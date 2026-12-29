#include "AsciiCtype.h"
#include "MethodCallSegment.h"
#include "InterpreterParts.h"   // decontCopied
#include "CoreLanes.h"
#include "Coro.h"
#include "MergeSort.h"
#include "NumTheory.h"

namespace rakupp {

void coerceElemValue(Interpreter& I, const std::string& want, Value& v, char how = 'o');   // InterpreterBinding.cpp
bool bridgedNumericInfix(Interpreter& I, const std::string& op, const Value& l, const Value& r, Value& out);   // InterpreterOperators.cpp

// How many positionals a `sort` / `min` / `max` callable takes: two or more is
// a comparator, fewer a key mapper. An operator (`&infix:<cmp>`, `&[<=>]`) is
// two, as Rakudo's infix protos `($, $, *%)` are, also when it is a multi
// dispatcher some scope extended — its own signature says nothing then.
// A lazy map/grep view reads its source by position. When it alone holds a
// source that only appends (LazySeqState::dropsRead), what it has read there
// goes, and its position with it: `gather {…}.map(…)` keeps neither (#263).
static void dropViewRead(const Value& src, size_t& spos) {
    if (spos < 1024 || !src.ext() || !std::static_pointer_cast<LazySeqState>(src.ext())->dropsRead) return;
    if (ValueList* a = src.arr(); a && src.arrS().use_count() == 2 && spos <= a->size())
        spos -= static_cast<LazySeqState*>(src.ext().get())->dropFront(*a, spos);
}
// …and one that reads its source by its OWN count (`.kv`, `.pairs`, `.rotor`):
// the source up to (logical) element L + need - 1, with what lies before L
// gone the same way. The offset to take off L comes back.
size_t lazyViewSource(Interpreter& I, const Value& src, size_t L, size_t need) {
    auto* st = src.ext() ? static_cast<LazySeqState*>(src.ext().get()) : nullptr;
    size_t off = st ? st->dropped : 0;
    if (st && st->dropsRead && L >= off + 1024 && src.arr() && src.arrS().use_count() == 2)
        off += st->dropFront(*src.arr(), L - off);
    I.materializeLazy(src, L - off + need);
    return off;
}
static size_t byArity(const Callable* c) {
    if (c->ci().params && !c->ci().params->empty()) return c->ci().params->size();
    const std::string& nm = c->ci().name;
    if (nm.size() > 8 && nm.compare(0, 7, "infix:<") == 0 && nm.back() == '>') return 2;
    return c->ci().placeholders.empty() ? (size_t)c->ci().whateverArity : c->placeholderPos();
}
// The built-in `&infix:<<=>>` / `<cmp>` / `<leg>` handed to `sort` as itself,
// which no user candidate extended: sort's operator lanes (cmpOp 1/2/3) answer
// as it would. 0 for anything else.
static int builtinCmpOp(const Callable* c) {
    if (!c || !c->ci().builtin || c->ci().isMultiDispatcher) return 0;
    const std::string& nm = c->ci().name;
    return nm == "infix:<<=>>" ? 1 : nm == "infix:<cmp>" ? 2 : nm == "infix:<leg>" ? 3 : 0;
}
// Every item a plain Str: `cmp`, `leg` and valueCmp all answer a byte compare
// for two of them (UTF-8 bytes order as code points), so sort that directly —
// valueCmp makes two std::string copies per comparison to get there. False
// leaves `order` untouched. `desc`: largest first.
static bool sortPlainStrs(const ValueList& items, std::vector<size_t>& order, bool desc) {
    for (auto& v : items)
        if (v.t != VT::Str || !v.hashKind.empty() || !v.enumName().empty()) return false;
    std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) {
        const int c = items[x].s.str().compare(items[y].s.str());
        return desc ? c > 0 : c < 0;
    });
    return true;
}

// A `next`/`last` PAYLOAD (6.e) joins the loop's results as a value — a Slip
// as its elements (`next slip($_, -$_)`), the Slip TYPE as itself.
static void pushLoopPayload(ValueList& out, const Value& v) {
    if (v.t == VT::Array && v.arr() && v.s == "Slip") { for (auto& e : *v.arr()) out.push_back(e); return; }
    out.push_back(v);
}

Value arrayMissingDefaultPublic(const Value& base);

// What `.pop`, `.shift` and the routines of those names take off an Array: false
// when it is empty. A HOLE comes off as what reading it would have given, the
// array's `is default`, else its element type (`my Int @a; @a[2] = 1; @a.shift`
// is Int), and an Array as the item it was.
bool Interpreter::takeArrayEnd(const Value& arr, bool back, Value& out) {
    {
        ParStripe gs(*this, arr.arr());
        if (RAKUPP_RACE_ON()) raceLenImpl(arr.arr(), RaceAcc::Write);
        ValueList& a = *arr.arr();
        if (a.empty()) return false;
        out = std::move(back ? a.back() : a.front());
        if (back) a.pop_back(); else a.erase(a.begin());
    }
    if (out.t == VT::Array) out.itemized = true;
    if (out.isHole()) out = arr.elemDefault() || !arr.ofType().empty() ? arrayMissingDefaultPublic(arr) : Value::any();
    return true;
}
Value coerceHash(const Value& v, bool store, bool objKeyed);
Value coerceArray(const Value& v, bool nativeTarget, bool storeNil);

// `%h.STORE(list)` / `@a.STORE(list)` — what `%h = list` and `@a = list` do,
// into the SAME container (an alias sees it), answering the container.
// (`:INITIALIZE` changes nothing for a plain one.) Nothing for another shape.
static std::optional<Value> plainContainerStore(const Value& inv, const ValueList& args) {
    ValueList pos;
    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) pos.push_back(a);
    if (pos.size() != 1) return std::nullopt;
    if (inv.t == VT::Hash) {
        Value nv = coerceHash(pos[0], /*store=*/true, inv.objKeyed);
        if (nv.hash()) *inv.hash() = *nv.hash();
    }
    else {
        Value nv = coerceArray(pos[0], false);
        if (nv.arr()) { keptEndsRefill(inv.arr()); *inv.arr() = *nv.arr(); }
    }
    return inv;
}

// A list of `src`'s ELEMENTS, element i being src's element `idx[i]`, carries
// where they came from (ElemView), so a write through it reaches the array as
// it does in Rakudo, whose list holds the array's own containers. `src` is a
// writable Array, or a list that already is such a view (the indices compose:
// `@a.reverse.reverse`, `.reverse.List`). A typed, defaulted or lazy array
// keeps its own checks on every store, which a mirrored write would skip: no
// view, and the list stays read-only as before.
void attachElemView(Value& out, const Value& src, ElemView order) {
    if (src.t != VT::Array || !src.arr() || !out.arr()) return;
    const size_t n = out.arr()->size();
    if (!src.isList) {
        // (a native array's elements are native, a defaulted one resets on Nil:
        // neither is a plain store, so neither gets a view)
        if (src.ext() || src.elemDefault() || src.holdsContainers() ||
            (!src.ofType().empty() && isNativeTypeName(src.ofType()))) return;
        order.src = src.arrS();
        order.srcSize = src.arr()->size();
        order.elemType = src.ofType();
        out.xw().view = std::move(order);
        return;
    }
    const ElemView* sv = src.elemView();
    if (!sv || src.arr()->size() == 0) return;
    // the same order over the same list: the source's view as it is
    if (order.kind == ElemView::Contig && order.a == 0 && n == src.arr()->size()) {
        out.xw().view = *sv;
        return;
    }
    if (n > 0xFFFFFFFFull) return;
    auto idx = std::make_shared<std::vector<uint32_t>>();
    idx->reserve(n);
    for (size_t i = 0; i < n; i++) {
        const size_t j = order.at(i);
        if (j >= src.arr()->size()) return;
        const size_t k = sv->at(j);
        if (k > 0xFFFFFFFFull) return;
        idx->push_back((uint32_t)k);
    }
    ElemView v;
    v.src = sv->src; v.srcSize = sv->srcSize; v.kind = ElemView::Explicit; v.idx = std::move(idx);
    out.xw().view = std::move(v);
}
static ElemView orderOf(ElemView::Kind k, size_t a = 0, size_t b = 0) {
    ElemView v; v.kind = k; v.a = a; v.b = b; return v;
}
// `.head(n)`, `.tail(n)`, `.skip(n)`, `.values` of an Array (or of a list of
// one's elements): the run from `start`, read from `n` items, is its elements
static void endsView(Value& out, const Value& inv, size_t n, size_t start) {
    if (inv.t == VT::Array && inv.arr() && inv.arr()->size() == n && out.arr() && !out.arr()->empty())
        attachElemView(out, inv, orderOf(ElemView::Contig, start));
}

// The container element i of such a list stands for: the Array's own slot,
// while the Array has the size it had when the list was made (after that its
// elements may have moved, and the list is values). Null for any other list.
// What writes through `$_` — map, grep, first, a `for` loop, an in-place
// hyper — asks it, as an assignment through `$r[i]` does, so `$r.map({ $_++ })`
// steps the array; viewElemSync then leaves the list holding what it wrote.
// (viewSlotOf: the same from a view a reader copied out of the list once, so
// a step per element asks only the Array's size; the reader checks i)
static inline Value* viewSlotOf(const ElemView& vw, size_t i) {
    if (!vw.src || vw.src->size() != vw.srcSize) return nullptr;
    const size_t k = vw.at(i);
    return k < vw.srcSize ? &(*vw.src)[k] : nullptr;
}
Value* viewElemSlot(const Value& list, size_t i) {
    const ElemView* vw = list.isList && !list.holdsContainers() ? list.elemView() : nullptr;
    return vw && list.arr() && i < list.arr()->size() ? viewSlotOf(*vw, i) : nullptr;
}
void viewElemSync(const Value& list, size_t i) {
    if (Value* s = viewElemSlot(list, i)) (*list.arr())[i] = *s;
}
// …a typed array's guard on such a write (elemAliasGuard), Any for an untyped one
Value viewElemGuard(Interpreter& I, const Value& list) {
    const ElemView* vw = list.elemView();
    if (!vw || !vw->src || vw->elemType.empty()) return Value::any();
    Value c = Value::array(); c.setArr(vw->src); c.ofTypeM() = vw->elemType;
    return I.elemAliasGuard(c, false, "");
}
// A lazy Seq that is such a list (grep's answer over an Array, a `.skip` of
// one) is read by the lazy arms an element a pull: each asks the slot as it
// reads, and the Seq's copy is made what the block wrote when the element is
// done, however the block was left (ViewSyncAt). One that drops what it has
// read (dropsRead) is never given a view: its positions move.
static bool lazyViewed(const Value& src) {
    return src.isList && !src.holdsContainers() && src.elemView() && src.ext() &&
           !std::static_pointer_cast<LazySeqState>(src.ext())->dropsRead;
}
// (the view is copied out once: a lazy list's is set when it is made, and the
// indices of one still growing are shared, so a step asks only the Array's size)
// (the test inline, the work not: most lists a reader reads are no view)
struct ViewSyncAt {
    const ElemView* vw; const Value& l; size_t i;
    ~ViewSyncAt() { if (vw) sync(); }
    void sync() const;
};
void ViewSyncAt::sync() const {
    auto* a = l.arr();
    if (i < a->size()) if (Value* s = viewSlotOf(*vw, i)) (*a)[i] = *s;
}
// …and the whole list as the positions a `for` loop walks (null: not a view).
// A lazy one's grow as the loop asks (`more`): one pull of the Seq, and its
// position, while the Array keeps its size.
std::shared_ptr<ArrayView> viewArrayView(const Value& list) {
    const bool lazy = lazyViewed(list) && std::static_pointer_cast<LazySeqState>(list.ext())->walkedLive();
    if (!lazy && !viewElemSlot(list, 0)) return nullptr;
    auto v = std::make_shared<ArrayView>();
    const ElemView vw = *list.elemView();
    v->first = vw.src;
    for (size_t i = 0; i < list.arr()->size(); i++) {
        const size_t k = vw.at(i);
        if (k >= vw.srcSize) return nullptr;
        v->second.push_back(k);
    }
    if (lazy)
        v->more = [l = list, vw](ArrayView& av) {
            auto st = std::static_pointer_cast<LazySeqState>(l.ext());
            const size_t n = av.second.size();
            while (l.arr()->size() <= n)
                if (st->exhausted || !st->appendNext || !st->appendNext(*l.arr())) { st->exhausted = true; return false; }
            const size_t k = vw.at(n);
            if (k >= vw.srcSize || vw.src->size() != vw.srcSize) return false;
            av.second.push_back(k);
            return true;
        };
    return v;
}

// BagHash.add(items): ONE onto each item's count (a new key at 1), an
// Iterable argument iterated one level, answering Nil. The counts come from
// a bag built of the items, so each key keeps its own type (an Int stays one).
static Value bagHashAdd(const Value& inv, const ValueList& args) {
    ValueList items;
    for (auto& a : args) {
        if (a.t == VT::Pair && a.namedArg) continue;
        // (a quanthash or Hash iterates to its Pairs, one element each)
        if ((a.t == VT::Array && !a.itemized) || a.t == VT::Range || (a.t == VT::Hash && !a.itemized))
            for (auto& x : toList(a)) items.push_back(x);
        else items.push_back(a);
    }
    // a Pair is an ELEMENT here, not a key => weight entry
    Value delta = makeBaggy(items, "BagHash", /*pairsAsElements=*/true);
    if (delta.hash())
        for (auto& kv : *delta.hash()) {
            auto it = inv.hash()->find(kv.first);
            if (it == inv.hash()->end()) (*inv.hash())[kv.first] = kv.second;
            else {
                auto keep = it->second.pairKeyShared();
                Value c = rtAdd(it->second, kv.second);   // (exactly, past 2**63 too)
                c.pairKeyRawM() = keep;
                it->second = std::move(c);
            }
        }
    return Value::nil();
}

// One element of a .flat: append x (or its spread) to out. Shared by the eager
// arm and the lazy view over an endless source (issue #30 follow-up) — the
// rules are .flat's own, and they are about the SLOT x sits in, not about x:
// a bare list slot spreads its Iterable, an ARRAY's slot never does because
// array assignment itemises each element into a Scalar container. So
// `.Array` of an ARRAY is a new Array (Rakudo's List.Array), and a lazy one is
// no exception: `my @l = 1..*; my $c = @l.Array; $c[0] = 99` leaves `@l[0]`
// alone. The copy keeps its own buffer and fills it from the source's, which
// it grows through the source's own pull, so each side is reified once.
static Value lazyArrayCopy(const Value& inv) {
    auto srcSt = std::static_pointer_cast<LazySeqState>(inv.ext());
    Value src = inv; src.itemized = false;
    Value out = Value::array(*inv.arr());
    decontCopiedElems(*out.arr());
    auto st = std::make_shared<LazySeqState>(*srcSt);
    st->pullHint = 0; st->dropsRead = false; st->dropped = st->keepTail = 0;   // (it reads by the copy's size)
    LazySeqState* stp = st.get();
    st->appendNext = [src, srcSt, stp](ValueList& buf) -> bool {
        ValueList& from = *src.arr();
        while (from.size() <= buf.size() && !srcSt->exhausted) {
            srcSt->pullHint = stp->pullHint;
            if (!srcSt->appendNext(from)) { srcSt->exhausted = true; break; }
        }
        stp->pullHint = 0;
        stp->exhausted = srcSt->exhausted;
        if (from.size() <= buf.size()) return false;
        const size_t had = buf.size();
        buf.insert(buf.end(), from.begin() + (std::ptrdiff_t)had, from.end());
        for (size_t i = had; i < buf.size(); i++) decontCopied(buf[i]);
        return true;
    };
    out.extM() = st;
    return out;
}

// `my @a = (1,2),(3,4); @a.flat` is TWO elements even though each element is
// a List, while `((1,2),(3,4)).flat` is four. `.item` opts out either way —
// a Hash's too: `($%h, 1).flat` keeps it whole, where `(%h, 1).flat` spreads
// its pairs — and `:hammer` (6.e) flattens containers regardless.
// `levels` is how many levels may still open below this element's own list:
// 0 keeps `x` whole whatever it is, a negative count never runs out. An
// element kept whole is not read at all (a gather inside stays unpulled).
static void flatOneInto(const Value& x, bool ofArray, bool hammer, ValueList& out, long long levels = -1) {
    if (isJunction(x)) { out.push_back(x); return; }   // one value: its eigenstates are not elements
    if (levels != 0 && (hammer || (!ofArray && !x.itemized))) {
        const long long below = levels < 0 ? -1 : levels - 1;
        if (x.t == VT::Array && x.arr()) {
            forceLazy(x);   // an unpulled gather flattens into its ELEMENTS
            for (auto& e : *x.arr()) flatOneInto(e, !x.isList, hammer, out, below);
            return;
        }
        // a Hash or a Map is Iterable and opens into its pairs; a Set, a Bag
        // and every object kept in a hash are not, and stay whole
        if (x.t == VT::Hash && x.hash() && (x.hashKind.empty() || x.hashKind == "Map" || x.hashKind == "Hash")) {
            for (auto& kv : *x.hash()) out.push_back(hashEntryPair(x, kv.first, kv.second));
            return;
        }
        if (x.t == VT::Range) { for (auto& e : x.flatten()) out.push_back(e); return; }
    }
    // What stays whole in an Array stays whole BECAUSE it is in a container,
    // and `.raku` says so: `[1, (2, 3)].flat` is `(1, $(2, 3))` (sheet LA-34),
    // `([1, [2]],).flat(1, :hammer)` is `(1, $[2])`.
    Value keep = x;
    if (ofArray && (keep.t == VT::Array || keep.t == VT::Hash)) keep.itemized = true;
    out.push_back(std::move(keep));
}
// `.flat`'s arguments: `:hammer`, and the level count. No count, `*`,
// `Whatever`, Inf and a negative count (Rakudo's wraps as unsigned) all mean
// every level, which is -1 here; any other value counts as its `.Int`.
struct FlatSpec { bool hammer = false; long long levels = -1; };
static FlatSpec flatSpec(const ValueList& args) {
    FlatSpec f; size_t npos = 0;
    for (auto& a : args) {
        if (a.t == VT::Pair) {
            if (a.s == "hammer") f.hammer = !a.pairVal() || a.pairVal()->truthy();
            continue;
        }
        if (++npos > 1)
            throw RakuError{Value::typeObj("X::AdHoc"),
                            "Too many positionals passed; expected 1 or 2 arguments but got " + std::to_string(npos + 1)};
        if (a.t == VT::Whatever || (a.t == VT::Type && a.s == "Whatever")) continue;
        const double n = a.toNum();
        if (std::isinf(n) || std::isnan(n)) continue;
        f.levels = a.t == VT::Int ? a.toInt() : (long long)n;
        if (f.levels < 0) f.levels = -1;
    }
    return f;
}
// A `.flat` or `flatmap` element that is itself a list still being produced
// (a gather, an endless one): its elements come one a pull, as the result is
// read. flatOneInto reads an element whole, and this one may never end:
// `(1, 2).flatmap({ gather { take $_ for 1..* } })[^3]`.
// `below` is the level count its elements are flattened with.
struct FlatInner {
    Value cur; size_t at = 0; long long below = -1;
    static bool takes(const Value& x, bool hammer = false) {
        if (!(x.t == VT::Array && x.ext() && x.arr() && (hammer || !x.itemized))) return false;
        auto* st = static_cast<LazySeqState*>(x.ext().get());
        return st->infinite || st->walkedLive();
    }
    void take(Value x, long long levels = -1) { cur = std::move(x); at = 0; below = levels; }
    bool pull(Interpreter& I, bool hammer, ValueList& out) {   // one more of it; false when it has ended (or there is none)
        while (cur.t == VT::Array) {
            const size_t off = lazyViewSource(I, cur, at, 1);
            if (at - off >= cur.arr()->size()) { cur = Value::nil(); return false; }
            const size_t had = out.size();
            flatOneInto((*cur.arr())[at++ - off], !cur.isList, hammer, out, below);
            if (out.size() > had) return true;
        }
        return false;
    }
};

// .rotor/.batch argument parsing, shared by the eager arm and the lazy view
// over an endless source. Sizes CYCLE (rotor(2, 3) is windows of 2, 3, 2, …);
// `size => gap` starts the next window size+gap later (negative overlaps);
// batch implies :partial, rotor drops a short final window unless :partial.
struct RotorSpec { long long n, step; };
static const long long kAll = 4000000000000000000LL; // a `*` / Inf rotor size: everything that is left
// `.map` needs a Callable. Anything else is X::Cannot::Map, which carries what
// was being mapped, how it was spelled, and the mistake it usually is — a
// Whatever swallowed by a list, a missing block, a `.classify` written as a
// `.map` (Nil-Any sheet NA-20).
[[noreturn]] void throwCannotMap(Interpreter& I, const std::string& what, const Value& using_);

// A START POSITION that is negative, or past what an Int can hold, is out of
// range for every string search that takes one — index, rindex, indices,
// contains, substr-eq — and the answer is a RETURNED Failure naming the method,
// the value and the range (Str sheet ST-27; roast asserts it with fails-like).
// A position merely past the END of the string is not an error. The exception
// is the one Rakudo's Str!fail-oor builds: `what` is "Position in calling
// 'index'", the range a Str, no comment, and the message reads "… out of
// range. Is: -1, should be in 0..3".
Value outOfRangePos(Interpreter& I, const std::string& method, const Value& gotIn, long long chars) {
    // a Num position is reported as the Int it makes: `.index("y", 1e34)` got
    // 9999999999999999455752309870428160 (and an Inf or a NaN, no Int, dies)
    Value got = gotIn;
    if (got.t == VT::Num) { got = I.methodCall(gotIn, "Int", ValueList{}); I.sinkValue(got); }
    const std::string what = "Position in calling '" + method + "'";
    const std::string range = "0.." + std::to_string(chars);
    const std::string msg = what + " out of range. Is: " + got.gist() + ", should be in " + range;
    Value f = rakuppNewFailure();
    (*f.hash())["exception"] = I.makeTypedEx("X::OutOfRange",
        {{"got", got}, {"what", Value::str(what)}, {"range", Value::str(range)},
         {"comment", Value::any()}}, msg);
    (*f.hash())["message"] = Value::str(msg);
    return f;
}
Value outOfRangePos(Interpreter& I, const std::string& method, const Value& got,
                    const std::string& subject) {
    return outOfRangePos(I, method, got, (long long)graphemeCount(subject));
}

static void parseRotorSpecs(const ValueList& args, bool isBatch,
                            std::vector<RotorSpec>& specs, bool& partial) {
    // A size of 0 is an empty sublist, which a rotor CYCLE may hold —
    // `(0..5).rotor(0, 1, *)` is ((), (0,), (1..5)) — but never a lone one,
    // and never a batch (S32-list/rotor.t)
    for (auto& a : args)
        if (a.isNumeric() && (a.toInt() < 0 || (a.toInt() == 0 && (isBatch || args.size() == 1)))) {
            // a real INSTANCE, so `.got` / `.range` / `.what` answer — the suite
            // asks `throws-like …, X::OutOfRange, got => 0`
            const std::string msg = "batch size is out of range. Is: " +
                std::to_string(a.toInt()) + ", should be in 1..^Inf";
            throw RakuError{g_makeTypedEx
                ? g_makeTypedEx("X::OutOfRange",
                    {{"got", a}, {"range", Value::str("1..^Inf")},
                     {"what", Value::str(isBatch ? "Batching sublist length is"
                                                 : "Rotorizing sublist length is")}}, msg)
                : Value::typeObj("X::OutOfRange"), msg};
        }
    partial = isBatch;
    // `.rotor(*@cycle)` is SLURPY, so a Positional argument spreads:
    // `.rotor(flat (3 xx $a), (2 xx $b))` hands over one list and means
    // the sizes inside it.
    ValueList flatArgs;
    for (auto& a : args) {
        // an ENDLESS range of sizes (`.rotor(1..*)`) is read as far as any list
        // could need: every size takes at least one element
        if (a.t == VT::Range && isEndlessRange(a)) {
            for (long long k = a.rFrom() + (a.rExFrom() ? 1 : 0), c = 0; c < 100000; k++, c++)
                flatArgs.push_back(Value::integer(k));
            continue;
        }
        if ((a.t == VT::Array || a.t == VT::Range) && !a.itemized)
            for (auto& x : a.flatten()) flatArgs.push_back(x);
        else flatArgs.push_back(a);
    }
    for (auto& a : flatArgs) {
        if (a.t == VT::Pair && a.s == "partial") { if (!a.pairVal() || a.pairVal()->truthy()) partial = true; }
        // `.batch(:2elems)` names the batch SIZE. It fell into the `size => gap`
        // arm below, where the key "elems" numified to 0 and the size became 1
        // with a gap of 1 + 2 — so `(1..5).batch(:2elems)` was `((1,), (4,))`
        // (Nil-Any sheet NA-30).
        else if (a.t == VT::Pair && !a.hasPairKey() && a.s == "elems" && a.pairVal()) {
            long long n = a.pairVal()->toInt(); if (n < 1) n = 1;
            specs.push_back({n, n});
        }
        else if (a.t == VT::Pair && a.pairVal()) {
            long long n = a.hasPairKey() ? a.nonStrKey().toInt() : std::atoll(a.s.c_str());
            if (n < 1) n = 1;
            specs.push_back({n, n + a.pairVal()->toInt()});
        }
        else if (a.t == VT::Whatever || (a.t == VT::Num && std::isinf(a.toNum()) && a.toNum() > 0))
            specs.push_back({kAll, kAll});
        else if (a.isNumeric()) { long long n = a.toInt(); if (n < (isBatch ? 1 : 0)) n = isBatch ? 1 : 0; specs.push_back({n, n}); }
    }
    if (specs.empty()) specs.push_back({1, 1});
}

// `.map` with an `is rw`, raw or `\x` parameter binds it to the Array's element, as
// a hyper's is (pendingRwSlots): one slot per parameter of the chunk, for the one call
// — `@a.map(&postfix:<++>)` steps each element
static bool takesRwParam(const Value& code) {
    if (!code.code() || code.code()->ci().builtin || !code.code()->ci().params) return false;
    for (auto& pp : *code.code()->ci().params)
        if (!pp.named && !pp.invocant && (pp.isRw || pp.isRaw || pp.sigil == '\\')) return true;
    return false;
}
struct RwSlotScope {
    ExecContext& t; std::vector<Value*> slots;
    RwSlotScope(ExecContext& x, Value* first, size_t n) : t(x) {
        if (!first) return;
        for (size_t k = 0; k < n; k++) slots.push_back(first + k);
        t.pendingRwSlots = &slots;
    }
    ~RwSlotScope() { if (!slots.empty()) t.pendingRwSlots = nullptr; }
};

[[noreturn]] void throwCannotMap(Interpreter& I, const std::string& what, const Value& u) {
    const bool listy = u.t == VT::Array || u.t == VT::Range;
    const bool hashy = u.t == VT::Hash;
    std::string using_ = listy ? "a List" : hashy ? "a Hash"
                                                  : "'" + I.methodCall(u, "raku", ValueList{}).toStr() + "'";
    std::string suggestion =
        hashy ? "Did you mean to add a stub ({ ... }) or did you mean to .classify?"
      : listy ? "Did a * (Whatever) get absorbed by a comma, range, series, or list repetition?\n"
                "Consider using a block if any of these are necessary for your mapping code."
              : "Did a * (Whatever) get absorbed by a list?";
    I.throwTypedV("X::Cannot::Map",
                  {{"what", Value::str(what)}, {"using", Value::str(using_)},
                   {"suggestion", Value::str(suggestion)}},
                  "Cannot map a " + what + " using " + using_ + "\n" + suggestion);   // (Rakudo's message ends with it)
}

} // namespace rakupp

// The TAIL of the method-dispatch chain.
//
// methodCallInner was a single 9,138-line function — 61% of Builtins.cpp, and
// enough on its own to make a GCC -O3 build of that file take 88s against
// clang's 27s, because the optimiser is superlinear in function size. This is
// the last ~2,200 lines of that chain, moved out verbatim.
//
// It is a SEGMENT, not a category. The chain is ORDER-SENSITIVE — an earlier arm
// shadows a later one — so these arms must keep running after every earlier segment
// (methodCallInner through methodCallPart3) and before the unknown-method fallthrough. Do not reorder them
// against the rest, and add a new arm where its priority belongs, not where it
// reads nicely.
//
// Returning std::optional lets every arm keep its original `return X;`: nothing
// inside was rewritten, so a `return` in a nested lambda still means what it did.
// nullopt = "not handled here", and the caller falls through to the next segment.
namespace rakupp {

// Does a map block `return` from the routine around it? A `return` anywhere in
// the block counts — but not one in a routine nested inside it, which returns
// from that routine instead. Asked once per block body (see the map arm).
static bool stmtReturnsOut(const Stmt* s);
static bool bodyReturnsOut(const std::vector<StmtPtr>& b) {
    for (auto& s : b) if (stmtReturnsOut(s.get())) return true;
    return false;
}
static bool exprReturnsOut(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Unary: { auto* u = static_cast<const Unary*>(e);
            if (u->op == "return" || u->op == "return-rw") return true;
            return exprReturnsOut(u->operand.get()); }
        case NK::BlockExpr: { auto* be = static_cast<const BlockExpr*>(e);
            return !be->isSub && bodyReturnsOut(be->body); }
        case NK::Assign: { auto* a = static_cast<const Assign*>(e);
            return exprReturnsOut(a->target.get()) || exprReturnsOut(a->value.get()); }
        case NK::Binary: { auto* b = static_cast<const Binary*>(e);
            return exprReturnsOut(b->lhs.get()) || exprReturnsOut(b->rhs.get()); }
        case NK::Call: { auto* c = static_cast<const Call*>(e);
            if (c->name == "return" || c->name == "return-rw" || exprReturnsOut(c->callee.get())) return true;
            for (auto& a : c->args) if (exprReturnsOut(a.get())) return true;
            return false; }
        case NK::MethodCall: { auto* mc = static_cast<const MethodCall*>(e);
            if (exprReturnsOut(mc->inv.get())) return true;
            for (auto& a : mc->args) if (exprReturnsOut(a.get())) return true;
            return false; }
        case NK::Index: { auto* ix = static_cast<const Index*>(e);
            return exprReturnsOut(ix->base.get()) || exprReturnsOut(ix->index.get()); }
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e);
            return exprReturnsOut(t->cond.get()) || exprReturnsOut(t->then.get()) || exprReturnsOut(t->els.get()); }
        case NK::ListExpr:
            for (auto& i : static_cast<const ListExpr*>(e)->items) if (exprReturnsOut(i.get())) return true;
            return false;
        case NK::ChainExpr:
            for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (exprReturnsOut(o.get())) return true;
            return false;
        case NK::Pair: return exprReturnsOut(static_cast<const PairExpr*>(e)->value.get());
        default: return false;
    }
}
static bool stmtReturnsOut(const Stmt* s) {
    if (!s) return false;
    switch (s->kind) {
        case NK::ReturnStmt: return true;
        case NK::ExprStmt: return exprReturnsOut(static_cast<const ExprStmt*>(s)->e.get());
        case NK::Block: return bodyReturnsOut(static_cast<const Block*>(s)->stmts);
        case NK::IfStmt: { auto* f = static_cast<const IfStmt*>(s);
            for (auto& br : f->branches) {
                if (exprReturnsOut(br.first.get())) return true;
                if (br.second && bodyReturnsOut(br.second->stmts)) return true;
            }
            return f->elseBlock && bodyReturnsOut(f->elseBlock->stmts); }
        case NK::WhileStmt: { auto* w = static_cast<const WhileStmt*>(s);
            return exprReturnsOut(w->cond.get()) || (w->body && bodyReturnsOut(w->body->stmts)); }
        case NK::RepeatStmt: { auto* r = static_cast<const RepeatStmt*>(s);
            return exprReturnsOut(r->cond.get()) || (r->body && bodyReturnsOut(r->body->stmts)); }
        case NK::LoopStmt: { auto* l = static_cast<const LoopStmt*>(s);
            return exprReturnsOut(l->init.get()) || exprReturnsOut(l->cond.get()) ||
                   exprReturnsOut(l->incr.get()) || (l->body && bodyReturnsOut(l->body->stmts)); }
        case NK::ForStmt: { auto* f = static_cast<const ForStmt*>(s);
            return exprReturnsOut(f->list.get()) || (f->body && bodyReturnsOut(f->body->stmts)); }
        case NK::GivenStmt: { auto* g = static_cast<const GivenStmt*>(s);
            return exprReturnsOut(g->topic.get()) || (g->body && bodyReturnsOut(g->body->stmts)); }
        case NK::WhenStmt: { auto* w = static_cast<const WhenStmt*>(s);
            return exprReturnsOut(w->cond.get()) || (w->body && bodyReturnsOut(w->body->stmts)); }
        default: return false;   // a nested routine returns from itself
    }
}
static bool mapBlockReturnsOut(const Value& fn) {
    if (fn.t != VT::Code || !fn.code() || !fn.code()->ci().body || fn.code()->ci().builtin) return false;
    thread_local std::unordered_map<const void*, bool> seen;   // per body, asked once
    const void* key = fn.code()->ci().body;
    auto it = seen.find(key);
    if (it != seen.end()) return it->second;
    bool r = bodyReturnsOut(*fn.code()->ci().body);
    seen.emplace(key, r);
    return r;
}

bool mayHaveStateDecl(const Stmt* s);

std::pair<long long, long long> Interpreter::hyperCfgOf(const Value& v) {
    if (v.t != VT::Array || (v.s != "HyperSeq" && v.s != "RaceSeq")) return {-1, -1};
    return {v.rFrom() > 0 ? v.rFrom() : -1, v.rTo() > 0 ? v.rTo() : -1};
}

// The settings are the VALUE's, in the two fields a Range keeps its ends in
// and a list leaves at 0: they go where the sequence goes and end with it.
// Never by its storage: an Array's `.race` shares the array's, and a freed
// list's address is the next one's.
void Interpreter::hyperCfgSet(Value& v, std::pair<long long, long long> cfg) {
    if (v.t != VT::Array || (cfg.first < 0 && cfg.second < 0 && !v.rFrom() && !v.rTo())) return;
    v.rFromM() = std::max(0LL, cfg.first);
    v.rToM() = std::max(0LL, cfg.second);
}

// `.map` / `.grep` on a HyperSeq or RaceSeq: the block runs on worker threads,
// in batches (runParallel), and the answer is a HyperSeq / RaceSeq again, in
// source order, carrying the same :batch / :degree on. Each call is a ROUTINE
// frame for `$/`, as a `start` block's is, so a match in the block is that
// call's own rather than a write every worker makes to the enclosing routine's.
//
// What stays serial, however it is asked for: a block that `return`s (the lazy
// map arm answers it), loop phasers (Rakudo refuses them in a hyper), `state`
// (one variable every worker would initialize and bump at once), a matcher
// that is not a block, and grep's adverbs and N-at-a-time form.
bool Interpreter::hyperSeqCall(const Value& inv, const std::string& m, ValueList& args,
                               const ValueList& items, Value& out) {
    const bool isMap = m == "map";
    if ((!isMap && m != "grep") || args.size() != 1 || args[0].t != VT::Code || !args[0].code())
        return false;
    const Value fn = args[0];
    const Callable& c = *fn.code();
    if (mapBlockReturnsOut(fn)) return false;
    if (c.ci().body)
        for (auto& s : *c.ci().body) {
            if (s->kind == NK::Block) {
                const std::string& ph = static_cast<Block*>(s.get())->phaser;
                if (ph == "FIRST" || ph == "NEXT" || ph == "LAST") return false;
            }
            if (mayHaveStateDecl(s.get())) return false;
        }
    const size_t ar = std::max<size_t>(1, codeArity(fn));
    if (!isMap && ar > 1) return false;
    // (as the serial map: a chunk short of the REQUIRED parameters dies)
    size_t required = ar;
    if (c.ci().params && !c.ci().params->empty()) {
        size_t req = 0;
        for (auto& pp : *c.ci().params)
            if (!pp.named && !pp.slurpy && !pp.optional && !pp.defaultVal) req++;
        if (req <= ar) required = req;
    }
    // `$_` aliases the element, as in the serial arms: each worker writes only
    // the elements of its own batches
    ValueList* const src = ar == 1 && inv.t == VT::Array && inv.arr() &&
                           items.size() == inv.arr()->size() ? inv.arr() : nullptr;
    // …through the typed array's guard, as the serial map's (`my Int @a; @a.hyper.map({ $_ = "x" })` dies)
    const Value wbGuard = src ? elemAliasGuard(inv, false, "") : Value::any();
    auto alias = [&](size_t i) {
        tctx().topicWriteback = &(*src)[i];
        if (wbGuard.t == VT::Array) tctx().topicWritebackGuard = {&(*src)[i], &wbGuard};
    };
    const bool asRoutine = c.ci().isBlock;
    const size_t total = items.size();
    const auto cfg = hyperCfgOf(inv);
    ValueList res;
    runParallel((total + ar - 1) / ar, cfg.first > 0 ? (size_t)cfg.first : 64,
                cfg.second > 0 ? (size_t)cfg.second : 0, [&]() -> ParIter {
        return [&, this](size_t k, ValueList* o) -> bool {
            // the call registers are one-shot; clear them however the call ends
            struct Regs { ~Regs() { tctx().topicWriteback = nullptr; tctx().forceRoutineFrame = false; } } regs;
            const size_t i = k * ar;
            if (isMap) {
                ValueList ca;
                for (size_t j = 0; j < ar && i + j < total; j++) ca.push_back(items[i + j]);
                if (ca.size() < required)
                    throw RakuError{Value::typeObj("X::AdHoc"),
                        "Too few positionals passed; expected " + std::to_string(required) +
                            " arguments but got " + std::to_string(ca.size())};
                if (src) alias(i);
                tctx().forceRoutineFrame = asRoutine;
                Value r;
                try { r = callCallable(fn, std::move(ca)); }
                catch (LastEx& le) { if (le.hasVal) pushLoopPayload(*o, le.val); return false; }
                catch (NextEx& ne) { if (ne.hasVal) pushLoopPayload(*o, ne.val); return true; }
                if (r.t == VT::Array && r.isList && r.s == "Slip")
                    for (auto& x : *r.arr()) o->push_back(x);
                else o->push_back(std::move(r));
                return true;
            }
            for (;;) {   // (again from the top on a `redo`)
                const Value v = items[i];
                if (src) alias(i);
                tctx().forceRoutineFrame = asRoutine;
                bool match;
                try { match = predAnswerTruthy(*this, callCallable(fn, ValueList{v}), v); }
                catch (LastEx&) { return false; }
                catch (NextEx&) { return true; }
                catch (RedoEx&) { continue; }
                // (a write to `$_` shows in what is kept)
                if (match) o->push_back(src ? (*src)[i] : v);
                return true;
            }
        };
    }, &res);
    out = Value::array(); out.isList = true; out.s = inv.s;
    *out.arr() = std::move(res);
    if (cfg.first >= 0 || cfg.second >= 0) hyperCfgSet(out, cfg);
    return true;
}

// `has $.b handles *`: the object hands a name it has no method for to the
// attribute. nullopt when no attribute of its class delegates everything.
std::optional<Value> Interpreter::catchAllDelegation(const Value& inv, const MName& m, ValueList& args,
                                                     const std::vector<ExprPtr>* rwArgs) {
    if (!(inv.t == VT::Object && inv.obj() && inv.obj()->cls)) return std::nullopt;
    for (ClassInfo* c = inv.obj()->cls.get(); c; c = c->parent.get()) {
        for (auto& a : c->attrs)
            for (auto& h : a.handles)
                if (h == "*") {
                    auto ait = inv.obj()->attrs.find(a.name);
                    Value target = ait != inv.obj()->attrs.end() ? ait->second : Value::any();
                    // an unset typed attr delegates to its type object
                    if ((target.t == VT::Any || target.t == VT::Nil) && !a.type.empty())
                        target = Value::typeObj(a.type);
                    // …and only for what the delegate CAN do: the rest is
                    // the class's own FALLBACK's (delegation beats FALLBACK,
                    // FALLBACK catches what delegation does not)
                    ClassInfo* tcls = target.t == VT::Object && target.obj() ? target.obj()->cls.get()
                                    : target.t == VT::Type && classes_.count(target.s) ? classes_[target.s].get()
                                    : nullptr;
                    if (inv.obj()->cls->findMethod("FALLBACK") && tcls && !tcls->findMethod(m)) {
                        Value* fb = inv.obj()->cls->findMethod("FALLBACK");
                        ValueList fa; fa.push_back(Value::str(m));
                        for (auto& x : args) fa.push_back(x);
                        return invokeMethod(*fb, inv, fa);
                    }
                    return methodCall(target, m, std::move(args), rwArgs);
                }
    }
    return std::nullopt;
}

// The fold behind a borrowed `.sum` / `.min` / `.max` (see methodCallTail):
// nullopt unless every element is a plain Int (or, for `.sum`, every one a
// Num), which is what lets it walk the live array — no element of either kind
// runs user code. An Int sum that leaves int64 goes on through applyArith,
// where BigInts live; Ints compare as Ints, keeping the first on ties.
std::optional<Value> borrowedNumericFold(const ValueList& a, char how) {   // (CoreLanes.h: the lanes fold with it too)
    if (a.empty()) return std::nullopt;
    auto plainInt = [](const Value& v) {
        return v.t == VT::Int && !v.x_ && v.hashKind.empty() && v.enumName().empty() && v.enumType().empty();
    };
    auto plainNum = [](const Value& v) {
        return v.t == VT::Num && !v.x_ && v.hashKind.empty() && v.enumName().empty() && v.enumType().empty();
    };
    if (plainInt(a[0])) {
        for (const Value& v : a) if (!plainInt(v)) return std::nullopt;
        if (how == 's') {
            long long acc = 0;
            for (size_t k = 0; k < a.size(); k++) {
                const long long x = a[k].i;
                long long next;
                if (!add_ovf(acc, x, &next)) { acc = next; continue; }   // (IntOps.h: MSVC has no builtin)
                Value big = Value::integer(acc);
                for (; k < a.size(); k++) big = applyArith("+", big, a[k]);
                return big;
            }
            return Value::integer(acc);
        }
        size_t at = 0;
        long long best = a[0].i;
        for (size_t k = 1; k < a.size(); k++) {
            const long long x = a[k].i;
            if (how == '<' ? x < best : x > best) { best = x; at = k; }
        }
        return a[at];
    }
    if (how == 's' && plainNum(a[0])) {
        for (const Value& v : a) if (!plainNum(v)) return std::nullopt;
        double acc = 0;   // the Int 0 the general fold starts from, as a Num
        for (const Value& v : a) { const double x = v.n; acc += x; }
        return Value::number(acc);
    }
    return std::nullopt;
}

// `$_` aliases the element `slot` for the block's call (the one-shot
// tctx().topicWriteback), and a typed array's element refuses what its type
// does (`guard`, elemAliasGuard: #184). The call has no name for the array, so
// the refusal names none.
static inline void aliasTopic(ExecContext& t, Value* slot, const Value& guard) {
    t.topicWriteback = slot;
    if (guard.t == VT::Array) t.topicWritebackGuard = {slot, &guard};
}

// ---- `map`, `flatmap` and `grep` over a list that is all there ------------
//
// The block runs when the result is READ, a chunk a pull, as Rakudo's does:
// `for @a.map({…}) {…}` runs block, body, block, body, `.first` and `[0]` run
// it as far as their answer, and a map nobody reads runs nothing. One loop for
// every reader, so the one that wants it all (`my @b = …`, `.elems`, a sunk
// statement) pulls until it ends. A step answers false when the list is done.
struct ChainStep {
    Interpreter* I;
    Value inv, fn;        // the invocant, whose own elements `$_` aliases; the block (grep: the matcher)
    ValueList items;      // its elements when the call was made, or (live) none
    size_t ar = 1, required = 1, i = 0;
    bool aliasable = false, loopPh = false, holesRead = false, rwParam = false, flat = false, elemItems = false;
    bool live = false;    // a plain Array: its own elements, read where they are when asked for
    bool viewed = false;  // a list of an Array's elements (ElemView): `$_` is the Array's slot (viewElemSlot)
    bool lean = false;    // …one at a time by a block that asks for nothing more: the short loops below
    char adv = 'v';       // grep's shape: v values, k indices, K :kv, p pairs
    Value wbGuard;
    BlockLoopCtl ctl;     // the block's `next` and `last` come back as a flag
    FlatInner inner;      // flatmap: an answer still being produced, spread as it is read
    ElemView view;        // (viewed: the list's view, copied once)
    ArrayReader rd;       // (after `inv` and `view`, which hold the storage it names)
    Value* viewSlot(size_t at) const { return viewed && at < inv.arr()->size() ? viewSlotOf(view, at) : nullptr; }
    Value* slotAt(size_t at) const {
        if (Value* s = viewSlot(at)) return s;
        return inv.arr() && at < inv.arr()->size() ? &(*inv.arr())[at] : nullptr;
    }
    // (after the block, the view's own copy holds what it wrote)
    struct Sync { const ChainStep& c; size_t at; ~Sync() { if (Value* s = c.viewSlot(at)) (*c.inv.arr())[at] = *s; } };
    void viewSetup(Interpreter& in) {
        viewed = aliasable && ar == 1 && viewElemSlot(inv, 0);   // (an `is rw` pair binds slots side by side: not a view's)
        if (viewed) { view = *inv.elemView(); wbGuard = viewElemGuard(in, inv); }
    }
    // The Array whose slots this reads (its own, or the one its list is a
    // view of) may be refilled before this has read to its end: it then reads
    // on over what the Array held (ArrayReader). A native array has no
    // containers to keep, and a List is never refilled.
    bool left = false;    // …and has: its slots are the Array's no longer
    void reads() {
        if (viewed) rd.reading(view.src.get());
        else if ((live || aliasable || rwParam) && inv.t == VT::Array && !inv.isList && inv.arr() &&
                 !isNativeTypeName(inv.ofType()))
            rd.reading(inv.arr());
    }
    void leave() {
        PRef<ValueList> held = rd.take();
        left = true;
        if (viewed) viewed = false;   // (its list holds what it read)
        else inv.setArr(std::move(held));
        if (picks) for (uint32_t& k : *picks) k = UINT32_MAX;   // (grep's answer writes through no more)
    }
    bool ended() { rd.done(); return false; }
    size_t size() const { return live ? inv.arr()->size() : items.size(); }
    Value elem(size_t at) const {   // what the block is handed (an Array's element is an item)
        if (const Value* s = viewSlot(at)) return *s;   // (what the Array holds now)
        if (!live) return items[at];
        Value e = (*inv.arr())[at];
        if (elemItems) itemizeScalar(e);
        return e;
    }
    // …a plain Array's (lazyChainSource's test): nothing between the block and the storage
    static bool ownElements(const Value& inv) {
        return inv.t == VT::Array && !inv.ext() && inv.arr() && inv.s.empty() && inv.ofType().empty() &&
               !inv.elemDefault() && !inv.holdsContainers() && !inv.elemView() && !isMultiDimShaped(inv);
    }
    void mapSetup(Interpreter& in, bool ownElems) {
        // A block of arity N consumes N elements per iteration
        // (e.g. `%h.kv.map(-> $k, $v {…})` or `{ $^a … $^b }`).
        ar = std::max<size_t>(1, codeArity(fn));
        aliasable = ar == 1 && ownElems;
        if (aliasable) wbGuard = in.elemAliasGuard(inv, false, "");   // (aliasTopic)
        viewSetup(in);
        // Does the block carry loop phasers (FIRST/NEXT/LAST)? One scan;
        // if so, hand callCallableRaw per-iteration control so they fire
        // with loop semantics in the block's own env (Base64's encoder
        // computes its padding in a LAST that reads the block param).
        if (fn.code() && fn.code()->ci().body)
            for (auto& st : *fn.code()->ci().body)
                if (st->kind == NK::Block) {
                    const std::string& ph = static_cast<Block*>(st.get())->phaser;
                    if (ph == "FIRST" || ph == "NEXT" || ph == "LAST") { loopPh = true; break; }
                }
        // `-> $a, $b?` takes a short last chunk happily (Nil-Any sheet
        // NA-20; roast S32-list/map.t asserts the death of `-> $a, $b`)
        required = ar;
        if (fn.code() && fn.code()->ci().params && !fn.code()->ci().params->empty()) {
            size_t req = 0;
            for (auto& pp : *fn.code()->ci().params)
                if (!pp.named && !pp.slurpy && !pp.optional && !pp.defaultVal) req++;
            if (req <= ar) required = req;
        }
        // a HOLE of a typed or defaulted Array reads as its default here
        // too: `my Int @a; @a[1]:delete; @a.map(*.^name)` is Int Int Int
        // (the `$_` write-back still reaches the slot itself)
        holesRead = inv.t == VT::Array && !inv.isList && (!inv.ofType().empty() || inv.elemDefault());
        rwParam = ownElems && takesRwParam(fn);
        lean = live && ar == 1 && !loopPh && !holesRead && !rwParam && !flat && wbGuard.t != VT::Array;
        ctl = BlockLoopCtl(fn);
    }
    void grepSetup(Interpreter& in, bool ownElems, char shape) {
        aliasable = ownElems;
        if (aliasable) wbGuard = in.elemAliasGuard(inv, false, "");   // (aliasTopic)
        viewSetup(in);
        adv = shape;
        ar = fn.t == VT::Code ? std::max<size_t>(1, codeArity(fn)) : 1;   // arity-N blocks test N at a time
        lean = live && ar == 1 && adv == 'v' && fn.t == VT::Code && wbGuard.t != VT::Array;
        ctl = BlockLoopCtl(fn);
    }
    static Value seqOver(std::function<bool(ValueList&)> next) {
        Value lz = Value::array(); lz.isList = true; lz.s = "Seq";
        auto st = std::make_shared<LazySeqState>();
        st->mapView = st->finiteChain = true;   // (it holds no more than the list it reads: nothing to drop)
        st->appendNext = std::move(next);
        lz.extM() = st;
        return lz;
    }
    // grep's answer is its matching elements, a list of the Array's own
    // (ElemView, Explicit) whose indices grow as the matcher keeps one, so a
    // reader of it writes through `$_` (`@a.grep(…).map({ $_++ })`), as
    // Rakudo's grep hands out the containers. Values only, one at a test; a
    // typed, defaulted or native Array as attachElemView rules.
    std::shared_ptr<std::vector<uint32_t>> picks;
    void picked(size_t at) { if (picks) picks->push_back(left ? UINT32_MAX : (uint32_t)(viewed ? view.at(at) : at)); }
    static Value grepOver(const std::shared_ptr<ChainStep>& step) {
        step->reads();
        Value lz = seqOver([step](ValueList& o) { return step->grepStep(o) || step->ended(); });
        const Value& a = step->inv;
        if (!step->aliasable || step->ar != 1 || step->adv != 'v' || a.arr()->size() > 0xFFFFFFFFull) return lz;
        ElemView v; v.kind = ElemView::Explicit;
        if (step->viewed) { v.src = step->view.src; v.srcSize = step->view.srcSize; v.elemType = step->view.elemType; }
        else if (!a.isList && !a.ext() && !a.elemDefault() && !a.holdsContainers() &&
                 (a.ofType().empty() || !isNativeTypeName(a.ofType()))) {
            v.src = a.arrS(); v.srcSize = a.arr()->size(); v.elemType = a.ofType();
        }
        if (!v.src) return lz;
        step->picks = std::make_shared<std::vector<uint32_t>>();
        v.idx = step->picks;
        lz.xw().view = std::move(v);
        return lz;
    }
    bool mapStep(ValueList& out) {
        ExecContext& t = Interpreter::tctx();
        if (rd.refilled()) leave();
        if (lean) {   // the general loop below, for one element and a plain block
            ValueList& src = *inv.arr();
            while (i < src.size()) {
                if (rd.refilled()) return leave(), mapStep(out);   // (its own block refilled the Array)
                const size_t at = i++;
                ValueList one{src[at]};
                if (elemItems) itemizeScalar(one[0]);
                t.topicWriteback = &src[at];
                Value r;
                ctl.arm(t);
                try { r = I->callCallable(fn, one); }
                catch (LastEx& le) {
                    t.topicWriteback = nullptr;
                    if (!le.label.empty()) throw;
                    i = SIZE_MAX;
                    if (le.hasVal) { pushLoopPayload(out, le.val); return true; }
                    return false;
                }
                catch (NextEx& ne) {
                    t.topicWriteback = nullptr;
                    if (!ne.label.empty()) throw;
                    if (ne.hasVal) { pushLoopPayload(out, ne.val); return true; }
                    continue;
                }
                catch (RedoEx& re) { t.topicWriteback = nullptr; if (!re.label.empty()) throw; i = at; continue; }   // `redo` asks again
                if (const int c = ctl.said(t)) {   // (the same three, as a flag)
                    if (c == 2) { i = SIZE_MAX; return false; }
                    if (c == 3) i = at;
                    continue;
                }
                if (r.t == VT::Array && r.isList && r.s == "Slip" && !isEndlessLazy(r)) {
                    forceLazy(r);
                    if (r.arr()->empty()) continue;
                    for (auto& x : *r.arr()) out.push_back(x);
                }
                else out.push_back(std::move(r));
                return true;
            }
            return false;
        }
        if (flat && inner.pull(*I, false, out)) return true;
        while (i < size()) {
            if (rd.refilled()) leave();
            const size_t at = i, n = size(); i += ar;
            ValueList ca;
            for (size_t k = 0; k < ar && at + k < n; k++) {
                ca.push_back(elem(at + k));
                if (holesRead && ca.back().t == VT::Any) ca.back() = arrayMissingDefaultPublic(inv);
            }
            // a chunk SHORTER than the arity is an error, not a call with the
            // tail repeated: `(1,2,3).map(-> $a, $b {…})` dies on its last chunk
            if (ca.size() < required)
                throw RakuError{Value::typeObj("X::AdHoc"),
                    "Too few positionals passed; expected " + std::to_string(required) +
                        " arguments but got " + std::to_string(ca.size())};
            Value* slot = aliasable || rwParam ? slotAt(at) : nullptr;
            if (aliasable && slot && !(inv.elemDefault() && slot->t == VT::Any))
                aliasTopic(t, slot, wbGuard);   // $_ mutations alias the element (a hole stays one)
            if (loopPh) t.loopPhaserCtl = (at == 0 ? 1 : 0) | (at + ar >= n ? 2 : 0) | 4;
            Value r;
            Sync sync{*this, at};
            RwSlotScope rws(t, rwParam ? slot : nullptr, ca.size());   // an `is rw`, raw or `\x` parameter is the element
            ctl.arm(t);
            try { r = I->callCallable(fn, ca); }
            // 6.e: `next $v` / `last $v` supply the value for the iteration
            // they end; a bare next/last still skips or stops
            catch (LastEx& le) {
                t.topicWriteback = nullptr;
                if (!le.label.empty()) throw;
                i = SIZE_MAX;
                if (le.hasVal) { pushLoopPayload(out, le.val); return true; }
                return false;
            }
            catch (NextEx& ne) {
                t.topicWriteback = nullptr;
                if (!ne.label.empty()) throw;
                if (ne.hasVal) { pushLoopPayload(out, ne.val); return true; }
                continue;
            }
            catch (RedoEx& re) { t.topicWriteback = nullptr; if (!re.label.empty()) throw; i = at; continue; }   // `redo` asks again
            if (const int c = ctl.said(t)) {   // (the same three, as a flag)
                if (c == 2) { i = SIZE_MAX; return false; }
                if (c == 3) i = at;
                continue;
            }
            // map keeps each answer as ONE element; only a Slip spreads (an
            // empty one adds nothing, so the next chunk is asked for). flatmap
            // is map then `.flat`: a gather spreads its elements (#235), a
            // nested list all the way down, and an itemized one stays whole.
            const size_t had = out.size();
            if (flat && FlatInner::takes(r)) { inner.take(std::move(r)); if (inner.pull(*I, false, out)) return true; continue; }
            if (flat) flatOneInto(r, false, false, out);
            else if (r.t == VT::Array && r.isList && r.s == "Slip" && !isEndlessLazy(r)) {
                forceLazy(r);   // (`(map …).Slip`: every element of it)
                for (auto& x : *r.arr()) out.push_back(x);
            }
            else out.push_back(std::move(r));
            if (out.size() > had) return true;
        }
        return false;
    }
    bool grepStep(ValueList& out) {
        ExecContext& t = Interpreter::tctx();
        if (rd.refilled()) leave();
        if (lean) {   // the general loop below, for one element, a block and plain values
            ValueList& src = *inv.arr();
            while (i < src.size()) {
                if (rd.refilled()) return leave(), grepStep(out);   // (its own block refilled the Array)
                const size_t at = i++;
                Value v = src[at];
                if (elemItems) itemizeScalar(v);
                t.topicWriteback = &src[at];
                bool match;
                ctl.arm(t);
                try { match = predAnswerTruthy(*I, I->callCallable(fn, {v}), v); }
                catch (LastEx& le) { t.topicWriteback = nullptr; if (!le.label.empty()) throw; i = SIZE_MAX; return false; }
                catch (NextEx& ne) { t.topicWriteback = nullptr; if (!ne.label.empty()) throw; continue; }
                catch (RedoEx&) { t.topicWriteback = nullptr; i = at; continue; }
                if (const int c = ctl.said(t)) {   // (the same three, as a flag)
                    if (c == 2) { i = SIZE_MAX; return false; }
                    if (c == 3) i = at;
                    continue;
                }
                if (!match) continue;
                if (at < src.size()) { v = src[at]; if (elemItems) itemizeScalar(v); }   // (what the block wrote to `$_` is what is kept)
                out.push_back(std::move(v)); picked(at);
                return true;
            }
            return false;
        }
        auto emit = [&](size_t idx, const Value& v) {
            if (adv == 'k' || adv == 'K') out.push_back(Value::integer((long long)idx));
            if (adv == 'p') { Value pr = Value::pair(std::to_string(idx), v); pr.setPairKey(Value::integer((long long)idx)); out.push_back(pr); }
            else if (adv != 'k') out.push_back(v);
        };
        while (i < size()) {
            if (rd.refilled()) leave();
            const size_t at = i, n = size(); i += ar;
            Value v = elem(at);
            if (fn.t != VT::Code) {   // `.grep(/re/)`, `.grep(Int)`, a junction, a value
                if (!matcherAccepts(*I, v, fn)) continue;
                emit(at, v); picked(at); return true;
            }
            ValueList ca{v};
            for (size_t k = 1; k < ar && at + k < n; k++) ca.push_back(elem(at + k));
            Value* slot = aliasable && ar == 1 ? slotAt(at) : nullptr;
            if (slot && !(inv.elemDefault() && slot->isHole())) aliasTopic(t, slot, wbGuard);
            Sync sync{*this, at};
            bool match;
            ctl.arm(t);
            try { match = predAnswerTruthy(*I, I->callCallable(fn, ca), v); }
            catch (LastEx& le) { t.topicWriteback = nullptr; if (!le.label.empty()) throw; i = SIZE_MAX; return false; }
            catch (NextEx& ne) { t.topicWriteback = nullptr; if (!ne.label.empty()) throw; continue; }
            catch (RedoEx&) { t.topicWriteback = nullptr; i = at; continue; }   // `redo` retries it
            if (const int c = ctl.said(t)) {   // (the same three, as a flag)
                if (c == 2) { i = SIZE_MAX; return false; }
                if (c == 3) i = at;
                continue;
            }
            // what the block wrote to `$_` is what is kept (a hole of an
            // `is default` array still reads as its default)
            if (slot && (slot = slotAt(at)) && !(inv.elemDefault() && slot->t == VT::Any)) {
                v = *slot; I->nativeElemsTag(inv, v);
                if (elemItems) itemizeScalar(v);
            }
            if (!match) continue;
            // an N-at-a-time block keeps each matching GROUP whole:
            // `(1,1,2,3).grep({ ($^a + $^b) %% 2 })` is ((1 1),)
            if (ar > 1 && adv == 'v') {
                Value grp = Value::array(); grp.isList = true;
                for (size_t k = 0; k < ar && at + k < size(); k++) grp.arr()->push_back(elem(at + k));
                out.push_back(grp);
            }
            else for (size_t k = 0; k < ar && at + k < size(); k++) emit(at + k, k == 0 ? v : elem(at + k));
            picked(at);   // (picks is null unless one element a test)
            return true;
        }
        return false;
    }
};

// An Int Range as the source a one-argument map or grep reads: counted out as
// it is read, an element a pull, and never built whole (the lazy arms map and
// filter it). Anything else comes back as it is.
// A map or grep the lazy arms answer: one block, one element a call, no loop
// phasers and no parameter bound to the element.
// grep's shape, from its arguments: v values, k indices, K `:kv`, p pairs; 0
// when they are not one matcher and at most one of those adverbs
static char grepShape(const ValueList& args, const Value*& matcher) {
    char shape = 'v'; size_t n = 0;
    for (auto& a : args) {
        if (a.t != VT::Pair) { matcher = &a; n++; continue; }
        if (!a.pairVal() || !a.pairVal()->truthy()) return 0;
        if (a.s == "k") shape = 'k'; else if (a.s == "kv") shape = 'K'; else if (a.s == "p") shape = 'p';
        else if (a.s != "v") return 0;
    }
    return n == 1 ? shape : 0;
}
static bool lazyArmTakes(std::string_view m, const ValueList& args) {
    if (m == "grep") {   // a block that tests one element, or a matcher that is no block (a type, a regex, a value)
        const Value* mt = nullptr;
        if (!grepShape(args, mt) || mt->t == VT::Bool) return false;
        return mt->t != VT::Code || (mt->code() && codeArity(*mt) <= 1);
    }
    if (args.size() != 1 || args[0].t != VT::Code || !args[0].code()) return false;
    const Value& fn = args[0];
    if (takesRwParam(fn)) return false;   // (any number of elements a call)
    if (fn.code()->ci().body)
        for (auto& s : *fn.code()->ci().body)
            if (s->kind == NK::Block) {
                const std::string& ph = static_cast<Block*>(s.get())->phaser;
                if (ph == "FIRST" || ph == "NEXT" || ph == "LAST") return false;
            }
    return true;
}
// The methods whose answer is a VIEW of the list: a Seq (or the List of it)
// that reads the list as it is read itself. The lazy arms, the views below
// them and the ones in SeqViews.cpp.
static bool makesView(std::string_view m, const ValueList& args) {
    if (m == "map" || m == "flatmap" || m == "grep") return lazyArmTakes(m, args);
    if (m == "head" || m == "skip") return args.empty() || args[0].t == VT::Int;
    if (m == "tail") return args.size() == 1 && args[0].t == VT::Int;   // (read whole, but not before it is read itself)
    return m == "Seq" || m == "list" || m == "List" || m == "cache" || m == "values" || m == "lazy" || m == "kv" ||
           m == "pairs" || m == "antipairs" || m == "flat" || m == "rotor" || m == "batch" ||
           m == "unique" || m == "squish" || m == "repeated" || m == "toggle" || m == "produce" || m == "slice";
}
// The methods that read a lazy list AS THEY GO, an element a pull. Every other
// method of a map or grep over a list that is all there reads it to its end
// first: its arm is written for a list it can see all of.
static bool readsAsItGoes(std::string_view m, const ValueList& args) {
    if (makesView(m, args)) return true;
    if (m == "first") {   // (`:end` reads from the other end)
        for (auto& a : args) if (a.t == VT::Pair && a.s == "end") return false;
        return true;
    }
    return m == "is-lazy" || m == "iterator" || m == "sink" || m == "defined" || m == "WHAT";
}
Value Interpreter::lazyChainSource(const Value& inv, const std::string& m, const ValueList& args) {
    if (!lazyArmTakes(m, args)) return inv;
    auto st = std::make_shared<LazySeqState>();
    // a finite Int range, counted out as it is read
    if (inv.t == VT::Range && !rangeEnds(inv) && !inv.rNum() &&
        (inv.ofType().empty() || inv.ofType() == "Int") &&
        inv.rFrom() > -4000000000000000000LL && inv.rTo() < 4000000000000000000LL) {
        auto next = std::make_shared<long long>(inv.rFrom() + (inv.rExFrom() ? 1 : 0));
        const long long last = inv.rTo() - (inv.rExTo() ? 1 : 0);
        st->appendNext = [next, last](ValueList& buf) -> bool {
            if (*next > last) return false;
            buf.push_back(Value::integer((*next)++));
            return true;
        };
        st->finiteChain = st->dropsRead = true;   // (it only appends: what its one reader has read goes, #263)
        Value lz = Value::array(); lz.isList = true;
        lz.extM() = st;
        return lz;
    }
    return inv;   // lazy already (its arms answer), or nothing this knows how to read lazily
}

// The lazy arms: a map or grep over a list that has a producer (an endless
// one, a gather, a handle's lines, lazyChainSource's view of an Array or a
// Range), one element a pull.
Value Interpreter::lazyMapOver(const Value& inv, const Value& fnArg, bool flat) {
    auto lst = std::static_pointer_cast<LazySeqState>(inv.ext());
    const bool infinite = lst->infinite || lst->overEndless;
        Value fn = fnArg, src = inv;                 // src shares arr+ext with inv
        Value out = Value::array(); out.isList = true; out.s = "Seq"; // 1:1 map → cache index == source index
        if (inv.s == "HyperSeq" || inv.s == "RaceSeq") out.s = inv.s;   // (and a hyper one stays one)
        auto st = std::make_shared<LazySeqState>();
        st->infinite = infinite; st->streaming = lst->streaming; st->finiteSource = lst->finiteSource; // (its source's: endless, a handle's lines)
        // …and one over a gather is what a gather is: not reified yet, and
        // not lazy unless it was declared so (`.is-lazy`, list assignment)
        st->gatherSeq = lst->gatherSeq; st->declaredLazy = lst->declaredLazy; st->finiteChain = lst->finiteChain;
        st->mapView = st->dropsRead = true; st->overEndless = lst->overEndless;   // (it appends: #263)
        Interpreter* self = this;
        // (its own source position: a `next` skips an element, so the cache
        // and the source part company)
        auto spos = std::make_shared<size_t>(0);
        auto ended = std::make_shared<bool>(false);
        std::weak_ptr<LazySeqState> stw = st;   // weak: st owns the closure
        const size_t ar = std::max<size_t>(1, codeArity(fn));   // a block of arity N takes N elements a call (a short last chunk is its signature's to judge)
        auto inner = std::make_shared<FlatInner>();
        // (over a list of an Array's elements, `$_` is the Array's slot: lazyViewed)
        const bool viewed = ar == 1 && lazyViewed(src);
        const Value vguard = viewed ? viewElemGuard(*this, src) : Value::any();
        const ElemView mv = viewed ? *src.elemView() : ElemView{};
        const BlockLoopCtl ctl(fn);
        st->appendNext = [self, src, fn, spos, ended, stw, ar, flat, inner, viewed, vguard, mv, ctl](ValueList& cache) -> bool {
            for (;;) {
                if (flat && inner->pull(*self, false, cache)) return true;
                if (*ended) return false;
                dropViewRead(src, *spos); size_t si = *spos;
                self->materializeLazy(src, si + ar);
                if (si >= src.arr()->size()) return false;
                ValueList one;
                for (size_t k = si; k < si + ar && k < src.arr()->size(); k++) one.push_back((*src.arr())[k]);
                *spos += one.size();
                Value* vs = viewed ? viewSlotOf(mv, si) : nullptr;
                if (vs) { one[0] = *vs; aliasTopic(Interpreter::tctx(), vs, vguard); }
                ViewSyncAt vsync{vs ? &mv : nullptr, src, si};
                // `last` ends the map and `next` skips the element, as in the
                // eager loop: `(^Inf).map({ last if $_ > 2; $_ })` is (0 1 2)
                // a Slip the block answers joins as its elements, as in the
                // eager map — `$plugin-groups.map(*.Slip)` is zef's flatten —
                // and an EMPTY one adds nothing, so the next element is asked for
                try {
                    ctl.arm(Interpreter::tctx());
                    Value r = self->callCallable(fn, one);
                    if (const int c = ctl.said(Interpreter::tctx())) {   // (what the handlers below do, as a flag)
                        if (vs) Interpreter::tctx().topicWriteback = nullptr;
                        if (c == 2) { if (auto s = stw.lock()) s->infinite = false; *ended = true; return false; }
                        if (c == 3) *spos -= one.size();   // `redo` asks again
                        continue;
                    }
                    if (flat) {   // flatmap is map then `.flat`: what the block answers spreads, by .flat's rule
                        if (FlatInner::takes(r)) { inner->take(std::move(r)); continue; }
                        const size_t had = cache.size();
                        flatOneInto(r, false, false, cache);
                        if (cache.size() > had) return true;
                        continue;
                    }
                    if (r.t == VT::Array && r.arr() && r.s == "Slip" && !isEndlessLazy(r)) {
                        forceLazy(r);   // (`(map …).Slip`: every element of it)
                        if (r.arr()->empty()) continue;
                        for (auto& e : *r.arr()) cache.push_back(e);
                        return true;
                    }
                    cache.push_back(std::move(r)); return true;
                }
                catch (LastEx& le) {
                    if (vs) Interpreter::tctx().topicWriteback = nullptr;
                    if (!le.label.empty()) throw;
                    if (auto s = stw.lock()) s->infinite = false;
                    *ended = true;   // nothing more, whatever the source still holds
                    if (le.hasVal) { pushLoopPayload(cache, le.val); return true; }
                    return false;
                }
                catch (NextEx& ne) {
                    if (vs) Interpreter::tctx().topicWriteback = nullptr;
                    if (!ne.label.empty()) throw;
                    if (ne.hasVal) { pushLoopPayload(cache, ne.val); return true; }
                }
                catch (RedoEx& re) {
                    if (vs) Interpreter::tctx().topicWriteback = nullptr;
                    if (!re.label.empty()) throw;
                    *spos -= one.size();
                }
            }
        };
        out.extM() = st;
        return out;
}
Value Interpreter::lazyGrepOver(const Value& inv, const Value& predArg, char shape) {
    auto lst = std::static_pointer_cast<LazySeqState>(inv.ext());
    const bool infinite = lst->infinite || lst->overEndless;
        // lazy filter: each appendNext pulls source elements (bounded per call)
        // until the predicate matches, so `(^Inf).grep(…).head(3)` terminates.
        Value pred = predArg, src = inv;
        Value out = Value::array(); out.isList = true; out.s = "Seq";   // a lazy grep is a Seq, as an eager one
        if (inv.s == "HyperSeq" || inv.s == "RaceSeq") out.s = inv.s;   // (and a hyper one stays one)
        auto st = std::make_shared<LazySeqState>();
        st->gatherSeq = lst->gatherSeq; st->declaredLazy = lst->declaredLazy; st->finiteChain = lst->finiteChain;   // see map
        st->streaming = lst->streaming; st->finiteSource = lst->finiteSource; st->dropsRead = true; st->overEndless = infinite;
        st->mapView = lst->finiteChain;   // over a list that is all there: an assignment or a sink reads it whole, as a map
        // NOT marked infinite even over an endless source: a grep can still
        // end — `(^Inf).grep({last if $_ > 5; True}).eager` is Roast's own
        // (S32-list/grep.t) — so whether it drains is only known by trying.
        auto spos = std::make_shared<size_t>(0); // next unexamined source index
        Interpreter* self = this;
        std::weak_ptr<LazySeqState> stw = st; // weak: st owns the closure
        auto ended = std::make_shared<bool>(false);   // a `last` in the block: nothing more, whoever asks again
        auto seen = std::make_shared<size_t>(0);      // how many elements it has tested: the next one's index
        // Over a list of an Array's elements (lazyViewed), `$_` is the Array's
        // slot, and what it keeps is a list of them too, its indices growing
        // as it keeps one (as ChainStep::grepOver's).
        const bool viewed = lazyViewed(src);
        const Value vguard = viewed ? viewElemGuard(*this, src) : Value::any();
        const ElemView sv = viewed ? *src.elemView() : ElemView{};
        std::shared_ptr<std::vector<uint32_t>> picks;
        if (viewed && shape == 'v') {
            picks = std::make_shared<std::vector<uint32_t>>();
            ElemView v; v.kind = ElemView::Explicit; v.src = sv.src; v.srcSize = sv.srcSize; v.elemType = sv.elemType; v.idx = picks;
            out.xw().view = std::move(v);
            st->dropsRead = false;   // (its positions are the view's)
        }
        const BlockLoopCtl ctl(pred);
        st->appendNext = [self, src, pred, spos, stw, ended, seen, shape, vguard, sv, picks, ctl](ValueList& cache) -> bool {
            if (*ended) return false;
            for (;;) {   // to the next match, however far that is (a million tries were the limit over an endless source)
                dropViewRead(src, *spos); self->materializeLazy(src, *spos + 1);
                if (*spos >= src.arr()->size()) {
                    // the source stopped growing: either it truly ran out, or it
                    // is endless and hit materializeLazy's ceiling. In the second
                    // case this view has no end either, and now knows it — a
                    // reduce over it must refuse rather than fold what got pulled
                    if (isEndlessLazy(src)) if (auto s = stw.lock()) s->infinite = true;
                    return false;
                }
                const size_t si = *spos;
                Value v = (*src.arr())[(*spos)++];
                const size_t at = (*seen)++;
                Value* vs = sv.src ? viewSlotOf(sv, si) : nullptr;
                if (vs) v = *vs;   // (what the Array holds now)
                bool match;
                if (pred.t == VT::Code) {
                    {
                        ViewSyncAt vsync{vs ? &sv : nullptr, src, si};
                        if (vs) aliasTopic(Interpreter::tctx(), vs, vguard);
                        else self->tctx().topicWriteback = &(*src.arr())[si]; // $_ mutations alias the element
                        ctl.arm(self->tctx());
                        try { match = predAnswerTruthy(*self, self->callCallable(pred, {v}), v); }
                        catch (LastEx&) { self->tctx().topicWriteback = nullptr; *ended = true; return false; } // `last` ends the grep
                        catch (NextEx&) { self->tctx().topicWriteback = nullptr; continue; }     // `next` skips
                        catch (RedoEx&) { self->tctx().topicWriteback = nullptr; (*spos)--; continue; } // `redo` retries
                        if (const int c = ctl.said(self->tctx())) {   // (the same three, as a flag)
                            self->tctx().topicWriteback = nullptr;
                            if (c == 2) { *ended = true; return false; }
                            if (c == 3) (*spos)--;
                            continue;
                        }
                    }
                    v = (*src.arr())[si]; // keep the (possibly mutated) value
                    } else match = self->boolify(self->smartmatchValue("~~", v, pred));   // a Regex, a type, a value
                if (!match) continue;
                if (picks) picks->push_back((uint32_t)sv.at(si));
                if (shape == 'k' || shape == 'K') cache.push_back(Value::integer((long long)at));
                if (shape == 'p') { Value p = Value::pair(std::to_string(at), v); p.setPairKey(Value::integer((long long)at)); cache.push_back(std::move(p)); }
                else if (shape != 'k') cache.push_back(v);
                return true;
            }
        };
        out.extM() = st;
        return out;
}

// `.head`, `.tail`, `.first` of a plain Array and of an Int Range, and a
// Range's `.elems` and `.end`, answered from where the elements are. The list
// arm of methodCallTail snapshots its invocant before it looks at the method:
// `@stack.tail` copied the stack to hand over its last element, and
// `$r.elems` built the range to count it (PERF-REVIEW-2026-12-12, S3 and S4).
// The answers are the general arms' own, element for element. False leaves
// the call to them, before anything ran.
// What one element answers `.first`'s matcher: 1 it is accepted, 0 it is not
// (or the block said `next`), 2 the block said `last` and the search is over,
// 3 it said `redo` and the element is asked again. `.first` took none of the
// three: a `next` in its block died for want of a loop, and a `last` ended
// the loop around the call.
static int firstAsks(Interpreter& I, const BlockLoopCtl& ctl, const Value& v, const Value& pred) {
    if (pred.t != VT::Code) return matcherAccepts(I, v, pred) ? 1 : 0;
    ExecContext& t = Interpreter::tctx();
    ctl.arm(t);
    try {
        const bool ok = matcherAccepts(I, v, pred);
        if (const int c = ctl.said(t)) { t.topicWriteback = nullptr; return c == 1 ? 0 : c; }
        return ok ? 1 : 0;
    }
    catch (LastEx& e) { t.topicWriteback = nullptr; if (!e.label.empty()) throw; return 2; }
    catch (NextEx& e) { t.topicWriteback = nullptr; if (!e.label.empty()) throw; return 0; }
    catch (RedoEx& e) { t.topicWriteback = nullptr; if (!e.label.empty()) throw; return 3; }
}

static bool readWhereItIs(Interpreter& I, const Value& inv, const MName& m, ValueList& args, Value& out) {
    const bool head = m == "head", tail = m == "tail", first = m == "first";
    // a count the general arms read as itself: a machine Int (not `*`, not `*-1`)
    auto plainCount = [&](long long& k) {
        if (args.size() != 1 || args[0].t != VT::Int || args[0].big() || args[0].isAllomorph() ||
            !args[0].enumName().empty()) return false;
        k = std::max(0LL, (long long)args[0].toInt());
        return true;
    };
    if (inv.t == VT::Range) {
        long long lo, hi, k;
        if (!(head || tail || first || m == "elems" || m == "end") || inv.b || !plainIntRange(inv, lo, hi)) return false;
        const unsigned long long un = hi >= lo ? (unsigned long long)hi - (unsigned long long)lo + 1 : 0;
        if (un > (unsigned long long)LLONG_MAX) return false;
        const long long n = (long long)un;
        if (m == "elems" || m == "end") {
            if (!args.empty()) return false;
            out = Value::integer(m == "elems" ? n : n - 1);
            return true;
        }
        if (args.empty()) { out = n ? Value::integer(tail ? hi : lo) : Value::nil(); return true; }
        if (first || !plainCount(k)) return false;
        if (k > n) k = n;
        out = Value::array(); out.isList = true;
        out.arr()->reserve((size_t)k);
        for (long long j = 0, at = tail ? hi - k + 1 : lo; j < k; j++) out.arr()->push_back(Value::integer(at + j));
        return true;
    }
    if (!(head || tail || first) || !ChainStep::ownElements(inv) || !inv.hashKind.empty() || !inv.enumName().empty())
        return false;
    // an Array's element is an item to whoever is handed it (a List's is bare)
    const bool elemItems = !inv.isList;
    auto elem = [&](size_t i) { Value e = (*inv.arr())[i]; if (elemItems) itemizeScalar(e); return e; };
    const size_t n = inv.arr()->size();
    if (args.empty()) { out = n ? elem(tail ? n - 1 : 0) : Value::nil(); return true; }
    if (!first) {
        long long k;
        if (!plainCount(k)) return false;
        const size_t cnt = (size_t)std::min<long long>(k, (long long)n), start = tail ? n - cnt : 0;
        out = Value::array(); out.isList = true;
        out.arr()->reserve(cnt);
        for (size_t j = 0; j < cnt; j++) out.arr()->push_back(elem(start + j));
        endsView(out, inv, n, start);
        return true;
    }
    // `.first(matcher)` with no adverb: the elements in turn, until one is accepted
    if (args.size() != 1 || args[0].t == VT::Pair || args[0].t == VT::Bool) return false;
    const Value pred = args[0];
    const bool aliasable = pred.t == VT::Code;   // (`$_` is the element itself: firstMatchIndex)
    const Value guard = aliasable ? I.elemAliasGuard(inv, false, "") : Value::any();
    const BlockLoopCtl ctl(pred);
    for (size_t i = 0; i < inv.arr()->size(); i++) {
        Value cur = elem(i);
        if (aliasable) aliasTopic(Interpreter::tctx(), &(*inv.arr())[i], guard);
        const int a = firstAsks(I, ctl, cur, pred);
        if (a == 3) { i--; continue; }
        if (a == 2) break;
        if (a == 0) continue;
        if (aliasable && i < inv.arr()->size()) cur = elem(i);   // (what the block left there, an item still)
        out = cur;
        return true;
    }
    out = Value::nil();
    return true;
}

// `.first`'s search: the first (or, `fromEnd`, the last) position `pred` accepts,
// items.size() for none. `$_` aliases the element, as `.map`'s does (through a
// typed array's guard): `@a.first({ $_ = 9; True })` writes it, and `items`
// keeps what it wrote for the answer.
static size_t firstMatchIndex(Interpreter& I, const Value& inv, ValueList& items, const Value* pred, bool fromEnd) {
    const bool aliasable = pred && pred->t == VT::Code && inv.t == VT::Array && inv.arr() && items.size() == inv.arr()->size();
    const bool viewed = aliasable && viewElemSlot(inv, 0);   // (a list of an Array's elements: the Array's slots)
    const ElemView view = viewed ? *inv.elemView() : ElemView{};
    const Value wbGuard = viewed ? viewElemGuard(I, inv) : aliasable ? I.elemAliasGuard(inv, false, "") : Value::any();
    const std::string natT = aliasable ? I.nativeElemTypeOf(inv) : std::string();   // (a native's answer stays one)
    const BlockLoopCtl ctl(pred ? *pred : Value());
    auto match = [&](size_t i) -> int {   // (firstAsks' answer, a `redo` asked again)
        if (!pred) return 1;
        for (;;) {
            Value* slot = viewed && i < inv.arr()->size() ? viewSlotOf(view, i) : nullptr;
            if (slot) items[i] = *slot;   // (what the Array holds now)
            if (aliasable) aliasTopic(Interpreter::tctx(), slot ? slot : &(*inv.arr())[i], wbGuard);
            const int a = firstAsks(I, ctl, items[i], *pred);
            // (the list keeps what the block wrote; the answer is only the hit's)
            if (slot) if (Value* s = viewSlotOf(view, i)) (*inv.arr())[i] = *s;
            if (aliasable && (a == 1 || !slot)) { items[i] = (*inv.arr())[i]; if (!natT.empty()) I.nativeElemTag(natT, items[i]); }
            if (a != 3) return a;
        }
    };
    if (fromEnd) { for (size_t i = items.size(); i-- > 0; ) { const int a = match(i); if (a == 1) return i; if (a == 2) break; } }
    else for (size_t i = 0; i < items.size(); i++) { const int a = match(i); if (a == 1) return i; if (a == 2) break; }
    return items.size();
}

// `%h.values.map({ $_ = 0 })` — Rakudo's `.values` hands out the hash's
// own containers, so a write to the topic lands in the hash; in a
// SetHash/BagHash/MixHash a weight of 0 deletes the key (quanthash.t).
// Our `.values` is a list of copies, so the shape is walked here, one
// key at a time, with each slot's topic written back after the block —
// or, for an `is rw`, raw or `\x` parameter, bound to it (RwSlotScope):
// `%h.values.map(-> $v is rw { $v++ })`. False leaves the call to the
// general path, before anything ran.
bool Interpreter::mapHashValues(MethodCall* mc, Value& out) {
    if ((opEq(mc->method, "map") || opEq(mc->method, "grep")) && mc->args.size() == 1 && !mc->meta &&
        !mc->hyper && !mc->methodExpr && mc->inv && mc->inv->kind == NK::MethodCall && mc->args[0] &&
        (mc->args[0]->kind == NK::BlockExpr || mc->args[0]->kind == NK::VarExpr)) {
        auto* vm = static_cast<MethodCall*>(mc->inv.get());
        if (opEq(vm->method, "values") && vm->args.empty() && !vm->meta && !vm->hyper && !vm->methodExpr &&
            vm->inv && vm->inv->kind == NK::VarExpr) {
            auto* ve = static_cast<VarExpr*>(vm->inv.get());
            Value* hv = !ve->declare && !ve->name.empty() && (ve->name[0] == '%' || ve->name[0] == '$')
                ? tctx().cur->find(ve->name) : nullptr;
            const std::string hk = hv && hv->t == VT::Hash ? hv->hashKind : std::string("-");
            if (hv && hv->hash() && (hk.empty() || hk == "SetHash" || hk == "BagHash" || hk == "MixHash")) {
                Value fn = eval(mc->args[0].get());
                const bool rw = takesRwParam(fn);
                if (fn.t == VT::Code && fn.code() && !fn.code()->ci().builtin && codeArity(fn) == 1 &&
                    (!fn.code()->ci().params || fn.code()->ci().params->empty() || rw)) {
                    auto h = hv->hashS();
                    std::vector<std::string> keys;
                    for (auto& kv : *h) keys.push_back(kv.first);
                    out = Value::array(); out.isList = true; out.s = "Seq";
                    // (a typed hash's value refuses what its type does: #184)
                    const Value vGuard = hk.empty() ? elemAliasGuard(*hv, true, ve->name) : Value::any();
                    const BlockLoopCtl ctl(fn);
                    for (auto& k : keys) {
                        auto it0 = h->find(k);
                        if (it0 == h->end()) continue;
                        Value slot = it0->second;
                        const Value before = slot;
                        if (!rw) tctx().topicWriteback = &slot;
                        Value r;
                        RwSlotScope rws(tctx(), rw ? &slot : nullptr, 1);
                        // (`next` and `last`, thrown or as a flag: what the block
                        // wrote before either still goes back to the hash)
                        int said = 0;
                        ctl.arm(tctx());
                        try { r = callCallable(fn, ValueList{slot}); }
                        catch (LastEx&) { said = 2; }
                        catch (NextEx&) { said = 1; }
                        tctx().topicWriteback = nullptr;
                        if (!said) said = ctl.said(tctx());
                        if (said == 3) throw RedoEx{};
                        if (!valueEqv(slot, before) && h->count(k)) {
                            if (hk.empty()) (*h)[k] = vGuard.t == VT::Array ? elemAliasStore(vGuard, slot) : slot;
                            else quantPut(*h, hk, k, nullptr, slot);
                        }
                        if (said == 2) break;
                        if (said == 1) continue;
                        if (opEq(mc->method, "map")) {
                            if (r.t == VT::Array && r.isList && r.s == "Slip")
                                for (auto& x : *r.arr()) out.arr()->push_back(x);
                            else out.arr()->push_back(r);
                        }
                        else if (predAnswerTruthy(*this, r, slot)) out.arr()->push_back(slot);
                    }
                    return true;
                }
            }
        }
    }
    return false;
}

// The elements `.append(LIST)` / `.prepend(LIST)` add: a FINITE lazy list is
// read to its end first, since its buffer holds only what was pulled — a map
// a routine returned appended nothing, and so did a gather or `$fh.lines(2, :close)`,
// whose handle then stayed open. (An endless one was refused already.)
static ValueList soleListElems(Interpreter& I, const Value& lst) {
    if (lst.ext()) I.drainWholeLazy(lst);
    return *lst.arr();
}

// A lazy list read to its END holds every element in its buffer, as a plain
// one does: `.sum`/`.min`/`.max` may fold it in place too (the whole-list
// methods have read it out by the time they ask) — a map a routine returned
// paid a 25% slower `.sum` for being lazy.
static bool lazyReadOut(const Value& lst) {
    auto st = std::static_pointer_cast<LazySeqState>(lst.ext());
    return st && st->exhausted && !st->infinite;
}

// The operator a BUILT-IN chaining comparison's Code stands for (`&[>]` is
// `infix:«>»`), or "" for any other callable: `reduce &[>], 6, 5, 4` chains
// as `[>]` does, 6 > 5 > 4, not (6 > 5) > 4 (rakudo#4128)
static std::string builtinChainOp(const Value& f) {
    if (f.t != VT::Code || !f.code() || !f.code()->ci().builtin) return "";
    const std::string& rn = f.code()->ci().name;
    std::string cop = rn.rfind("infix:<", 0) == 0 && rn.back() == '>' ? rn.substr(7, rn.size() - 8)
                    : rn.rfind("infix:\u00AB", 0) == 0 && rn.size() > 10 ? rn.substr(8, rn.size() - 10) : std::string();
    static const std::set<std::string> chainOps = {"<", "<=", ">", ">=", "==", "!=", "eq", "ne", "lt", "le",
        "gt", "ge", "=:=", "===", "eqv", "before", "after", "~~"};
    return chainOps.count(cop) ? cop : std::string();
}

// `.combinations` over a NON-Int Range of sizes, as Rakudo reads it (rakudo#1629):
// from `(min + excludes-min).Int`, to `(max - excludes-max).Int`, or every size
// when max is past the list's — `2.3..^3.6` over three elements is sizes 2 and 3
static bool ratSizeRange(const Value& k, size_t n, long long& lo, long long& hi) {
    const RangeEnds* re = k.t == VT::Range ? rangeEnds(k) : nullptr;
    if (!re || !re->from.isNumeric() || !re->to.isNumeric() || (re->from.t == VT::Int && re->to.t == VT::Int)) return false;
    const double mn = re->from.toNum(), mx = re->to.toNum();
    lo = mn < 0 ? 0 : (long long)std::trunc(mn + (k.rExFrom() ? 1 : 0));
    hi = mx > (double)n ? (long long)n : (long long)std::trunc(mx - (k.rExTo() ? 1 : 0));
    return true;
}

// The EnumHOW protocol, called on the HOW with the enum first (rakudo#2165):
// `E.HOW.add_enum_value(E, key => value)` adds a member after the
// declaration, and the readers are the `.^` forms of the same names
std::optional<Value> Interpreter::enumHowMethod(const MName& m, ValueList& args) {
    if (!args.empty() && args[0].t == VT::Array && !args[0].enumType().empty() && args[0].enumName().empty()) {
        const std::string tn(args[0].enumType().str());
        if (m == "add_enum_value" && args.size() == 2 && args[1].t == VT::Pair) {
            auto ep = enumPairs_.find(tn);
            Value pairs = ep != enumPairs_.end() ? ep->second : args[0];
            const std::string key = args[1].s.copyText();
            const long long ord = (long long)pairs.arr()->size();
            const Value val = args[1].pairVal() ? *args[1].pairVal() : Value::integer(ord);
            Value ev = Value::enumVal(key, val.t == VT::Int ? val.toInt() : ord);
            if (val.t != VT::Int) ev.setPairVal(makePayload<Value>(val));
            ev.setEnumType(tn);
            global_->define(tn + "::" + key, ev);   // (where `.pick`, `.succ` and `.^enum_value_list` find a member)
            pairs.arr()->push_back(Value::pair(key, val));
            return ev;
        }
        if (m == "enum_values" || m == "enum_value_list") return methodCall(args[0], "^" + m, ValueList{});
        if (m == "enum_from_value" && args.size() == 2) {   // the member whose value it is, else Mu
            for (auto& ev : toList(methodCall(args[0], "^enum_value_list", ValueList{})))
                if (valueEqv(methodCall(ev, "value", ValueList{}), args[1])) return ev;
            return Value::typeObj("Mu");
        }
    }
    return std::nullopt;
}

// The list methods an object with an `iterator` of its own answers from that
// iterator, as Any's and Iterable's do in Rakudo: `.map`, `.skip`, `.sum` ask
// `self.iterator`, while `.list`, `.elems`, `.reverse`, `.join` and `.kv` take
// the invocant as ONE item. A class is asked as its instances are, where the
// method does not need a defined invocant. The answer is read as the iterator
// goes, so an endless one has a `.head`.
std::optional<Value> Interpreter::iterableAnswer(const Value& inv, const std::string& m, ValueList& args, const std::vector<ExprPtr>* rwArgs) {
    enum { Any = 1, Defined = 2, Role = 4 };   // for a class too; for an instance only; for one that does Iterable only
    static const std::unordered_map<std::string, int> kHow = {
        {"Seq", Any}, {"map", Any}, {"grep", Any}, {"unique", Any}, {"squish", Any}, {"repeated", Any}, {"skip", Any},
        {"nodemap", Any}, {"deepmap", Any}, {"duckmap", Any},
        {"sort", Defined}, {"first", Defined}, {"head", Defined}, {"tail", Defined}, {"batch", Defined},
        {"rotor", Defined}, {"sum", Defined}, {"min", Defined}, {"max", Defined}, {"minmax", Defined},
        {"collate", Defined}, {"pairup", Defined}, {"toggle", Defined}, {"slice", Defined},
        {"classify", Any | Role}, {"lazy", Any | Role}, {"hyper", Any | Role}, {"race", Any | Role},
        {"flat", Defined | Role}, {"Set", Defined | Role}, {"SetHash", Defined | Role}, {"Bag", Defined | Role},
        {"BagHash", Defined | Role}, {"Mix", Defined | Role}, {"MixHash", Defined | Role}};
    const auto how = kHow.find(m);
    if (how == kHow.end()) return std::nullopt;
    ClassInfo* c = nullptr;
    if (inv.t == VT::Object && inv.obj() && !inv.obj()->hasBoxed) c = inv.obj()->cls.get();
    else if (inv.t == VT::Type && (how->second & Any))
        if (auto it = classes_.find(inv.s); it != classes_.end()) c = it->second.get();
    if (!c || !c->findMethod("iterator") || c->findMethod(m) || c->delegatedNames.count(m)) return std::nullopt;
    if ((how->second & Role) && !isIterableObj(inv)) return std::nullopt;
    Value seq = methodCall(Value::typeObj("Seq"), "new", ValueList{methodCall(inv, "iterator", {})});
    return m == "Seq" ? seq : methodCall(seq, m, args, rwArgs);
}

std::optional<Value> Interpreter::methodCallTail(const Value& inv, const MName& m,
                                                 ValueList& args,
                                                 const std::vector<ExprPtr>* rwArgs) {
    auto a0 = [&]() -> Value { return args.empty() ? Value::any() : args[0]; };
    if (auto r = inv.t == VT::Code ? codePrecMethod(*this, inv, m, args) : inv.t == VT::Type && inv.s == "Metamodel::EnumHOW" ? enumHowMethod(m, args) : std::nullopt) return r;   // `&infix:<+>.prec` (OperatorProps.cpp), `E.HOW.add_enum_value`
    if (m == "fmt" && inv.t == VT::Pair)
        return Value::str(doSprintf(args.empty() ? "%s\t%s" : a0().toStr(),
                                    {inv.pairKeyV(),
                                     inv.pairVal() ? *inv.pairVal() : Value::any()}));
    if (m == "fmt" && inv.t != VT::Array && inv.t != VT::Range && inv.t != VT::Hash)
        return Value::str(doSprintf(args.empty() ? "%s" : a0().toStr(), {inv}));
    // Cool.printf / Cool.sprintf: the invocant IS the format ("%s\n".printf($x))
    // An ARRAY argument spreads into the directive list, exactly like the
    // sprintf() builtin: `"%08x-%04x…".sprintf(@unpacked)` formats the
    // elements, not the array-as-one-value (UUID::V4 builds its UUIDs so).
    auto spreadFmtArgs = [&]() {
        ValueList out;
        for (auto& x : args) {
            if (x.t == VT::Array && x.arr() && !x.itemized)
                for (auto& e : *x.arr()) out.push_back(e);
            else out.push_back(x);
        }
        return out;
    };
    if (m == "printf" && (inv.t == VT::Str || inv.t == VT::Match)) {
        // ioEmit, not std::cout: it takes the output lock, and it honours a
        // rebound `$*OUT`. Writing the stream directly meant
        // `my $*OUT = open(…); "%s\n".printf(…)` went to the terminal while
        // `say` on the next line went to the file.
        ValueList fa = spreadFmtArgs();
        return ioEmit(doSprintf(inv.toStr(), fa, langRev_), "$*OUT", false);
    }
    if (m == "sprintf" && (inv.t == VT::Str || inv.t == VT::Match)) {
        ValueList fa = spreadFmtArgs();
        return Value::str(doSprintf(inv.toStr(), fa, langRev_));
    }
    // Str.parse-base($radix) — "ff".parse-base(16) == 255; fractions give a Rat.
    // An allomorph is a Str too and parses its Str face: `<42>.parse-base(16)`
    // is 66, as `@*ARGS` and `<…>` words hand it in (#212).
    if (m == "parse-base" && (inv.t == VT::Str || inv.t == VT::Match || inv.isAllomorph()) && !args.empty()) {
        std::string s = inv.toStr(); long long base = a0().toInt();
        // The digits and the sign may be written in any script Unicode gives a
        // value to: U+2212 MINUS is a minus, and an Nd digit is its value
        // (roast parse-base.t parses "๕๖๗۶۷៤៥１２３"). The parse below is
        // byte-oriented, so both are folded to ASCII first — the same step
        // numifyStr takes.
        {
            for (size_t k = 0; (k = s.find("\xE2\x88\x92", k)) != std::string::npos; )
                s.replace(k, 3, "-");
            bool anyHigh = false;
            for (unsigned char c : s) if (c >= 0x80) { anyHigh = true; break; }
            if (anyHigh) {
                std::string t;
                for (uint32_t cp : utf8cp(s)) {
                    int dv = cp >= 0x80 ? uniDigitValue(cp) : -1;
                    if (dv >= 0) t += (char)('0' + dv); else t += cpToU8(cp);
                }
                s = std::move(t);
            }
        }
        // the Failure carries a real exception object, so a handler reads
        // `.radix`, or `.source`/`.pos`/`.reason`, off it
        auto typedFailure = [&](const char* type, std::vector<std::pair<std::string, Value>> attrs,
                                const std::string& msg) {
            Value f = armedFailure(type, msg);
            (*f.hash())["exception"] = makeTypedEx(type, std::move(attrs), msg);
            return f;
        };
        if (base < 2 || base > 36)
            return typedFailure("X::Syntax::Number::RadixOutOfRange", {{"radix", Value::integer(base)}},
                                "Radix " + std::to_string(base) + " out of range (allowed: 2..36)");
        const std::string source = inv.toStr();
        size_t i2 = 0; bool neg = false;
        if (i2 < s.size() && (s[i2] == '-' || s[i2] == '+')) { neg = s[i2] == '-'; i2++; }
        const size_t digitsFrom = i2;
        auto digval = [&](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'z') return c - 'a' + 10;
            if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
            return -1;
        };
        auto badDigits = [&]() -> Value {
            // i2 is where the parse stopped; the folded text keeps one byte per
            // character, so it is also the character position in the source
            const std::string reason = "malformed base-" + std::to_string(base) + " number";
            const std::string& shown = source;
            return typedFailure("X::Str::Numeric",
                {{"source", Value::str(source)}, {"pos", Value::integer((long long)i2)},
                 {"reason", Value::str(reason)}},
                "Cannot convert string to number: " + reason + " in '" + shown.substr(0, std::min(i2, shown.size())) +
                "<HERE>" + shown.substr(std::min(i2, shown.size())) + "' (indicated by <HERE>)");
        };
        // a run of digits, `_` only between two of them; false at a stray character
        auto digitRun = [&](BigInt& acc, BigInt* scale) -> bool {
            for (; i2 < s.size() && s[i2] != '.'; i2++) {
                if (s[i2] == '_' && i2 > digitsFrom && digval(s[i2 - 1]) >= 0 && digval(s[i2 - 1]) < base &&
                    i2 + 1 < s.size() && digval(s[i2 + 1]) >= 0 && digval(s[i2 + 1]) < base) continue;
                const int d = digval(s[i2]);
                if (d < 0 || d >= base) return false;
                acc = acc * BigInt(base) + BigInt(d);
                if (scale) *scale = *scale * BigInt(base);
            }
            return true;
        };
        BigInt whole(0), fnum(0), fden(1);
        const size_t wholeFrom = i2;
        if (!digitRun(whole, nullptr)) { if (i2 == wholeFrom) i2 = 0; return badDigits(); }   // (no digit: at the start)
        bool any = i2 > wholeFrom;
        if (i2 < s.size() && s[i2] == '.') {
            const size_t fracFrom = ++i2;
            if (!digitRun(fnum, &fden) || i2 == fracFrom) return badDigits();   // `12.` — a point needs digits after it
            any = true;
        }
        if (!any) { i2 = 0; return badDigits(); }
        if (fden.fitsLL() && fden.toLL() == 1) {
            if (neg) whole = -whole;
            return Value::bigint(whole);
        }
        BigInt num = whole * fden + fnum;
        if (neg) num = -num;
        return Value::rat(std::move(num), std::move(fden));
    }
    // Str.indices($needle, :overlap) — every start position of the substring.
    // A Cool number is its Str, as for `.index`: `422.indices(2)` is (1, 2)
    // (S32-str/indices.t died there; it had read as passing, as the harness
    // took a run that printed no plan for a pass)
    if (m == "indices" && (inv.t == VT::Str || inv.t == VT::Match || inv.t == VT::Int || inv.t == VT::Num ||
                           inv.t == VT::Rat || inv.t == VT::Bool) && !args.empty()) {
        // …and a type object is no needle, as for `.index`: `42.indices: Str`
        // dies (it answered (0 1 2), the type read as "")
        if (a0().t == VT::Type) throwNeedleNoMatch(inv, m, args);
        std::string s = inv.toStr(), needle = a0().toStr();
        bool overlap = false, icase = false, imark = false;
        for (auto& a : args) if (a.t == VT::Pair) {
            if (a.s == "overlap") overlap = !a.pairVal() || a.pairVal()->truthy();
            else if (a.s == "i" || a.s == "ignorecase") icase = !a.pairVal() || a.pairVal()->truthy();
            else if (a.s == "smartcase" && sixE() && !args.empty())
                icase = (!a.pairVal() || a.pairVal()->truthy()) && strHasNoUpper(args[0].toStr()); // 6.e
            else if (a.s == "m" || a.s == "ignoremark") imark = !a.pairVal() || a.pairVal()->truthy();
        }
        // a second positional is the CHARACTER position to start looking from.
        // A NEGATIVE one, or one past what an Int can hold, is out of range and
        // answers a Failure rather than searching from the start
        // (Str sheet ST-27).
        long long fromChar = 0;
        for (size_t i = 1; i < args.size(); i++)
            if (args[i].t != VT::Pair) {
                if (args[i].isNumeric()) {
                    double fd = args[i].toNum();
                    if (fd < 0 || fd > 9.2e18) return outOfRangePos(*this, "indices", args[i], s);
                }
                fromChar = args[i].toInt();
                break;
            }
        if (imark) { s = markFold(s); needle = markFold(needle); }
        if (icase) {
            auto fold = [](const std::string& in) {
                std::string o; for (auto c : utf8cp(in)) o += cpToU8(toLowerCp(c)); return o;
            };
            s = fold(s); needle = fold(needle);
        }
        // …in the text searched: a fold changes its bytes but keeps its characters,
        // and a CR LF or a mark-carrying cluster is one character of several bytes
        const size_t from = graphemeToByte(s, fromChar);
        Value out = Value::array(); out.isList = true;
        // the answers are CHARACTER positions, not byte offsets; matches come in order, each
        // on a grapheme boundary, so the count goes on from the previous one, not from 0
        size_t lastByte = 0, lastG = 0;
        auto charPos = [&](size_t byte) { // GRAPHEME positions, as .index answers (this counted codepoints)
            byte = std::min(byte, s.size());
            lastG += graphemeCount(s.substr(lastByte, byte - lastByte));
            lastByte = byte;
            return lastG;
        };
        // An EMPTY needle is found at EVERY position, the one past the end
        // included: `"foo".indices("")` is (0, 1, 2, 3) (roast indices.t).
        if (needle.empty()) {
            // (from the position asked for: past the end there is nothing, Rakudo's `()`)
            for (size_t g = (size_t)fromChar, n = graphemeCount(s); g <= n; g++)
                out.arr()->push_back(Value::integer((long long)g));
            return out;
        }
        // a match must begin and end on grapheme boundaries, as for .index: the
        // "\n" of a "\r\n" or a lone combining mark is not found inside its cluster
        if (from <= s.size())
            for (size_t p = graphemeFind(s, needle, from); p != std::string::npos;
                 p = graphemeFind(s, needle, p + (overlap ? 1 : needle.size())))
                out.arr()->push_back(Value::integer(charPos(p)));
        return out;
    }
    // Str.chop($n = 1)
    // Real numbers are their own conjugate; a Cool number chops its string form.
    if (m == "conj" && (inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Bool)) return inv;
    // .lsb / .msb — least / most significant set bit of an Int (Nil for 0).
    if ((m == "lsb" || m == "msb") && (inv.t == VT::Int || inv.t == VT::Bool)) {
        // A NEGATIVE number is measured in two's complement, where the top bit
        // is the sign: `msb` is the length of |n| - 1, so -1 is 0 and both -255
        // and -256 are 8. Measuring |n| instead answered 7 for -126 and -255
        // (S32-num/int.t). The SUB form already had this rule; the method did
        // not, and the two disagreed on the same number.
        const bool neg = inv.big() ? inv.big()->sign < 0 : inv.toInt() < 0;
        // a BIG integer reads its bits off its limbs — 64 bits is not the
        // limit, and halving it a bit at a time was quadratic: about forty
        // minutes for `(2 ** 1_000_000).msb`
        if (inv.big() && !inv.big()->fitsLL()) {
            const BigInt& n = *inv.big();
            if (m == "lsb") return Value::integer(n.lowestSetBit());
            // for a negative, the LENGTH of |n| - 1 — not its top index
            return Value::integer(neg ? (n.abs() - BigInt(1)).bitLength() : n.bitLength() - 1);
        }
        long long v = inv.toInt();
        if (v == 0) return Value::nil();
        unsigned long long u = v < 0 ? (unsigned long long)(-(v + 1)) + 1ull : (unsigned long long)v;
        if (m == "lsb") return Value::integer(rakupp::ctzll(u));
        if (!neg) return Value::integer(63 - rakupp::clzll(u));
        unsigned long long below = u - 1ull;                 // |v| - 1
        return Value::integer(below == 0 ? 0 : 64 - rakupp::clzll(below));
    }
    if (m == "chop" && (inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Complex))
        return methodCall(Value::str(inv.toStr()), "chop", std::move(args), rwArgs);
    if (m == "chop" && (inv.t == VT::Str || inv.t == VT::Match)) {
        const std::string chopSrc = inv.toStr();
        auto cps = utf8cp(chopSrc);
        long long n = 1;
        if (!args.empty()) {   // a count of any kind: `"abc".chop("1000000000000000000000000000000")` is ""
            Value c = a0();
            if (c.t == VT::Str && !c.isAllomorph()) { c = numifyStrFailure(c.toStr()); sinkValue(c); }
            n = c.toNum() >= 9e18 ? std::numeric_limits<long long>::max() : c.toInt();
        }
        if (n < 0) n = 0;
        // by GRAPHEME, as .flip/.substr/.comb count: "x\x[301]".chop is "" (one cluster), not "x"
        auto starts = uniGraphemeStarts(cps, chopSrc);
        size_t keep = n == 0 ? cps.size() : (size_t)n >= starts.size() ? 0 : starts[starts.size() - (size_t)n];
        std::string r;
        for (size_t k = 0; k < keep; k++) r += cpToUtf8(cps[k]);
        return Value::str(r);
    }
    // numeric .narrow — the narrowest type that holds the value.
    //
    // For a Num, Rakudo's test is APPROXIMATE: the value narrows when its `.Int`
    // is `=~=` to it, a RELATIVE comparison against $*TOLERANCE (1e-15). That is
    // what S32-num/narrow.t asserts — `((.1e0 + .2e0) * 10).narrow` is the Int
    // 3, not 3.0000000000000004 — and an exact test cannot answer it.
    //
    // One half of that rule is NOT copied. `=~=` falls back to an ABSOLUTE
    // comparison when either side is zero, which makes every number under 1e-15
    // narrow to 0: Rakudo answers 0 for `1e-300.narrow`, destroying the value
    // outright. Nothing in Roast asks for that, so a Num narrows to zero only
    // when it IS zero. (Int-Num-Rat sheet N-19 records the whole rule as a
    // Rakudo bug; this follows Roast where Roast speaks and declines the rest.)
    if (m == "narrow" && inv.isNumeric()) {
        if (inv.t == VT::Rat && inv.ratN() && inv.ratD() && inv.ratD()->fitsLL() && inv.ratD()->toLL() == 1)
            return Value::bigint(*inv.ratN());
        if (inv.t == VT::Num && std::isfinite(inv.n)) {
            // past the int64 range a double is still an exact integer — 1e20 and
            // (2**70).Num both are — and numToIntExact converts without loss.
            if (inv.n == std::trunc(inv.n)) return numToIntExact(inv.n);
            double whole = std::trunc(inv.n);
            if (whole != 0.0 &&
                std::fabs(inv.n - whole) <= 1e-15 * std::fabs(inv.n))
                return numToIntExact(whole);
        }
        return inv;
    }
    // .UInt — Int coercion that fails on negatives
    if (m == "UInt") {
        // `.Int` and a look at the sign: exact at any length, and a Failure for
        // what has no Int (a string that is no number, NaN)
        Value iv = inv;
        if (inv.t == VT::Str || inv.t == VT::Match || inv.t == VT::Rat || inv.t == VT::Num) {
            ValueList none;
            iv = methodCall(inv, "Int", none);
            if (iv.t != VT::Int) return iv;
        }
        else if (inv.t != VT::Int) iv = Value::integer(inv.toInt());
        if (iv.big() ? iv.big()->sign < 0 : iv.toInt() < 0)
            return armedFailure("X::OutOfRange", "Cannot coerce " + iv.toStr() + " to UInt: it is negative");
        return iv.big() ? Value::bigint(*iv.big()) : Value::integer(iv.toInt());
    }
    // Baggy.kxxv — every key repeated by its weight
    if (m == "kxxv" && inv.t == VT::Hash && inv.hash() &&
        (inv.hashKind == "Bag" || inv.hashKind == "BagHash" || inv.hashKind == "Set" || inv.hashKind == "SetHash")) {
        Value out = Value::array(); out.isList = true;
        for (auto& kv : *inv.hash()) {
            long long n = inv.hashKind[0] == 'S' ? 1 : kv.second.toInt();
            const Value el = hashEntryKey(inv, kv.first, kv.second);   // the element, not its key string
            for (long long k = 0; k < n; k++) out.arr()->push_back(el);
        }
        return out;
    }
    // Rat.base-repeating($radix) — (non-repeating part, repeating cycle)
    // `.base-repeating` defaults to base 10 — it required an explicit base and
    // was X::Method::NotFound without one (N-20).
    if (m == "base-repeating" && inv.t == VT::Rat && inv.ratN() && inv.ratD() && args.empty())
        return methodCall(inv, m, ValueList{Value::integer(10)});
    if (m == "base-repeating" && inv.t == VT::Rat && inv.ratN() && inv.ratD() && !args.empty()) {
        long long base = a0().toInt();
        if (base < 2 || base > 36)
            return armedFailure("X::Syntax::Number::RadixOutOfRange",
                                "Radix " + std::to_string(base) + " out of range (allowed: 2..36)");
        auto digchr = [](int d) -> char { return d < 10 ? char('0' + d) : char('A' + d - 10); };
        BigInt n = inv.ratN()->abs(), d = inv.ratD()->abs();
        std::string sign = inv.ratN()->sign < 0 ? "-" : "";
        BigInt q, r; BigInt::divmod(n, d, q, r);
        std::string whole = sign + q.toString(); // NB: decimal digits of the WHOLE part are base-10 for base 10 only
        if (base != 10) { // re-render the whole part in the target base
            BigInt w = q; std::string ws;
            if (w.isZero()) ws = "0";
            while (!w.isZero()) { BigInt q2, r2; BigInt::divmod(w, BigInt(base), q2, r2); ws.insert(ws.begin(), digchr((int)r2.toLL())); w = q2; }
            whole = sign + ws;
        }
        // An integral value has no point, as Rakudo writes it: `(4/1)` is ("4", "")
        // in base 10. (Rakudo answers the DECIMAL digits whatever the base; the
        // digits here are the base's own.)
        Value out = Value::array(); out.isList = true;
        if (r.isZero()) {
            out.arr()->push_back(Value::str(whole));
            out.arr()->push_back(Value::str(""));
            return out;
        }
        // The cycle of n/d can be d-1 digits long. Past the cap this FAILS: it
        // used to stop at 10,000 digits and answer them with an empty cycle, so
        // 1/10007 (a 10,006-digit cycle) came back wrong (ORACLE-PLAN P2).
        const size_t kMaxDigits = 1000000;
        std::string fracDigits, cycle;
        std::map<std::string, size_t> seen; // remainder -> position in fracDigits
        BigInt rem = r;
        while (!rem.isZero()) {
            if (fracDigits.size() >= kMaxDigits)
                return armedFailure("X::AdHoc", "base-repeating: the expansion of " + inv.toStr()
                                    + " runs past " + std::to_string(kMaxDigits) + " digits without repeating");
            std::string key = rem.toString();
            auto it = seen.find(key);
            if (it != seen.end()) { cycle = fracDigits.substr(it->second); fracDigits = fracDigits.substr(0, it->second); break; }
            seen[key] = fracDigits.size();
            rem = rem * BigInt(base);
            BigInt q2, r2; BigInt::divmod(rem, d, q2, r2);
            fracDigits += digchr((int)q2.toLL());
            rem = r2;
        }
        out.arr()->push_back(Value::str(whole + "." + fracDigits));
        out.arr()->push_back(Value::str(cycle));
        return out;
    }
    // the KEY/POS protocol on an undefined scalar: vacuously empty (xxKEY.t)
    if ((inv.t == VT::Any || inv.t == VT::Nil) && inv.enumName().empty()) {
        if (m == "EXISTS-KEY" || m == "EXISTS-POS") return Value::boolean(false);
        if ((m == "AT-KEY" || m == "AT-POS") && !args.empty()) return Value::any();
        if ((m == "DELETE-KEY" || m == "DELETE-POS") && !args.empty()) return Value::nil();
    }
    // Pair
    // low-level access protocol as ordinary methods (xxKEY.t etc.)
    if (inv.t == VT::Hash && inv.hash()) {
        // on an OBJECT-KEYED hash (declared `{Mu:U}`) a TYPE-OBJECT key keys by
        // its (parenthesised) name, not its empty stringification —
        // `%!Conversions{Mu:U} handles <AT-KEY EXISTS-KEY>` stores per-type
        // converters and `{Str}` must not collide with `{Int}` (DBIish). A
        // plain hash keeps Rakudo's ""-key for type objects.
        bool objKeyed = inv.objKeyed;
        const bool quant = quantValueType(inv.hashKind.str()) != nullptr;
        // (what one of them answers for an element it does not hold)
        // (…and a plain hash its element default: `Int` for `my Int %h`, as
        // `%h<k>` reads it, the `is default` value when it has one)
        auto missing = [&] {
            if (quant) return inv.hashKind[0] == 'S' ? Value::boolean(false) : Value::integer(0);
            if (inv.elemDefault()) return *inv.elemDefault();
            if (!inv.ofType().empty()) { Value dv = typedElemDefault(inv); if (dv.t != VT::Nil) return dv; }
            return Value::any();
        };
        // The payload index for a key. An OBJECT-KEYED hash indexes by IDENTITY,
        // so `1` and `"1"` stay two entries (sheet HM-04); a type object keeps
        // its parenthesised name, which the declaration paths also write.
        auto kkey = [objKeyed, quant, &inv](const Value& k) -> std::string {
            return objKeyed ? objHashIndex(k) : quant ? hashSubKey(k, &inv) : k.toStr();
        };
        // (a Failure key throws, as `%h{$f}` does)
        if (!args.empty() && m.size() > 4 && m.compare(m.size() - 4, 4, "-KEY") == 0) detonateFailureKey(args[0]);
        if (m == "AT-KEY" && !args.empty()) {
            auto it = inv.hash()->find(kkey(args[0]));
            return it != inv.hash()->end() ? it->second : missing();
        }
        if (m == "EXISTS-KEY" && !args.empty())
            return Value::boolean(inv.hash()->count(kkey(args[0])) > 0);
        if (m == "DELETE-KEY" && !args.empty()) {
            auto it = inv.hash()->find(kkey(args[0]));
            if (it == inv.hash()->end()) return missing();
            Value v = it->second; inv.hash()->erase(it); return v;
        }
        if (m == "ASSIGN-KEY" && args.size() >= 2 && quant) { Value home = inv; return quantStore(home, args[0], args[1]); }
        if ((m == "ASSIGN-KEY" || m == "BIND-KEY") && args.size() >= 2) {
            const std::string k = kkey(args[0]);
            if (!objHashKeyType(inv).empty()) {
                Value stored = args[0]; stored.itemized = false;   // as the subscript path does
                inv.hash()->setObjKey(k, stored);
            }
            Value& slot = (*inv.hash())[k];
            slot = m == "ASSIGN-KEY" ? rtElementItem(args[1]) : args[1];
            // BIND-KEY puts the value in the slot with NO Scalar container around
            // it, so the element is immutable afterwards — exactly as `%h<k> := v`
            // is. Binding something that NAMES a container (the argument arrives
            // as a Proxy, taken raw by the eval arm) aliases it instead, and
            // writing through that alias is the whole point of it.
            //
            // Only the METHOD spelling was missing this; the subscript spelling
            // has marked it all along. Hash::Agnostic is written entirely in the
            // method spelling — `method BIND-KEY($key,\value) is raw { %!hash.BIND-KEY($key,value) }`
            // — so a bound key stayed writable there, and seven dists sit behind it.
            if (m == "BIND-KEY" && !(args[1].t == VT::Hash && args[1].hashKind == "Proxy"))
                slot.readonly = true;
            return args[1];
        }
    }
    // `@a.BIND-POS($i, $container)` — the positional twin of BIND-KEY. The value
    // arrives as the caller's CONTAINER (the eval arm takes that argument raw),
    // so storing it as-is makes the slot an alias for it: reading `@a[$i]` in a
    // value context fetches through it, and binding to `@a[$i]` picks the same
    // container up. BinaryHeap's `!sift-down` is built entirely on this.
    if (inv.t == VT::Array && inv.arr() && m == "BIND-POS" && args.size() >= 2) {
        if (isNativeElemType(inv.ofType()))
            throw RakuError{Value::typeObj("X::Bind"), "Cannot bind to a natively typed array"};
        if (inv.isList && inv.s.empty() && inv.enumName().empty())
            throwTyped("X::Immutable", {{"method", m}, {"typename", "List"}},
                "Cannot call 'BIND-POS' on an immutable 'List'");
        long long i = writeIndexInt(args[0]);
        if (i < 0) i += (long long)inv.arr()->size();
        if (i < 0) i = 0;
        if (i >= (1LL << 20)) growToIndexCheck(i);   // (an index past the machine's memory)
        while ((long long)inv.arr()->size() <= i) inv.arr()->push_back(Value::hole());
        (*inv.arr())[(size_t)i] = args[1];
        return args[1];
    }
    // (Array AT-POS/EXISTS-POS/ASSIGN-POS/DELETE-POS are fully handled in
    // methodCallPart3, which runs before this file — no Array arm here.)
    if (inv.t == VT::Pair) {
        if (m == "Pair") return inv;   // .Pair on a Pair is itself
        if (m == "key") return inv.pairKeyV(); // object/array keys preserved
        if (m == "value") {
            if (!inv.pairVal()) return Value::any();
            Value v = *inv.pairVal();
            // an object hash's entry keeps its key object beside the value
            // (elemKey); that is the hash's, and must not travel with the value
            // into whatever it is assigned to next (`%by{…} = .value`)
            if (v.t != VT::Pair && v.hasPairKey()) v.pairKeyRawM() = nullptr;
            return v;
        }
        if (m == "kv") { Value o = Value::array({inv.pairKeyV(), inv.pairVal() ? *inv.pairVal() : Value::any()}); o.isList = true; return o; }
        // a Pair is Associative on its one key: the value there, Nil elsewhere
        if ((m == "AT-KEY" || m == "EXISTS-KEY") && args.size() == 1) {
            const bool hit = args[0].toStr() == inv.s.str();
            if (m == "EXISTS-KEY") return Value::boolean(hit);
            return hit ? (inv.pairVal() ? *inv.pairVal() : Value::any()) : Value::nil();
        }
        if (m == "antipair") {
            // The VALUE becomes the key, as itself — `(a => 1).antipair` is
            // `1 => "a"`, an Int key, not the string "1" (sheet HM-17). Same
            // rule the list forms below already follow.
            Value val = inv.pairVal() ? *inv.pairVal() : Value::any();
            // …and the KEY becomes the value as itself too: `(0 => 1).antipair`
            // is `1 => 0`, an Int value
            Value p = Value::pair(val.toStr(), inv.pairKeyV());
            if (val.t != VT::Str) p.setPairKey(val);
            return p;
        }
        // `.freeze` snapshots the value out of its container. rakupp's Pair already
        // copies rather than binding, so the pair is frozen the moment it is built —
        // if Pair ever holds a real container this has to copy pairVal explicitly.
        if (m == "freeze") return inv;
        // `.hash` / `.Hash` / `.Map` on a Pair is the one-entry hash it describes
        if (m == "hash" || m == "Hash" || m == "Map") {
            Value h = Value::makeHash();
            h.hashRef()[inv.s] = inv.pairVal() ? *inv.pairVal() : Value::any();
            if (m == "Map") h.hashKind = "Map";
            return h;
        }
        // A Pair is ONE element, so its list views are one long: `.keys` is the key,
        // not an index (that is what a Positional would answer).
        if (m == "keys" || m == "values" || m == "pairs") {
            Value o = Value::array(); o.isList = true;
            o.arr()->push_back(m == "keys"   ? (inv.pairKeyV())
                           : m == "values" ? (inv.pairVal() ? *inv.pairVal() : Value::any())
                                           : inv);
            return o;
        }
        // `.antipairs`/`.invert` are the LIST forms of .antipair — and a list
        // VALUE inverts to one pair per element: `(a => (1,2)).invert` is
        // (1 => "a", 2 => "a")
        if (m == "antipairs" || m == "invert") {
            Value o = Value::array(); o.isList = true;
            Value val = inv.pairVal() ? *inv.pairVal() : Value::any();
            // a HASH value inverts to one pair per ENTRY, and the entry itself is the
            // new key: `:foo{ :42a, :72b }.invert` is ((:a(42)) => "foo", …)
            if (m == "invert" && val.t == VT::Hash && val.hash()) {
                Value o2 = Value::array(); o2.isList = true;
                for (auto& kv : *val.hash()) {
                    Value p = Value::pair("", inv.pairKeyV());
                    p.setPairKey(Value::pair(kv.first, kv.second));
                    o2.arr()->push_back(std::move(p));
                }
                return o2;
            }
            ValueList vs = (m == "invert" && val.t == VT::Array && val.arr()) ? *val.arr() : ValueList{val};
            // the old KEY is the new value as itself (`(42 => 70).invert` is 70 => 42)
            Value oldKey = inv.pairKeyV();
            for (auto& v : vs) {
                Value p = Value::pair(v.toStr(), oldKey);
                // a Str key needs no separate key VALUE — carrying one makes the
                // pair render as `"bar" => "foo"` instead of `:bar("foo")`
                if (v.t != VT::Str) p.setPairKey(v);
                o.arr()->push_back(std::move(p));
            }
            return o;
        }
    }

    // A TYPE OBJECT (or an undefined value) is ONE element too, as `.List`
    // already answered: `Any.Array` is [(Any)], not an error. Coercing an
    // absent hash lookup with `.Array` is how one Weekly Challenge solution
    // reads a graph's missing edges.
    // …and Nil is one element too — but an ARRAY ELEMENT cannot hold Nil: a
    // stored Nil becomes the element default, so `Nil.Array` is `[Any]`
    // (Nil-Any sheet NA-04, and the same rule NA-11 gives `[Nil]`).
    if (m == "Array" && (inv.t == VT::Type || inv.t == VT::Any || inv.t == VT::Nil)) {
        Value one = Value::array();
        one.arr()->push_back(inv.t == VT::Nil ? Value::any() : inv);
        return one;
    }
    // `Map.Hash` / `Hash.Hash` — an associative TYPE object coerces to the Hash type object
    if (m == "Hash" && inv.t == VT::Type && (inv.s == "Map" || inv.s == "Hash"))
        return Value::typeObj("Hash");
    if ((m == "Hash" || m == "hash") && (inv.t == VT::Type || inv.t == VT::Any || inv.t == VT::Nil))
        return Value::makeHash();
    // scalar .Array / .List — a 1-element container: "LLL".Array is ["LLL"]
    if ((m == "Array" || m == "List") &&
        (inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Bool ||
         inv.t == VT::Str || inv.t == VT::Complex || inv.t == VT::Pair)) {
        Value one = Value::array(); one.arr()->push_back(inv);
        one.isList = (m == "List");
        return one;
    }
    // A TYPE OBJECT is an EMPTY list, not a one-element one: `Num.pairs` is (),
    // `Range.reduce(&[+])` is Nil. (An INSTANCE of the same type is one element —
    // that is the branch just below.)
    if (inv.t == VT::Type || inv.t == VT::Any || inv.t == VT::Nil) {
        // …but only for the KEY/VALUE family. `.map`/`.sort`/`.grep` still see a
        // ONE-element list (`Int.map({$_})` is `((Int))`) — a type object has no
        // ELEMENTS to pair up, yet it is still a single thing to iterate.
        // `.pairup` joins them: it PAIRS the elements, and there are none.
        static const std::set<std::string> emptyList = {
            "pairs", "antipairs", "kv", "keys", "values", "invert", "pairup"};
        if (emptyList.count(m)) { Value o = Value::array(); o.isList = true; return o; }
        // Neither reducer has a seed to start from, and neither dies: both
        // answer Nil (NA-25). `.tree` and `.are` answer the invocant itself
        // (NA-44, NA-31) — there is no structure to descend into.
        if (m == "reduce" || m == "produce") return Value::nil();
        // Methods Rakudo declares only for a DEFINED invocant have no candidate
        // here, and a missing candidate is X::Multi::NoMatch, not a quiet
        // answer (NA-05, NA-28, NA-30, NA-45).
        static const std::set<std::string> needsDefined = {
            "batch", "rotor", "toggle", "slice", "splice",
            "minmax", "min", "max", "sum"};
        if (needsDefined.count(m))
            throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                            "Cannot resolve caller " + (const std::string&)m +
                                "(" + inv.typeName() + ":U: ...); none of these signatures matches"};
    }
    // list methods on a lone scalar treat it as a 1-element list: 42.grep(*>3), 'x'.map(...)
    // (a Code is one too — `(&say).kv` is `(0, &say)`)
    if (inv.t == VT::Code &&
        (m == "kv" || m == "pairs" || m == "antipairs" || m == "keys" || m == "values")) {
        Value one = Value::array(); one.arr()->push_back(inv); one.isList = true;
        return methodCall(one, m, args, rwArgs);
    }
    if ((inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Bool ||
         inv.t == VT::Str || inv.t == VT::Complex || inv.t == VT::Pair ||
         inv.t == VT::Type ||  // a type object is one item to ITERATE (see above)
         inv.t == VT::Any || inv.t == VT::Nil) && // …and so is an undefined value
        (m == "grep" || m == "map" || m == "flatmap" || m == "first" || m == "sort" || m == "reverse" ||
         m == "flat" || m == "reduce" || m == "grep-index" || m == "first-index" || m == "Supply" ||
         m == "head" || m == "tail" || m == "skip" || m == "elems" || m == "end" ||
         m == "keys" || m == "values" || m == "kv" || m == "pairs" || m == "batch" ||
         m == "rotor" || m == "unique" || m == "squish" || m == "antipairs" ||
         m == "collate" ||     // `Supply.collate` is `(Supply,).collate` (Roast collate.t)
         m == "repeated" || m == "produce" || m == "pairup" ||
         // …but an ENUM type object picks from its VALUES, which a later arm
         // knows how to enumerate: `Order.pick` is one of Less/Same/More, not
         // the type object itself.
         ((m == "pick" || m == "roll") && !(inv.t == VT::Type && inv.s == "Order")) ||
         m == "slice" || m == "Slip" || m == "chrs" ||
         // `.hash`/`.Hash`/`.Map` read the invocant as a hash INITIALIZER, so a
         // lone non-Pair is an odd-element store: `42.hash` and `Any.Map` are
         // X::Hash::Store::OddNumber, which the list arm already raises.
         // (`.hash`/`.Hash` on an undefined invocant answered `{}` above.)
         m == "hash" || m == "Hash" || m == "Map" ||
         // …but Supply declares classify/categorize for an INSTANCE only, and
         // roast (S17-supply/classify.t) asks for the death: a class-method call
         // must not quietly classify the one-element list `(Supply,)`.
         ((m == "classify" || m == "categorize") && !(inv.t == VT::Type && inv.s == "Supply")) ||
         m == "combinations" || m == "permutations")) {
        // …but a bad `.map` argument is reported against the SCALAR, not the
        // one-element list it is about to become: `42.map(1)` says "Cannot map
        // a Int" (Nil-Any sheet NA-20).
        if (m == "map" && !args.empty() && args[0].t != VT::Code &&
            !(args[0].t == VT::Pair && args[0].namedArg))
            throwCannotMap(*this, inv.typeName(), args[0]);
        // toList keeps the scalar as one item, but a Blob/Buf expands to its
        // BYTES (`$blob.rotor(3, :partial)` in Base64 chunks byte-wise)
        Value one = Value::array(); *one.arr() = toList(inv); one.isList = true;
        return methodCall(one, m, args, rwArgs);
    }

    // lazy list (infinite `… … *` or a lazy `.map` over one): keep `.map`/`.head`
    // lazy so consumers materialise only what they index.
    if (inv.t == VT::Array && inv.ext()) {
        auto lst = std::static_pointer_cast<LazySeqState>(inv.ext());
        bool infinite = lst->infinite || lst->overEndless;
        // a list DECLARED lazy (`lazy gather {…}`) has no count to give
        // until it is made eager: Rakudo refuses rather than reifying it
        if (m == "elems" && lst->declaredLazy && !lst->exhausted) throwTypedV("X::Cannot::Lazy", {{"action", Value::str(".elems")}}, "Cannot .elems a lazy list");
        if (m == "chrs" && infinite) throwTypedV("X::Cannot::Lazy", {{"action", Value::str(".chrs")}, {"what", Value::str("List")}}, "Cannot .chrs a lazy list onto a List");   // (rakudo#2742)
        // a sequence whose length is KNOWN (`permutations(30)`, `42 xx 2**62`)
        // answers its count without building anything
        if (lst->hasCount && (m == "elems" || m == "Numeric" || m == "Int" || m == "Bool") &&
            !(lst->countVal.t == VT::Num && std::isinf(lst->countVal.n))) {
            if (m == "Bool") return Value::boolean(applyArith(">", lst->countVal, Value::integer(0)).truthy());
            return lst->countVal;
        }
        // …and a Seq over a PredictiveIterator (`Seq.new($iter)`) asks the
        // iterator: `.elems` is what was pulled plus its `.count-only`, and
        // `.tail` steps over the rest with `.skip-one`, pulling only what it
        // answers with (seq.t, tail.t)
        if (lst->iterObj.t == VT::Object && lst->iterObj.obj() && lst->iterObj.obj()->cls && !lst->exhausted) {
            ClassInfo* ic = lst->iterObj.obj()->cls.get();
            Value* co = ic->findMethod("count-only");
            if (co && (m == "elems" || m == "Numeric" || m == "Int")) {
                ValueList none;
                Value c = invokeMethod(*co, lst->iterObj, none);
                if (inv.arr()->empty()) return c;
                return applyArith("+", Value::integer((long long)inv.arr()->size()), c);
            }
            Value* po = ic->findMethod("pull-one");
            if (co && po && m == "tail" && inv.arr()->empty() &&
                (args.empty() || (args.size() == 1 && args[0].t == VT::Int && !args[0].big()))) {
                ValueList none;
                long long cnt = invokeMethod(*co, lst->iterObj, none).toInt();
                long long want = args.empty() ? 1 : std::max<long long>(0LL, args[0].i);
                Value* so = ic->findMethod("skip-one");
                for (long long k = cnt - want; k > 0; k--) {
                    Value r = invokeMethod(so ? *so : *po, lst->iterObj, none);
                    if (so ? !r.truthy() : (r.t == VT::Type && r.s == "IterationEnd")) break;
                }
                ValueList got;
                for (long long k = std::min(cnt, want); k > 0; k--) {
                    Value x = invokeMethod(*po, lst->iterObj, none);
                    if (x.t == VT::Type && x.s == "IterationEnd") break;
                    got.push_back(std::move(x));
                }
                lst->exhausted = true;
                if (args.empty()) return got.empty() ? Value::nil() : got.back();
                Value out = Value::array(); out.isList = true; out.s = "Seq";
                *out.arr() = std::move(got);
                return out;
            }
        }
        // `.cache` of a STREAMING Seq (one whose end is not known yet) keeps it
        // lazy: it remembers what gets pulled, it does not pull everything now
        if (m == "cache" && lst->streaming && !lst->finiteSource) {
            Value out = inv; out.isList = true; out.s.clear();
            return out;
        }
        // a HyperSeq/RaceSeq is never lazy: it is evaluated eagerly in batches
        if (m == "is-lazy" && (inv.s == "HyperSeq" || inv.s == "RaceSeq")) return Value::boolean(false);
        if (m == "is-lazy") {
            // lazy by declaration until it has been read to its end: Rakudo's
            // `for @e { }` reifies it, and `@e.is-lazy` is False after
            if (lst->declaredLazy) return Value::boolean(!lst->exhausted);
#if RAKUPP_HAVE_CORO
            // a plain gather is not lazy, endless or not — Rakudo asks the
            // iterator, and a gather's says no — and asking pulls nothing
            if (lst->gatherSeq) return Value::boolean(false);
#else
            // A gather has not been run yet, so whether it is lazy is not known
            // until it has been. This is the only question that asks without
            // consuming, so it does the first pull itself; a gather that turns
            // out to be finite answers False, as it did when the probe was eager.
            if (lst->gatherSeq) { materializeLazy(inv, 1); return Value::boolean(!lst->exhausted); }
#endif
            // a source read live but finite (a Channel, a handle's lines, a conditioned
            // `Seq.from-loop`, a map or grep over a list) is not lazy either: Rakudo asks the iterator, and theirs say no
            if (((lst->streaming || lst->finiteSource) && !lst->infinite) || lst->finiteChain) return Value::boolean(false);
            return Value::boolean(true);
        }
#if RAKUPP_HAVE_CORO
        // A gather still producing answers its list VIEWS without pulling —
        // `gather {…}.values`, `.List`, `.list`, `.Seq`, `.cache` run its block
        // only as far as the view is read, as in Rakudo. They share its buffer
        // and its state. `.lazy` is a view of its own that says it is lazy, so
        // that list assignment leaves it alone.
        // …but a lazy ARRAY has no List to give until it is read to its end
        // (`my @e = lazy 1..3; @e.List` dies in Rakudo; a lazy Seq's is itself)
        if (m == "List" && !inv.isList && lst->declaredLazy && !lst->exhausted && args.empty())
            throwTyped("X::Cannot::Lazy", {{"action", "List"}}, "Cannot List a lazy list");
        // …and its `.Array` is the lazy Array over the same source, as `my @x =`
        // makes it: `(lazy 1..3).Array.is-lazy` is True
        if (m == "Array" && lst->declaredLazy && !lst->exhausted && args.empty()) {
            if (!inv.isList) return lazyArrayCopy(inv);   // (a new Array, as below)
            Value out = inv; out.isList = false; out.s.clear(); out.itemized = false;
            return out;
        }
        if (lst->gatherSeq && !lst->exhausted && !infinite && args.empty() &&
            (m == "values" || m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "lazy")) {
            Value out = inv; out.isList = true; out.itemized = false;
            if (m == "List" || m == "list" || m == "cache") out.s.clear();
            else out.s = "Seq";
            if (m == "lazy" && !lst->declaredLazy) {
                out.b = true;
                auto st = std::make_shared<LazySeqState>();
                st->gatherSeq = true;
                st->declaredLazy = true;
                LazySeqState* stp = st.get();
                std::shared_ptr<LazySeqState> src = lst;
                // the same buffer grows through the source's own pull
                st->appendNext = [src, stp](ValueList& buf) -> bool {
                    src->pullHint = stp->pullHint; stp->pullHint = 0;
                    bool more = src->appendNext(buf);
                    stp->exhausted = src->exhausted;
                    return more;
                };
                out.extM() = st;
            }
            return out;
        }
#endif
        // A FINITE list lazy by declaration (`lazy 1..3`), not yet pulled to its
        // end, refuses and renders exactly as an endless one does — Rakudo has
        // no count for it until it is made eager — but `.eager` and `.reduce`
        // run it out, which an endless one cannot do.
        const bool declLive = !infinite && lst->declaredLazy && !lst->exhausted;
        // A list still being produced, whatever produces it (an endless source,
        // a gather, a stream, a map or grep nobody has read to its end): the
        // Seqs made of it are views, read as they are read themselves.
        const bool live = infinite || lst->walkedLive();
        const bool asItGoes = readsAsItGoes(m.s, args);
        if (live) {
            Value view;
            if (seqViewMethod(inv, nullptr, m.s, args, view)) {
                // `.head` of a list of an Array's elements: element i is its source's i
                if (m == "head" && lazyViewed(inv) && view.ext()) {
                    view.xw().view = *inv.elemView();
                    std::static_pointer_cast<LazySeqState>(view.ext())->dropsRead = false;   // (its positions are the view's)
                }
                return view;
            }
        }
        // `.lazy` of one that ends: the routine's declared view of it
        if (live && !infinite && m == "lazy" && args.empty() && !lst->gatherSeq && !lst->declaredLazy)
            return callBuiltin("lazy", ValueList{inv});
        if (declLive && (m == "eager" || m == "reduce")) materializeLazy(inv, kDrainAll);
        else if (infinite || declLive) {
            // operations that need the end of the list can't complete on an infinite
            // source (.List/.Array/.gist stay ANSWERABLE — lazy views and "(...)"
            // — in their own arms below, as in Rakudo)
            // Rakudo splits the refusals two ways, and which way it goes is
            // observable: some hand back an ARMED FAILURE, so `my $t =
            // @lazy.sum` only detonates when $t is used, and the rest THROW at
            // once (sheets NA-23, LA-27, LA-23). Measured against the 2026.08
            // binary for both a lazy List and a lazy Array; the two agree
            // except for `pop`, which a List refuses as X::Immutable instead.
            static const std::set<std::string> kLazyFailure = {
                "elems", "reverse", "sum", "pick", "roll", "Capture", "rotate",
                "Numeric", "Int", "pop"};
            static const std::set<std::string> kLazyThrow = {
                "end", "tail", "sort", "min", "max", "minmax", "eager", "reduce",
                "push", "append", "grab", "Set", "Bag", "Mix", "SetHash", "BagHash", "MixHash",
                "classify", "categorize", "combinations", "permutations", "nodemap"};
            // …but `.roll($n)` and `.List` of a lazy ARRAY throw where the
            // no-argument forms fail, and a lazy LIST answers `.List` with
            // itself.
            // …except a `.map` over one, which may yet END — its block can say
            // `last` — so `.eager` runs it to that point, as Rakudo does:
            // `(^Inf).map({ last if $_ > 6; $_ }).eager` is (0 … 6)
            // …and so do the methods Rakudo lets read one whole (`.reduce`,
            // `.Hash`, a junction of it, `.pairup`): it is a list that has ended then
            static const std::set<std::string> kRunsOut = {
                "eager", "reduce", "Hash", "any", "all", "one", "none", "pairup", "deepmap", "duckmap"};
            if (kRunsOut.count(m) && (lst->mapView || lst->mayEnd || lst->overEndless) && lst->appendNext && !lst->exhausted) {   // (…and a from-loop, a grep)
                ValueList& buf = *inv.arr();
                while (lst->appendNext(buf)) {}
                lst->exhausted = true;
                lst->infinite = lst->overEndless = false;
                Value all = Value::array(); all.isList = true;
                *all.arr() = buf;
                return m == "eager" ? all : methodCall(all, m, args, rwArgs);
            }
            if (m == "roll" && !args.empty())
                throwTyped("X::Cannot::Lazy", {{"action", "roll"}}, "Cannot roll a lazy list");
            if (m == "List" && !inv.isList)
                throwTyped("X::Cannot::Lazy", {{"action", "List"}}, "Cannot List a lazy list");
            if (m == "Capture") {   // a Failure, as Rakudo's List.Capture answers
                const std::string msg = "Cannot create a Capture from a lazy list";
                Value f = armedFailure("X::Cannot::Lazy", msg);
                if (g_makeTypedEx)
                    (*f.hash())["exception"] = g_makeTypedEx("X::Cannot::Lazy",
                        {{"action", Value::str("create a Capture from")}}, msg);
                return f;
            }
            if (kLazyFailure.count(m))
                return armedFailure("X::Cannot::Lazy", "Cannot " + m + " a lazy list");
            if (kLazyThrow.count(m))
                throwTyped("X::Cannot::Lazy", {{"action", m.s}}, "Cannot " + m + " a lazy list");
            if (m == "fmt")
                throwTyped("X::Cannot::Lazy", {{"action", ".fmt"}}, "Cannot .fmt a lazy list");
            // `join` and `Str` answer the REIFIED PREFIX with `...` for the
            // rest — `my @a = 1..*; @a[2]; @a.join(",")` is `1,2,3,...`, and a
            // list nothing has pulled from yet is just `...` (sheet LA-14).
            if (m == "join" || m == "Str") {
                std::string sep = m == "join" && !args.empty() ? args[0].toStr()
                                : m == "join" ? "" : " ";
                // (a SEQ shows none of what it has cached: `(1, {…} ... *).join`
                // and `(1, 2 ... *).join` are just `...`, prefix pulled or not)
                if (inv.isList) return Value::str("...");
                std::string out;
                if (inv.arr()) for (auto& e : *inv.arr()) { out += e.toStr(); out += sep; }
                return Value::str(out + "...");
            }
            if (m == "shift") { materializeLazy(inv, 1); if (inv.arr()->empty()) return Value::nil(); Value v = inv.arr()->front(); inv.arr()->erase(inv.arr()->begin()); return v; }
        } else {
            // FINITE lazy (a gather that outgrew its probe, a lazy map over a finite
            // source, …): whole-list operations force full materialisation first,
            // so .elems/.sort/.join see every element, not just the cached prefix.
            // `list`/`Seq`/`cache`/`flat` belong here for the same reason as
            // `List`/`Array`: each answers the WHOLE sequence. Without them the
            // generic arm downstream snapshots `toList(inv)` — the 64-element
            // probe prefix — so `gather for 1..200 { take $_ }.list.elems` said
            // 64, and `for … .list { }` iterated 64 times, silently dropping the
            // tail. (An ENDLESS source never reaches here: it keeps its growing
            // view in the `infinite` arm above, which is what issue #30 built.)
            static const std::set<std::string> forceAll = {
                "list", "Seq", "cache", "flat",
                "elems", "end", "pop", "tail", "reverse", "sort", "eager", "List", "Array",
                "sum", "min", "max", "minmax", "join", "Str", "gist", "raku", "perl", "reduce",
                "Numeric", "Int", "all", "any", "one", "none", "unique", "squish",
                "classify", "categorize", "Set", "Bag", "Mix", "SetHash", "BagHash",
                "MixHash", "Hash", "hash", "antipairs", "pairs", "kv", "keys", "values",
                "rotate", "pick", "roll", "combinations", "permutations", "splice"};
            // …but not by the ones that read as they go (readsAsItGoes): the
            // views of it pull nothing up front, whatever produces it. A map
            // or grep over a list that is all there is read to its end by
            // EVERY other method; a gather or a stream by the ones above (the
            // general arms ask for the rest of it themselves).
            if (!asItGoes && (lst->finiteChain ? !lst->exhausted : forceAll.count(m) > 0))
                materializeLazy(inv, kDrainAll);
        }
        // a map or grep the lazy arms take (lazyArmTakes), whatever produces the
        // list; and over one with a producer of its own, the plain forms as before
        if ((m == "map" || m == "flatmap") && asItGoes) return lazyMapOver(inv, args[0], m == "flatmap");
        if (m == "grep" && asItGoes) { const Value* mt = nullptr; const char shape = grepShape(args, mt); return lazyGrepOver(inv, *mt, shape); }
        if (m == "map" && !lst->finiteChain && !args.empty() && args[0].t == VT::Code && codeArity(args[0]) == 1)
            return lazyMapOver(inv, args[0]);
        if (m == "grep" && !lst->finiteChain && !args.empty()) return lazyGrepOver(inv, args[0]);
        // first match, scanning lazily (bounded) — and with no matcher, the first
        // element: `(1..*).map(…).first` is that element, not Nil, and pulls one
        if (m == "first" && (asItGoes || infinite)) {
            bool wantK = false, wantKv = false, wantP = false; // :k index / :kv / :p forms
            for (auto& a : args) if (a.t == VT::Pair && a.pairVal() && a.pairVal()->truthy()) {
                if (a.s == "k") wantK = true;
                else if (a.s == "kv") wantKv = true;
                else if (a.s == "p") wantP = true;
            }
            Value pred; bool havePred = false;
            for (auto& a : args) if (a.t != VT::Pair) { pred = a; havePred = true; break; }
            // `:end` scans BACKWARDS, which a list with no end cannot be asked
            // to do: there is no last element to start from. Answering the
            // first match instead — which is what an unguarded forward scan
            // did — is a different question with a plausible-looking answer.
            for (auto& a : args)
                if (a.t == VT::Pair && a.s == "end" && (!a.pairVal() || a.pairVal()->truthy()) && infinite)
                    throwTyped("X::Cannot::Lazy", {{"action", "first"}},
                               "Cannot first a lazy list");
            // (over a list of an Array's elements, `$_` is the Array's slot: lazyViewed)
            const bool viewed = havePred && pred.t == VT::Code && lazyViewed(inv);
            const Value vguard = viewed ? viewElemGuard(*this, inv) : Value::any();
            const ElemView fv = viewed ? *inv.elemView() : ElemView{};
            for (size_t si = 0; ; si++) {   // to the first match, however far that is
                materializeLazy(inv, si + 1);
                if (si >= inv.arr()->size()) break;
                Value* vs = viewed ? viewSlotOf(fv, si) : nullptr;
                Value v = vs ? *vs : (*inv.arr())[si];
                if (vs) aliasTopic(tctx(), vs, vguard);
                bool match;
                {
                    ViewSyncAt vsync{vs ? &fv : nullptr, inv, si};
                    match = !havePred ? true
                          : pred.t == VT::Regex ? regexAccepts(v, pred.s, &pred)
                          : pred.t == VT::Code ? predAnswerTruthy(*this, callCallable(pred, {v}), v)
                                               : boolify(smartmatchValue("~~", v, pred));
                }
                if (match) {
                    if (vs) v = (*inv.arr())[si];
                    if (wantK) return Value::integer((long long)si);
                    if (wantP) return Value::pair(std::to_string(si), v);
                    if (wantKv) { Value o = Value::array(); o.isList = true;
                                  o.arr()->push_back(Value::integer((long long)si));
                                  o.arr()->push_back(v); return o; }
                    return v;
                }
            }
            return Value::nil();
        }
        if (m == "skip" && asItGoes) { // lazy skip: shared view starting n further along the source
            long long n = args.empty() ? 1 : std::max(0LL, args[0].toInt());
            materializeLazy(inv, (size_t)n);   // (what it skips is read here, as Rakudo's `.skip` steps its iterator when it is called)
            Value src = inv;
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            auto st = std::make_shared<LazySeqState>();
            st->viewOf(lst.get(), 'e');   // (it is what its source is; by its own count: dropped + size)
            Interpreter* self = this;
            LazySeqState* stp = st.get();
            st->appendNext = [self, src, n, stp](ValueList& cache) -> bool {
                const size_t si = stp->dropped + cache.size() + (size_t)n, off = lazyViewSource(*self, src, si, 1);
                if (si - off >= src.arr()->size()) return false;
                cache.push_back((*src.arr())[si - off]);
                return true;
            };
            out.extM() = st;
            // …of a list of an Array's elements: the same, n further along
            if (lazyViewed(inv) && inv.elemView()->kind == ElemView::Explicit) {
                ElemView v = *inv.elemView(); v.a += (size_t)n;
                out.xw().view = std::move(v);
                st->dropsRead = false;   // (its positions are the view's)
            }
            return out;
        }
        if (m == "head" && asItGoes) {
            size_t n = args.empty() ? 1 : (size_t)std::max(0LL, args[0].toInt());
            materializeLazy(inv, n);
            Value out = Value::array(); out.isList = true;
            if (args.empty()) return inv.arr()->empty() ? Value::nil() : (*inv.arr())[0]; // scalar .head
            for (size_t i = 0; i < n && i < inv.arr()->size(); i++) out.arr()->push_back((*inv.arr())[i]);
            if (lazyViewed(inv)) attachElemView(out, inv, orderOf(ElemView::Contig));   // (its elements are the Array's)
            return out;
        }
        // ---- ENDLESS-source views (issue #30 follow-up). Each stays LAZY, so
        // `.kv`/`.pairs`/… over `1 xx *` stream instead of freezing at whatever
        // prefix happened to be materialised. Finite lazies keep the
        // force-then-eager path (the forceAll block above).
        if ((live && args.empty() && (m == "values" || m == "Seq" || m == "list" || m == "List" || m == "cache")) ||
            (infinite && m == "lazy")) {
            Value out = inv; out.isList = true; out.itemized = false; // the same shared cache + state, list-shaped (and no item: `$s.list`)
            // …and the VIEW's own type: `.List`/`.list`/`.cache` of an endless
            // Seq is a List, which is why `(1…∞) eqv (1…∞).List` is False.
            // (`.Seq` and `.lazy` stay a Seq; `.values` keeps what it had.)
            if (m == "List" || m == "list" || m == "cache") out.s.clear();
            else if (m == "Seq") out.s = "Seq";
            return out;
        }
        if (infinite && m == "Array") { // a lazy Array (Rakudo)
            // …and of a lazy ARRAY, a new one: writes to it must not reach the
            // source. A Seq's buffer has no other reader, so it is shared.
            if (!inv.isList) return lazyArrayCopy(inv);
            Value out = inv; out.isList = false; return out;
        }
        // (.gist and .raku of an endless source are answered in segment 2, which
        // runs before this one — see MethodCallPart2's gist/raku arms)
        if (infinite && m == "keys") { // 0, 1, 2, … — as endless as the source
            Value out = Value::array(); out.isList = true;
            auto st = std::make_shared<LazySeqState>(); st->infinite = st->dropsRead = true; LazySeqState* stp = st.get();
            st->appendNext = [stp](ValueList& cache) -> bool {
                cache.push_back(Value::integer((long long)(stp->dropped + cache.size())));
                return true;
            };
            out.extM() = st;
            return out;
        }
        if (live && m == "kv") { // index, value, index, value, …
            Value src = inv; Interpreter* self = this;
            Value out = Value::array(); out.isList = true;
            auto st = std::make_shared<LazySeqState>(); st->viewOf(lst.get(), 'e'); LazySeqState* stp = st.get();
            st->appendNext = [self, src, stp](ValueList& cache) -> bool {   // (by its own count, as .skip)
                const size_t k = (stp->dropped + cache.size()) / 2, off = lazyViewSource(*self, src, k, 1); // two per element
                if (k - off >= src.arr()->size()) return false;
                cache.push_back(Value::integer((long long)k));
                cache.push_back((*src.arr())[k - off]);
                return true;
            };
            out.extM() = st;
            return out;
        }
        if (live && (m == "pairs" || m == "antipairs")) {
            bool anti = m == "antipairs";
            Value src = inv; Interpreter* self = this;
            Value out = Value::array(); out.isList = true;
            auto st = std::make_shared<LazySeqState>(); st->viewOf(lst.get(), 'e');
            LazySeqState* stp = st.get();   // (by its own count, as .skip)
            st->appendNext = [self, src, anti, stp](ValueList& cache) -> bool {
                const size_t k = stp->dropped + cache.size(), off = lazyViewSource(*self, src, k, 1);
                if (k - off >= src.arr()->size()) return false;
                const Value& v = (*src.arr())[k - off];
                Value p;
                if (anti) { // value => index
                    p = Value::pair(v.toStr(), Value::integer((long long)k));
                    p.setPairKey(v);
                }
                else { // index => value, with an Int key (mirrors the eager arm)
                    p = Value::pair(std::to_string(k), v);
                    p.setPairKey(Value::integer((long long)k));
                }
                cache.push_back(std::move(p));
                return true;
            };
            out.extM() = st;
            return out;
        }
        if (live && m == "flat") {
            const FlatSpec f = flatSpec(args);
            const bool hammer = f.hammer;
            // the source's own elements are level one: `.flat(0)` opens none of
            // them, `.flat(1)` opens them and nothing inside
            const long long levels = f.levels, below = levels < 0 ? -1 : levels - 1;
            Value src = inv; Interpreter* self = this;
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            auto st = std::make_shared<LazySeqState>(); st->viewOf(lst.get(), 'e');
            auto spos = std::make_shared<size_t>(0); // next source element to spread
            auto inner = std::make_shared<FlatInner>();
            st->appendNext = [self, src, hammer, levels, below, spos, inner](ValueList& cache) -> bool {
                if (inner->pull(*self, hammer, cache)) return true;
                const size_t off = lazyViewSource(*self, src, *spos, 1);
                if (*spos - off >= src.arr()->size()) return false;
                // a Seq's element spreads by the LIST rule (ofArray = false); may
                // add ZERO elements (an empty sublist) — callers simply re-pull
                const Value& e = (*src.arr())[(*spos)++ - off];
                if (levels != 0 && FlatInner::takes(e, hammer)) inner->take(e, below);
                else flatOneInto(e, false, hammer, cache, levels);
                return true;
            };
            out.extM() = st;
            return out;
        }
        if (live && (m == "rotor" || m == "batch")) {   // (…or one still read as it goes)
            std::vector<RotorSpec> specs;
            bool partial;
            // a LAZY list of sizes (`.rotor(1...*)`) is read as far as any list
            // could need — every size takes at least one element
            ValueList rargs;
            for (auto& ra : args) {
                if (ra.t == VT::Array && ra.ext() && !ra.itemized) {
                    materializeLazy(ra, 100000);
                    Value l = Value::array(*ra.arr()); l.isList = true;
                    rargs.push_back(l);
                }
                else rargs.push_back(ra);
            }
            parseRotorSpecs(rargs, m == "batch", specs, partial);
            Value src = inv; Interpreter* self = this;
            Value out = Value::array(); out.isList = true;
            auto st = std::make_shared<LazySeqState>(); st->viewOf(lst.get(), 'e');
            auto pos = std::make_shared<size_t>(0); // next source index
            auto cyc = std::make_shared<size_t>(0); // spec cycle counter
            st->appendNext = [self, src, specs, partial, pos, cyc](ValueList& cache) -> bool {
                const RotorSpec& sp = specs[*cyc % specs.size()];
                const size_t off = lazyViewSource(*self, src, *pos, (size_t)sp.n);   // (`have` and `j` count from the start)
                size_t have = off + src.arr()->size();
                if (*pos >= have) return false;
                if (*pos + (size_t)sp.n > have && !partial) return false;
                Value chunk = Value::array(); chunk.isList = true;
                for (size_t j = *pos; j < *pos + (size_t)sp.n && j < have; j++)
                    chunk.arr()->push_back((*src.arr())[j - off]);
                cache.push_back(std::move(chunk));
                (*cyc)++;
                *pos += (size_t)(sp.step < 1 ? 1 : sp.step);
                return true;
            };
            out.extM() = st;
            return out;
        }
    }

    // a Regex is a Callable with no phasers of its own (rak asks before running one)
    if (inv.t == VT::Regex && m == "has-loop-phasers") return Value::boolean(false);
    if (inv.t == VT::Regex && m == "ACCEPTS") // returns the Match (or Nil), sets $/
        return regexMatchOn(args.empty() ? Value::str("") : args[0], inv.s, &inv);

    // `.set` / `.unset` exist on SetHash ONLY — Set.^can('set') and
    // BagHash.^can('set') are both False in Rakudo, and roast checks .^can.
    // Both take a single (possibly listy) positional and return Nil.
    if (inv.t == VT::Hash && inv.hash() && inv.hashKind == "SetHash" &&
        (m == "set" || m == "unset")) {
        for (auto& a : args)
            for (auto& x : a.flatten()) {
                std::string k = baggyKeyStr(x);
                if (m == "set") { Value b = Value::boolean(true); b.pairKeyRawM() = baggyKey(x); (*inv.hash())[k] = std::move(b); }
                else inv.hash()->erase(k);
            }
        return Value::nil();
    }
    if (inv.t == VT::Hash && m == "ACCEPTS" && !args.empty() &&
        (inv.hashKind == "Set" || inv.hashKind == "SetHash" ||
         inv.hashKind == "Bag" || inv.hashKind == "BagHash" ||
         inv.hashKind == "Mix" || inv.hashKind == "MixHash")) {
        return Value::boolean(quantAccepts(inv, args[0]));
    }
    // BagHash.remove(keys): takes ONE off each named key's count (removing the
    // key when it reaches zero) and answers Nil. Note this is NOT `.delete`,
    // which drops the key outright — Rakudo defines `remove` on BagHash alone,
    // not on SetHash or MixHash.
    if (inv.t == VT::Hash && inv.hash() && m == "add" && inv.hashKind == "BagHash") return bagHashAdd(inv, args);
    if (inv.t == VT::Hash && inv.hash() && m == "remove" && inv.hashKind == "BagHash") {
        for (auto& a : args)
            for (auto& k : (a.t == VT::Array || a.t == VT::Range) ? a.flatten() : ValueList{a}) {
                const std::string key = baggyKeyStr(k);
                if (auto it = inv.hash()->find(key); it != inv.hash()->end())
                    quantPut(*inv.hash(), "BagHash", key, baggyKey(k), rtSub(it->second, Value::integer(1)));
            }
        return Value::nil();
    }
    // quanthash STORE: replace contents — (items) or the (keys, values) candidate
    if (inv.t == VT::Hash && m == "STORE" && !args.empty() &&
        (inv.hashKind == "Set" || inv.hashKind == "SetHash" ||
         inv.hashKind == "Bag" || inv.hashKind == "BagHash" ||
         inv.hashKind == "Mix" || inv.hashKind == "MixHash")) {
        Value nv;
        if (args.size() == 2 && (args[0].t == VT::Array || args[0].t == VT::Range) &&
            (args[1].t == VT::Array || args[1].t == VT::Range)) {
            ValueList ks = args[0].flatten(), vs = args[1].flatten(), pairs;
            for (size_t i = 0; i < ks.size(); i++)
                { Value p = Value::pair("", i < vs.size() ? vs[i] : Value::any()); if (ks[i].t == VT::Str) p.s = ks[i].s; p.setPairKey(ks[i]); pairs.push_back(std::move(p)); }
            nv = makeBaggy(pairs, inv.hashKind, false);
        } else {
            ValueList items;
            for (auto& a : args) {
                if (a.t == VT::Array || a.t == VT::Range) for (auto& x : a.flatten()) items.push_back(x);
                else items.push_back(a);
            }
            nv = makeBaggy(items, inv.hashKind, false);
        }
        if (inv.hash() && nv.hash()) { *inv.hash() = *nv.hash(); return inv; }
        return nv;
    }
    if (m == "STORE" && ((inv.t == VT::Hash && inv.hash() && (inv.hashKind.empty() || inv.hashKind == "Map")) ||
                         (inv.t == VT::Array && inv.arr() && !inv.isList && inv.hashKind.empty())))
        if (auto r = plainContainerStore(inv, args)) return *r;
    // %h.Capture — a Capture whose named part is the hash's pairs
    if (inv.t == VT::Hash && m == "Capture" &&
        (inv.hashKind.empty() || inv.hashKind == "Map" ||
         inv.hashKind == "Set" || inv.hashKind == "SetHash" ||
         inv.hashKind == "Bag" || inv.hashKind == "BagHash" ||
         inv.hashKind == "Mix" || inv.hashKind == "MixHash")) {
        Value c = Value::array(); c.hashKind = "Capture"; c.itemized = true;
        if (inv.objKeyed || (!inv.hashKind.empty() && inv.hashKind != "Map")) {
            // object keys are stored under their WHICH; a named argument
            // is keyed by the key's Str
            for (auto& p : toList(methodCall(inv, "pairs", ValueList{}))) {
                if (p.t != VT::Pair) continue;
                std::string ks = p.hasPairKey() ? (p.nonStrKey().t == VT::Str ? p.nonStrKey().toStr()
                                                : methodCall(p.nonStrKey(), "Str", ValueList{}).toStr())
                                             : p.s.copyText();
                Value np = Value::pair(ks, p.pairVal() ? *p.pairVal() : Value::any()); np.namedArg = true;
                c.arr()->push_back(std::move(np));
            }
            return c;
        }
        if (inv.hash()) for (auto& kv : *inv.hash()) { Value np = Value::pair(kv.first, kv.second); np.namedArg = true; c.arr()->push_back(std::move(np)); }
        return c;
    }
    // $obj.Capture — the object's public attributes as NAMED arguments, each
    // read through its accessor (a method may override the attribute's value)
    if (inv.t == VT::Object && inv.obj() && inv.obj()->cls && m == "Capture") {
        Value c = Value::array(); c.hashKind = "Capture"; c.itemized = true;
        std::set<std::string> seen;
        for (ClassInfo* ci = inv.obj()->cls.get(); ci; ci = ci->parent.get())
            for (auto& at : ci->attrs) {
                if (!at.pub || !seen.insert(at.name).second) continue;
                Value v;
                try { v = methodCall(inv, at.name, {}); }
                catch (RakuError&) {
                    auto it = inv.obj()->attrs.find(at.name);
                    if (it == inv.obj()->attrs.end()) continue;
                    v = it->second;
                }
                Value np = Value::pair(at.name, v); np.namedArg = true;
                c.arr()->push_back(std::move(np));
            }
        std::sort(c.arr()->begin(), c.arr()->end(),
                  [](const Value& a, const Value& b) { return a.s < b.s; });
        return c;
    }
    // @a.Capture — elements become positional arguments, Pairs become named ones
    // (so the nameds sort to the back of the rendering, as in `\(2, :a(1))`)
    if (inv.t == VT::Array && inv.hashKind.empty() && m == "Capture") {
        // a LAZY list cannot become a Capture: there is no end to take apart
        if (inv.ext() && std::static_pointer_cast<LazySeqState>(inv.ext())->infinite)
            throwTypedV("X::Cannot::Lazy", {{"action", Value::str("create a Capture from")}},
                        "Cannot create a Capture from a lazy list");
        ValueList items = toList(inv);
        Value c = Value::array(); c.hashKind = "Capture"; c.itemized = true;
        for (auto& e : items) if (e.t != VT::Pair) c.arr()->push_back(e);
        // …and each Pair is a NAMED part, keyed by its key's Str
        for (auto& e : items)
            if (e.t == VT::Pair) {
                Value p = e;
                if (e.hasPairKey()) {
                    const Value& k = e.nonStrKey();
                    // a type object keys by its name — unless its class says
                    // otherwise with a Str method of its own
                    auto ci = k.t == VT::Type ? classes_.find(k.s.str()) : classes_.end();
                    bool ownStr = ci != classes_.end() && ci->second && ci->second->findMethodForCall("Str");
                    std::string ks = k.t == VT::Type && !ownStr ? k.s.copyText()
                                   : k.t == VT::Object || ownStr ? methodCall(k, "Str", ValueList{}).toStr() : strOf(k);
                    p = Value::pair(ks, e.pairVal() ? *e.pairVal() : Value::any());
                }
                p.namedArg = true;
                c.arr()->push_back(p);
            }
        return c;
    }
    // a RANGE unpacks into its attributes
    if (inv.t == VT::Range && m == "Capture") {
        Value c = Value::array(); c.hashKind = "Capture"; c.itemized = true;
        auto named = [&](const char* k, Value v) { Value p = Value::pair(k, std::move(v)); p.namedArg = true; c.arr()->push_back(p); };
        named("excludes-max", Value::boolean(inv.rExTo()));
        named("excludes-min", Value::boolean(inv.rExFrom()));
        named("is-int", methodCall(inv, "is-int", ValueList{}));
        named("max", methodCall(inv, "max", ValueList{}));
        named("min", methodCall(inv, "min", ValueList{}));
        return c;
    }

    // list / array / range
    if (inv.t == VT::Range && m == "ACCEPTS")
        return Value::boolean(applyArith("~~", args.empty() ? Value::any() : args[0], inv).truthy());
    // `@a.ACCEPTS($x)` — a list matches iff $x is a same-length list, element-wise
    if ((inv.t == VT::Array) && m == "ACCEPTS") {
        Value x = args.empty() ? Value::any() : args[0];
        if (x.t != VT::Array && x.t != VT::Range) return Value::boolean(false);
        ValueList self = toList(inv), other = toList(x);
        if (self.size() != other.size()) return Value::boolean(false);
        for (size_t i = 0; i < self.size(); i++)
            if (!applyArith("~~", other[i], self[i]).truthy()) return Value::boolean(false);
        return Value::boolean(true);
    }
    // `.int-bounds($lo, $hi)` — the TWO-ARGUMENT form stores the bounds into
    // its arguments and answers a Bool, so `(1..Inf).int-bounds(my $lo, my $hi)`
    // is False with both left undefined where the no-argument form fails. It
    // sat inside the finite arm, so an infinite range never reached it and the
    // Failure blew the caller up instead of telling it there are none (RG-26).
    if (inv.t == VT::Range && m == "int-bounds" && args.size() >= 2 &&
        rwArgs && rwArgs->size() >= 2) {
        Value b = methodCall(inv, "int-bounds", ValueList{});
        const bool have = b.t == VT::Array && b.arr() && b.arr()->size() == 2;
        if (have)
            for (int k = 0; k < 2; k++) {
                Value* lv = nullptr;
                try { lv = lvalue((*rwArgs)[(size_t)k].get()); } catch (RakuError&) {}
                if (lv) *lv = (*b.arr())[(size_t)k];
            }
        return Value::boolean(have);
    }
    // A Range that starts at -Inf, Inf or NaN — see degenRange in Value.h.
    // Ahead of every other Range arm, because the integer fields it would
    // otherwise read hold the saturated int64 limits and answer nonsense:
    // `(Inf..Inf)[^5]` counted up from the int64 maximum and wrapped, and
    // `(-Inf..0).map` walked up from the minimum instead of standing still.
    if (inv.t == VT::Range) {
        DegenRange d = degenRange(inv);
        if (d == DegenRange::Empty) {
            if (m == "elems" || m == "end") return Value::integer(m == "end" ? -1 : 0);
            if (m == "is-lazy" || m == "infinite") return Value::boolean(false);
            if (m == "AT-POS" || m == "head" || m == "tail") {
                if (m == "AT-POS" || args.empty()) return Value::nil();
                Value o = Value::array(); o.isList = true; return o;
            }
            if (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "flat" ||
                m == "eager" || m == "Array" || m == "reverse" || m == "sort")
                { Value o = Value::array(); o.isList = true; return o; }
        }
        else if (d == DegenRange::Repeat) {
            const Value& rep = rangeEnds(inv)->from;
            auto take = [&](long long k) {
                Value o = Value::array(); o.isList = true;
                o.arr()->assign((size_t)std::max(0LL, k), rep);
                return o;
            };
            if (m == "is-lazy" || m == "infinite") return Value::boolean(true);
            if (m == "min") return rep;
            if (m == "head") return args.empty() ? rep : take(args[0].toInt());
            if (m == "AT-POS") return rep;
            if (m == "elems")
                return ioFailure("X::Cannot::Lazy", {{"action", Value::str(".elems")}},
                                 "Cannot .elems a lazy list");
            if (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "flat")
                return take(10000);      // the bounded prefix every endless range hands out
            if (m == "map" || m == "grep" || m == "first")
                return methodCall(take(10000), m, args, rwArgs);
        }
    }
    // A Range is immutable: the six resizing methods refuse it with
    // X::Immutable naming the method and the typename, the way a List does.
    // They used to reach the generic method lookup and come back as
    // X::Method::NotFound, which says the wrong thing and carries neither
    // attribute (S02-types/range.t asserts both).
    if (inv.t == VT::Range &&
        (m == "push" || m == "pop" || m == "shift" || m == "unshift" ||
         m == "append" || m == "prepend"))
        throwTyped("X::Immutable", {{"method", m}, {"typename", "Range"}},
                   "Cannot call '" + m + "' on an immutable 'Range'");
    // `.minmax` is `int-bounds` for an Int range — the first and last integer
    // it iterates, so `(^10).minmax` is (0, 9) — and the RAW endpoints for any
    // other, so `(3.5..4.5).minmax` is (3.5, 4.5) and `("a".."z")` is ("a",
    // "z"). It used to route to the List arm, which read the integer fields and
    // answered codepoints for a string range and the int64 limits for
    // `-Inf..Inf`. A non-Int range with an excluded end has no answer at all:
    // Rakudo fails it, because neither endpoint is an element.
    if (inv.t == VT::Range && m == "minmax" && args.empty()) {
        const bool isInt = methodCall(inv, "is-int", ValueList{}).truthy();
        if (isInt) return methodCall(inv, "int-bounds", ValueList{});
        if (inv.rExFrom() || inv.rExTo())
            return ioFailure("X::AdHoc", {},
                             "Cannot return minmax on Range with excluded ends");
        Value o = Value::array({methodCall(inv, "min", ValueList{}),
                                methodCall(inv, "max", ValueList{})});
        o.isList = true; return o;
    }
    // `.min`/`.max` with `:k`, `:kv`, `:p`, `:v` — a Range answers these as
    // SCALARS, not as the list of winning positions a List gives, because its
    // extremes are its endpoints and there is exactly one of each. The key of
    // `min` is always 0; the key of `max` is `.end`, the index of the last
    // ELEMENT — so `(2^..^6).max(:kv)` is (2, 6), pairing the last index with
    // the raw endpoint, a pair whose halves never meet in the list. An endless
    // range keys on Inf and an empty one on -1. The VALUE is always the raw
    // endpoint, exclusions and all: `(1.5..3).max(:kv)` is (1, 3) though the
    // element at index 1 is 2.5. `:by` is a comparator, not an adverb, and
    // still goes to the list. (S02-types/range.t, 26 assertions.)
    if (inv.t == VT::Range && (m == "min" || m == "max")) {
        char want = 0;
        bool by = false;
        for (auto& a : args) {
            if (a.t == VT::Code) by = true;
            if (a.t != VT::Pair || !a.pairVal()) continue;
            if (a.s == "by") { by = true; continue; }
            if (!a.pairVal()->truthy()) continue;        // `:!k` asks for the plain answer
            if (a.s == "k" || a.s == "v" || a.s == "kv" || a.s == "p")
                want = a.s == "kv" ? 'm' : a.s[0];
        }
        // `:by` compares by something other than the natural order, so the
        // endpoints stop being the extremes and only the elements can answer.
        if (by && !isEndlessRange(inv) && inv.rTo() < 9000000000000000000LL &&
            inv.rFrom() > -9000000000000000000LL) {
            Value lst = Value::array(); lst.isList = true; *lst.arr() = toList(inv);
            return methodCall(lst, m, args, rwArgs);
        }
        if (want && !by) {
            Value raw = methodCall(inv, m, ValueList{});        // the endpoint itself
            if (want == 'v') return raw;
            Value key;
            if (m == "min") key = Value::integer(0);
            else if (isEndlessRange(inv) || inv.rTo() >= 9000000000000000000LL)
                key = Value::number(INFINITY);
            else {
                Value n = methodCall(inv, "elems", ValueList{});
                key = applyArith("-", n, Value::integer(1));
            }
            if (want == 'k') return key;
            if (want == 'p') {
                Value p = Value::pair(key.toStr(), raw);
                p.setPairKey(key);   // the key is an Int, not its text
                return p;
            }
            Value o = Value::array({key, raw}); o.isList = true; return o;
        }
    }
    // A range with an end past int64 (`10**20..Inf`, `10**20..10**20+2`,
    // `-10**20..5`): its fields saturated at the endless mark, so they are not
    // its elements, and listing it counted on from int64's top and wrapped
    // round to the negatives. Its lists step from the carried start, exactly,
    // as its `for` does (runBigRangeFor): a few elements are a List
    // (Value::flatten walks the carried ends), more or endlessly many a lazy
    // Seq that counts up to the carried end.
    if (inv.t == VT::Range && !inv.rNum()) if (const RangeEnds* bre = rangeEnds(inv)) {
        const auto big = [](const Value& v) { return v.t == VT::Int && (v.big() || rangeRunawayZone(v.i)); };
        if (bre->from.t == VT::Int && (big(bre->from) || big(bre->to))) {
            const bool endless = bre->to.t != VT::Int;   // Inf or *
            if (m == "is-lazy") return Value::boolean(inv.b || endless);
            if (m == "min" && args.empty()) return bre->from;
            Value first = inv.rExFrom() ? applyArith("+", bre->from, Value::integer(1)) : bre->from;
            bool few = !endless;
            if (few) {
                Value n = applyArith("-", bre->to, first);
                few = !applyArith(">", n, Value::integer((long long)kRangeWalkCap - 2)).truthy();
            }
            const bool eagerAsk = m == "list" || m == "List" || m == "Seq" || m == "Array" || m == "eager" ||
                                  m == "cache" || m == "flat" || m == "values" || m == "reverse" || m == "tail" ||
                                  m == "kv" || m == "pairs" || m == "antipairs" || m == "join" || m == "rotor" ||
                                  m == "batch" || m == "Slip" || m == "sort" || m == "unique" || m == "squish";
            const bool lazyAsk = m == "head" || m == "skip" || m == "map" || m == "grep" || m == "first" ||
                                 m == "iterator" || m == "lazy" || m == "AT-POS";
            if (few && (eagerAsk || lazyAsk)) {
                Value o = Value::array(); o.isList = true;
                *o.arr() = inv.flatten();
                if (m == "list" || m == "List" || m == "values") return o;
                if (m == "Seq") { o.s = "Seq"; return o; }
                return methodCall(o, m, args);
            }
            const bool down = m == "reverse" && !endless && args.empty();   // (from its last element, as lazily)
            if (down || lazyAsk || (eagerAsk && (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "flat" || m == "values"))) {
                Value out = Value::array(); out.isList = true; out.s = "Seq";
                auto st = std::make_shared<LazySeqState>(); st->infinite = endless; st->finiteSource = down;
                const bool exTo = inv.rExTo();
                const Value last = down && exTo ? applyArith("-", bre->to, Value::integer(1)) : bre->to;
                auto next = std::make_shared<Value>(down ? last : first);
                const Value stop = down ? first : bre->to;
                const char* within = down ? ">=" : exTo ? "<" : "<=";
                st->appendNext = [this, next, stop, within, down, endless](ValueList& cache) -> bool {
                    if (!endless && !applyArith(within, *next, stop).truthy()) return false;
                    cache.push_back(*next);
                    *next = applyArith(down ? "-" : "+", *next, Value::integer(1));
                    return true;
                };
                out.extM() = st;
                if (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "flat" || m == "values" || m == "lazy" || down)
                    return out;
                return methodCall(out, m, args);
            }
        }
    }
    if (inv.t == VT::Range && m == "is-lazy")
        return Value::boolean(inv.b || inv.rTo() >= 9000000000000000000LL); // `lazy 1..3` marks .b
    // finite-Range scalar accessors: endpoints (min/max ignore exclusivity), the
    // exclusion flags, and the integer-inclusive int-bounds.
    if (inv.t == VT::Range && inv.rTo() < 9000000000000000000LL &&
        inv.rFrom() > -9000000000000000000LL) {
        if (m == "excludes-min") return Value::boolean(inv.rExFrom());
        if (m == "excludes-max") return Value::boolean(inv.rExTo());
        if (m == "infinite")     return Value::boolean(false);
        // fractional ranges aren't integer-bounded, and neither is a Str range
        if (m == "is-int")       return Value::boolean(!inv.rNum() && inv.ofType() != "Str");
        // .min/.max/.bounds answer the endpoint OBJECTS when the range kept them
        // (`(1/2 .. 1/3).min` is a Rat, not the Int it iterates from)
        const RangeEnds* re = rangeEnds(inv);
        if (m == "min" && re) return re->from;
        if (m == "max" && re) return re->to;
        if (m == "min")
            return inv.ofType() == "Str" ? Value::str(cpToU8((uint32_t)inv.rFrom()))
                 : inv.rNum() ? Value::number(inv.n)
                 : inv.rFrom() <= -9000000000000000000LL ? Value::number(-INFINITY)
                 : Value::integer(inv.rFrom());
        if (m == "max")
            return inv.ofType() == "Str" ? Value::str(cpToU8((uint32_t)inv.rTo()))
                 : inv.rNum() ? Value::number(inv.im())
                 : inv.rTo() >= 9000000000000000000LL ? Value::number(INFINITY)
                 : Value::integer(inv.rTo());
        if (m == "bounds") {
            Value o = re ? Value::array({re->from, re->to})
                   : inv.ofType() == "Str" ? Value::array({Value::str(cpToU8((uint32_t)inv.rFrom())),
                                                         Value::str(cpToU8((uint32_t)inv.rTo()))})
                   : inv.rNum() ? Value::array({Value::number(inv.n), Value::number(inv.im())})
                              : Value::array({Value::integer(inv.rFrom()), Value::integer(inv.rTo())});
            o.isList = true; return o;
        }
        if (m == "int-bounds") {
            // There are no integer bounds when an endpoint is not a whole
            // number to begin with: a fractional START (the END may be
            // fractional — `(0..5.5)` is (0, 5)), a string range, or an
            // infinite or NaN endpoint. Rakudo fails all of those, and
            // S02-types/range.t walks fifteen Inf/NaN combinations expecting it.
            const RangeEnds* re = rangeEnds(inv);
            auto nonFinite = [](const Value& v) {
                return v.t == VT::Num && !std::isfinite(v.n);
            };
            bool fracStart = inv.rNum() && inv.n != std::floor(inv.n);
            if (inv.ofType() == "Str" || fracStart ||
                (re && (nonFinite(re->from) || nonFinite(re->to))))
                return ioFailure("X::AdHoc", {}, "Cannot determine integer bounds");
            // An excluded end only bites when a step LANDS on it, so the
            // adjustment is for a whole-number endpoint alone: `(1..^5.0)` is
            // (1, 4) but `(0..^5.5)` is (0, 5) — 5 is inside 5.5 whether or not
            // the end is excluded. Subtracting unconditionally lost that last
            // integer for every fractional end.
            const bool wholeTop = !inv.rNum() || inv.im() == std::floor(inv.im());
            const bool wholeBot = !inv.rNum() || inv.n == std::floor(inv.n);
            Value o = Value::array({Value::integer(inv.rFrom() + (inv.rExFrom() && wholeBot ? 1 : 0)),
                                    Value::integer(inv.rTo() - (inv.rExTo() && wholeTop ? 1 : 0))});
            o.isList = true; return o;
        }
    }
    // an infinite range (…..Inf) must not materialise: only lazy views are defined
    // `$range.in-range($v)` — True when the value is inside, and otherwise
    // THROWS X::OutOfRange (Rakudo throws here; it does not hand back a soft
    // Failure, so even `.defined` on the result explodes)
    if (inv.t == VT::Range && m == "in-range" && !args.empty()) {
        if (applyArith("~~", args[0], inv).truthy()) return Value::boolean(true);
        std::string what = "Value";
        for (auto& a : args) if (a.t == VT::Pair && a.pairVal()) what = a.pairVal()->toStr();
        // (a zero-denominator Rat has no gist — it shows as `<0/0>`)
        std::string is;
        try { is = args[0].gist(); } catch (RakuError&) { is = g_rakuRepr ? g_rakuRepr(args[0]) : std::string("<0/0>"); }
        throwTypedV("X::OutOfRange",
            {{"got", args[0]}, {"what", Value::str(what)}, {"range", inv}},
            what + " out of range. Is: " + is + ", should be in " + inv.gist());
    }
    // An endless Range is summed by the limit of its arithmetic series, not by
    // adding up elements there is no end of: `(1..Inf).sum` is Inf and
    // `(-Inf..0).sum` is -Inf (both Rakudo's answers). `.reduce` asks the same
    // question of an arbitrary operator, and endlessReduce answers only the
    // ones that can be answered without the elements.
    // A Range of integers sums by Gauss — count × (lo + hi) / 2 — instead of
    // walking it. `(1..10**100).sum` (S03-operators/range-int.t) has no other
    // answer: its endpoint does not fit a long long, so the range carries the
    // same sentinel an endless one does and flatten() would hand back a prefix.
    // …and one whose start is whole but written as a Rat or a Num (`1.0..10.1`,
    // `1e0^..4e0`): its elements are the whole numbers between, and Rakudo
    // sums them by its int-bounds, to an Int (55, not 55.0 or 55e0)
    if (inv.t == VT::Range && m == "sum" && inv.rNum() && args.empty())
        if (const RangeEnds* re = rangeEnds(inv))
            if ((re->from.t == VT::Rat || re->from.t == VT::Num) && re->to.isNumeric() &&
                std::isfinite(re->from.toNum()) && std::isfinite(re->to.toNum())) {
                ValueList none;
                Value lo = methodCall(re->from, "floor", none), hi = methodCall(re->to, "floor", none);
                if (applyArith("==", lo, re->from).truthy()) {
                    if (inv.rExFrom()) lo = applyArith("+", lo, Value::integer(1));
                    if (inv.rExTo() && applyArith("==", hi, re->to).truthy()) hi = applyArith("-", hi, Value::integer(1));
                    Value count = applyArith("+", applyArith("-", hi, lo), Value::integer(1));
                    if (applyArith("<", count, Value::integer(1)).truthy()) return Value::integer(0);
                    return applyArith("div", applyArith("*", count, applyArith("+", lo, hi)), Value::integer(2));
                }
            }
    if (inv.t == VT::Range && m == "sum" && !inv.rNum() && inv.ofType() != "Str" &&
        !isEndlessRange(inv)) {
        const RangeEnds* re = rangeEnds(inv);
        Value lo = re ? re->from : Value::integer(inv.rFrom());
        Value hi = inv.big() ? Value::bigint(*inv.big())          // an endpoint past long long
                 : re     ? re->to
                          : Value::integer(inv.rTo());
        if (lo.t == VT::Int && hi.t == VT::Int) {
            if (inv.rExFrom()) lo = applyArith("+", lo, Value::integer(1));
            if (inv.rExTo())   hi = applyArith("-", hi, Value::integer(1));
            Value count = applyArith("+", applyArith("-", hi, lo), Value::integer(1));
            if (applyArith("<", count, Value::integer(1)).truthy()) return Value::integer(0);
            return applyArith("div", applyArith("*", count, applyArith("+", lo, hi)),
                              Value::integer(2));
        }
    }
    if (inv.t == VT::Range && isEndlessRange(inv)) {
        if (m == "sum") return endlessRangeSum(inv);
        // …and `(1..*).rotor(…)` chunks it LAZILY, through the lazy-list arm
        if ((m == "rotor" || m == "batch") && isEndlessRange(inv)) {
            Value lz = methodCall(inv, "Seq", ValueList{});
            if (lz.t == VT::Array && lz.ext()) return methodCall(lz, m, args, rwArgs);
        }
        if (m == "reduce" && !args.empty() && args[0].t == VT::Code) {
            std::string n = args[0].code() ? args[0].code()->ci().name : std::string(), op;
            if (n.rfind("infix:<", 0) == 0 && n.back() == '>') op = n.substr(7, n.size() - 8);
            Value r; endlessReduce(op, inv, r); return r; // throws when there is no answer
        }
    }
    // `(1..n).reduce(&[*])` asks what `[*] 1..n` asks, and gets the same answer
    // from the endpoints (intRangeReduce): only for the engine's own operator,
    // not a user's `infix:<*>` that happens to have its name, nor a wrapped one.
    if (inv.t == VT::Range && m == "reduce" && args.size() == 1 && args[0].t == VT::Code && args[0].code() &&
        args[0].code()->ci().engineInfix && args[0].code()->cold().wrappers.empty()) {
        const std::string& n = args[0].code()->ci().name;
        if (n == "infix:<+>" || n == "infix:<*>" || n == "infix:<×>" || n == "infix:<min>" || n == "infix:<max>")
            if (Value r; intRangeReduce(n.substr(7, n.size() - 8), inv, r)) return r;
    }
    // …and a range too long to walk is answered from its ends or refused, by
    // any reducer: a block or a user's operator has no name to answer for
    if (inv.t == VT::Range && m == "reduce" && !args.empty() && args[0].t == VT::Code && args[0].code())
        if (Value r; longRangeReduce(reducerOpName(args[0]), inv, r)) return r;
    // …but a range whose top is a BIGINT only LOOKS endless: `i` saturated at the
    // same sentinel. Answer the three questions that are about the endpoint from
    // the carried objects before falling into the endless arm. (Iterating such a
    // range is still refused there, which is the right answer for 10**42 elements.)
    // `*..1` — endless BELOW, bounded above. Neither the finite arm (which wants
    // both ends in range) nor the endless arm (which keys on the TOP) claimed it,
    // so `.min` answered the raw LLONG_MIN and `.max` a number off by the
    // exclusive adjustment.
    // (A carried Int start — `(-2**63)..5` — is a start: the arm below answers it.)
    const bool carriedLow = inv.t == VT::Range && rangeRunawayZone(inv.rFrom()) && inv.rFrom() < 0 &&
                            rangeEnds(inv) && rangeEnds(inv)->from.t == VT::Int;
    if (inv.t == VT::Range && inv.rFrom() <= -9000000000000000000LL && !carriedLow &&
        inv.rTo() < 9000000000000000000LL) {
        if (m == "min")          return Value::number(-INFINITY);
        if (m == "max")          return rangeEnds(inv) && (rangeEnds(inv)->to.t == VT::Int || rangeEnds(inv)->to.t == VT::Rat ||
                                                   rangeEnds(inv)->to.t == VT::Num) ? rangeEnds(inv)->to   // (`*..-10**20`, `*..2.5`)
                                                                                 : Value::integer(inv.rTo());
        if (m == "excludes-min") return Value::boolean(inv.rExFrom());
        if (m == "excludes-max") return Value::boolean(inv.rExTo());
        if (m == "infinite" || m == "is-lazy") return Value::boolean(true);
        if (m == "bounds") { Value o = Value::array({Value::number(-INFINITY), Value::integer(inv.rTo())});
                             o.isList = true; return o; }
        if (m == "elems")
            return ioFailure("X::Cannot::Lazy", {{"action", Value::str(".elems")}},
                             "Cannot .elems a lazy list");
        if (m == "list" || m == "List" || m == "Seq" || m == "eager" ||
            m == "Array" || m == "reverse" || m == "sort" || m == "join" || m == "iterator")
            throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot ." + std::string(m) + " a lazy list"};
    }
    if (inv.t == VT::Range && (inv.rTo() >= 9000000000000000000LL || carriedLow)) {
        if (const RangeEnds* bre = rangeEnds(inv)) {
            if (bre->to.t == VT::Int) {
                if (m == "min" && carriedLow) return bre->from;
                if (m == "max") return bre->to;
                if (m == "is-int") return Value::boolean(bre->from.t == VT::Int);
                if (m == "infinite") return Value::boolean(false);   // 1..2**70 only LOOKS endless
                // `int64.Range` and `int.Range` END on the int64 limits, which
                // are also the endless sentinel — so the integer bounds have to
                // come from the carried endpoints or the range looks unbounded
                // and int-bounds fails (S02-types/int-uint.t reads exactly this).
                if (m == "int-bounds" && bre->from.t == VT::Int) {
                    Value o = Value::array({
                        inv.rExFrom() ? applyArith("+", bre->from, Value::integer(1)) : bre->from,
                        inv.rExTo()   ? applyArith("-", bre->to,   Value::integer(1)) : bre->to});
                    o.isList = true; return o;
                }
                if (m == "bounds") { Value o = Value::array({bre->from, bre->to}); o.isList = true; return o; }
                if (m == "elems" || m == "Numeric" || m == "Int")
                    return applyArith("+", applyArith("-", bre->to, bre->from),
                                      Value::integer(1 - (inv.rExFrom() ? 1 : 0) - (inv.rExTo() ? 1 : 0)));
            }
        }
    }
    // `is-int` on a range with no finite end. Its top (or bottom) is `*`, `Inf`
    // or NaN, none of which is an Int object, so the answer is always False —
    // but only the finite arm above defined the method at all, so every such
    // range answered X::Method::NotFound and took the whole expression with it.
    // (The bigint arm just above claims the ranges that only look endless.)
    if (inv.t == VT::Range && m == "is-int" &&
        (inv.rTo() >= 9000000000000000000LL || inv.rFrom() <= -9000000000000000000LL))
        return Value::boolean(false);
    // …and `int-bounds` on one has no answer: there is no last integer. Only
    // the finite arm defined it, so an infinite range answered
    // X::Method::NotFound where Rakudo hands back a Failure.
    if (inv.t == VT::Range && m == "int-bounds" &&
        (inv.rTo() >= 9000000000000000000LL || inv.rFrom() <= -9000000000000000000LL))
        return ioFailure("X::AdHoc", {}, "Cannot determine integer bounds");
    // An endless range whose LOW end is FRACTIONAL steps by one FROM that
    // fraction — `(1.5..*)` is 1.5, 2.5, 3.5 — where the integer arm below
    // walks the whole numbers around it. Same shape as the string arm that
    // follows, and for the same reason: the integer fields cannot say what the
    // first element is. (S07-iterators/range-iterator.t pulls fourteen of
    // these.)
    if (inv.t == VT::Range && inv.rTo() >= 9000000000000000000LL && inv.rNum() &&
        rangeEnds(inv)) {
        Value first = rangeEnds(inv)->from;
        if (inv.rExFrom()) first = applyArith("+", first, Value::integer(1));
        auto take = [&](long long k) {
            Value o = Value::array(); o.isList = true;
            Value cur = first;
            for (long long i = 0; i < k; i++) { o.arr()->push_back(cur); cur = applyArith("+", cur, Value::integer(1)); }
            return o;
        };
        if (m == "is-lazy" || m == "infinite") return Value::boolean(true);
        if (m == "min")  return rangeEnds(inv)->from;   // (the end as given, as .min is for every range: `2.5^..*` is 2.5)
        if (m == "max")  return Value::number(INFINITY);
        if (m == "head" && args.empty()) return first;
        if (m == "head") return take(std::max(0LL, args[0].toInt()));
        if (m == "AT-POS" && !args.empty()) {
            long long i = args[0].toInt();
            if (i < 0) return Value::any();
            return applyArith("+", first, Value::integer(i));
        }
        if (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "lazy" || m == "flat")
            return take(10000);          // the same bounded prefix the Int arm hands out
    }
    // An endless range whose LOW end is a STRING climbs by `succ`, not by
    // codepoint: `('a'..*)[^5]` is a, b, c, d, e. Reading the integer field gave
    // the codepoints 97..101 instead.
    if (inv.t == VT::Range && inv.rTo() >= 9000000000000000000LL && rangeEnds(inv) &&
        rangeEnds(inv)->from.t == VT::Str) {
        std::string first = rangeEnds(inv)->from.s.copyText();
        if (inv.rExFrom()) first = strSucc(first);
        auto take = [&](long long n) {
            Value o = Value::array(); o.isList = true;
            std::string cur = first;
            for (long long i = 0; i < n; i++) { o.arr()->push_back(Value::str(cur)); cur = strSucc(cur); }
            return o;
        };
        if (m == "is-lazy" || m == "infinite") return Value::boolean(true);
        if (m == "min")  return Value::str(rangeEnds(inv)->from.s);
        if (m == "max")  return Value::number(INFINITY);
        if (m == "head" && args.empty()) return Value::str(first);
        if (m == "head") return take(std::max(0LL, args[0].toInt()));
        if (m == "AT-POS" && !args.empty()) {
            long long i = args[0].toInt();
            if (i < 0) return Value::any();
            std::string cur = first;
            for (long long k = 0; k < i; k++) cur = strSucc(cur);
            return Value::str(cur);
        }
        if (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "lazy" || m == "flat")
            return take(10000);          // the same bounded prefix the Int arm hands out
    }
    if (inv.t == VT::Range && inv.rTo() >= 9000000000000000000LL) {
        long long lo = inv.rFrom() + (inv.rExFrom() ? 1 : 0);
        if (m == "is-lazy" || m == "infinite") return Value::boolean(true);
        if (m == "head" && args.empty()) return Value::integer(lo); // scalar first element
        if (m == "head") { long long n = std::max(0LL, args[0].toInt());
            Value o = Value::array(); o.isList = true; for (long long i = 0; i < n; i++) o.arr()->push_back(Value::integer(lo + i)); return o; }
        // a skip is a Seq, as Rakudo's is: a Range here said `.^name` Range and
        // gisted `2..Inf` where Rakudo says `(...)`
        if (m == "skip") {
            long long n = args.empty() ? 1 : std::max(0LL, args[0].toInt());
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            auto st = std::make_shared<LazySeqState>(); st->infinite = true;
            auto next = std::make_shared<long long>(lo + n);
            st->appendNext = [next](ValueList& cache) -> bool { cache.push_back(Value::integer((*next)++)); return true; };
            out.extM() = st;
            return out;
        }
        // `.elems` on an ENDLESS range is X::Cannot::Lazy, not Inf — and it is a
        // SOFT failure, so `throws-like $range.elems, …` still gets to see it
        // rather than being blown up while its arguments are built.
        if (m == "elems")
            return ioFailure("X::Cannot::Lazy", {{"action", Value::str(".elems")}},
                             "Cannot .elems a lazy list");
        if (m == "min") return inv.rFrom() <= -9000000000000000000LL
            ? Value::number(-INFINITY) : Value::integer(inv.rFrom());
        if (m == "max") return Value::number(INFINITY);                 // `1..*` .max is Inf, not an error
        if (m == "excludes-min") return Value::boolean(inv.rExFrom());
        if (m == "excludes-max") return Value::boolean(inv.rExTo());
        if (m == "bounds") { Value o = Value::array({Value::integer(inv.rFrom()), Value::number(INFINITY)}); o.isList = true; return o; }
        // …and to every method that makes a view of a list it is the endless
        // list of its elements, read as that view is read (a method with no
        // such arm saw `flatten()`'s first 10,000: `(1..*).toggle(* < 20000)`)
        if (m == "list" || m == "List" || m == "Seq" || m == "cache" || m == "lazy" || m == "flat") return makeInfArray(lo);
        if (makesView(m.s, args) || m == "map" || m == "grep" || m == "first") return methodCall(makeInfArray(lo), m, args, rwArgs);
        if (m == "AT-POS" && !args.empty()) return Value::integer(lo + args[0].toInt()); // infRange[i]
        // (`Str` and `gist` are NOT here: an endless range renders as its endpoint
        // form — 1..* and 1..Inf — instead of dying, the same as Rakudo.)
        // `.Array` is the same lazy integers, typed Array (`(1..*).Array.is-lazy`)
        if (m == "Array") { Value a = makeInfArray(lo); a.isList = false; return a; }
        // (…but `.join` answers the lazy marker, as for any lazy list: `...`)
        if (m == "join") return Value::str("...");
        if (m == "tail" || m == "pop" || m == "reverse" || m == "sort" || m == "eager")
            throwTyped("X::Cannot::Lazy", {{"action", m.s}}, "Cannot " + m + " an infinite range");
    }
    // `.hyper` / `.race` — the parallel iteration wrappers, run SERIALLY: the
    // stand-in is the same flat list a Seq would give (ordered, which race
    // permits and hyper requires), so downstream .map/.grep/.sum proceed as
    // usual; the :degree/:batch tuning nameds arrive as ignored extras.
    // `.serial` unwraps a HyperSeq — on the plain-list stand-in it is the
    // identity. (Ecosystem and JSON::Fast::Hyper want exactly this surface.)
    // `Iterable.hyper.configuration` — the TYPE OBJECT answers the parallel
    // defaults, which is how a module reads them before hyperizing anything
    // (hyperize's INIT, and Ecosystem/JSON::Fast::Hyper behind it). Serial here,
    // so the numbers are Rakudo's documented defaults rather than a live pool's.
    if ((m == "hyper" || m == "race") && inv.t == VT::Type &&
        (inv.s == "Iterable" || inv.s == "Any" || inv.s == "List" ||
         inv.s == "Array" || inv.s == "Seq" || inv.s == "HyperSeq")) {
        unsigned hc = std::thread::hardware_concurrency();
        Value cfg = Value::makeHash();
        (*cfg.hash())["batch"]  = Value::integer(64);
        (*cfg.hash())["degree"] = Value::integer(hc > 1 ? (long long)hc - 1 : 1);
        cfg.hashKind = "HyperConfiguration";
        Value o = Value::makeHash();
        (*o.hash())["configuration"] = cfg;
        o.hashKind = "HyperSeq";
        return o;
    }
    if (inv.t == VT::Hash && inv.hash() &&
        (inv.hashKind == "HyperSeq" || inv.hashKind == "HyperConfiguration") &&
        (m == "configuration" || m == "batch" || m == "degree")) {
        std::string key = m == "configuration" ? std::string("configuration") : std::string(m);
        auto it = inv.hash()->find(key);
        if (it != inv.hash()->end()) return it->second;
        auto c = inv.hash()->find("configuration");
        if (c != inv.hash()->end() && c->second.hash()) {
            auto k = c->second.hash()->find(key);
            if (k != c->second.hash()->end()) return k->second;
        }
    }
    // `.hyper` here is the identity on a plain list, so `.configuration` has to
    // answer on one too — that is what a hyperized sequence is asked for.
    if (m == "configuration" && (inv.t == VT::Array || inv.t == VT::Range)) {
        unsigned hc = std::thread::hardware_concurrency();
        long long batch = 64, degree = hc > 1 ? (long long)hc - 1 : 1;
        if (inv.t == VT::Array) { // what `.hyper(:batch, :degree)` asked for
            const auto asked = hyperCfgOf(inv);
            if (asked.first >= 0)  batch  = asked.first;
            if (asked.second >= 0) degree = asked.second;
        }
        Value cfg = Value::makeHash();
        (*cfg.hash())["batch"]  = Value::integer(batch);
        (*cfg.hash())["degree"] = Value::integer(degree);
        cfg.hashKind = "HyperConfiguration";
        return cfg;
    }
    if ((m == "hyper" || m == "race" || m == "serial") &&
        (inv.t == VT::Array || inv.t == VT::Range || (inv.t == VT::Hash && inv.hash()))) {
        // a batch or degree below 1 is refused before anything runs
        if (m != "serial")
            for (auto& a : args)
                if (a.t == VT::Pair && a.pairVal() && (a.s == "batch" || a.s == "degree") &&
                    a.pairVal()->isNumeric() && a.pairVal()->toInt() <= 0)
                    throwTypedV("X::Invalid::Value",
                                {{"method", Value::str(std::string(m))}, {"name", Value::str(a.s)},
                                 {"value", *a.pairVal()}},
                                "Invalid value '" + a.pairVal()->toStr() + "' for :" + a.s +
                                    " on method " + std::string(m));
        // what `.hyper`/`.race` answer IS a HyperSeq/RaceSeq: a list whose
        // `.map` and `.grep` run over worker threads (hyperSeqCall)
        const char* seqKind = m == "hyper" ? "HyperSeq" : m == "race" ? "RaceSeq" : "";
        // `.hyper(:batch(42), :degree(16))` — what it was ASKED is what the
        // workers use and what `.configuration` answers (hyperize reads it
        // straight back: `@a.&hyperize(42).configuration.batch`). The answer
        // carries it (hyperCfgSet).
        long long batch = -1, degree = -1;
        if (m != "serial")
            for (auto& a : args)
                if (a.t == VT::Pair && a.pairVal()) {
                    if (a.s == "batch") batch = a.pairVal()->toInt();
                    else if (a.s == "degree") degree = a.pairVal()->toInt();
                }
        const bool asked = batch >= 0 || degree >= 0;
        if (inv.t == VT::Range) {
            Value r = inv; Value l = methodCall(r, "list", {}, nullptr);
            if (*seqKind && l.t == VT::Array) l.s = seqKind;
            if (asked) hyperCfgSet(l, {batch, degree});
            return l;
        }
        if (inv.t == VT::Hash) {
            Value o = Value::array(); o.isList = true;
            for (auto& kv : *inv.hash()) o.arr()->push_back(hashEntryPair(inv, kv.first, kv.second));
            if (*seqKind) o.s = seqKind;
            if (asked) hyperCfgSet(o, {batch, degree});
            return o;
        }
        // An Array's HyperSeq SHARES its storage — a write to `$_` in its
        // `.map` reaches the array. A sequence asked again keeps the settings it has
        const bool again = inv.s == "HyperSeq" || inv.s == "RaceSeq";
        Value o = inv; o.isList = true; o.itemized = false;
        if (*seqKind) o.s = seqKind;
        else if (o.s == "HyperSeq" || o.s == "RaceSeq") o.s = "Seq";   // `.serial`
        if (m != "serial" && !again) hyperCfgSet(o, {batch, degree});
        return o;
    }
    // `.all`/`.any`/`.one`/`.none` on a single (non-container) value → a one-element
    // junction (Rakudo: `5.all` === `all(5)`); containers are handled just below.
    if ((m == "all" || m == "any" || m == "none" || m == "one") &&
        inv.t != VT::Array && inv.t != VT::Range && inv.t != VT::Hash) {
        Value j = Value::array(); j.setEnumName(m);
        j.setArr(makePayload<ValueList>(ValueList{inv}));
        return j;
    }
    // Answers that need only the SIZE (or one element) of an Array, taken BEFORE the
    // copy below. `toList` returns by value and for an Array that is the whole
    // vector, so the generic segment copied every element — allocating and
    // destroying 40,000 Values to answer `.elems` — before it had even looked at
    // which method was called. That made `@a.elems` and `@a[$i]` inside a loop
    // quadratic in the array's length. Deliberately narrow: the copy also serves as
    // a snapshot for the arms that mutate the invocant (`reverse` sorts `items` in
    // place, `push`/`splice` write through `inv.arr`), so only arms that just READ
    // may be hoisted past it.
    if (inv.t == VT::Array && inv.arr()) {
        const ValueList& live = *inv.arr();
        if (m == "elems") return Value::integer((long long)live.size());
        if (m == "end")   return Value::integer((long long)live.size() - 1);
        // (AT-POS/EXISTS-POS answered in methodCallPart3 before this runs)
    }
    if (inv.t == VT::Array || inv.t == VT::Range)
        if (Value w; readWhereItIs(*this, inv, m, args, w)) return w;
    // A MATCH is Positional over its captures, so the list methods work on it:
    // `$0.flatmap({…})` / `$m.map(…)` (URI::Escape unescapes that way). Route it
    // through the list arms as its capture list rather than duplicating them.
    if (inv.t == VT::Match) {
        static const std::set<std::string> listy = {
            "map", "flatmap", "grep", "first", "reduce", "sort", "reverse",
            "flat", // Email::Valid asks a Match for `.flat` before it walks the captures
            "join", "kv", "pairs", "antipairs", "head", "tail", "skip", "rotor",
            "classify", "categorize", "unique", "squish", "sum", "min", "max",
            "combinations", "permutations", "batch", "produce", "tree"};
        if (listy.count(m.s)) {
            Value l = Value::array(); l.isList = true;
            if (inv.arr()) *l.arr() = *inv.arr();
            return methodCall(l, m, std::move(args), rwArgs);
        }
    }
    // A map or grep with one argument reads a plain Array's own elements where
    // they are, with no snapshot of them (ChainStep, live), and counts an Int
    // Range out (lazyChainSource): the block runs as the result is read.
    if ((m == "map" || m == "grep") && args.size() == 1 && !inv.ext() && args[0].t != VT::Pair && args[0].t != VT::Bool) {
        const bool isMap = m == "map";
        if (ChainStep::ownElements(inv) && (args[0].t == VT::Code || !isMap)) {
            if (inv.arr()->empty()) { Value none = Value::array(); none.isList = true; none.s = "Seq"; return none; }
            auto step = std::make_shared<ChainStep>();
            step->I = this; step->inv = inv; step->fn = args[0]; step->live = true;
            step->elemItems = !inv.isList && inv.hashKind.empty() && inv.enumName().empty();
            if (isMap) {
                step->mapSetup(*this, true); step->reads();
                return ChainStep::seqOver([step](ValueList& o) { return step->mapStep(o) || step->ended(); });
            }
            step->grepSetup(*this, true, 'v');
            return ChainStep::grepOver(step);
        }
        if (inv.t == VT::Range)
            if (Value lz = lazyChainSource(inv, m, args); lz.ext()) return isMap ? lazyMapOver(lz, args[0]) : lazyGrepOver(lz, args[0]);
    }
    if (inv.t == VT::Array || inv.t == VT::Range || inv.t == VT::Hash) {
        // The snapshot below serves the arms that READ the whole list. The
        // through-the-handle mutators never touch it — their arms operate on
        // inv.arr alone — yet they paid the O(n) copy per call, which turned
        // every accumulate loop quadratic: `@a.push($x)` 48k times in cognates'
        // build-db was ~1.15 billion Value copies, the bulk of its 197 s.
        // (The Hash `.push` arm has its own gate; lazy arrays are excluded —
        // their arms materialize through the snapshot machinery.)
        auto throughHandle = [&]() {
            return m == "push" || m == "append" || m == "unshift" ||
                   m == "prepend" || m == "pop" || m == "shift" || m == "splice";
        };
        // `.sum`, `.min` and `.max` of a plain array of Ints (or `.sum` of Nums)
        // read the elements where they are: the snapshot below copied every
        // element to fold it once. Only when no element could run user code —
        // an object, a hole, an allomorph or a mixin takes the general arms.
        if (inv.t == VT::Array && inv.arr() && (!inv.ext() || lazyReadOut(inv)) && args.empty() &&
            (m == "sum" || m == "min" || m == "max")) {
            if (auto r = borrowedNumericFold(*inv.arr(), m == "sum" ? 's' : m == "min" ? '<' : '>'))
                return r;
        }
        ValueList items;
        // Hash push/append also skip the snapshot: their arm reads only args and
        // inv.hash, and the per-call pair materialization made `%h.push` in an
        // accumulate loop quadratic (same disease the Array gate cured).
        bool hashPush = inv.t == VT::Hash && inv.hash() && (m == "push" || m == "append");
        // The key/value walkers likewise read *inv.hash directly and never look
        // at `items` — for them the snapshot materialized a Pair per entry only
        // to be discarded, the dominant cost of `%h.values` on a large hash.
        bool hashDirect = inv.t == VT::Hash && inv.hash() &&
            (m == "values" || m == "keys" || m == "kv" || m == "pairs" || m == "antipairs");
        if (!(inv.t == VT::Array && inv.arr() && !inv.ext() && throughHandle()) && !hashPush && !hashDirect)
            items = toList(inv);
        // A bound element of a list (`(@a[0], "x")` with `@a[0] := $s`) is a
        // Proxy, so a block's `$_` writes through it; a method that only
        // compares the values reads them (it compared the Proxy: always first)
        if ((m == "sort" || m == "min" || m == "max" || m == "minmax") && !items.empty())
            for (auto& v : items)
                if (v.t == VT::Hash && v.hashKind == proxyKind()) v = deproxy(v);
        // Each element of an ARRAY lives in a Scalar container, so a method that
        // hands the elements to a block, or hands them back, hands out ITEMS:
        // `@rows.map({ my @r = $_ })` takes each row whole, and `@rows.grep(…)`
        // and `.head` answer `$[1, 2]`. A List's elements are bare, and `.List`
        // is the one view of an Array that drops the containers (Rakudo).
        const bool elemItems = inv.t == VT::Array && !inv.isList && inv.hashKind.empty() && inv.enumName().empty();
        if (elemItems && !items.empty() &&
            (m == "map" || m == "flatmap" || m == "grep" || m == "first" || m == "sort" ||
             m == "classify" || m == "categorize" || m == "min" || m == "max" || m == "minmax" ||
             m == "unique" || m == "squish" || m == "head" || m == "tail" || m == "skip" ||
             m == "reverse" || m == "Seq" || m == "list" || m == "cache" || m == "eager" ||
             m == "Slip" || m == "values" || m == "rotor" || m == "batch" || m == "toggle"))
            for (auto& e : items) itemizeScalar(e);
        if (m == "map" || m == "grep" || m == "first") nativeElemsTag(inv, items);   // a native array's are natives to them
        // `.map` / `.grep` on what `.hyper` / `.race` answered run over worker
        // threads (hyperSeqCall). One that has to stay serial takes the
        // ordinary arm, and still answers a HyperSeq / RaceSeq.
        if (inv.t == VT::Array && (m == "map" || m == "grep") &&
            (inv.s == "HyperSeq" || inv.s == "RaceSeq")) {
            Value po;
            // (an ENDLESS one runs serially, lazily, and answers its kind too)
            if (!inv.ext() && hyperSeqCall(inv, m, args, items, po)) return po;
            Value plain = inv; plain.s = std::string();
            Value r = methodCall(plain, m, std::move(args), rwArgs);
            // (a lazy answer too: `(1..Inf).hyper.map(…)` is a HyperSeq)
            if (r.t == VT::Array) {
                r.s = inv.s;
                const auto cfg = hyperCfgOf(inv);
                if (cfg.first >= 0 || cfg.second >= 0) hyperCfgSet(r, cfg);
            }
            return r;
        }
        // .collate — UCA-ordered sort (the coll infix already implements DUCET;
        // this just wires the method Rakudo exposes on lists)
        if (m == "collate") {
            ValueList sorted = items;
            std::stable_sort(sorted.begin(), sorted.end(), [&](const Value& a, const Value& b) {
                return applyArith("coll", a, b).i < 0;
            });
            // a Seq, as `.sort` answers — Roast collate.t reads `.raku` of it
            Value outv = Value::array(); outv.isList = true; outv.s = "Seq";
            *outv.arr() = std::move(sorted);
            return outv;
        }
        // junction methods: @a.any / .all / .none / .one — a tagged-Array junction
        if (m == "any" || m == "all" || m == "none" || m == "one") {
            Value j = Value::array(); j.setEnumName(m);
            j.setArr(makePayload<ValueList>(items));
            return j;
        }
        if (m == "Supply") { Value s = Value::makeHash(); s.hashKind = "Supply"; Value v = Value::array(); *v.arr() = items; (*s.hash())["values"] = v; return s; }
        if (m == "chrs") { std::string r; for (auto& x : items) { if (x.t == VT::Nil) warnUninit("Use of Nil in numeric context"); r += chrsCp(x); } return Value::str(nfcNormalize(std::move(r))); } // list of codepoints -> Str (NFC)
        if (m == "of") return Value::typeObj("Mu"); // element type of an untyped Array/List
        // the positional protocol, spelled out — a Range answers these as the
        // list it stands for, and an Array/List does too
        if (m == "AT-POS" && !args.empty()) {
            long long i = args[0].toInt(), n = (long long)items.size();
            if (i < 0) i += n;
            if (i >= 0 && i < n) return items[(size_t)i];
            // past the end: an Array's element default, but a List (or the
            // Range or Seq it stands for) has none — `(1, 2, 3).AT-POS(5)` is Nil
            return inv.t == VT::Array && !inv.isList ? Value::any() : Value::nil();
        }
        if (m == "EXISTS-POS" && !args.empty()) {
            // a negative position never exists — `.EXISTS-POS(-1)` is False on a
            // List, an Array and a Range alike (`[*-1]` resolves before it asks)
            long long i = args[0].toInt(), n = (long long)items.size();
            return Value::boolean(i >= 0 && i < n);
        }
        // `.slice(@indices)` — the elements at those positions, as a Seq
        if (m == "slice") {
            Value o = Value::array(); o.isList = true; o.s = "Seq";
            long long n = (long long)items.size();
            for (auto& a : args) {
                if (a.t == VT::Pair) continue;
                for (auto& iv : (a.t == VT::Array || a.t == VT::Range) ? toList(a) : ValueList{a}) {
                    long long i = iv.toInt();
                    if (i < 0) i += n;
                    if (i >= 0 && i < n) o.arr()->push_back(items[(size_t)i]);
                }
            }
            return o;
        }
        if (m == "elems") return Value::integer((long long)items.size());
        if (m == "end") return Value::integer((long long)items.size() - 1);
        // `.Array` DECONTAINERIZES. A hash/scalar value sits in a container, so
        // an Array read out of one is itemized; returning it unchanged meant
        // `my @a = $v.Array` bound it as ONE element while `.Array.elems` said 3.
        // `@($v)` was already right, which is what made the two disagree.
        if (m == "Array") {
            if (inv.t != VT::Array) return Value::array(items);
            // `.Array` on a shaped array is its LEAVES as a plain Array — the
            // shape is what it drops (Rakudo: `[1, 2, 3, 4, 5, 6]`).
            if (isMultiDimShaped(inv)) return Value::array(shapedLeaves(inv));
            // Otherwise it is a NEW Array of the same elements, never the
            // invocant itself: Prettier::Table does `@rows.map(*.Array)` and
            // then unshifts a sort key onto each row, which must not grow the
            // table's own rows. Rakudo's copy is plain whatever the source
            // was — `my Int @t; @t.Array.of` is Mu, a 1-dim shape is dropped —
            // and itemized elements stay itemized (`items` keeps the marker).
            // A slot bound to a container (`@a[0] := $x`) copies as what it
            // holds, so the copy does not write through to `$x`.
            decontCopiedElems(items);
            { Value out = Value::array(std::move(items)); nilElemsToDefault(*out.arr(), out); return out; }   // (a Nil is Any in an Array)
        }
        if (m == "values") {
            Value out = Value::array();
            if (inv.t == VT::Hash) { for (auto& kv : *inv.hash()) out.arr()->push_back(kv.second); }
            else out.setArr(makePayload<ValueList>(items));
            out.isList = true;
            endsView(out, inv, items.size(), 0);   // (an Array's `.values` is its elements, as `.Seq`)
            return out;
        }
        // `.pairup` reads the list PAIRWISE — but a Pair element already is one,
        // so it stands alone and does not consume its neighbour.
        if (m == "pairup") {
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            for (size_t i = 0; i < items.size(); i++) {
                if (items[i].t == VT::Pair) { out.arr()->push_back(items[i]); continue; }
                // A non-itemized Map contributes its OWN pairs rather than
                // standing in as one key: `({a => 1}, 2, 3).pairup` is
                // `(:a(1), 2 => 3)`. An itemized `$(…)` stays a key
                // (Nil-Any sheet NA-27).
                if (items[i].t == VT::Hash && items[i].hash() && !items[i].itemized &&
                    items[i].hashKind.empty()) {
                    for (auto& kv : *items[i].hash())
                        out.arr()->push_back(Value::pair(kv.first, kv.second));
                    continue;
                }
                if (i + 1 >= items.size())
                    throw RakuError{Value::typeObj("X::Pairup::OddNumber"),
                                    "Odd number of elements found for .pairup()"};
                Value p = Value::pair(items[i].toStr(), items[i + 1]);
                // a non-Str key keeps its own value (`1 => 2`, not `"1" => 2`)
                if (items[i].t != VT::Str) p.setPairKey(items[i]);
                out.arr()->push_back(std::move(p));
                i++;
            }
            return out;
        }
        if (m == "flat") {
            // deep-flatten NON-itemized sublists ((((0,1),2),3).flat is 0,1,2,3);
            // itemized Arrays ([..] / .item) stay whole elements
            // An element of a LIST flattens if it is a non-itemized Iterable —
            // `(6, @a).flat` and `(6, [7,8]).flat` both spread. An element of an
            // ARRAY does not: array assignment itemises each element, so
            // `[[1,2],[3]].flat` stays two elements. `$@a` / `.item` opt out
            // either way.
            // `:hammer` (6.e) hammers the containers flat: itemisation stops
            // mattering, so `[[1,2],[3]].flat(:hammer)` is (1,2,3) where plain
            // .flat keeps the two itemised Arrays whole.
            // `.flat(2)` opens two levels and keeps what lies deeper whole, with
            // `:hammer` or without; the invocant's own elements are level one.
            const FlatSpec f = flatSpec(args);
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            bool topOfArray = inv.t == VT::Array && !inv.isList;
            for (auto& x : items) flatOneInto(x, topOfArray, f.hammer, *out.arr(), f.levels);
            return out;
        }
        // `.eager` on a concrete Array is the identity — it keeps the same
        // container (and its element type: `my int @a` stays array[int]); only a
        // lazy Seq needs forcing (its elements are already materialised in `items`).
        // A SEQ is the exception: eager answers the List it reified to, not
        // another Seq (sheet LA-10).
        if (m == "eager" && inv.t == VT::Array && !inv.ext() && inv.s != "Seq")
            return inv;
        // an ARRAY is its own .list (`[2, 3].list` is still [2 3])
        // …and its own .cache: `@a.cache === @a`, and `$[1, 2].cache` is the Array
        if ((m == "list" || m == "cache") && inv.t == VT::Array && !inv.isList && inv.s.empty() && !inv.ext() && !inv.b && args.empty()) {
            Value out = inv; out.itemized = false; return out;
        }
        if (m == "list" || m == "cache" || m == "eager" || m == "Seq" || m == "List" || m == "lazy") {
            // (`.List` reads the raw slots: toList filled an `is default` or a
            // typed array's holes with what a read gives, and its List holds Nil)
            Value out = m == "List" && inv.t == VT::Array && !inv.isList && inv.arr() && !inv.ext() &&
                        (inv.elemDefault() || !inv.ofType().empty()) ? Value::list(*inv.arr()) : Value::list(items);
            // an ARRAY's holes become Nil in its List — a deleted or never-written
            // slot, not the `is default` value the Array would read (delete.t)
            // …and its elements come out of their containers: `@a[0] = [1, 2]`
            // itemized that slot, but `@a.List` holds the Array itself, so
            // `cross(|@a.List)` and `@a.List.flat` see its elements, as in Rakudo
            if (m == "List" && inv.t == VT::Array && !inv.isList && out.arr())
                for (auto& e : *out.arr()) {
                    if (e.isHole()) e = Value::nil();
                    e.itemized = false;
                }
            if (m == "Seq") out.s = "Seq"; // `.Seq` really is one — `(1,2).Seq.raku` says so
            // `.eager` answers a LIST — `(1..*).list.head(3).eager` is `(1, 2, 3)`,
            // not a Seq (sheet LA-10). `.cache` keeps the invocant's own type.
            if (m == "lazy") out.b = true; // `.lazy` MARKS it: `.is-lazy` says True after
            // …and the mark survives the list views: `@a.lazy.List.is-lazy` is True
            else if (inv.t == VT::Array && inv.b && m != "eager") out.b = true;
            // an Array's `.Seq` is its elements (`@a.Seq.List` takes writes, as
            // in Rakudo — `@a.List` does not), and a list of an Array's elements
            // stays one through these views
            if (inv.t == VT::Array && inv.arr() && out.arr() && out.arr()->size() == inv.arr()->size() &&
                ((m == "Seq" && !inv.isList) || (inv.isList && inv.elemView())))
                attachElemView(out, inv, orderOf(ElemView::Contig));
            return out;
        }
        if (m == "reverse") {
            std::reverse(items.begin(), items.end());
            // a HOLE in a typed (or defaulted) array reads as what reading it gives
            if (inv.t == VT::Array && (inv.elemDefault() || !inv.ofType().empty()))
                for (auto& e : items)
                    if (e.isHole() || e.t == VT::Nil) e = arrayMissingDefaultPublic(inv);
            Value out = Value::list(items);
            if (inv.t == VT::Array && inv.arr() && inv.arr()->size() == items.size() && !items.empty())
                attachElemView(out, inv, orderOf(ElemView::Reverse, items.size() - 1));
            return out;
        }
        if (m == "rotate") {
            // the rotation count binds an Int; an undefined one is a binding
            // failure, not a rotation of zero
            if (!args.empty() && (args[0].t == VT::Type || args[0].t == VT::Any || args[0].t == VT::Nil))
                throw RakuError{Value::typeObj("X::TypeCheck::Binding::Parameter"),
                    "Type check failed in binding to parameter '$n'; expected Int but got " +
                    args[0].typeName() + " (" + args[0].gist() + ")"};
            long n = args.empty() ? 1 : args[0].toInt(); long sz = (long)items.size();
            if (sz) { n = ((n % sz) + sz) % sz; std::rotate(items.begin(), items.begin() + n, items.end()); }
            Value out = Value::list(items);
            if (inv.t == VT::Array && inv.arr() && (long)inv.arr()->size() == sz && sz > 0)
                attachElemView(out, inv, orderOf(ElemView::Rotate, (size_t)n, (size_t)sz));
            return out; }
        if (m == "permutations") {
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            std::vector<size_t> idx(items.size());
            for (size_t i = 0; i < idx.size(); i++) idx[i] = i;
            // generate in lexicographic order of indices (matches Rakudo's ordering)
            do {
                Value perm = Value::array(); perm.isList = true; // a sublist gists with (…)
                for (size_t i : idx) perm.arr()->push_back(items[i]);
                out.arr()->push_back(perm);
            } while (std::next_permutation(idx.begin(), idx.end()));
            return out;
        }
        if (m == "combinations") {
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            long long lo = 0, hi = (long long)items.size();
            if (!args.empty()) {
                Value k = a0();
                // a Range of SIZES, with both endpoints' exclusivity honoured:
                // `1^..3` is sizes 2 through 3, `0^..0` none at all. The low
                // `^` was ignored, so every such call also produced the sizes
                // below it (roast S32-list/combinations.t).
                if (ratSizeRange(k, items.size(), lo, hi)) {}   // (a non-Int range of sizes, rakudo#1629)
                else if (k.t == VT::Range) { lo = k.rFrom() + (k.rExFrom() ? 1 : 0);
                                             hi = k.rExTo() ? k.rTo() - 1 : k.rTo(); }
                else { lo = hi = k.toInt(); }
            }
            if (hi > (long long)items.size()) hi = (long long)items.size();
            if (lo < 0) lo = 0;   // (there is no size below 0: `-9223372036854775808..1` stepped through every one of them)
            for (long long k = lo; k <= hi; k++) {
                std::vector<bool> mask(items.size(), false);
                for (long long i = 0; i < k; i++) mask[items.size() - 1 - i] = true; // start: choose last k, then permute mask ascending
                std::vector<size_t> sel;
                // enumerate all k-subsets in index-ascending order
                std::vector<long long> c(k);
                for (long long i = 0; i < k; i++) c[i] = i;
                while (k == 0 ? (sel.empty()) : true) {
                    Value combo = Value::array(); combo.isList = true; // each combo is a List
                    for (long long i = 0; i < k; i++) combo.arr()->push_back(items[c[i]]);
                    out.arr()->push_back(combo);
                    if (k == 0) break;
                    long long i = k - 1;
                    while (i >= 0 && c[i] == (long long)items.size() - k + i) i--;
                    if (i < 0) break;
                    c[i]++;
                    for (long long j = i + 1; j < k; j++) c[j] = c[j-1] + 1;
                }
            }
            return out;
        }
        if (m == "join") {
            // the separator is `Str(Cool)`: an undefined one cannot coerce, and
            // stringifying it to "" hid the mistake
            if (!args.empty() && (a0().t == VT::Type || a0().t == VT::Any || a0().t == VT::Nil))
                throw RakuError{Value::typeObj("X::TypeCheck::Binding::Parameter"),
                    "Type check failed in binding to parameter '$separator'; expected Str but got " +
                    a0().typeName() + " (" + a0().gist() + ")"};
            // each element through ITS OWN .Str, so a user `method Str` is honoured —
            // except a Str-ish one, which contributes its VALUE (Str:D candidate)
            const std::string sep = args.empty() ? "" : nfcNormalize(a0().toStr());
            // A HOLE stringifies as what READING it would give: "" for a plain
            // array, the `is default(v)` value where there is one, and the
            // element type's object for a typed array (sheet LA-14).
            const Value* dflt = inv.t == VT::Array && inv.elemDefault()
                                    ? inv.elemDefault().get() : nullptr;
            std::string out;
            for (size_t k = 0; k < items.size(); k++) {   // NFG: composing across the joins
                if (k) nfcAppendPart(out, sep, 1);
                const Value& e = (dflt && items[k].t == VT::Any) ? *dflt : items[k];
                nfcAppendPart(out, strInStrContext(e), e);
            }
            return Value::str(std::move(out));
        }
        if (m == "fmt" && inv.t == VT::Array && inv.b)   // a `.lazy`-marked list
            throwTyped("X::Cannot::Lazy", {{"action", ".fmt"}}, "Cannot .fmt a lazy list");
        if (m == "fmt" && !args.empty() && args[0].t == VT::Hash && args[0].hashKind == "Format") {
            // A Format consumes as many values per application as it has
            // directives: from an associative invocant its key (and value),
            // from a list the next `arity` elements
            const std::string fmt = (*args[0].hash())["fmt"].toStr();
            const long long ar = (*args[0].hash())["arity"].toInt();
            const bool assoc = inv.t == VT::Hash && inv.hash();
            std::string sep = args.size() > 1 ? args[1].toStr() : (assoc ? "\n" : " ");
            std::string out;
            bool first = true;
            auto emit = [&](const ValueList& vs) {
                if (!first) out += sep;
                first = false;
                out += doSprintf(fmt, vs);
            };
            if (assoc) {
                for (auto& kv : *inv.hash()) {
                    const Value key = hashEntryKey(inv, kv.first, kv.second);
                    if (ar >= 2) emit({key, kv.second}); else emit({key});
                }
                return Value::str(out);
            }
            if (ar == 0) {
                if (!items.empty())
                    throwTypedV("X::Str::Sprintf::Directives::Count",
                        {{"args-have", Value::integer(0)}, {"args-used", Value::integer(1)},
                         {"format", Value::str(fmt)}},
                        "Your printf-style directives specify 0 arguments, but 1 argument was supplied to format '" +
                        fmt + "'");
                return Value::str("");
            }
            for (size_t k = 0; k < items.size(); k += (size_t)ar) {
                ValueList vs;
                for (size_t j = k; j < k + (size_t)ar && j < items.size(); j++) vs.push_back(items[j]);
                emit(vs);
            }
            return Value::str(out);
        }
        if (m == "fmt") {
            // An ASSOCIATIVE invocant formats its (key, value) PAIRS: the
            // default format is `%s\t%s`, the default separator a NEWLINE, and
            // a format with a single directive consumes only the KEY (sheet
            // HM-15). A Set/Bag/Mix is one of these, and its value is the
            // weight. The list defaults below — `%s` joined by a space — are a
            // different method on a different type, and a hash borrowing them
            // printed `%h.fmt` as "a b".
            const bool assoc = inv.t == VT::Hash && inv.hash() &&
                (inv.hashKind.empty() || inv.hashKind == "Map" || inv.hashKind == "Stash" ||
                 inv.hashKind.rfind("Set", 0) == 0 || inv.hashKind.rfind("Bag", 0) == 0 ||
                 inv.hashKind.rfind("Mix", 0) == 0);
            std::string fmt = args.empty() ? (assoc ? "%s\t%s" : "%s") : a0().toStr();
            std::string sep = args.size() > 1 ? args[1].toStr() : (assoc ? "\n" : " ");
            std::string out;
            auto countDirectives = [](const std::string& f) {
                size_t n = 0;
                for (size_t i = 0; i + 1 < f.size(); i++)
                    if (f[i] == '%') { if (f[i + 1] == '%') i++; else n++; }
                return n;
            };
            if (assoc) {
                const bool keyOnly = countDirectives(fmt) < 2;
                bool first = true;
                for (auto& kv : *inv.hash()) {
                    if (!first) out += sep;
                    first = false;
                    const Value key = hashEntryKey(inv, kv.first, kv.second);
                    out += keyOnly ? doSprintf(fmt, {key}) : doSprintf(fmt, {key, kv.second});
                }
                return Value::str(out);
            }
            // Each element is formatted ON ITS OWN, so a format wanting two
            // arguments can never be satisfied by a plain element — Rakudo
            // reports the sprintf arity failure as X::AdHoc (sheet LA-12). A
            // Pair (and a Setty/Baggy entry, handled above) supplies two, so
            // the count is only checked where one is supplied.
            {
                size_t directives = 0;
                for (size_t i = 0; i + 1 < fmt.size(); i++)
                    if (fmt[i] == '%') { if (fmt[i + 1] == '%') i++; else directives++; }
                bool allPlain = true;
                for (auto& it : items) if (it.t == VT::Pair) { allPlain = false; break; }
                if (directives > 1 && allPlain && !items.empty())
                    throw RakuError{Value::typeObj("X::AdHoc"),
                        "Your printf-style directives specify " + std::to_string(directives) +
                        " arguments, but 1 argument was supplied to format '" + fmt + "'"};
            }
            for (size_t k = 0; k < items.size(); k++) {
                if (k) out += sep;
                // a Pair element formats as its (key, value) — `@pairs.fmt('%s: %s', ', ')`
                // is how CBOR::Simple prints a map in diagnostic notation
                if (items[k].t == VT::Pair)
                    out += doSprintf(fmt, {Value::str(items[k].s),
                                           items[k].pairVal() ? *items[k].pairVal() : Value::any()});
                // an ITERABLE element is formatted RECURSIVELY with the same
                // format and separator, so a nested list spreads:
                // `(1, (2, 3)).fmt("<%s>", ",")` is "<1>,<2>,<3>" (LA-12)
                else if ((items[k].t == VT::Array && items[k].arr() && !items[k].itemized) ||
                         items[k].t == VT::Range) {
                    ValueList fa{Value::str(fmt), Value::str(sep)};
                    out += methodCall(items[k], "fmt", fa).toStr();
                }
                else out += doSprintf(fmt, {items[k]});
            }
            return Value::str(out);
        }
        if (m == "sum") {
            // Fold through the EXACT tower rather than a double: summing into a
            // double and casting back saturated at int64 (`(2**70, 1).sum` came
            // out as 9223372036854775807) and lost Rat exactness. applyArith also
            // autothreads a junction element, which is what Rakudo does.
            if (items.empty()) return Value::integer(0);
            Value acc = Value::integer(0);
            for (auto& v : items) {
                if (v.t == VT::Any || v.t == VT::Nil) warnUninitNum(v);   // 0, with Rakudo's warning
                // an object adds its .Bridge / .Numeric (CORE's `+`, never a user multi)
                if (v.t == VT::Object)
                    if (Value b; bridgedNumericInfix(*this, "+", acc, v, b)) { acc = b; continue; }
                acc = applyArith("+", acc, v);
            }
            return acc;
        }
        // `.^enum_value_list` — the members themselves, in declaration order —
        // and `.^enum_values`, the same Map `.enums` is
        // (the `^` is already stripped by the time an enum type gets here)
        if ((m == "^enum_value_list" || m == "enum_value_list") && !inv.enumType().empty()) {
            Value o = Value::array(); o.isList = true;
            for (auto& v : items) {
                if (v.t != VT::Pair) continue;
                Value mv;
                if (Value* f = tctx().cur->find(std::string(inv.enumType().c_str()) + "::" + v.s)) mv = *f;
                else if (Value* f2 = tctx().cur->find(v.s.copyText())) mv = *f2;
                else continue;
                o.arr()->push_back(mv);
            }
            return o;
        }
        if (m == "enums" || ((m == "^enum_values" || m == "enum_values") && !inv.enumType().empty())) { // enum type (a pair-list) -> Map of name => value
            Value h = Value::makeHash();
            if (m == "enums") h.hashKind = "Map";   // (`.^enum_values` is a Hash in Rakudo)
            for (auto& v : items) if (v.t == VT::Pair) (*h.hash())[v.s] = v.pairVal() ? *v.pairVal() : Value::any();
            return h;
        }
        if (m == "shape") { // a declared shape (my @a[2;3]) reports its dims; else (*,)
            Value o = Value::array(); o.isList = true;
            if (inv.shape() && !inv.shape()->empty())
                for (long long d : *inv.shape()) o.arr()->push_back(Value::integer(d));
            else o.arr()->push_back(Value::whatever());
            return o;
        }
        if (m == "hyper" || m == "race") { Value o = Value::array(items); o.isList = true; return o; } // parallel -> sequential
        if (m == "is-lazy") return Value::boolean(inv.t == VT::Array && inv.b); // materialised list is not lazy (unless `lazy`-marked)
        // A RIGHT-associative operator folds from the right: `.reduce(&[**])` is
        // 2**(3**4), not (2**3)**4. `&[OP]` callables carry their name, which is
        // the only place the associativity is recorded.
        auto rightAssoc = [this](const Value& f) { return foldsFromRight(f); };
        if (m == "reduce" && !args.empty() && args[0].t == VT::Code) { // fold with a 2-arg op: (1,2,3).reduce(* + *)
            // over NOTHING an operator answers its identity — `().reduce(&[+])`
            // is 0 — which the [op] metaop already knows how to look up
            if (items.empty()) {
                const std::string& cn = args[0].code() ? args[0].code()->ci().name : std::string();
                if (cn.rfind("infix:<", 0) == 0 && cn.back() == '>') {
                    ValueList none;
                    return applyReduce(cn.substr(7, cn.size() - 8), none);
                }
                // …but a plain BLOCK has no identity to fall back on, so folding
                // nothing with one is an error, not a quiet Any (Nil-Any sheet
                // NA-25).
                throw RakuError{Value::typeObj("X::AdHoc"),
                    "Too few positionals passed; expected 2 arguments but got 0"};
            }
            // A ONE-element list still CALLS the reducer with that single
            // element — an operator answers it, a two-parameter block without a
            // default dies "Too few positionals" (NA-25). Handing the element
            // straight back skipped the call, so the error never happened and a
            // reducer with a side effect never ran.
            if (items.size() == 1) {
                size_t req = 0;
                if (args[0].code()) {
                    if (args[0].code()->ci().params && !args[0].code()->ci().params->empty()) {
                        for (auto& pp : *args[0].code()->ci().params)
                            if (!pp.named && !pp.slurpy && !pp.optional && !pp.defaultVal) req++;
                    } else req = args[0].code()->placeholderPos();
                }
                if (req > 1)
                    throw RakuError{Value::typeObj("X::AdHoc"),
                        "Too few positionals passed; expected " + std::to_string(req) +
                            " arguments but got 1"};
                return callCallable(args[0], ValueList{items[0]});
            }
            // the SHORT-CIRCUIT operators fold the Rakudo way: a Callable item is
            // a thunk, run only when reached (`(True, &falseish).reduce(&infix:<&&>)`)
            if (args[0].code()) {
                const std::string& rn = args[0].code()->ci().name;
                const bool andOp = rn == "infix:<&&>" || rn == "infix:<and>";
                const bool orOp = rn == "infix:<||>" || rn == "infix:<or>";
                if (andOp || orOp) {
                    auto val = [&](const Value& x) -> Value {
                        return x.t == VT::Code ? callCallable(x, ValueList{}) : x;
                    };
                    Value acc = val(items[0]);
                    for (size_t k = 1; k < items.size(); k++) {
                        const bool t = acc.truthy();
                        if (andOp ? !t : t) return acc;
                        acc = val(items[k]);
                    }
                    return acc;
                }
            }
            // …and so does a BUILT-IN chaining comparison, as under `[op]` (rakudo#4128)
            if (std::string cop = builtinChainOp(args[0]); !cop.empty()) return applyReduce(cop, items);
            // an `is assoc<chain>` operator tests each ADJACENT pair, as a chained
            // comparison does: `(5,4,3,2,1).reduce(&infix:<eog>)` is
            // 5 eog 4 && 4 eog 3 && …, False at the first pair that fails
            // (S32-list/reduce.t)
            if (args[0].code() && args[0].code()->ci().assocChain) {
                for (size_t k = 0; k + 1 < items.size(); k++)
                    if (!callCallable(args[0], ValueList{items[k], items[k + 1]}).truthy())
                        return Value::boolean(false);
                return Value::boolean(true);
            }
            // an N-ARY reducer (`{ $^a + $^b * $^c }`) takes N-1 new items per step:
            // ((1 + 2*3) + 4*5) + … — and from the right when it is assoc<right>
            {
                size_t arity = 0;
                if (args[0].code()) {
                    if (args[0].code()->ci().params && !args[0].code()->ci().params->empty()) {
                        for (auto& pp : *args[0].code()->ci().params)
                            if (!pp.named && !pp.slurpy && !pp.optional && !pp.defaultVal) arity++;
                    } else
                        for (auto& ph : args[0].code()->ci().placeholders)
                            if (!ph.empty() && ph.find(':') == std::string::npos) arity++;
                }
                if (arity > 2 && items.size() >= arity) {
                    const size_t step = arity - 1;
                    if (rightAssoc(args[0])) {
                        size_t k = items.size() - arity;
                        ValueList grp(items.begin() + (long)k, items.end());
                        Value acc = callCallable(args[0], grp);
                        while (k >= step) {
                            k -= step;
                            ValueList g2(items.begin() + (long)k, items.begin() + (long)(k + step));
                            g2.push_back(acc);
                            acc = callCallable(args[0], g2);
                        }
                        return acc;
                    }
                    Value acc = items[0];
                    try {
                        for (size_t k = 1; k + step <= items.size(); k += step) {
                            ValueList grp{acc};
                            for (size_t j = 0; j < step; j++) grp.push_back(items[k + j]);
                            acc = callCallable(args[0], grp);
                        }
                    } catch (LastEx&) {}
                    return acc;
                }
            }
            // `last` in the folding block ENDS THE FOLD and answers the
            // accumulator built so far — it is a loop from the block's point of
            // view, so the control exception must not escape as "last without
            // loop construct".
            if (rightAssoc(args[0])) {
                Value acc = items.back();
                try {
                    for (size_t k = items.size() - 1; k-- > 0; ) acc = callCallable(args[0], {items[k], acc});
                } catch (LastEx&) {}
                return acc;
            }
            // A block whose accumulator is `is raw` folds CONTAINERS: each step
            // hands the next the element its tail subscript names, not a copy,
            // so `(%h, |@path).reduce: -> $h is raw, $k { $h{$k} }` ends on the
            // leaf — and assigning through it vivifies the path (S32-list/reduce.t)
            const Callable* rc = args[0].code();
            const bool rawAcc = rc && rc->ci().isBlock && rc->ci().params && !rc->ci().params->empty() &&
                                ((*rc->ci().params)[0].isRaw || (*rc->ci().params)[0].isRw);
            Value acc = items[0];
            try {
                for (size_t k = 1; k < items.size(); k++) {
                    if (!rawAcc) { acc = callCallable(args[0], {acc, items[k]}); continue; }
                    struct WantG { ExecContext& t; int w; ~WantG() { t.wantTailContainer = w; } }
                        wg{tctx(), tctx().wantTailContainer};
                    tctx().wantTailContainer = (int)tctx().callFrames.size() + 1;
                    acc = callCallable(args[0], {acc, items[k]});
                }
            } catch (LastEx&) {}
            return acc;
        }
        if (m == "produce" && !args.empty() && args[0].t == VT::Code) { // scan: running reductions
            { Value view; if (seqViewMethod(inv, &items, m.s, args, view)) return view; }   // (binary, from the left: read as it is read)
            Value out = Value::array(); out.isList = true; out.s = "Seq"; // .produce is a Seq
            if (items.empty()) return out;
            // an N-ARY producer takes N-1 new items per step, as `.reduce` does
            {
                const size_t arity = reducerArity(args[0]);
                if (arity > 2) {
                    const size_t step = arity - 1;
                    if (rightAssoc(args[0])) {
                        Value acc = items.back(); out.arr()->push_back(acc);
                        size_t k = items.size() - 1;
                        while (k >= step) {
                            k -= step;
                            ValueList g(items.begin() + (long)k, items.begin() + (long)(k + step));
                            g.push_back(acc);
                            acc = callCallable(args[0], g);
                            out.arr()->push_back(acc);
                        }
                        return out;
                    }
                    Value acc = items[0]; out.arr()->push_back(acc);
                    for (size_t k = 1; k + step <= items.size(); k += step) {
                        ValueList g{acc};
                        for (size_t j = 0; j < step; j++) g.push_back(items[k + j]);
                        acc = callCallable(args[0], g);
                        out.arr()->push_back(acc);
                    }
                    return out;
                }
            }
            if (rightAssoc(args[0])) {
                // the running folds of the SUFFIXES, reported left to right
                ValueList acc(items.size());
                acc[items.size() - 1] = items.back();
                for (size_t k = items.size() - 1; k-- > 0; )
                    acc[k] = callCallable(args[0], {items[k], acc[k + 1]});
                for (size_t k = items.size(); k-- > 0; ) out.arr()->push_back(acc[k]);
                return out;
            }
            return out;   // (not reached: the binary producer is the view above)
        }
        // `%h.classify-list($mapper, *@values)` classifies INTO the invocant and
        // answers it. A list-valued key NESTS — `("1a","1b")` files the value
        // under %h<1a><1b> — which is what separates it from plain `.classify`.
        // `.categorize-list` files under EVERY key the mapper yields instead.
        // …but only for an invocant that is NOT a Hash. A Hash (and a Baggy) has
        // a fuller implementation further down — `:as`, `:into`, the mixed-level
        // check, object-hash keys — and this arm, reached first, silently filed
        // the `as => &code` adverb away as one of the VALUES to classify
        // (roast S32-list/classify-list.t and categorize-list.t, every `&as` case).
        if ((m == "classify-list" || m == "categorize-list") && !args.empty() &&
            inv.t != VT::Hash) {
            bool cat = (m == "categorize-list");
            Value self = inv.t == VT::Hash && inv.hash() ? inv : Value::makeHash();
            Value mapper = args[0];
            ValueList vals;
            for (size_t i = 1; i < args.size(); i++)
                for (auto& x : toList(args[i])) vals.push_back(x);
            auto keyFor = [&](const Value& v) -> Value {
                if (mapper.t == VT::Code) return callCallable(mapper, {v});
                if (mapper.t == VT::Hash && mapper.hash()) {
                    auto it = mapper.hash()->find(v.toStr());
                    return it != mapper.hash()->end() ? it->second : Value::any();
                }
                if (mapper.t == VT::Array && mapper.arr()) {
                    long long i = v.toInt();
                    return (i >= 0 && i < (long long)mapper.arr()->size()) ? (*mapper.arr())[i] : Value::any();
                }
                return v;
            };
            // walk/‌create the nested hashes, then append at the leaf
            auto fileUnder = [&](Value& root, const ValueList& path, const Value& v) {
                Value* cur = &root;
                for (size_t d = 0; d + 1 < path.size(); d++) {
                    Value& slot = (*cur->hash())[path[d].toStr()];
                    if (slot.t != VT::Hash || !slot.hash()) slot = Value::makeHash();
                    cur = &slot;
                }
                Value& leaf = (*cur->hash())[path.back().toStr()];
                if (leaf.t != VT::Array || !leaf.arr()) leaf = Value::array();
                leaf.arr()->push_back(v);
            };
            for (auto& v : vals) {
                Value k = keyFor(v);
                if (k.t == VT::Array && k.arr() && !k.arr()->empty()) {
                    if (cat) for (auto& kk : *k.arr()) fileUnder(self, ValueList{kk}, v);
                    else     fileUnder(self, *k.arr(), v);
                }
                else fileUnder(self, ValueList{k}, v);
            }
            return self;
        }
        if (m == "classify" || m == "categorize") { // group elements by a mapper into a Hash of lists
            Value* into = nullptr; Value* asF = nullptr;
            for (auto& x : args) if (x.t == VT::Pair && x.pairVal()) {
                if (x.s == "into")   into = x.pairVal();
                else if (x.s == "as") asF = x.pairVal();  // what gets STORED, vs what is classified BY
            }
            // The classifier is the first POSITIONAL argument — `:as` and
            // `:into` may be written before it (`classify(:as(*  * 2), * % 2)`),
            // and reading args[0] blindly took the adverb for the classifier and
            // keyed by the element itself (Nil-Any sheet NA-33).
            Value mapper; bool haveMapper = false;
            for (auto& x : args)
                if (!(x.t == VT::Pair && (x.s == "into" || x.s == "as"))) {
                    mapper = x; haveMapper = true; break;
                }
            if (!haveMapper)
                throw RakuError{Value::typeObj("X::AdHoc"),
                    "Must specify something to " + (const std::string&)m +
                        " with, a Callable, Hash or List"};
            Value h = Value::makeHash();
            // …and the result is an OBJECT hash (Rakudo's `Hash[Mu,Mu]`), so a
            // key keeps the classifier's own type instead of stringifying.
            h.ofTypeM() = "Mu,Mu,Any";
            h.objKeyed = true;
            // A key that is itself a LIST is a multi-LEVEL path: the element lands
            // in a hash of hashes, one level per key (`classify { [.&odd, .&big] }`
            // is %h<odd><big>), not under the keys joined into one string.
            // Rakudo's classify/categorize answer an OBJECT hash (`Mu %{Mu}`), so a
            // key keeps the classifier's own type: `(61,).classify(*)` has the Int
            // 61 for a key, not "61". Our payload is string-keyed, so the original
            // travels on the stored value's pairKey — the same channel Set/Bag/Mix
            // already use, which .key/.keys/.pairs/hashToPairs/.raku all honour.
            // (Math::NumberTheory reads `$_.key` straight out of a classify and
            // hands it to `power-mod(Int:D …)`, which a Str never bound.)
            // An UNDEFINED key keeps its gist — Nil, (Any), (Int) — instead of
            // collapsing to the empty string. Rakudo shows `Bag(Nil(6))` where
            // rakupp showed `Bag((6))` for lines a classifier could not key
            // (issue #14's file: lines with fewer words than the index).
            auto keyOf = [](const Value& kv) {
                // the OBJECT-HASH index, so a classify's keys line up with a
                // `:{ }` literal's (roast's classify/categorize files compare
                // the two with `is-deeply`) — identity for everything but a
                // plain Str, which indexes by itself
                if (!rtIsDefined(kv)) return kv.gist();
                return objHashIndex(kv);
            };
            auto keyObj = [](const Value& kv) -> std::shared_ptr<Value> {
                return kv.t == VT::Str ? nullptr : std::make_shared<Value>(kv);
            };
            auto add = [&](const ValueList& path, const Value& vIn) {
                // `:as` maps the STORED value; the key still comes from the classifier
                Value v = asF ? callCallable(*asF, {vIn}) : vIn;
                // …and the bucket is an ARRAY, whose elements cannot hold Nil:
                // `Nil.classify({$_})` files `[Any]` under the key Nil (NA-14).
                if (v.t == VT::Nil) v = Value::any();
                Value* level = &h;
                for (size_t d = 0; d + 1 < path.size(); d++) {
                    std::string ks = keyOf(path[d]);
                    auto it = level->hash()->find(ks);
                    if (it == level->hash()->end() || it->second.t != VT::Hash || !it->second.hash()) {
                        Value nested = Value::makeHash();
                        nested.ofTypeM() = "Mu,Mu,Any"; // a nested level is an object hash too
                        nested.objKeyed = true;
                        nested.pairKeyRawM() = keyObj(path[d]);
                        (*level->hash())[ks] = std::move(nested);
                    }
                    level = &(*level->hash())[ks];
                }
                std::string key = keyOf(path.back());
                auto it = level->hash()->find(key);
                if (it == level->hash()->end()) {
                    Value a = Value::array(); a.arr()->push_back(v);
                    a.pairKeyRawM() = keyObj(path.back());
                    (*level->hash())[key] = std::move(a);
                }
                else {
                    if (it->second.t != VT::Array) {
                        Value a = Value::array(); a.arr()->push_back(it->second);
                        a.pairKeyRawM() = it->second.pairKeyShared();
                        it->second = a;
                    }
                    it->second.arr()->push_back(v);
                }
            };
            for (auto& v : items) {
                // the classifier may be a Callable (called), a Hash (indexed by the
                // element), or an Array (indexed by the element as position)
                Value k;
                if (mapper.t == VT::Code) k = deproxy(callCallable(mapper, {v}));
                else if (mapper.t == VT::Hash && mapper.hash()) { auto it = mapper.hash()->find(v.toStr()); k = it != mapper.hash()->end() ? it->second : Value::any(); }
                else if (mapper.t == VT::Array && mapper.arr()) { long long i = v.toInt(); k = (i >= 0 && i < (long long)mapper.arr()->size()) ? (*mapper.arr())[i] : Value::any(); }
                else k = v;
                forceLazy(k);   // a mapper that answers a gather: its categories
                // An UNDEFINED key keeps its gist — Nil, (Any), (Int) — instead of
                // collapsing to the empty string. Rakudo shows `Bag(Nil(6))` where
                // rakupp showed `Bag((6))` for lines a classifier could not key
                // (issue #14's file: lines with fewer words than the index).
                auto pathOf = [&](const Value& kv) {
                    ValueList p;
                    if (kv.t == VT::Array && kv.arr() && !kv.itemized && !kv.arr()->empty() &&
                        !isJunction(kv))   // a Junction is ONE key (classify.t)
                        for (auto& e : *kv.arr()) p.push_back(deproxy(e));
                    else p.push_back(deproxy(kv));
                    return p;
                };
                // categorize's classifier returns a LIST OF categories (each of
                // which may be a multi-level path); classify's returns just one.
                if (m == "categorize" && k.t == VT::Array && k.arr()) { for (auto& kk : *k.arr()) add(pathOf(kk), v); }
                else add(pathOf(k), v);
            }
            if (into) { // :into(%h) — append into an existing hash and return it
                if (into->t != VT::Hash || !into->hash()) *into = Value::makeHash();
                for (auto& kv : *h.hash()) {
                    auto it = into->hash()->find(kv.first);
                    if (it == into->hash()->end()) (*into->hash())[kv.first] = kv.second;
                    else if (it->second.t == VT::Array && kv.second.t == VT::Array)
                        for (auto& e : *kv.second.arr()) it->second.arr()->push_back(e);
                }
                return *into;
            }
            return h;
        }
        if (m == "rotor" || m == "batch") { // chunk into sublists of a fixed size
            // sizes cycle, `size => gap`, :partial — parsing shared with the
            // lazy endless-source arm (parseRotorSpecs above)
            std::vector<RotorSpec> specs;
            bool partial;
            // a LAZY list of sizes (`.rotor(1...*)`) is read as far as any list
            // could need — every size takes at least one element
            ValueList rargs;
            for (auto& ra : args) {
                if (ra.t == VT::Array && ra.ext() && !ra.itemized) {
                    materializeLazy(ra, 100000);
                    Value l = Value::array(*ra.arr()); l.isList = true;
                    rargs.push_back(l);
                }
                else rargs.push_back(ra);
            }
            parseRotorSpecs(rargs, m == "batch", specs, partial);
            Value out = Value::array(); out.isList = true;
            // a gap may move BACK, as long as the whole cycle moves on: `2 => -2, 1`
            // re-reads each window's start. A cycle that never advances is clamped.
            long long cycleStep = 0;
            for (auto& sp : specs) cycleStep += sp.step;
            // a gap reaching back past its own sublist's start is refused up
            // front (`<a b c>.rotor: 1 => -2`, S32-list/rotor.t)
            for (auto& sp : specs)
                if (sp.n < kAll && sp.step < 0 && !items.empty()) {
                    const std::string msg = "Rotorizing gap is out of range. Is: " + std::to_string(sp.step - sp.n) +
                                            ", should be in " + std::to_string(-sp.n) + "..^Inf; Ensure a negative gap is not larger than the length of the sublist";
                    throw RakuError{g_makeTypedEx
                        ? g_makeTypedEx("X::OutOfRange", {{"got", Value::integer(sp.step - sp.n)},
                                                          {"what", Value::str("Rotorizing gap is")}}, msg)
                        : Value::typeObj("X::OutOfRange"), msg};
                }
            for (long long i = 0, k = 0; i < (long long)items.size(); k++) {
                const RotorSpec& sp = specs[k % specs.size()];
                const bool short_ = sp.n < kAll && i + sp.n > (long long)items.size();
                if (short_ && !partial) break;
                Value chunk = Value::array(); chunk.isList = true;
                for (long long j = i; j < i + sp.n && j < (long long)items.size(); j++) chunk.arr()->push_back(items[(size_t)j]);
                out.arr()->push_back(chunk);
                // `:partial` emits THE final partial batch — one, and then the
                // walk is over. With a negative gap the windows overlap, so
                // carrying on produced a tail of ever-shorter leftovers
                // ((1..5).rotor(3 => -2, :partial) ended …(4,5),(5,)).
                if (short_ || sp.n >= kAll) break;
                long long step = cycleStep > 0 ? sp.step : (sp.step < 1 ? 1 : sp.step);
                if (i + step < 0) {
                    const std::string msg = "Rotorizing gap is out of range. Is: " + std::to_string(sp.step - sp.n) +
                                            ", should be in " + std::to_string(-sp.n) + "..^Inf; Ensure a negative gap is not larger than the length of the sublist";
                    throw RakuError{g_makeTypedEx
                        ? g_makeTypedEx("X::OutOfRange", {{"got", Value::integer(sp.step - sp.n)},
                                                          {"what", Value::str("Rotorizing gap is")}}, msg)
                        : Value::typeObj("X::OutOfRange"), msg};
                }
                i += step;
            }
            return out;
        }
        if (m == "snip" && sixE()) { // 6.e: split into sublists — each predicate consumes the
            // leading run it matches; leftovers form the final sublist. The predicate
            // arg is one Callable/type-object, or a list of them.
            ValueList preds;
            for (auto& p : args) {
                if (p.t == VT::Array && p.arr()) for (auto& q : *p.arr()) preds.push_back(q); // a (p1,p2) list of preds
                else preds.push_back(p);
            }
            auto matches = [&](const Value& pred, const Value& el) -> bool {
                if (pred.t == VT::Code) return boolify(callCallable(pred, {el}));
                if (pred.t == VT::Type) return rtTypeMatch(el, pred.s.copyText());
                return deepEq(pred, el);
            };
            Value out = Value::array(); out.isList = true;
            size_t idx = 0;
            for (auto& pred : preds) {
                Value sub = Value::array(); sub.isList = true;
                while (idx < items.size() && matches(pred, items[idx])) sub.arr()->push_back(items[idx++]);
                out.arr()->push_back(sub);
            }
            if (idx < items.size()) {
                Value sub = Value::array(); sub.isList = true;
                while (idx < items.size()) sub.arr()->push_back(items[idx++]);
                out.arr()->push_back(sub);
            }
            return out;
        }
        if (m == "are") { // 6.e: narrowest common type, or `.are(T)` = all-conform check
            if (!args.empty()) {
                // `.are(T)` asks whether every element CONFORMS to T, which is the
                // smartmatch question — the nominal matcher used here knows
                // nothing about a Pair (or a Match, or a junction), so a list of
                // Pairs was reported as not being Pairs at all.
                std::string t = typeOfVal(args[0]);
                // A mismatch is a FAILURE, not a throw: `.are(T)` answers True or
                // hands back a Failure naming the first element that does not
                // conform, so `if @a.are(Int) { }` reads it without a `try`
                // (Nil-Any sheet NA-31). The exception is a plain X::AdHoc —
                // roast S29-any/are.t asserts both the type and the wording, and
                // even carries an `# XXX proper exception?` next to it.
                for (size_t k = 0; k < items.size(); k++)
                    if (!applyArith("~~", items[k], args[0]).truthy()) {
                        Value f = rakuppNewFailure();
                        const std::string msg = "Expected '" + t + "' but got '" +
                                                typeOfVal(items[k]) + "' in element " +
                                                std::to_string(k);
                        (*f.hash())["exception"] = Value::typeObj("X::AdHoc");
                        (*f.hash())["message"]   = Value::str(msg);
                        return f;
                    }
                return Value::boolean(true);
            }
            if (items.empty()) return Value::nil();
            // The narrowest type or ROLE every element matches, found by walking
            // the FIRST element's own linearisation (roles included) and taking
            // the first entry the rest conform to: `(1, 2.5)` is Real, `(1, "a")`
            // is Cool, `("foo", MyStr.new)` is Str (Nil-Any sheet NA-31). Folding
            // pairwise over a table of built-in ancestries could not see a user
            // class's chain at all, so anything home-made collapsed to Any.
            // Membership is decided on the other elements' linearisations too,
            // not by smartmatch: `~~` is deliberately loose in places (a tagged
            // value answers Cool), and that looseness would report Cool for a
            // list of Ints and a Date, where Rakudo says Any.
            std::map<std::string, std::set<std::string>> mroCache;
            auto mroOf = [&](const Value& v) -> const std::set<std::string>& {
                std::string key = typeOfVal(v);
                auto it = mroCache.find(key);
                if (it != mroCache.end()) return it->second;
                ValueList mroArgs{Value::pair("roles", Value::boolean(true))};
                Value mro = methodCall(v, "^mro", mroArgs);
                std::set<std::string> names;
                if (mro.t == VT::Array && mro.arr())
                    for (auto& t : *mro.arr()) names.insert(typeOfVal(t));
                return mroCache.emplace(std::move(key), std::move(names)).first->second;
            };
            ValueList mroArgs0{Value::pair("roles", Value::boolean(true))};
            Value mro0 = methodCall(items[0], "^mro", mroArgs0);
            if (mro0.t == VT::Array && mro0.arr())
                for (auto& cand : *mro0.arr()) {
                    const std::string cn = typeOfVal(cand);
                    bool all = true;
                    for (size_t k = 1; k < items.size() && all; k++)
                        all = mroOf(items[k]).count(cn) > 0;
                    if (all) return cand;
                }
            std::string lub = typeOfVal(items[0]);
            for (size_t k = 1; k < items.size(); k++) lub = lubType(lub, typeOfVal(items[k]));
            return Value::typeObj(lub);
        }
        if (m == "minmax") {
            bool haveBlock = false;
            for (auto& a : args)
                if (a.t == VT::Code || (a.t == VT::Pair && a.s == "by")) haveBlock = true;
            // Range.minmax → the (min max) List; List.minmax → a min..max Range
            // (with a block, a Range orders its ELEMENTS like any list)
            if (inv.t == VT::Range && !haveBlock && inv.ofType() == "Str") {
                Value out = Value::array(); out.isList = true;   // (a string range's ends are strings)
                out.arr()->push_back(methodCall(inv, "min", ValueList{}));
                out.arr()->push_back(methodCall(inv, "max", ValueList{}));
                return out;
            }
            if (inv.t == VT::Range && !haveBlock) {
                Value out = Value::array(); out.isList = true;
                out.arr()->push_back(Value::integer(inv.rFrom() + (inv.rExFrom() ? 1 : 0)));
                out.arr()->push_back(Value::integer(inv.rTo() - (inv.rExTo() ? 1 : 0)));
                return out;
            }
            // an optional &mapper (or `:by(&code)`) decides the ORDER; the
            // endpoints are still the original elements. As for min/max, the block
            // is the first CODE argument — an adverb may precede it.
            Value mapper = Value::nil();
            for (auto& a : args)
                if (a.t == VT::Code) { mapper = a; break; }
            for (auto& a : args)
                if (a.t == VT::Pair && a.s == "by" && a.pairVal()) mapper = *a.pairVal();
            // a TWO-parameter block is a comparator, as for min/max
            bool comparator = false;
            if (mapper.t == VT::Code && mapper.code())
                comparator = byArity(mapper.code()) >= 2;
            auto cmp = [&](const Value& a, const Value& ak, const Value& b, const Value& bk) {
                if (!comparator) return valueCmp(ak, bk);
                long long o = callCallable(mapper, ValueList{a, b}).toInt();
                return o < 0 ? -1 : o > 0 ? 1 : 0;
            };
            Value lo, hi, loK, hiK; bool started = false;
            ValueList each;
            std::vector<char> exOf;   // with a KEY, an endpoint's own exclusion rides along
            bool exLo = false, exHi = false;
            if (inv.t == VT::Range) each = inv.flatten();
            else if (mapper.t == VT::Code && comparator) each = items;
            // a Range stands for its two ends and a nested list for its
            // elements (minmaxOperands); with a KEY the ends keep their exclusions
            else minmaxOperands(items, each, mapper.t == VT::Code ? &exOf : nullptr);
            for (size_t ei = 0; ei < each.size(); ei++) {
                const Value& v = each[ei];
                if (v.t == VT::Nil || v.t == VT::Any || v.t == VT::Type) continue;
                const bool ex = ei < exOf.size() && exOf[ei];
                Value k = v;
                if (mapper.t == VT::Code && !comparator) { ValueList one{v}; k = callCallable(mapper, one); }
                if (!started) { lo = hi = v; loK = hiK = k; exLo = exHi = ex; started = true; continue; }
                // (a new minimum is not asked about the maximum: the block would see it)
                if (cmp(v, k, lo, loK) < 0) { lo = v; loK = k; exLo = ex; }
                else if (cmp(v, k, hi, hiK) > 0) { hi = v; hiK = k; exHi = ex; }
            }
            if (!started) { // no defined elements: Rakudo's empty minmax is Inf..-Inf
                Value rr = Value::range(0, -1, false, false);
                setRangeEnds(rr, Value::number(INFINITY), Value::number(-INFINITY));
                return rr;
            }
            if (lo.t == VT::Int && hi.t == VT::Int)
                return Value::range(lo.toInt(), hi.toInt(), exLo, exHi);
            // two STRING ends make a string Range (`<one two three>.minmax` is
            // "one".."two"), carried as its endpoints
            if (lo.t == VT::Str && hi.t == VT::Str && lo.hashKind.empty() && hi.hashKind.empty()) {
                Value rr = Value::range(u8FirstCp(lo.s), u8FirstCp(hi.s), false, false);
                rr.ofTypeM() = "Str";
                attachRangeEnds(rr, Value::str(lo.s), Value::str(hi.s));
                return rr;
            }
            // Rat and Num extremes make a Range as well, built the way `..` builds
            // it (`(3e0, 1e0).minmax` is 1e0..3e0, so `.bounds` works on it)
            auto real = [](const Value& v) {
                return (v.t == VT::Int || v.t == VT::Rat || v.t == VT::Num) && v.hashKind.empty();
            };
            if (real(lo) && real(hi)) return rtRangeVal(lo, hi, exLo, exHi);
            Value out = Value::array(); out.isList = true; // other endpoints stay a List
            out.arr()->push_back(lo); out.arr()->push_back(hi);
            return out;
        }
        if (m == "min" || m == "max") {
            bool wantMax = (m == "max");
            // Rakudo: the extremum of an empty list is ±Inf (min → Inf, max → -Inf)
            // — but with `:k`/`:v`/`:kv`/`:p` the answer is a LIST of the winning
            // positions, and an empty list has none, so it stays empty. (An
            // author summing `.Bag.max(:v)` over possibly-empty bags got -Inf.)
            if (items.empty()) {
                for (auto& a : args)
                    if (a.t == VT::Pair && a.pairVal() && a.pairVal()->truthy() &&
                        (a.s == "k" || a.s == "v" || a.s == "kv" || a.s == "p")) {
                        Value o = Value::array(); o.isList = true; return o;
                    }
                return Value::number(m == "min" ? INFINITY : -INFINITY);
            }
            // an optional &mapper: compare by mapper($_), returning the original
            // element. `:by(&code)` is the named spelling, for the sub form.
            // The block is the first CODE argument, not the first argument — an
            // adverb may come before it (`.min(:k, { … })`), and looking only at
            // args[0] silently dropped the mapper and compared the raw elements.
            Value mapper = Value::nil();
            for (auto& a : args)
                if (a.t == VT::Code) { mapper = a; break; }
            // `:k`/`:v`/`:kv`/`:p` answer EVERY position attaining the extremum,
            // as indices / values / both interleaved / index => value pairs
            char want = 0;
            for (auto& a : args)
                if (a.t == VT::Pair) {
                    if (a.s == "by" && a.pairVal()) mapper = *a.pairVal();
                    else if (a.pairVal() && a.pairVal()->truthy() &&
                             (a.s == "k" || a.s == "v" || a.s == "kv" || a.s == "p"))
                        want = a.s == "kv" ? 'm' : a.s[0];
                }
            // An ASSOCIATIVE invocant answers those adverbs as a MAPPING, not as a
            // numbered list: `%h.max(:v)` is the largest VALUE and `:k` its key,
            // where a Positional's `:k` is the index. It maxes by value too, so
            // `bag(1,1,2).max(:k)` is (1) — the element that occurs most — even
            // though the bare `.max` still compares whole pairs.
            const bool assocAdv = want && inv.t == VT::Hash;
            // a TWO-parameter block is a COMPARATOR (`.min: { $^a <=> $^b }`),
            // not a key mapper: it orders pairs of elements, as `sort`'s does
            bool comparator = false;
            if (mapper.t == VT::Code && mapper.code())
                comparator = byArity(mapper.code()) >= 2;
            Value best, bestKey; bool started = false;
            std::vector<size_t> at;
            for (size_t i = 0; i < items.size(); i++) {
                const Value& v = items[i];
                // undefined elements (holes in a sparse array, type objects) don't compete
                if (v.t == VT::Nil || v.t == VT::Any || v.t == VT::Type) continue;
                Value key = v;
                if (assocAdv && v.t == VT::Pair && v.pairVal()) key = *v.pairVal();
                if (mapper.t == VT::Code && !comparator) { ValueList one{v}; key = callCallable(mapper, one); }
                if (!started) { best = v; bestKey = key; started = true; at = {i}; continue; }
                int c;
                if (comparator) {
                    Value o = callCallable(mapper, ValueList{v, best});
                    c = (int)o.toInt();   // an Order: Less / Same / More
                    c = c < 0 ? -1 : c > 0 ? 1 : 0;
                }
                else c = valueCmp(key, bestKey); // strict compare keeps the FIRST on ties
                if ((!wantMax && c < 0) || (wantMax && c > 0)) { best = v; bestKey = key; at = {i}; }
                else if (c == 0) at.push_back(i);
            }
            if (!started) { // all undefined — same rule as the empty list above
                if (want) { Value o = Value::array(); o.isList = true; return o; }
                return Value::number(m == "min" ? INFINITY : -INFINITY);
            }
            if (!want) return best;
            Value o = Value::array(); o.isList = true; // Rakudo answers a List here
            for (size_t i : at) {
                if (assocAdv && items[i].t == VT::Pair) {
                    const Value& pv = items[i];
                    Value k = pv.pairKeyV();
                    if (want == 'k' || want == 'm') o.arr()->push_back(k);
                    if (want == 'v' || want == 'm') o.arr()->push_back(pv.pairVal() ? *pv.pairVal() : Value::any());
                    if (want == 'p') o.arr()->push_back(pv);
                    continue;
                }
                if (want == 'k' || want == 'm') o.arr()->push_back(Value::integer((long long)i));
                if (want == 'v' || want == 'm') o.arr()->push_back(items[i]);
                if (want == 'p') {
                    Value pr = Value::pair(std::to_string(i), items[i]);
                    pr.setPairKey(Value::integer((long long)i));
                    o.arr()->push_back(std::move(pr));
                }
            }
            return o;
        }
        // resolve a head/tail count arg: Int, `*` (all), or `*-N` (WhateverCode of the length)
        auto resolveCount = [&](Value a, long long sz) -> long long {
            if (a.t == VT::Whatever) return sz;
            if (a.isNumeric() && std::isinf(a.toNum())) return sz; // head(Inf) / tail(Inf) = all
            // ANY Callable count is an offset from the END, as Rakudo reads it: called
            // with 0, and added to the element count — `*-2` is all but two, and
            // `*.elems - 1` (0.elems - 1, so 0) is all of it (rakudo#2485)
            if (a.t == VT::Code) { ValueList one{Value::integer(0)}; return sz + callCallable(a, one).toInt(); }
            if (a.t == VT::Str) { // a non-numeric string count is an error (.skip("foo"))
                const std::string_view s = a.s; bool num = !s.empty();
                for (char c : s) if (!ascii::isdigit((unsigned char)c) && c != '-' && c != '+' && c != '.' && c != ' ') { num = false; break; }
                if (!num) throw RakuError{Value::typeObj("X::Str::Numeric"), "Cannot convert string to number: '" + std::string(s) + "'"};
            }
            return a.toInt();
        };
        if (m == "head") {
            // NIL when there is nothing to take, for the same reason `.tail`
            // below answers Nil: an empty list has no first element, and Nil
            // (not Any) is Rakudo's word for that (Nil-Any sheet NA-29).
            if (args.empty()) return items.empty() ? Value::nil() : items.front();
            long long n = resolveCount(a0(), (long long)items.size());
            if (n < 0) n = 0;
            Value o = Value::array(); o.isList = true;
            for (long long k = 0; k < n && k < (long long)items.size(); k++) o.arr()->push_back(items[k]);
            endsView(o, inv, items.size(), 0);
            return o;
        }
        if (m == "tail") {
            // NIL, not Any, when there is nothing to take — `.first` already
            // answers Nil and `.tail` did not. The difference is not cosmetic:
            // Nil assigned into a TYPED container resets it to the type object,
            // where Any type-fails, so `has CounterTracker @!ct; @!ct.push:
            // @!ct.tail.clone` works upstream and threw here (RakuDoc::Render's
            // ScopedData opens every scope that way).
            if (args.empty()) return items.empty() ? Value::nil() : items.back();
            long long n = resolveCount(a0(), (long long)items.size());
            if (n < 0) n = 0;
            Value o = Value::array(); o.isList = true;
            long long start = std::max(0LL, (long long)items.size() - n);
            for (long long k = start; k < (long long)items.size(); k++) o.arr()->push_back(items[k]);
            endsView(o, inv, items.size(), (size_t)start);
            return o;
        }
        if (m == "skip") { // drop the first n elements (default 1)
            // 6.e added a LIST form: the counts alternate produce, skip,
            // produce, skip… so .skip(2,3) keeps the first two, drops the next
            // three and then produces everything left. A single Int keeps the
            // 6.c meaning — skip that many — because that candidate is the more
            // specific one and did not move.
            bool manyCounts  = args.size() > 1;
            bool iterableArg = args.size() == 1 &&
                               (args[0].t == VT::Array || args[0].t == VT::Range);
            // Before 6.e there is no candidate taking two counts at all. A single
            // ITERABLE argument is a different matter: it numifies to its length
            // and skips that many, which is what 6.d does with `.skip((2,3))`, so
            // that spelling keeps falling through to the plain path.
            if (manyCounts && !sixE())
                throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                    "Cannot resolve caller skip(" + inv.typeName() + ": Int, Int); "
                    "the list form of skip arrived with 6.e"};
            if (sixE() && (manyCounts || iterableArg)) {
                ValueList counts;
                if (args.size() == 1) counts = toList(args[0]);
                else for (auto& a2 : args) counts.push_back(a2);
                Value o = Value::array(); o.isList = true;
                size_t at = 0;
                bool producing = true;                 // the first count is a PRODUCE
                for (auto& cv : counts) {
                    long long n = std::max(0LL, cv.toInt());
                    for (long long k = 0; k < n && at < items.size(); k++, at++)
                        if (producing) o.arr()->push_back(items[at]);
                    producing = !producing;
                }
                for (; at < items.size(); at++) o.arr()->push_back(items[at]); // the tail is produced
                return o;
            }
            long long n = args.empty() ? 1 : resolveCount(a0(), (long long)items.size());
            if (n < 0) n = 0;
            Value o = Value::array(); o.isList = true;
            for (long long k = n; k < (long long)items.size(); k++) o.arr()->push_back(items[k]);
            endsView(o, inv, items.size(), (size_t)n);
            return o;
        }
        if (m == "first") {
            // :k → index; :v → value (the default); :kv → both; :p → index => value;
            // :end → search backwards for the LAST match
            char want = 0; bool wantEnd = false;
            ValueList firstSel;
            for (auto& a : args) if (a.t == VT::Pair && a.pairVal()) {
                // :!v is an error — "not the value" has nothing to return
                if (a.s == "v" && !a.pairVal()->truthy())
                    throw RakuError{Value::typeObj("X::Adverb"), "Specified a negated :v adverb"};
                if (!a.pairVal()->truthy()) continue;
                if (a.s == "end") wantEnd = true;
                else if (a.s == "k" || a.s == "v" || a.s == "p") { want = a.s[0]; firstSel.push_back(Value::str(a.s)); }
                else if (a.s == "kv") { want = 'm'; firstSel.push_back(Value::str("kv")); }
            }
            // Two shape adverbs at once is X::Adverb — but `.first` hands it back
            // as a FAILURE rather than throwing, so `my $r = @a.first(…, :k, :v)`
            // only detonates when $r is used (Nil-Any sheet NA-22).
            if (firstSel.size() > 1) {
                Value o = Value::array(firstSel); o.isList = true; o.s = "Seq";
                Value f = rakuppNewFailure();
                const std::string msg = "Cannot use both adverbs at the same time";
                Value none = Value::array(); none.isList = true; none.s = "Seq";
                (*f.hash())["exception"] = makeTypedEx(
                    "X::Adverb", {{"what", Value::str("first")}, {"source", Value::str("a List")},
                                  {"nogo", o}, {"unexpected", none}}, msg);
                (*f.hash())["message"] = Value::str(msg);
                return f;
            }
            auto answer = [&](size_t i) -> Value {
                if (want == 'k') return Value::integer((long long)i);
                if (want == 'p') {
                    Value pr = Value::pair(std::to_string(i), items[i]);
                    pr.setPairKey(Value::integer((long long)i));
                    return pr;
                }
                if (want == 'm') { // `.first(:kv)` answers a LIST of two, not a Seq
                    Value o = Value::array(); o.isList = true;
                    o.arr()->push_back(Value::integer((long long)i));
                    o.arr()->push_back(items[i]);
                    return o;
                }
                return items[i];
            };
            Value pred; bool havePred = false;
            for (auto& a : args) if (a.t != VT::Pair) { pred = a; havePred = true; break; }
            // A Bool matcher is a mistake, and `.first` reports it as a FAILURE:
            // `.grep` throws, `.first` hands one back (Nil-Any sheet NA-22).
            if (havePred && pred.t == VT::Bool) {
                const std::string msg =
                    "Cannot use Bool as Matcher with '.first'.  Did you mean to use $_ inside a block?";
                Value f = rakuppNewFailure();
                (*f.hash())["exception"] = Value::typeObj("X::Match::Bool");
                (*f.hash())["message"]   = Value::str(msg);
                return f;
            }
            const size_t hit = firstMatchIndex(*this, inv, items, havePred ? &pred : nullptr, wantEnd);
            // (the hit was read back from the Array after the block ran: an item, as before it)
            if (hit < items.size() && elemItems) itemizeScalar(items[hit]);
            return hit < items.size() ? answer(hit) : Value::nil(); // no match: Nil (like Rakudo)
        }
        // How many to take out of a Set, a Bag or a Mix: all for `*` and Inf, what a
        // block makes of `total`, never less than none, and a NaN is no number.
        auto quantCount = [&](const Value& a, const Value& total) -> long long {
            const bool asked = a.t == VT::Code;
            const Value n = asked ? callCallable(a, ValueList{total}) : a;
            if (n.t == VT::Num && std::isnan(n.n))
                throwTyped("X::Numeric::CannotConvert", {{"target", "Int"}, {"source", "NaN"}}, "Cannot convert NaN to Int");
            if (n.t == VT::Whatever || (n.t == VT::Type && n.s == "Whatever") || (n.t == VT::Num && std::isinf(n.n) && n.n > 0))
                return LLONG_MAX;
            return std::max(0LL, n.toInt());
        };
        if ((m == "pickpairs" || m == "grabpairs") && inv.t == VT::Hash && inv.hash() &&
            (inv.hashKind == "Set" || inv.hashKind == "SetHash" ||
             inv.hashKind == "Bag" || inv.hashKind == "BagHash" ||
             inv.hashKind == "Mix" || inv.hashKind == "MixHash")) {
            // random DISTINCT keys as key => weight Pairs (unweighted among
            // keys); grabpairs also REMOVES them from the (mutable) hash
            if (m == "grabpairs" &&
                (inv.hashKind == "Set" || inv.hashKind == "Bag" || inv.hashKind == "Mix"))
                throw RakuError{Value::typeObj("X::Immutable"),
                    "Cannot call 'grabpairs' on an immutable '" + inv.hashKind + "'"};
            std::vector<std::string> keys;
            for (auto& kv : *inv.hash()) keys.push_back(kv.first);
            const long long n = args.empty() ? 1 : quantCount(args[0], Value::integer((long long)keys.size()));
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            for (long long k = 0; k < n && !keys.empty(); k++) {
                size_t i = (size_t)(randDouble() * keys.size());
                if (i >= keys.size()) i = keys.size() - 1;
                std::string key = keys[i]; keys.erase(keys.begin() + i);
                const Value& w = (*inv.hash())[key];
                out.arr()->push_back(Value::pair(key, w));
                quantPairKey(out.arr()->back(), inv, key, w);   // its key is the element, not "3"
                if (m == "grabpairs") inv.hash()->erase(key);
            }
            if (args.empty()) return out.arr()->empty() ? Value::nil() : (*out.arr())[0];
            return out;
        }
        if (m == "grab" && inv.t == VT::Hash && inv.hash() &&
            (inv.hashKind == "Set" || inv.hashKind == "SetHash" ||
             inv.hashKind == "Bag" || inv.hashKind == "BagHash" ||
             inv.hashKind == "Mix" || inv.hashKind == "MixHash")) {
            // .grab = .pick that CONSUMES: each draw removes one unit of weight
            if (inv.hashKind == "Set" || inv.hashKind == "Bag" || inv.hashKind == "Mix")
                throw RakuError{Value::typeObj("X::Immutable"),
                    "Cannot call 'grab' on an immutable '" + inv.hashKind + "'"};
            if (inv.hashKind == "MixHash")   // a Failure, as Rakudo's (rakudo#2109)
                return armedFailure("X::AdHoc", ".grab is not supported on a MixHash");
            bool one = args.empty();
            const long long want = one ? 1 : quantCount(args[0], quantTotal(inv));   // (`.grab(* / 2)`: of the total)
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            for (long long k = 0; k < want; k++) {
                double total = 0;
                for (auto& kv : *inv.hash())
                    total += inv.hashKind == "SetHash" ? 1.0 : kv.second.toNum();
                if (total <= 0) break;
                double r = randDouble() * total;
                std::string key;
                for (auto& kv : *inv.hash()) {
                    double w = inv.hashKind == "SetHash" ? 1.0 : kv.second.toNum();
                    if (w <= 0) continue;
                    if (r < w) { key = kv.first; break; }
                    r -= w;
                }
                if (key.empty() && !inv.hash()->empty()) key = inv.hash()->begin()->first;
                if (key.empty()) break;
                const auto elem = quantElem(*inv.hash(), key, (*inv.hash())[key]);   // the element behind the key
                out.arr()->push_back(elem ? *elem : Value::str(key));
                if (inv.hashKind == "SetHash") inv.hash()->erase(key);
                else {
                    // exact decrement — a count past long long must not saturate
                    Value c = rtSub((*inv.hash())[key], Value::integer(1));
                    bool pos = c.big() ? c.big()->sign > 0 : c.i > 0;
                    c.pairKeyRawM() = elem;   // (the smaller count still stands for that element)
                    if (!pos) inv.hash()->erase(key); else (*inv.hash())[key] = std::move(c);
                }
            }
            if (one) return out.arr()->empty() ? Value::nil() : (*out.arr())[0];
            return out;
        }
        // `.pick(**)` — every element in a random order, then again, endlessly:
        // a LAZY Seq of successive shuffles (S32-list/pick.t)
        if (m == "pick" && args.size() == 1 && args[0].typeName() == "HyperWhatever" &&
            inv.enumType().empty() && !(inv.t == VT::Hash)) {
            ValueList pool = items;
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            if (pool.empty()) return out;
            auto st = std::make_shared<LazySeqState>();
            st->infinite = true;
            st->appendNext = [pool](ValueList& cache) -> bool {
                ValueList round = pool;
                for (size_t k = round.size(); k > 1; k--) {
                    size_t j = (size_t)(randDouble() * k);
                    if (j >= k) j = k - 1;
                    std::swap(round[k - 1], round[j]);
                }
                for (auto& v : round) cache.push_back(v);
                return true;
            };
            out.extM() = st;
            out.b = true;   // is-lazy
            return out;
        }
        if (m == "pick" || m == "roll") { // random element(s); pick = without replacement
            // an enum type picks from its VALUES (red/green/blue), not its (key=>val) pairs: the members, so a Str-valued one keeps its `.value` (rakudo#2165)
            ValueList enumVals;
            for (auto& pr : items) if (!inv.enumType().empty() && pr.t == VT::Pair) {
                if (Value* f = tctx().cur->find(std::string(inv.enumType().c_str()) + "::" + pr.s)) { enumVals.push_back(*f); continue; }
                Value ev = Value::enumVal(pr.s, pr.pairVal() ? pr.pairVal()->toInt() : 0);
                ev.setEnumType(inv.enumType()); enumVals.push_back(ev);
            }
            // quanthashes pick from their KEYS (Bag/Mix: weighted by count — sampled,
            // never materialized: a bag with a count of 10^9 must not build a pool)
            static const std::set<std::string> setty = {"Set", "SetHash"};
            static const std::set<std::string> baggy = {"Bag", "BagHash", "Mix", "MixHash"};
            if (inv.t == VT::Hash && inv.hash() && (setty.count(inv.hashKind) || baggy.count(inv.hashKind))) {
                if (m == "pick" && inv.hashKind.rfind("Mix", 0) == 0) // Mix has no .pick — weights aren't multiplicities
                    throw RakuError{Value::typeObj("X::AdHoc"),
                        "Cannot .pick from a " + inv.hashKind + "; use .roll instead"};
                if (!args.empty() && args[0].t == VT::Num && std::isnan(args[0].n)) quantCount(args[0], Value::integer(0));
                // element, weight — the ELEMENT, not the map key: a quanthash keys
                // by identity (`Str|a`), so drawing the key would hand back that
                // identity string instead of the value that was put in.
                std::vector<std::pair<Value, double>> pool;
                double total = 0;
                for (auto& kv : *inv.hash()) {
                    double w = setty.count(inv.hashKind) ? 1.0 : kv.second.toNum();
                    if (w > 0) {
                        pool.push_back({hashEntryKey(inv, kv.first, kv.second), w});
                        total += w;
                    }
                }
                auto draw = [&]() -> long long { // weighted index, -1 when exhausted
                    if (total <= 0) return -1;
                    double r = randDouble() * total;
                    for (size_t k = 0; k < pool.size(); k++) {
                        if (r < pool[k].second) return (long long)k;
                        r -= pool[k].second;
                    }
                    for (size_t k = pool.size(); k-- > 0;) if (pool[k].second > 0) return (long long)k;
                    return -1;
                };
                // An empty quanthash still answers with a SEQ, like the
                // non-empty path below — `set().roll(1)` is `().Seq`, which is
                // what S02-types/set.t asserts. It returned a plain Array here,
                // and nothing noticed until `eqv` learned to tell a Seq from an
                // Array: the tests compared equal on elements and so passed for
                // the wrong reason.
                if (pool.empty()) {
                    if (args.empty()) return Value::nil();
                    Value empty = Value::array(); empty.isList = true; empty.s = "Seq";
                    return empty;
                }
                if (args.empty()) { long long k = draw(); return k < 0 ? Value::nil() : pool[k].first; }
                bool all = args[0].t == VT::Whatever ||
                           // the NAME `Whatever` is the TYPE OBJECT, and Rakudo
                           // treats .roll(Whatever) exactly as .roll(*)
                           (args[0].t == VT::Type && args[0].s == "Whatever") ||
                           (args[0].t == VT::Str && (args[0].s == "*" || args[0].s == "Inf")) ||
                           (args[0].isNumeric() && std::isinf(args[0].toNum()));
                if (all && m == "roll") { // roll(*): an INFINITE lazy stream of weighted draws
                    Value out = Value::array(); out.isList = true; out.s = "Seq";
                    auto st = std::make_shared<LazySeqState>();
                    st->infinite = true;
                    auto poolC = pool; double totalC = total;
                    st->appendNext = [poolC, totalC](ValueList& cache) -> bool {
                        double r = randDouble() * totalC;
                        for (auto& pw : poolC) {
                            if (r < pw.second) { cache.push_back(pw.first); return true; }
                            r -= pw.second;
                        }
                        if (!poolC.empty()) { cache.push_back(poolC.back().first); return true; }
                        return false;
                    };
                    out.extM() = st;
                    return out;
                }
                double totalUnits = 0; for (auto& pw : pool) totalUnits += setty.count(inv.hashKind) ? 1 : std::ceil(pw.second);
                // .pick(&calc) applies the Callable to the total weight (`$b.total`)
                const long long n = all ? (long long)totalUnits : quantCount(args[0], quantTotal(inv));
                Value out = Value::array(); out.isList = true; out.s = "Seq";
                if (m == "pick") { // without replacement: consume one unit of weight per draw
                    for (long long i = 0; i < n; i++) {
                        long long k = draw();
                        if (k < 0) break;
                        out.arr()->push_back(pool[k].first);
                        double dec = std::min(1.0, pool[k].second);
                        pool[k].second -= dec; total -= dec;
                    }
                }
                else for (long long i = 0; i < n; i++) {
                    long long k = draw();
                    if (k < 0) break;
                    out.arr()->push_back(pool[k].first);
                }
                return out;
            }
            const ValueList& pool0 = inv.enumType().empty() ? items : enumVals;
            // Nothing to draw from: a bare `.pick`/`.roll` is Nil, and the
            // counted form is the empty LIST (`.roll(n)` a Seq) — not an empty
            // ARRAY, which compared unequal to `()` (Nil-Any sheet NA-43).
            if (pool0.empty()) {
                if (args.empty()) return Value::nil();
                Value o = Value::array(); o.isList = true;
                if (m == "roll") o.s = "Seq";
                return o;
            }
            bool all = !args.empty() && (args[0].t == VT::Whatever ||
                       (args[0].t == VT::Type && args[0].s == "Whatever") || // .pick(Whatever) == .pick(*)
                       (args[0].t == VT::Str && (args[0].s == "*" || args[0].s == "Inf")) ||
                       (args[0].isNumeric() && std::isinf(args[0].toNum())));
            if (args.empty()) return pool0[(size_t)(randDouble() * pool0.size())]; // single element
            if (m == "roll" && all) { // roll(*): an INFINITE lazy stream of random draws
                Value out = Value::array(); out.isList = true; out.s = "Seq";
                auto st = std::make_shared<LazySeqState>();
                st->infinite = true;
                ValueList poolC = pool0;
                st->appendNext = [poolC](ValueList& cache) -> bool {
                    cache.push_back(poolC[(size_t)(randDouble() * poolC.size())]);
                    return true;
                };
                out.extM() = st;
                return out;
            }
            long long n = all ? (long long)pool0.size()
                : args[0].t == VT::Code ? std::max(0LL, callCallable(args[0], ValueList{Value::integer((long long)pool0.size())}).toInt())
                : args[0].toInt();
            if (n < 0 && m == "pick" && inv.t != VT::Range)   // (Rakudo's refusal, of a list: it was an empty Seq, as a small Range's still is)
                throw RakuError{Value::typeObj("X::OutOfRange"),
                                "Coercion to UInt out of range. Is: " + std::to_string(n) + ", should be in 0..^Inf"};
            Value out = Value::array(); out.isList = true; out.s = "Seq"; // .pick(n)/.roll(n) return a Seq
            if (m == "pick") { // without replacement
                ValueList pool = pool0;
                for (long long i = 0; i < n && !pool.empty(); i++) {
                    size_t j = (size_t)(randDouble() * pool.size());
                    out.arr()->push_back(std::move(pool[j]));   // (the last one takes its place: no shifting the rest down)
                    pool[j] = std::move(pool.back()); pool.pop_back();
                }
            } else { // roll: with replacement
                for (long long i = 0; i < n; i++) out.arr()->push_back(pool0[(size_t)(randDouble() * pool0.size())]);
            }
            return out;
        }
        // The Seqs that read their source as they are read themselves (SeqViews.cpp)
        if (m == "unique" || m == "repeated" || m == "toggle" || m == "squish") {
            Value view;
            if (seqViewMethod(inv, &items, m.s, args, view)) return view;
        }
        if (m == "sort") {
            // Deciding the order from a flat array of int64 keys instead of from
            // the Values themselves. Every comparison in the generic path is an
            // out-of-line valueCmp plus two RANDOM probes into an array of
            // Values — sizeof(Value) is ~100 bytes, so 50k elements is a 5 MB
            // working set the sort walks in shuffled order, and the comparator
            // measured 35% of `(1..50_000).map(…).sort` compiled. When every
            // element is a native Int the whole order is decided by one int64
            // apiece: pull those out, sort sixteen-byte (key, index) pairs with
            // an inlined compare, and the probes go away with the call. The
            // index tiebreak is what makes plain sort stable here.
            //
            // Returns false — leaving `order` untouched — for any list this does
            // not describe, including one long enough that an index needs more
            // than 32 bits.
            // (`desc`: largest first — still stable, equal keys keep their order)
            auto sortByNativeInt = [](const ValueList& xs, std::vector<size_t>& order, bool desc = false) {
                if (xs.size() > 0xFFFFFFFFull) return false;
                for (const Value& v : xs)
                    if (!((v.t == VT::Int && !v.big() && !v.isAllomorph()) || v.t == VT::Bool)) return false;
                std::vector<std::pair<long long, uint32_t>> kv(xs.size());
                for (size_t i = 0; i < xs.size(); i++)
                    kv[i] = { xs[i].t == VT::Bool ? (xs[i].b ? 1LL : 0LL) : xs[i].i, (uint32_t)i };
                std::sort(kv.begin(), kv.end(), [desc](const std::pair<long long, uint32_t>& a,
                                                       const std::pair<long long, uint32_t>& b) {
                    if (a.first != b.first) return desc ? a.first > b.first : a.first < b.first;
                    return a.second < b.second;
                });
                for (size_t i = 0; i < kv.size(); i++) order[i] = kv[i].second;
                return true;
            };
            // :k sorts the INDICES of the elements instead of the elements
            bool wantK = false;
            for (auto& av : args)
                if (av.t == VT::Pair && av.namedArg && av.s == "k")
                    wantK = !av.pairVal() || av.pairVal()->truthy();
            std::vector<size_t> order(items.size());
            for (size_t i = 0; i < order.size(); i++) order[i] = i;
            // (an object's `Str` or `Numeric` is the program's code, and is asked
            // what Rakudo asks it, no more)
            auto mergeQuietly = [&order](const ValueList& xs, auto&& wrong) {
                for (const Value& v : xs)
                    if (v.t == VT::Object) return mergeOrder(order, wrong);
                mergeOrderQuiet(order, wrong);
            };
            if (!args.empty() && args[0].t == VT::Code) {
                Value blk = args[0];
                size_t arity = byArity(blk.code());
                // a 0-arity comparator ((1..10).sort(&rand)) has no candidate
                if (arity == 0 && blk.code()->ci().params && blk.code()->ci().hadSig)
                    throw RakuError{Value::typeObj("X::TypeCheck::Argument"),
                        "Uncallable 0-arity comparator for sort"};
                if (arity >= 2) {
                    // Rakudo's merge takes the RIGHT element only when
                    // `by(left, right) > 0`, so a comparator that answers a Bool
                    // rather than an Order still orders the list: `.sort(-> $a,
                    // $b { $b.value > $a.value })` is descending there, and
                    // ML::TriesWithFrequencies sorts its Pareto children that
                    // way. Asked as `cmp(x, y) < 0` no pair ever compared less
                    // and the list came back untouched. The two spellings agree
                    // for every antisymmetric comparator.
                    // The comparator nearly every sort is written with —
                    // `{ $^a <=> $^b }`, `{ $^b cmp $^a }`, `-> $a, $b { $b <=> $a }`:
                    // ONE `<=>`/`cmp`/`leg` between its two plain parameters, in
                    // either order. Its answer is that operator's, so the sort asks
                    // the operator directly instead of calling the block ~n·log n
                    // times (a comparator call was ~0.7 µs; the 10k-element sort
                    // in mutsu's bench-array was 96 ms of its 100). Not when a
                    // user `infix` may take the operator over (the shadow mask),
                    // and over native Ints `<=>` and `cmp` are the int64 key
                    // order, ascending or descending.
                    int cmpOp = 0;          // 1 <=>, 2 cmp, 3 leg
                    bool cmpSwapped = false;
                    if (const Callable* c = blk.code();
                        c && !c->ci().isMultiDispatcher && !c->ci().isMultiCandidate && c->cold().wrappers.empty() &&
                        c->ci().body && c->ci().body->size() == 1) {
                        std::string pa, pb;
                        if ((!c->ci().params || c->ci().params->empty()) && c->ci().placeholders.size() == 2 &&
                            c->ci().placeholders[0].size() > 2 && c->ci().placeholders[0][1] == '^' &&
                            c->ci().placeholders[1].size() > 2 && c->ci().placeholders[1][1] == '^') {
                            pa = c->ci().placeholders[0]; pb = c->ci().placeholders[1];
                        }
                        else if (c->ci().placeholders.empty() && c->ci().params && c->ci().params->size() == 2) {
                            bool plain = true;
                            for (const Param& p : *c->ci().params)
                                if (p.sigil != '$' || p.name.size() < 2 || !p.type.empty() || p.typeCapture ||
                                    p.whereExpr || p.litVal || p.defaultVal || p.subSig || p.codeSig || p.named ||
                                    p.slurpy || p.optional || p.isRw || p.isRaw || p.isCopy || p.coerce ||
                                    p.defConstraint || !p.userTraits.empty() || p.invocant) { plain = false; break; }
                            if (plain) { pa = (*c->ci().params)[0].name; pb = (*c->ci().params)[1].name; }
                        }
                        const Stmt* st0 = (*c->ci().body)[0].get();
                        if (!pa.empty() && st0 && st0->kind == NK::ExprStmt) {
                            const Expr* e0 = static_cast<const ExprStmt*>(st0)->e.get();
                            if (e0 && e0->kind == NK::Binary) {
                                auto* bx = static_cast<const Binary*>(e0);
                                int op = bx->op == "<=>" ? 1 : bx->op == "cmp" ? 2 : bx->op == "leg" ? 3 : 0;
                                auto nameOf = [](const Expr* x) -> std::string {
                                    if (!x || x->kind != NK::VarExpr) return {};
                                    auto* v = static_cast<const VarExpr*>(x);
                                    return v->declare ? std::string() : v->name;
                                };
                                const std::string l = nameOf(bx->lhs.get()), r = nameOf(bx->rhs.get());
                                if (op && l == pa && r == pb) cmpOp = op;
                                else if (op && l == pb && r == pa) { cmpOp = op; cmpSwapped = true; }
                                if (cmpOp && lexShadowPossible(bx->op)) cmpOp = 0;
                            }
                        }
                    }
                    // …and a COMPILED block (no tree to read) carries the shape
                    // its compiler found (Callable::cmpShape)
                    if (!cmpOp && blk.code() && !blk.code()->ci().body && blk.code()->ci().cmpShape) {
                        static const char* const kShapeOps[] = {"", "<=>", "cmp", "leg"};
                        const int sh = blk.code()->ci().cmpShape;
                        const int op = sh < 0 ? -sh : sh;
                        if (op >= 1 && op <= 3 && !lexShadowPossible(kShapeOps[op])) {
                            cmpOp = op;
                            cmpSwapped = sh < 0;
                        }
                    }
                    if (!cmpOp) cmpOp = builtinCmpOp(blk.code());   // `&infix:<cmp>`, `&[<=>]`
                    if (cmpOp && cmpOp != 3 && sortByNativeInt(items, order, cmpSwapped)) {
                        // (ordered as the operator orders them)
                    }
                    else if ((cmpOp == 2 || cmpOp == 3) && sortPlainStrs(items, order, cmpSwapped)) {
                        // (`cmp` and `leg` agree on two plain Strs)
                    }
                    else if (cmpOp) {
                        static const std::string kOps[] = {"", "<=>", "cmp", "leg"};
                        const std::string& opn = kOps[cmpOp];
                        // the block's answer for (first, second) is OP(first, second),
                        // or OP(second, first) when it names them the other way round
                        mergeQuietly(items, [&](size_t x, size_t y) {
                            const Value& first = items[x]; const Value& second = items[y];
                            Value v = cmpSwapped ? applyArith(opn, second, first) : applyArith(opn, first, second);
                            return v.toInt() > 0;
                        });
                    }
                    else
                        mergeOrder(order, [&](size_t x, size_t y) {
                            return callCallable(blk, {items[x], items[y]}).toInt() > 0;
                        });
                } else {
                    // A 1-ary block is a KEY EXTRACTOR, so it runs ONCE PER ELEMENT and
                    // the sort compares the extracted keys — a Schwartzian transform,
                    // which is what Rakudo does. Calling it inside the comparator ran it
                    // O(n log n) times instead of O(n): the documented
                    // `(0..0x1FFFF).sort(*.uniname.chars)` took 49s against Rakudo's 1.2s.
                    ValueList keys(items.size());
                    for (size_t i = 0; i < items.size(); i++) keys[i] = deproxy(callCallable(blk, {items[i]}));
                    if (!sortByNativeInt(keys, order))
                        mergeQuietly(keys, [&](size_t x, size_t y) { return valueCmp(keys[x], keys[y]) > 0; });
                }
            } else if (!sortByNativeInt(items, order) && !sortPlainStrs(items, order, false)) {
                mergeQuietly(items, [&](size_t x, size_t y) {
                    const Value& xa = items[x]; const Value& yb = items[y];
                    bool nx = xa.t == VT::Num && std::isnan(xa.n), ny = yb.t == VT::Num && std::isnan(yb.n);
                    if (nx || ny) return nx && !ny; // NaN sorts after everything
                    return valueCmp(xa, yb) > 0;
                });
            }
            ValueList out;
            out.reserve(order.size());
            for (size_t i : order) out.push_back(wantK ? Value::integer((long long)i) : items[i]);
            Value res = Value::list(out);
            // (the sorted list is of the array's own elements)
            if (!wantK && inv.t == VT::Array && inv.arr() && inv.arr()->size() == items.size() &&
                items.size() <= 0xFFFFFFFFull) {
                auto idx = std::make_shared<std::vector<uint32_t>>();
                idx->reserve(order.size());
                for (size_t i : order) idx->push_back((uint32_t)i);
                ElemView o = orderOf(ElemView::Explicit);
                o.idx = std::move(idx);
                attachElemView(res, inv, std::move(o));
            }
            return res;
        }
        if (m == "tree") {
            // .tree — a nested view of the list. No arg: identity (already nested).
            // .tree(N): N levels deep, flattening everything below level N into leaves.
            // .tree(&c0, &c1, …): descend, then apply closure cD to each level-D node.
            // `*` is no depth LIMIT, which is what no argument already means
            if (args.empty() || args[0].t == VT::Whatever) {
                Value o = Value::array(); *o.arr() = items; o.isList = true; return o;
            }
            // closures may be passed as bare args (`.tree(&a, &b)`) or one array (`.tree([&a, &b])`)
            ValueList closures;
            if (args[0].t == VT::Array && args[0].arr()) { for (auto& e : *args[0].arr()) if (e.t == VT::Code) closures.push_back(e); }
            else for (auto& a : args) if (a.t == VT::Code) closures.push_back(a);
            bool byClosure = !closures.empty();
            long long depth = byClosure ? (long long)closures.size() : args[0].toInt();
            // `.tree(0)` is the IDENTITY, not "flatten everything": roast asks for
            // it by `===`, so it must be the same object and not an equal copy.
            if (!byClosure && depth <= 0) return inv;
            std::function<Value(const Value&, long long)> build = [&](const Value& node, long long d) -> Value {
                bool isList = node.t == VT::Array || node.t == VT::Range;
                if (!isList) return node;
                if (byClosure) {
                    if (d >= (long long)closures.size()) return node; // past the last closure: leaf
                    // the LAST closure is applied to the node itself (by identity, so a
                    // single-closure `.tree(&c)` calls c(self)); deeper closures rebuild
                    if (d + 1 >= (long long)closures.size()) return callCallable(closures[d], ValueList{node});
                    Value kids = Value::array(); kids.isList = true;
                    for (auto& e : (node.t == VT::Range ? node.flatten() : *node.arr()))
                        kids.arr()->push_back(build(e, d + 1));
                    return callCallable(closures[d], ValueList{kids});
                }
                if (d >= depth) { // depth cap: flatten the rest into one level
                    Value o = Value::array(); o.isList = true;
                    for (auto& e : node.flatten()) o.arr()->push_back(e);
                    return o;
                }
                Value kids = Value::array(); kids.isList = true;
                for (auto& e : (node.t == VT::Range ? node.flatten() : *node.arr()))
                    kids.arr()->push_back(build(e, d + 1));
                // every node BELOW the root is an item — that is what stops a later
                // `.flat` from descending, so `.tree(2).flat.elems` is 2 and not 6
                if (d > 0) kids.itemized = true;
                return kids;
            };
            Value self = inv; self.isList = true; // shares the invocant's storage (=== identity)
            return build(self, 0);
        }
        if ((m == "deepmap" || m == "nodemap" || m == "duckmap") && !args.empty() &&
            args[0].t == VT::Code) {
            // deepmap descends nested arrays/hashes and applies the fn at the
            // leaves — which it receives as ALIASES (`.deepmap(++*)` mutates the
            // source); nodemap applies per top-level node without descending;
            // duckmap applies where the fn "quacks", descending on failure.
            const Value& fn = args[0];
            // All three walk ONE element at a time, so a mapper that wants more
            // than one parameter can never be called (Nil-Any sheet NA-32).
            if (codeArity(fn) > 1)
                throw RakuError{Value::typeObj("X::AdHoc"),
                    "." + (const std::string&)m + " only supports Callables with a single parameter, got " +
                        std::to_string(codeArity(fn))};
            // A SLIP result splices into the level it was produced at, and Empty
            // — the empty Slip — vanishes (NA-32). Anything else is one element.
            auto isEmptySlip = [](const Value& r) {
                return r.t == VT::Array && r.isList && r.s == "Slip" && (!r.arr() || r.arr()->empty());
            };
            auto pushResult = [](Value& o, Value r) {
                if (r.t == VT::Array && r.isList && r.s == "Slip") {
                    if (r.arr()) for (auto& y : *r.arr()) o.arr()->push_back(y);
                    return;
                }
                // an ARRAY result is assigned into, so a Nil leaf is the
                // element default (`[1, 2].deepmap({ Nil })` is [Any, Any])
                if (!o.isList && r.t == VT::Nil) r = Value::any();
                o.arr()->push_back(std::move(r));
            };
            auto leaf = [&](Value& slot) -> Value {
                tctx().topicWriteback = &slot; // $_/placeholder mutations alias the node
                Value r;
                try { r = callCallable(fn, ValueList{slot}); }
                catch (...) { tctx().topicWriteback = nullptr; throw; }
                tctx().topicWriteback = nullptr;
                return r;
            };
            // `next` in the block drops the element and `last` ends the walk, as
            // in `map` — S32-list/duckmap.t's `<a b c>.duckmap({ next if $_ eq
            // "b"; $_ })` is `a c`. duckmap's catch-all below took the control
            // exception for "does not quack" and kept the element.
            // (nodemap does NOT flatten a Slip: `.nodemap({ slip })` keeps each
            // as an element, `(Empty, Empty)`)
            auto pushEl = [&](Value& o, Value& x, const std::function<Value(Value&)>& f) -> bool {
                try { if (m == "nodemap") o.arr()->push_back(f(x)); else pushResult(o, f(x)); }
                catch (NextEx&) { }
                catch (LastEx&) { return false; }
                return true;
            };
            std::function<Value(Value&)> deepEl = [&](Value& e) -> Value {
                // a nested RANGE is Iterable too: its mapped elements, itemized
                // like a nested list's (`(1, 2..3).deepmap(* + 1)` is (2, $(3, 4)))
                if (e.t == VT::Range && !isEndlessRange(e)) {
                    Value l = Value::array(); l.isList = true;
                    for (auto& x : toList(e)) l.arr()->push_back(x);
                    return deepEl(l);
                }
                if (e.t == VT::Array && e.arr()) {
                    Value o = Value::array(); o.isList = e.isList;
                    for (auto& x : *e.arr()) pushResult(o, deepEl(x));
                    // An INNER result is itemized, so it stays one element of the
                    // level above: `(1, (2, 3)).deepmap(* * 10)` is
                    // `(10, $(20, 30))`, not a flattened `(10, 20, 30)` (NA-32).
                    o.itemized = true;
                    return o;
                }
                if (e.t == VT::Hash && e.hash() && e.hashKind.empty()) {
                    Value o = Value::makeHash();
                    for (auto& kv : *e.hash()) {
                        Value r = deepEl(kv.second);
                        if (isEmptySlip(r)) continue;   // a value mapped to Empty drops its key
                        (*o.hash())[kv.first] = std::move(r);
                    }
                    return o;
                }
                return leaf(e);
            };
            std::function<Value(Value&)> duckEl = [&](Value& e) -> Value {
                try { return leaf(e); }
                catch (NextEx&) { throw; }
                catch (LastEx&) { throw; }
                catch (...) {
                    // (a nested Range descends as the list it is)
                    if (e.t == VT::Range && !isEndlessRange(e)) {
                        Value l = Value::array(); l.isList = true;
                        for (auto& x : toList(e)) l.arr()->push_back(x);
                        return duckEl(l);
                    }
                    if (e.t == VT::Array && e.arr()) {
                        Value o = Value::array(); o.isList = e.isList;
                        for (auto& x : *e.arr()) if (!pushEl(o, x, duckEl)) break;
                        // what the descent returns is ONE element of the level
                        // above: `(1, (2, 3)).duckmap(…)` is (10, $(20, 30))
                        o.itemized = true;
                        return o;
                    }
                    if (e.t == VT::Hash && e.hash() && e.hashKind.empty()) {
                        Value o = Value::makeHash();
                        for (auto& kv : *e.hash()) (*o.hash())[kv.first] = duckEl(kv.second);
                        return o;
                    }
                    return e;
                }
            };
            auto applyEl = [&](Value& e) -> Value {
                return m == "deepmap" ? deepEl(e) : m == "duckmap" ? duckEl(e) : leaf(e);
            };
            if (inv.t == VT::Hash && inv.hash() && inv.hashKind.empty()) {
                Value o = Value::makeHash();
                for (auto& kv : *inv.hash()) {
                    Value r = applyEl(kv.second);
                    if (isEmptySlip(r)) continue;   // `{ … if … }` answering Empty drops the key
                    (*o.hash())[kv.first] = std::move(r);
                }
                return o;
            }
            // deepmap/duckmap answer in the invocant's own container (Array in,
            // Array out); nodemap always answers a List
            Value out = Value::array();
            out.isList = (m == "nodemap") || inv.t != VT::Array || inv.isList;
            if (inv.t == VT::Array && inv.arr()) {
                for (auto& e : *inv.arr()) if (!pushEl(out, e, applyEl)) break;
            }
            else { Value tmp = inv; return applyEl(tmp); }
            // a TYPED array keeps its type while the results fit it (`my Str @a;
            // @a.deepmap("x" ~ *)` is a Str @), and is a List when they do not
            // (`@a.deepmap(*.chars)` is (1, 2, 4))
            if (m == "deepmap" && !out.isList && inv.t == VT::Array && !inv.ofType().empty() &&
                inv.ofType() != "Mu" && inv.ofType() != "Any") {
                bool fits = true;
                for (auto& x : *out.arr()) if (!typeOrSubsetMatches(x, inv.ofType())) { fits = false; break; }
                if (fits) out.ofTypeM() = inv.ofType();
                else out.isList = true;
            }
            return out;
        }
        if (m == "map" || m == "flatmap") { // flatmap == map, then .flat
            // the mapper must be a Callable — `%h.map(Hash)` (a type object),
            // `.map(1)`, `.map((3,4))` and `.map({a => 1})` all die (NA-20).
            // The named-only forms delegate instead: `map(flat => &f)` is
            // flatmap, and node/deep/duck are the three walkers.
            {
                Value namedFn; std::string namedTo;
                bool positional = false, wantItem = false;
                for (auto& a : args) {
                    if (a.t == VT::Pair && a.namedArg) {
                        const std::string_view k = a.s.str();
                        if (k == "item") { if (!a.pairVal() || a.pairVal()->truthy()) wantItem = true; }
                        else if ((k == "flat" || k == "node" || k == "deep" || k == "duck") &&
                                 a.pairVal() && a.pairVal()->t == VT::Code) {
                            namedFn = *a.pairVal();
                            namedTo = k == "flat" ? "flatmap" : std::string(k) + "map";
                        }
                    } else positional = true;
                }
                if (!positional && !namedTo.empty())
                    return methodCall(inv, namedTo, ValueList{namedFn});
                // `:item` maps the invocant as ONE item: the block sees the whole
                // list as `$_`, so `(1, 2).map(:item, *.elems)` is `(2,)`.
                if (wantItem && positional) {
                    Value fn;
                    for (auto& a : args) if (!(a.t == VT::Pair && a.namedArg)) { fn = a; break; }
                    Value o = Value::array(); o.isList = true; o.s = "Seq";
                    if (fn.t == VT::Code) {
                        Value self = inv; if (self.t == VT::Array) self.itemized = true;
                        o.arr()->push_back(callCallable(fn, ValueList{self}));
                    }
                    return o;
                }
                if (!args.empty() && args[0].t != VT::Code &&
                    !(args[0].t == VT::Pair && args[0].namedArg))
                    throwCannotMap(*this, inv.typeName(), args[0]);
            }
            // The block runs as the result is read (ChainStep): a `return` in it
            // leaves a routine that may be long gone by then, X::ControlFlow::Return
            // (S04-statements/return.t), as in Rakudo.
            if (args.empty() || args[0].t != VT::Code || items.empty()) {
                Value out = Value::array(); out.isList = true; out.s = "Seq";
                return out;
            }
            auto step = std::make_shared<ChainStep>();
            step->I = this; step->inv = inv; step->fn = args[0]; step->items = std::move(items);
            step->flat = m == "flatmap";
            step->mapSetup(*this, inv.t == VT::Array && inv.arr() && step->items.size() == inv.arr()->size());
            step->reads();
            return ChainStep::seqOver([step](ValueList& out) { return step->mapStep(out) || step->ended(); });
        }
        if (m == "grep") {
            Value out = Value::array(); out.isList = true; out.s = "Seq"; // Rakudo: .grep is lazy
            if (args.empty()) return out;
            // adverbs: :v values (default), :k indices, :kv, :p pairs. Exactly
            // ONE may select the shape — two at once is X::Adverb with `.nogo`
            // naming both — and any other named argument is X::Adverb with
            // `.unexpected` naming it. A NEGATED selector (`:!k`) simply means
            // plain values. Unknown adverbs used to be swallowed silently, and a
            // second selector quietly replaced the first (Nil-Any sheet NA-21;
            // roast S32-list/grep.t asserts the unexpected-adverb throw).
            std::string adv = "v";
            Value mt; bool haveMt = false;
            ValueList selected, unexpected;
            for (auto& a : args) {
                if (a.t == VT::Pair && a.namedArg &&
                    (a.s == "k" || a.s == "v" || a.s == "kv" || a.s == "p")) {
                    if (!a.pairVal() || a.pairVal()->truthy()) {
                        adv = a.s; selected.push_back(Value::str(a.s));
                    }
                    // `:!v` asks for "not the values", which names no shape at
                    // all — Rakudo reports it as an unexpected adverb.
                    else if (a.s == "v") unexpected.push_back(Value::str(a.s));
                }
                else if (a.t == VT::Pair && a.namedArg) unexpected.push_back(Value::str(a.s));
                else if (!haveMt) { mt = a; haveMt = true; }
            }
            auto adverbList = [](const ValueList& names) {
                Value o = Value::array(names); o.isList = true; o.s = "Seq"; return o;
            };
            if (!unexpected.empty())
                throwTypedV("X::Adverb",
                            {{"what", Value::str("grep")}, {"source", Value::str("a List")},
                             {"unexpected", adverbList(unexpected)}, {"nogo", adverbList({})}},
                            "Unexpected adverb" + std::string(unexpected.size() > 1 ? "s" : "") +
                                " '" + unexpected[0].toStr() + "'");
            if (selected.size() > 1)
                throwTypedV("X::Adverb",
                            {{"what", Value::str("grep")}, {"source", Value::str("a List")},
                             {"nogo", adverbList(selected)}, {"unexpected", adverbList({})}},
                            "Cannot use both adverbs at the same time");
            if (!haveMt) return out;
            if (mt.t == VT::Bool)
                throw RakuError{Value::typeObj("X::Match::Bool"),
                    "Cannot use Bool as Matcher with '.grep'.  Did you mean to use $_ inside a block?"};
            if (items.empty()) return out;
            auto step = std::make_shared<ChainStep>();   // (the matcher runs as the result is read)
            step->I = this; step->inv = inv; step->fn = mt; step->items = std::move(items);
            step->elemItems = elemItems;
            step->grepSetup(*this, inv.t == VT::Array && inv.arr() && step->items.size() == inv.arr()->size(), adv == "kv" ? 'K' : adv[0]);
            return ChainStep::grepOver(step);
        }
        // a Setty/Baggy .hash is a PLAIN Hash copy (values: Bool for Set, counts for Bag/Mix)
        if ((m == "hash" || m == "Hash") && inv.t == VT::Hash &&
            (inv.hashKind.rfind("Set", 0) == 0 || inv.hashKind.rfind("Bag", 0) == 0 ||
             inv.hashKind.rfind("Mix", 0) == 0)) {
            // (an object hash, as Rakudo's: 1 and "1" stay two keys)
            Value h = Value::makeHash(); h.objKeyed = true;
            h.ofTypeM() = m == "Hash" ? "Any,Mu" : inv.hashKind[0] == 'S' ? "Bool,Mu" : inv.hashKind[0] == 'B' ? "UInt,Mu" : "Real,Mu";
            if (inv.hash()) for (auto& kv : *inv.hash()) {
                const Value el = hashEntryKey(inv, kv.first, kv.second);
                Value w = inv.hashKind[0] == 'S' ? Value::boolean(true) : kv.second;
                w.setPairKey(el);
                (*h.hash())[objHashIndex(el)] = std::move(w);
            }
            return h;
        }
        // %h.hash() is the hash itself — out of its Scalar: `$x.Hash` is `{…}`, not `${…}`
        if (m == "hash" && inv.t == VT::Hash) { Value r = inv; r.itemized = false; return r; }
        // %h.Hash — a Hash is already one, so it answers itself; a Map (immutable)
        // answers a mutable Hash copy. Only `.hash` was implemented, so the
        // idiomatic `(%meta<provides> // {}).Hash` died with "No such method".
        if (m == "Hash" && inv.t == VT::Hash) {
            if (inv.hashKind.empty() || inv.hashKind == "Hash") { Value r = inv; r.itemized = false; return r; }
            Value h = Value::makeHash();
            if (inv.hash()) *h.hash() = *inv.hash();
            return h;
        }
        if (m == "Map" && inv.t == VT::Hash) { // %h.Map — an immutable view (detached copy)
            if (inv.hashKind == "Map") return inv; // a Map's .Map is the Map ITSELF, not a copy
            Value h = Value::makeHash();
            if (inv.objKeyed) mergeHash(h, inv);
            else if (inv.hash()) *h.hash() = quantValueType(inv.hashKind.str()) ? quantAsPlain(inv) : *inv.hash();
            // …and a Map's values are BARE: the Hash's Scalar containers do not come
            // along (`Foo.new(|%args.Map)` fills `has @.a` from the Array; S32-hash/map.t)
            if (h.hash()) for (auto& kv : *h.hash()) kv.second.itemized = false;
            h.hashKind = "Map";
            return h;
        }
        if ((m == "hash" || m == "Hash" || m == "Map") && inv.t == VT::Array) { // list -> Hash/Map
            // Pairs map directly; non-Pair elements pair up CONSECUTIVELY as
            // key, value — `(0,"a",1,"b").hash` is {0 => "a", 1 => "b"}, so
            // `@a.kv.reverse.hash` inverts an index map (value => index).
            Value h = Value::makeHash();
            for (size_t k = 0; k < items.size(); k++) {
                // …and a HASH element contributes its own pairs, rather than
                // its stringification standing in as one key: `(%a, %b).Hash`
                // is how hashes are merged (later keys win), and pairing the
                // first one up with the second as key => value made nonsense
                // of it.
                if (items[k].t == VT::Hash && items[k].hash()) {
                    mergeHash(h, items[k]);
                }
                else if (items[k].t == VT::Pair)
                    (*h.hash())[pairKeyText(items[k])] = pairPlainValue(items[k]);
                else if (k + 1 < items.size()) {
                    std::string key = items[k].toStr(); // sequenced explicitly: in `m[f(k)] = g(++k)`
                    (*h.hash())[key] = items[++k];        // the RHS would evaluate before the key!
                }
                else throwHashOddNumber((long long)h.hash()->size(), items[k]); // as Hash.new and Rakudo
            }
            // `.Map` asks for a MAP: `(a => 1, b => 2).Map` is immutable and
            // reports Map, where `.Hash`/`.hash` answer a mutable Hash. All
            // three shared this one builder and every one of them came back a
            // Hash — which is also what `--> Map()` on a routine coerces
            // through, so Red's `method exports(--> Map())` handed `use` the
            // wrong kind of thing.
            if (m == "Map") h.hashKind = "Map";
            return h;
        }
        if ((m == "push" || m == "append") && inv.t == VT::Hash) { // %h.push(:a(1)) accumulates into a list
            // Flatten the arguments into the pairs they contribute FIRST: a list, a
            // Seq or a Hash argument contributes its own pairs (`%inv.push: %wc.invert`
            // was silently dropping every one of them). A NAMED argument contributes
            // nothing at all — `%h.push(e => 6)` is a bareword fat-arrow, which binds
            // as a named and is a no-op, not an element.
            ValueList flat;
            for (auto& a : args) {
                if (a.t == VT::Pair && a.namedArg) continue;
                if (a.t == VT::Pair) { flat.push_back(a); continue; }
                if (a.t == VT::Hash && a.hash()) {
                    if (!a.hashKind.empty() && quantValueType(a.hashKind.str())) { flat.push_back(a); continue; }   // (a Bag is one item)
                    for (auto& kv : *a.hash()) {
                        Value p = Value::pair(kv.first, kv.second);
                        if (a.objKeyed) { p.setPairKey(hashEntryKey(a, kv.first, kv.second)); p.pairVal()->pairKeyRawM().reset(); }
                        flat.push_back(std::move(p));
                    }
                    continue;
                }
                if (a.t == VT::Array || a.t == VT::Range) { for (auto& x : a.flatten()) flat.push_back(x); continue; }
                flat.push_back(a);
            }
            // Rakudo pairs consecutive NON-Pair items up as key, value:
            // `%h.push: ('a', 42)` is `a => 42`, and a lone trailing item warns
            // and contributes nothing. ML::TriesWithFrequencies rebuilds every
            // traversed node with `%resChildren.push: ($k, $chNode)`, so dropping
            // the non-Pair items left each rebuilt trie childless.
            for (size_t fi = 0; fi < flat.size(); fi++) {
                const Value& a = flat[fi];
                std::string key; Value val;
                if (a.t == VT::Pair) {
                    key = pairKeyText(a); val = pairPlainValue(a);
                } else {
                    if (fi + 1 >= flat.size()) {
                        std::string msg = "Trailing item in Hash." + m.s;
                        if (quietDepth_ == 0 && !runControlWarn(msg)) std::cerr << msg << "\n";
                        break;
                    }
                    key = a.toStr(); val = flat[++fi];
                }
                // a TYPED hash (`my Int %h`, `my Hash() %h`) checks what lands
                // in the entry: the value for a new key, and for an existing
                // one the Array the two make (below)
                std::string wantT = elemTypeOf(inv);
                // an OBJECT hash checks the KEY against its key type, and keys
                // by identity (`my Int %h{Rat}; %h.push: 1 => 3` dies)
                if (inv.objKeyed && a.t == VT::Pair) {
                    Value kobj = a.pairKeyV();
                    key = objHashIndex(kobj);                       // keyed by identity
                    if (!inv.hash()->count(key)) inv.hash()->setObjKey(key, kobj);
                    const std::string kt = objHashKeyType(inv);
                    if (!kt.empty() && kt != "Any" && kt != "Mu" && kt.find('(') == std::string::npos &&
                        !typeOrSubsetMatches(kobj, kt))
                        throwTypedV("X::TypeCheck::Binding::Parameter",
                            {{"got", kobj}, {"expected", Value::typeObj(kt)}},
                            "Type check failed in binding to parameter 'key'; expected " + kt +
                            " but got " + kobj.typeName());
                }
                auto it = inv.hash()->find(key);
                if (it == inv.hash()->end()) {
                    // a NEW key stores the value as it is — a List, a Slip and all
                    // (append and push agree here — it is the existing-key branch that
                    // tells them apart) — in the entry's Scalar: `.raku` of it is
                    // `$(1, 2)` / `$(slip(…))`
                    if (!wantT.empty()) {
                        coerceElemValue(*this, wantT, val);
                        checkElemType(wantT, val, "%h");
                    }
                    Value& slot = (*inv.hash())[key];
                    slot = val;
                    itemizeScalar(slot);   // a Hash too: `my @c = %p<b>` is one element
                    continue;
                }
                // An EXISTING key: an Array value takes the new one in place
                // (append flattens it, push does not); anything else becomes an
                // Array with the new value after it — Rakudo's `[|old, |new]`
                // for append and `[old, new]` for push. Append SLIPS both: a
                // Hash into its pairs, a List or a Range into its elements, so
                // `:b(2, 3)` then `.append(:b<Y>)` is `[2, 3, "Y"]`
                // (S32-hash/push.t) while `.push` keeps `(2, 3)` whole.
                auto slipInto = [&](Value& ar, const Value& x, bool deep) {
                    if (x.t == VT::Hash && x.hash() && (x.hashKind.empty() || x.hashKind == "Map")) {
                        for (auto& kv : *x.hash()) {
                            Value p = Value::pair(kv.first, kv.second);
                            if (x.objKeyed) p.setPairKey(hashEntryKey(x, kv.first, kv.second));
                            ar.arr()->push_back(std::move(p));
                        }
                    }
                    else if (!deep && x.t == VT::Array && x.arr())
                        for (auto& e : *x.arr()) ar.arr()->push_back(e);
                    else for (auto& e : x.flatten()) ar.arr()->push_back(e);
                };
                const bool append = m == "append";
                // (an entry bound to a variable, `my $x := %h<k>`: the merge is
                // the container's, which the variable sees)
                PRef<Value> boundCell = cellOfProxy(&it->second);
                Value& entry = boundCell ? *boundCell : it->second;
                Value merged = entry;
                if (merged.t == VT::Array && !merged.isList && merged.arr()) {
                    // (a typed hash's refusal must leave the entry as it was)
                    if (!wantT.empty()) { merged = Value::array(); *merged.arr() = *entry.arr(); merged.itemized = true; }
                    if (append) slipInto(merged, val, true);
                    // a Slip pushed onto the Array slips into it, as Array.push does
                    else if (val.t == VT::Array && val.isList && val.s == "Slip" && val.arr())
                        for (auto& x : *val.arr()) merged.arr()->push_back(x);
                    else merged.arr()->push_back(val);
                }
                else {
                    merged = Value::array(); merged.itemized = true;
                    if (append) {
                        // (an entry bound to a variable slips that variable's value)
                        slipInto(merged, entry.isCell() ? *entry.deref() : entry, false);
                        slipInto(merged, val, true);
                    }
                    else {
                        // (a Slip slips into the new Array, as it does in `[…]`)
                        for (const Value* x : {&entry, &val}) {
                            if (x->t == VT::Array && x->isList && x->s == "Slip" && x->arr())
                                for (auto& e : *x->arr()) merged.arr()->push_back(e);
                            else merged.arr()->push_back(*x);
                        }
                    }
                }
                if (!wantT.empty()) {
                    coerceElemValue(*this, wantT, merged);   // `my Hash() %h`: the merged pairs are a Hash again
                    checkElemType(wantT, merged, "%h");
                    itemizeScalar(merged);                   // …held in the entry as one item
                }
                // an Array entry is grown, not replaced (a bound alias sees it)
                if (merged.t == VT::Array && merged.arr() && entry.t == VT::Array &&
                    !entry.isList && entry.arr()) {
                    if (merged.arr() != entry.arr()) *entry.arr() = *merged.arr();
                }
                else entry = merged;
            }
            return inv;
        }
        if (m == "keys") {
            Value out = Value::array();
            // Set/Bag/Mix recover the element's original type from the count's pairKey.
            if (inv.t == VT::Hash) { for (auto& kv : *inv.hash()) out.arr()->push_back(hashEntryKey(inv, kv.first, kv.second)); }
            else for (size_t i = 0; i < items.size(); i++) out.arr()->push_back(Value::integer((long long)i));
            out.isList = true;
            return out;
        }
        if (m == "invert" && inv.t == VT::Array) { // (a=>1, b=>2).invert -> Seq of value=>key
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            auto push1 = [&](const Value& v, const Value& k) {
                Value p = Value::pair(v.toStr(), k);
                if (v.t != VT::Str) p.setPairKey(v); // keep a numeric key numeric
                out.arr()->push_back(std::move(p));
            };
            // every element must be a Pair: an Int dies, in Rakudo's words ("… in invert; …")
            for (auto& e : items)
                if (e.t != VT::Pair)
                    throwTypedV("X::TypeCheck", {{"operation", Value::str("invert")}, {"got", e}, {"expected", Value::typeObj("Pair")}},
                                "Type check failed in invert; expected Pair but got " + e.typeName());
            for (auto& e : items) if (e.t == VT::Pair) {
                Value val = e.pairVal() ? *e.pairVal() : Value::any();
                Value key = e.pairKeyV();
                if (val.t == VT::Array && val.arr()) for (auto& vv : *val.arr()) push1(vv, key);
                else push1(val, key);
            }
            return out;
        }
        if (m == "invert" && inv.t == VT::Hash) { // %h.invert -> list of (value => key)
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            auto push1 = [&](const Value& v, const Value& k) {
                Value p = Value::pair(v.toStr(), k);
                if (v.t != VT::Str) p.setPairKey(v); // a numeric value stays a numeric key
                out.arr()->push_back(std::move(p));
            };
            for (auto& kv : *inv.hash()) {
                Value key = hashEntryKey(inv, kv.first, kv.second);
                if (kv.second.t == VT::Array && kv.second.arr())
                    for (auto& v : *kv.second.arr()) push1(v, key);
                // …and a Hash value spreads its PAIRS: each becomes a key
                else if (kv.second.t == VT::Hash && kv.second.hash() && kv.second.hashKind.empty()) {
                    for (auto& e : *kv.second.hash()) {
                        Value pr = Value::pair(e.first, e.second);
                        Value p = Value::pair(pr.gist(), key);
                        p.setPairKey(pr);
                        out.arr()->push_back(std::move(p));
                    }
                }
                else push1(kv.second, key);
            }
            return out;
        }
        if ((m == "categorize-list" || m == "classify-list") && inv.t == VT::Hash) {
            // %h.categorize-list(mapper, values, :&as) — mutate %h in place (shared
            // container) and return it. mapper: Callable → mapper(v); Hash → lookup;
            // Array → index. categorize: the result is a LIST of categories (each a
            // key, or a key-PATH array for nested classification); classify: one.
            if (inv.hashKind == "Bag" || inv.hashKind == "Mix" || inv.hashKind == "Set")
                throw RakuError{Value::typeObj("X::Immutable"),
                                "Cannot call " + m + " on an immutable " + inv.hashKind};
            bool baggy = inv.hashKind == "BagHash" || inv.hashKind == "MixHash";
            Value asF, mapper; bool haveMapper = false; ValueList vals;
            for (auto& a2 : args) {
                if (a2.t == VT::Pair && a2.s == "as" && a2.pairVal()) { asF = *a2.pairVal(); continue; }
                if (!haveMapper) { mapper = a2; haveMapper = true; continue; }
                if (a2.t == VT::Array && a2.ext())
                    throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot " + m + " a lazy list"};
                if (a2.t == VT::Range || a2.t == VT::Array) { for (auto& x : a2.flatten()) vals.push_back(x); }
                else vals.push_back(a2);
            }
            int runMode = 0; // 0 unset, 1 flat keys, 2 nested key-paths (mixing throws)
            for (auto& v : vals) {
                Value cat;
                if (mapper.t == VT::Code) cat = callCallable(mapper, ValueList{v});
                else if (mapper.t == VT::Hash) {
                    if (!mapper.hash()) continue;
                    auto f = mapper.hash()->find(v.toStr());
                    if (f == mapper.hash()->end()) continue;
                    cat = f->second;
                }
                else if (mapper.t == VT::Array) {
                    long long i = v.toInt();
                    if (!mapper.arr() || i < 0 || (size_t)i >= mapper.arr()->size()) continue;
                    cat = (*mapper.arr())[i];
                }
                else continue;
                if (cat.t == VT::Nil || cat.t == VT::Any) continue; // Nil category: skip the value
                ValueList cats;
                if (m == "categorize-list" && cat.t == VT::Array) {
                    if (!cat.arr() || cat.arr()->empty()) continue;
                    cats = *cat.arr();
                } else cats.push_back(cat);
                Value sv = asF.t == VT::Code ? callCallable(asF, ValueList{v}) : v;
                for (auto& c : cats) {
                    int mode = c.t == VT::Array ? 2 : 1;
                    if (runMode == 0) runMode = mode;
                    else if (runMode != mode)
                        throw RakuError{Value::typeObj("X::Invalid::ComputedValue"),
                            m + " mapper on " + inv.typeName() + " cannot produce mixed-level keys"};
                    if (mode == 2 && baggy) {
                        const bool cat = m == "categorize-list";
                        throw RakuError{Value::typeObj("X::Invalid::ComputedValue"),
                            "mapper on " + m + " computed to " + (cat ? "a nested Iterable" : "an Iterable") +
                            " item, which cannot be used because " + inv.typeName() +
                            " cannot be nested and so does not support multi-level " +
                            (cat ? "categorization" : "classification")};
                    }
                    if (mode == 1) {
                        // (one more of it: a MixHash's 2 stays an Int, roast S32-list/classify-list.t)
                        if (isMutableQuantHash(inv)) { Value home = inv; quantStep(home, c, true, true); }
                        else {
                            Value& slot = (*inv.hash())[c.toStr()];
                            if (slot.t != VT::Array || !slot.arr()) { slot = Value::array(); slot.itemized = true; }
                            slot.arr()->push_back(sv);
                        }
                    } else { // key path: descend/autovivify nested hashes, push at the leaf
                        if (!c.arr() || c.arr()->empty()) continue;
                        // mutable cursor for the descent; the copy shares inv's
                        // hash shared_ptr, so the autovivified writes still land in
                        // the caller's container (see the same pattern in Part3)
                        Value invLocal = inv;
                        Value* curH = &invLocal;
                        for (size_t k = 0; k + 1 < c.arr()->size(); k++) {
                            Value& slot = (*curH->hash())[(*c.arr())[k].toStr()];
                            if (slot.t != VT::Hash || !slot.hash()) { slot = Value::makeHash(); slot.itemized = true; }
                            curH = &slot;
                        }
                        Value& slot = (*curH->hash())[c.arr()->back().toStr()];
                        if (slot.t != VT::Array || !slot.arr()) { slot = Value::array(); slot.itemized = true; }
                        slot.arr()->push_back(sv);
                    }
                }
            }
            return inv;
        }
        if (m == "toggle" && inv.t == VT::Hash) { // Any.toggle works over .list
            Value lst = methodCall(inv, "list", ValueList{});
            return methodCall(lst, "toggle", args, rwArgs);
        }
        if (m == "antipairs" && inv.t == VT::Hash) { // (value => key) pairs, like invert
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            for (auto& kv : *inv.hash()) {
                Value p = Value::pair(kv.second.toStr(), hashEntryKey(inv, kv.first, kv.second));
                if (kv.second.t != VT::Str) p.setPairKey(kv.second); // numeric value -> numeric key
                out.arr()->push_back(std::move(p));
            }
            return out;
        }
        if (m == "pairs" || m == "kv" || m == "antipairs") {
            Value out = Value::array(); out.isList = true; out.s = "Seq";
            if (inv.t == VT::Hash) {
                for (auto& kv : *inv.hash()) {
                    Value key = hashEntryKey(inv, kv.first, kv.second);
                    if (m == "kv") { out.arr()->push_back(key); out.arr()->push_back(kv.second); }
                    // (Hash antipairs answered by its own arm above)
                    else { Value p = hashEntryPair(inv, kv.first, kv.second);
                           // …and a STR key of an object hash needs recovering
                           // too: the payload indexes by identity (`Str|a`)
                           if (key.t != VT::Str) p.setPairKey(std::move(key));
                           else p.s = key.s;
                           out.arr()->push_back(std::move(p)); }
                }
            } else {
                // an ARRAY's element is a container, so a nested Array or Hash
                // comes out itemized: `[[1, 2], 3].kv` is (0, $[1, 2], 1, 3)
                // (a List's elements are bare values, and stay as they are)
                if (inv.t == VT::Array && !inv.isList)
                    for (auto& e : items)
                        if ((e.t == VT::Array || e.t == VT::Hash) && !e.itemized) e.itemized = true;
                for (size_t i = 0; i < items.size(); i++) {
                    if (m == "kv") { out.arr()->push_back(Value::integer((long long)i)); out.arr()->push_back(items[i]); }
                    else if (m == "antipairs") { // value => index
                        Value p = Value::pair(items[i].toStr(), Value::integer((long long)i));
                        p.setPairKey(items[i]);
                        out.arr()->push_back(p);
                    }
                    else {
                        Value p = Value::pair(std::to_string(i), items[i]);
                        p.setPairKey(Value::integer((long long)i)); // Int keys
                        out.arr()->push_back(p);
                    }
                }
            }
            return out;
        }
        // mutators on real arrays
        if (inv.t == VT::Array && inv.arr()) {
            // a List (or Slip) has a fixed size — the resizing mutators die.
            // Rakudo's message names 'List' even for a Slip invocant; splice is
            // a DISPATCH failure there (List has no splice candidates, only the
            // proto), so its message differs. Seq/Uni/Junction/Capture-tagged
            // arrays are excluded — they have their own (unfixed) stories.
            if (inv.isList && inv.enumName().empty() &&
                (inv.s.empty() || inv.s == "Slip")) {
                if (m == "push" || m == "append" || m == "pop" || m == "unshift" ||
                    m == "prepend" || m == "shift")
                    throwTyped("X::Immutable", {{"method", m}, {"typename", "List"}},
                        "Cannot call '" + m + "' on an immutable 'List'");
                if (m == "splice") {
                    std::string sig = "splice(List:D";
                    for (auto& x : args)
                        sig += ", " + x.typeName() +
                               (x.t == VT::Type || x.t == VT::Any || x.t == VT::Nil ? ":U" : ":D");
                    throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                        "Cannot resolve caller " + sig + "); Routine does not have any candidates.  Is only the proto defined?"};
                }
            }
            // a native-typed array (`my str @a`, `my int @a`) takes what its
            // element takes (nativeElemStore): True as 1, 300 into an int8 as
            // 44, a Num into a num array and nothing else. A refusal is
            // X::TypeCheck naming push / unshift (`throws-like …, got => Str`)
            // and an unbox for append / prepend, as Rakudo words each.
            const std::string natT = elemTypeForStore(inv, false);
            const bool natArr = !natT.empty() && !typeNameLead(natT[0]) && isNativeTypeName(natT);
            auto natCheck = [&](Value& v) {
                if (!natArr) return;
                // …but a mixin over a Str (`"bar" but Type<words>`, highlighter's
                // tagged needle) is a Str with a role on it: its box is the string
                if (natT == "str" && v.t == VT::Object && v.obj() && v.obj()->hasBoxed &&
                    v.obj()->boxed().t == VT::Str)
                    return;
                nativeElemStore(natT, v, m == "push" || m == "unshift" ? 'p' : 'a', 0, m.s);
            };
            // a shaped array (`my @a[2;2]`) has fixed dimensions — size-changing
            // operations are illegal
            if (inv.shape() && !inv.shape()->empty()) {
                static const std::set<std::string> fixedIllegal = {
                    "push", "append", "pop", "unshift", "prepend", "shift",
                    "splice", "reverse", "rotate"};
                if (fixedIllegal.count(m))
                    throwTypedV("X::IllegalOnFixedDimensionArray", {{"operation", Value::str(m)}},
                                "Cannot " + m + " a fixed-dimension array");
            }
            // a BOXED typed array (`my Int @a`, `has Str @.d`) checks the same
            // way — that is the half natCheck left out, and it is why
            // `has Str @.data` silently accepted Ints (issue #63).
            const std::string boxedElem = elemTypeOf(inv);
            const std::string boxedSpec = ofTypeSmiley(inv.ofType()) ? boxedElem + ':' + ofTypeSmiley(inv.ofType()) : boxedElem;
            // Both checks see the value that ACTUALLY LANDS, so they run per
            // arm, after append/prepend's one-level flattening: `my int @a;
            // @a.append([1,2])` appends two ints and is legal (natCheck read
            // the raw argument and rejected the Array), while `my Int @a;
            // @a.push([1,2])` stores the Array itself and is not.
            auto elemCheck = [&](Value& v) {
                natCheck(v);
                if (!boxedElem.empty()) {
                    coerceElemValue(*this, boxedElem, v);   // `my Int() @a; @a.push: "3"`
                    checkElemType(boxedSpec, v, "");          // (`my Int:D @a; @a.push: Int` dies)
                }
            };
            // P3 (the no-crash contract): in parallel mode the structural
            // mutators below run under the array's stripe — unguarded
            // concurrent pushes are still a race for the USER's data (loss is
            // allowed), but vector growth can no longer corrupt the runtime.
            // Only the change itself: a `where` block, a coercion, a lazy
            // argument or `.grab({ … })` runs the user's code, and that takes
            // stripes of its own. Two threads, each pushing to its own array,
            // could wait for each other for ever.
            auto locked = [&] {
                Interpreter::ParStripe g(*this, inv.arr());
                if (RAKUPP_RACE_ON()) raceLenImpl(inv.arr(), raceResizes(m.s) ? RaceAcc::Write : RaceAcc::Read);
                return g;
            };
            // …and an argument that IS the array is read under it too (`@a.append(@a)`)
            auto lockedIfOwn = [&](const Value& a) {
                std::unique_lock<std::recursive_mutex> l;
                if (a.t == VT::Array && a.arr() == inv.arr() && !a.ext()) l = std::move(locked().l);
                return l;
            };
            const bool checksElems = natArr || !boxedElem.empty();
            // a native-int element array (`uint32 @W`) wraps each stored value to
            // its bit width (SHA1's `@W.push: S(...)` relies on uint32 overflow)
            auto natMask = [&](Value v) -> Value {
                if (natArr) return v;   // (natCheck converts what a native array takes)
                bool sign; int bits = Value::natWidthOfType(inv.ofType(), sign);
                if (bits > 0 && bits < 64 && (v.t == VT::Int || v.t == VT::Bool)) {
                    unsigned long long u = (unsigned long long)v.toInt() & ((1ULL << bits) - 1);
                    long long x = (sign && (u & (1ULL << (bits - 1)))) ? (long long)u - (long long)(1ULL << bits) : (long long)u;
                    return Value::integer(x);
                }
                // a boxed array's element is boxed: a native's tags stay behind
                // (`@a.push($an-int); @a[0] = 2**70` holds the big Int)
                if (v.natBits() && !isNativeTypeName(inv.ofType())) {
                    v.setNatBits(0); v.natSigned = v.natFloat = false;
                }
                return v;
            };
            // a stored Nil resets to the element default, as assignment does
            auto elemDef = [&](const Value& v) -> Value { return rtElementItem(nilElemDefault(v, inv)); };   // (…and the item an element is)
            // push/unshift add each argument as one element; append/prepend flatten
            // A SLIP argument SLIPS: `@a.push(Empty)` adds nothing and
            // `@a.push(slip(7, 8))` adds two elements, where an ordinary list
            // argument (`()`, `[]`) is one. append/prepend already flatten a
            // lone Positional, so only push/unshift had to say so — they
            // stored the Slip itself, which left `@a.push: Empty` one element
            // longer than Rakudo (roast S02-types/undefined-types.t) and, once
            // a typed array started checking its elements, made an Int array
            // reject the Empty it should have ignored. …and so does one in a
            // Scalar: Rakudo's push asks the value's type, through the
            // container, so `my $s = slip(1, 2); @a.push($s)` is [1, 2] (the
            // sub form already said so; `.append($s)` is one item).
            auto slipped = [](const ValueList& in) -> ValueList {
                bool any = false;
                for (auto& x : in) if (x.t == VT::Array && x.s == "Slip") { any = true; break; }
                if (!any) return in;
                ValueList out;
                for (auto& x : in)
                    if (x.t == VT::Array && x.s == "Slip") {
                        if (x.arr()) for (auto& y : *x.arr()) out.push_back(y);
                    }
                    else out.push_back(x);
                return out;
            };
            // each value checked, then added; a value refused leaves those before it in
            auto addAll = [&](ValueList vals) {
                if (!checksElems) {
                    auto g = locked();
                    for (auto& a : vals) inv.arr()->push_back(elemDef(m == "push" ? natMask(a) : a));
                }
                else for (auto& a : vals) {
                    Value v = m == "push" ? natMask(a) : a;
                    elemCheck(v);
                    v = elemDef(v);
                    auto g = locked();
                    inv.arr()->push_back(std::move(v));
                }
            };
            if (m == "push") { addAll(slipped(args)); return inv; } // returns the array (shared storage)
            // append/prepend follow the single-argument rule: a lone Positional arg is
            // treated as the list of values (flattened one level); multiple args are each
            // added as-is (nested lists preserved, exactly like push).
            auto appendValues = [this](ValueList& args) -> ValueList {
                // …but an ITEMIZED array is one item, not a list to flatten:
                // `@paths.append($[|@prefix, $node])` adds ONE path, which is how
                // ML::TriesWithFrequencies gathers its root-to-leaf paths.
                // (`push` never had to say so — it flattens nothing.)
                if (args.size() == 1 && (args[0].itemized || isJunction(args[0]))) return args;   // (a Junction is one too)
                if (args.size() == 1 && isMultiDimShaped(args[0]))
                    return shapedLeaves(args[0]);   // a shaped array appends its leaves
                if (args.size() == 1 && args[0].t == VT::Array && args[0].arr())
                    return soleListElems(*this, args[0]);   // one-level: the sole list's own elements
                // …and a sole RANGE contributes its VALUES, by the same
                // single-argument rule. `my Int @x; @x.append: $from .. $to` is
                // how Text::CSV builds a column range, and appending the Range
                // itself failed the element type check.
                if (args.size() == 1 && args[0].t == VT::Range) return args[0].flatten();
                // …and a sole HASH contributes its PAIRS — a Hash is Iterable,
                // so the single-argument rule spreads it exactly as it spreads
                // a list: `@a.append(%h)` adds one element per key (LA-22).
                if (args.size() == 1 && args[0].t == VT::Hash && args[0].hash() &&
                    (args[0].hashKind.empty() || args[0].hashKind == "Map")) {
                    ValueList out;
                    for (auto& kv : *args[0].hash()) {
                        Value p = hashEntryPair(args[0], kv.first, kv.second);
                        p.pairKeyRawM() = kv.second.elemKey();
                        out.push_back(p);
                    }
                    return out;
                }
                return args;               // 2+ args: each as-is
            };
            // An ENDLESS argument can never finish being appended: Rakudo
            // refuses `append` with X::Cannot::Lazy (sheet LA-22), and this
            // extends the same refusal to `prepend`, where Rakudo 2026.08
            // simply hangs — a hang is not a behaviour worth imitating
            // (REVIEW-GRAND's precedent for choosing the sane answer).
            // `push` is exempt: it adds the Range itself, unflattened.
            if (m == "append" || m == "push" || m == "prepend")
                for (auto& a : args)
                    if (isEndlessLazy(a) ||
                        (a.t == VT::Range && !a.rNum() && a.rTo() >= 9000000000000000000LL &&
                         (m != "push")))   // push adds the Range itself, unflattened
                        throwTyped("X::Cannot::Lazy", {{"action", m.s}},
                                   "Cannot " + m + " a lazy list onto an Array");
            auto valuesToAdd = [&] { auto own = lockedIfOwn(args.size() == 1 ? args[0] : Value()); return appendValues(args); };
            if (m == "append") { addAll(valuesToAdd()); return inv; }
            if (m == "unshift") { ValueList u; for (auto& a : slipped(args)) { elemCheck(a); u.push_back(elemDef(a)); }
                                  auto g = locked();
                                  inv.arr()->insert(inv.arr()->begin(), u.begin(), u.end()); return inv; }
            if (m == "prepend") { auto f = valuesToAdd(); for (auto& a : f) { elemCheck(a); a = elemDef(a); }
                                  auto g = locked();
                                  inv.arr()->insert(inv.arr()->begin(), f.begin(), f.end()); return inv; }
            // popping/shifting an EMPTY Array yields a FAILURE, not a bare
            // undefined value: it boolifies False — so `while @a.shift -> $x`
            // terminates, which is how Cro's router drains its handler queue —
            // but detonates with X::Cannot::Empty the moment the value is USED.
            if (m == "pop" || m == "shift") {
                for (auto& av : args)
                    if (av.t != VT::Pair)
                        throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                            "Cannot resolve caller " + m.s + "(Array:D, " + av.typeName() + ") — " + m.s + " takes no argument"};
                Value v;
                if (!takeArrayEnd(inv, m == "pop", v)) {
                    // the WHAT is the container's own type: `array[int]` for a native one
                    const std::string what = inv.typeName();
                    Value f = rakuppNewFailure();
                    (*f.hash())["exception"] = makeTypedEx("X::Cannot::Empty",
                        {{"action", Value::str(m)}, {"what", Value::str(what)}},
                        "Cannot " + m + " from an empty " + what);
                    (*f.hash())["message"] = Value::str("Cannot " + m + " from an empty " + what);
                    return f;
                }
                return v;
            }
            // `.grab` is `.pick` that CONSUMES: the drawn elements leave the
            // array. A bare grab answers one element (Nil on an empty array);
            // `.grab($n)`, `.grab(*)` and `.grab({…})` answer a Seq of up to
            // that many (sheet LA-25).
            if (m == "grab") {
                if (inv.ext() && isEndlessLazy(inv))
                    throwTyped("X::Cannot::Lazy", {{"action", "grab"}},
                               "Cannot grab from a lazy list");
                bool one = args.empty();
                bool all = !one && (args[0].t == VT::Whatever ||
                                    (args[0].t == VT::Type && args[0].s == "Whatever") ||
                                    (args[0].isNumeric() && std::isinf(args[0].toNum())));
                long long have = [&] { auto g = locked(); return (long long)inv.arr()->size(); }();
                long long n = one ? 1 : all ? have
                            : args[0].t == VT::Code
                                ? callCallable(args[0], ValueList{Value::integer(have)}).toInt()
                                : args[0].toInt();
                Value out = Value::seq();
                auto g = locked();
                for (long long k = 0; k < n && !inv.arr()->empty(); k++) {
                    size_t j = (size_t)(randDouble() * inv.arr()->size());
                    out.arr()->push_back((*inv.arr())[j]);
                    inv.arr()->erase(inv.arr()->begin() + j);
                }
                if (one) return out.arr()->empty() ? Value::nil() : (*out.arr())[0];
                return out;
            }
            if (m == "splice") { // .splice($start?, $count?, *@replacement) → the removed elements
                // a NATIVE array stores what it is given there and then, so a
                // lazy replacement list is refused, as its STORE refuses one
                static const std::set<std::string> kNative = {
                    "int", "int8", "int16", "int32", "int64", "uint", "uint8", "uint16", "uint32",
                    "uint64", "num", "num32", "num64", "str", "byte"};
                if (args.size() > 2 && kNative.count(inv.ofType()))
                    for (size_t k = 2; k < args.size(); k++) {
                        const Value& r = args[k];
                        if (((r.t == VT::Range || r.t == VT::Array) && r.b) || isEndlessLazy(r) ||
                            (r.t == VT::Range && isEndlessRange(r)))
                            throwTypedV("X::Cannot::Lazy",
                                        {{"action", Value::str("splice in")}},
                                        "Cannot splice in a lazy list");
                    }
                // a lazy array only holds a prefix — materialize enough to cover the window
                if (inv.ext()) {
                    long s0 = args.size() > 0 ? args[0].toInt() : 0;
                    materializeLazy(inv, args.size() > 1 ? (size_t)(std::max(0L, s0) + args[1].toInt()) : kDrainAll);
                }
                long n = [&] { auto g = locked(); return (long)inv.arr()->size(); }();
                // `*-2` / `{ $_ - 2 }` resolve against the length, like .head/.tail
                // do — .toInt() on a WhateverCode is 0, so `splice(*-2, *-1)` was
                // splicing nothing at the front.
                auto resolve = [&](const Value& a, long long sz) -> long {
                    if (a.t == VT::Whatever) return (long)sz;
                    if (a.t == VT::Code) { ValueList one{Value::integer(sz)}; return (long)callCallable(const_cast<Value&>(a), one).toInt(); }
                    return (long)a.toInt();
                };
                long start = args.size() > 0 ? resolve(args[0], n) : 0;
                // Both arguments are VALIDATED, and a bad one is THROWN, not
                // clamped: an offset outside 0..elems and a negative size are
                // each X::OutOfRange, named for the argument (sheet LA-24).
                if (start < 0 || start > n)
                    throwTypedV("X::OutOfRange",
                        {{"what", Value::str("Offset argument to splice")},
                         {"got", Value::integer(start)},
                         {"range", Value::str("0.." + std::to_string(n))}},   // Rakudo's is a Str
                        "Offset argument to splice out of range. Is: " + std::to_string(start) +
                            ", should be in 0.." + std::to_string(n));
                // the COUNT resolves against what is left after the start
                long count = args.size() > 1 ? resolve(args[1], n - start) : (n - start);
                if (count < 0)
                    throwTypedV("X::OutOfRange",
                        {{"what", Value::str("Size argument to splice")},
                         {"got", Value::integer(count)},
                         {"range", Value::str("0..^" + std::to_string(n - start))}},
                        "Size argument to splice out of range. Is: " + std::to_string(count) +
                            ", should be in 0..^" + std::to_string(n - start));
                count = std::min(count, n - start);   // a size past the end clamps
                Value removed = Value::array(); // the removed elements are an Array
                removed.ofTypeM() = inv.ofType(); // …of the SAME type as the source
                ValueList repl;
                for (size_t k = 2; k < args.size(); k++) {
                    // (a Nil ARGUMENT is Any, as any slurpy sees it; not the array's default)
                    if (args[k].t == VT::Nil) { repl.push_back(Value::typeObj("Any")); continue; }
                    // From 6.e an ITEMIZED array argument goes in whole: the
                    // point of writing `$[8, 9]` is to insert one element that
                    // happens to be an array, and before 6.e there was no way to
                    // say it — every replacement flattened.
                    if (sixE() && args[k].t == VT::Array && args[k].itemized) { repl.push_back(args[k]); continue; }
                    // a Hash is ONE replacement element in every language version,
                    // itemized or not: `@a.splice(1, 0, %h)` inserts the whole hash
                    // (only `|%h` flattens it — and as NAMED args, which splice
                    // ignores). Flattening a bare `%h` to its pairs scattered the
                    // record across the array — Crane's positional `add` splices a
                    // `$value` holding a Hash exactly this way.
                    if (args[k].t == VT::Hash) { repl.push_back(args[k]); continue; }
                    // an ENDLESS replacement can never be spliced in
                    if (isEndlessLazy(args[k]) ||
                        (args[k].t == VT::Range && !args[k].rNum() &&
                         args[k].rTo() >= 9000000000000000000LL))
                        throwTyped("X::Cannot::Lazy", {{"action", "splice in"}},
                                   "Cannot splice in a lazy list");
                    auto own = lockedIfOwn(args[k]);
                    for (auto& x : toList(args[k])) repl.push_back(x);
                }
                // a typed array checks its REPLACEMENTS before any of them lands
                // — a splice that dies leaves the array untouched — and says
                // so with its own exception (Rakudo: X::TypeCheck::Splice).
                // A NATIVE element type converts each one (True as 1) or
                // refuses it as an unboxing failure, as Rakudo does (X::AdHoc,
                // "This type cannot unbox to a native integer"), not as a
                // splice type check.
                if (std::string nt = elemTypeForStore(inv, false); !nt.empty() && !typeNameLead(nt[0]) && isNativeTypeName(nt))
                    for (auto& x : repl) nativeElemStore(nt, x, 'a');
                else if (std::string want = elemTypeOf(inv); !want.empty())
                    for (auto& x : repl) {
                        if (typeOrSubsetMatches(x, want)) continue;   // (Nil too: splice stores, it does not reset)
                        throwTypedV("X::TypeCheck::Splice",
                            // (Rakudo's splice names the TYPE it got, not the value:
                            // "expected Int but got Str (Str)")
                            {{"got", Value::typeObj(x.typeName())}, {"expected", Value::typeObj(want)}, {"action", Value::str("splice")}},
                            "Type check failed in splice; expected " + want +
                                " but got " + x.typeName() + " (" + x.typeName() + ")");
                    }
                auto g = locked();
                n = (long)inv.arr()->size();   // (another thread may have shortened it since)
                start = std::min(start, n);
                count = std::min(count, n - start);
                for (long k = 0; k < count; k++) removed.arr()->push_back((*inv.arr())[start + k]);
                inv.arr()->erase(inv.arr()->begin() + start, inv.arr()->begin() + start + count);
                inv.arr()->insert(inv.arr()->begin() + start, repl.begin(), repl.end());
                return removed;
            }
        }
        if (inv.t == VT::Hash && inv.hash()) {
            if (m == "exists") return Value::boolean(inv.hash()->count(a0().toStr()) > 0);
        }
    }

    // an undefined scalar still reports as a 1-item list for .elems (Any.elems == 1)
    if ((inv.t == VT::Any || inv.t == VT::Nil) && m == "elems") return Value::integer(1);
    // Any.* single-item list semantics: a scalar answers the list-y methods
    // as a one-element list (Rakudo's Any fallbacks): 5.sum == 5, "x".join eq "x"
    if (inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Str ||
        inv.t == VT::Bool || inv.t == VT::Complex || inv.t == VT::Match) {
        if (m == "join") return Value::str(inv.toStr());
        if (m == "sum") return inv.isNumeric() ? inv : Value::number(inv.toNum());
        if (m == "min" || m == "max") return inv;
        if (m == "minmax") {
            if (inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Str)   // 2.5.minmax is 2.5..2.5
                return rtRangeVal(inv, inv, false, false);
            long long v = inv.toInt();
            return Value::range(v, v, false, false);
        }
        if (m == "expmod" && args.size() >= 2) { // modular exponentiation (bigint-safe)
            if (inv.t == VT::Int && !inv.big() && args[0].t == VT::Int && !args[0].big() && args[0].i >= 0 &&
                args[1].t == VT::Int && !args[1].big() && args[1].i > 0) {
                const uint64_t m = (uint64_t)args[1].i, r = powModU64(magU(inv.i), (uint64_t)args[0].i, m);
                return Value::integer((long long)(inv.i < 0 && r && (args[0].i & 1) ? m - r : r));
            }
            // (a Str, a Rat or a Num is its Int first, however long that is)
            auto whole = [&](Value v) {
                if (v.t == VT::Str || v.t == VT::Match) v = numifyStrOrThrow(v.toStr());
                if (v.t != VT::Int) { ValueList none; v = methodCall(v, "Int", none); }
                if (v.t != VT::Int) throw RakuError{Value::typeObj("X::AdHoc"), "expmod: not a number that has an Int"};
                return v.big() ? *v.big() : BigInt(v.toInt());
            };
            BigInt base = whole(inv);
            BigInt e = whole(args[0]);
            BigInt mod = whole(args[1]);
            // A modulus of zero or less has no residues to answer in; Rakudo
            // refuses it (libtommath's "Value out of range"), and answering, as
            // this did, gave 0 for 0 and -12 for `expmod(-3, 5, -7)`.
            if (mod.sign <= 0)
                throw RakuError{Value::typeObj("X::AdHoc"),
                                "expmod: the modulus must be positive, not " + mod.toString()};
            auto modOf = [&](const BigInt& x) { BigInt q, r; BigInt::divmod(x, mod, q, r); if (r.sign < 0) r = r + mod; return r; };
            // A NEGATIVE exponent asks for the modular inverse raised to |e|
            // (Math::NumberTheory's modular-inverse is `power-mod($k, -1, $n)`).
            // Halving a negative `e` in the square-and-multiply below just ran the
            // |e| = 1 case and answered the base itself.
            if (e.sign < 0) {
                if (mod.abs().fitsLL() && mod.abs().toLL() == 1) return Value::integer(0);
                // extended Euclid over the residue: x with (base·x) ≡ 1 (mod m)
                BigInt m = mod.abs(), a = modOf(base);
                BigInt old_r = a, r0 = m, old_s(1), s0(0);
                while (!r0.isZero()) {
                    BigInt q, rem; BigInt::divmod(old_r, r0, q, rem);
                    old_r = r0; r0 = rem;
                    BigInt ns = old_s - q * s0; old_s = s0; s0 = ns;
                }
                if (!(old_r.fitsLL() && old_r.toLL() == 1))
                    throw RakuError{Value::typeObj("X::AdHoc"),
                                    "expmod: " + base.toString() + " has no inverse modulo " +
                                    mod.toString()};
                BigInt q, inv; BigInt::divmod(old_s, m, q, inv);
                if (inv.sign < 0) inv = inv + m;
                base = inv;
                e = e.abs();
            }
            const BigInt result = powMod(base, e, mod);
            return result.fitsLL() ? Value::integer(result.toLL()) : Value::bigint(result);
        }
    }
    // $x.take — the method form of take
    if (m == "take") {
        if (tctx().gatherStack.empty())
            throw RakuError{Value::typeObj("X::ControlFlow"), "take without gather"};
        auto& coll = *tctx().gatherStack.back();
        coll.push_back(inv);
        if (tctx().curGather && tctx().gatherStack.size() == 1) { gatherTakeYield(coll); return inv; }   // see gatherTake
        size_t lim = tctx().gatherLimits.empty() ? 0 : tctx().gatherLimits.back();
        if (lim && coll.size() >= lim) throw StopGatherEx{};
        return inv;
    }
    if (m == "pick" || m == "roll") {
        if (inv.t == VT::Type && inv.s == "Order") { // built-in enum: its three values
            Value l = Value::array({Value::orderVal(-1), Value::orderVal(0), Value::orderVal(1)}); l.isList = true;
            return methodCall(l, m, args);
        }
        if (inv.t != VT::Type) { // any scalar picks from a one-element pool: 42.pick == 42
            Value l = Value::array({inv}); l.isList = true;
            return methodCall(l, m, args);
        }
    }
    // Cool list methods on a scalar treat it as a one-element list:
    // 5.unique is (5,), 5.permutations is ((5,),), 5.classify{…} groups the one
    // element. Whitelisted so a genuine typo still errors.
    if (inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Str ||
        inv.t == VT::Bool || inv.t == VT::Complex) {
        static const std::set<std::string> listCool = {
            "unique", "squish", "repeated", "permutations", "combinations",
            "classify", "categorize", "rotor", "batch",
            "chrs", // `(65).chrs` is "A" — one codepoint is a one-element list
        };
        if (listCool.count(m)) {
            // toList keeps a plain scalar as one item but expands a Blob/Buf to
            // its bytes (`$blob.rotor(3, :partial)` in Base64 chunks byte-wise)
            Value l = Value::array(); *l.arr() = toList(inv); l.isList = true;
            return methodCall(l, m, std::move(args), rwArgs);
        }
    }
    // Real numification protocol: built-in numerics answer .Bridge with a Num
    if (m == "Bridge" && (inv.t == VT::Int || inv.t == VT::Num || inv.t == VT::Rat || inv.t == VT::Bool))
        return Value::number(inv.toNum());
    // …and a class that DOES Real without writing its own `.Bridge` inherits
    // the role's default, which delegates to `.Num`. It was X::Method::NotFound
    // (S32-num/real-bridge.t, "Real.Bridge delegates to Num").
    //
    // Only for Real. A `Cool` class with a `.Numeric` of its own — S32-trig's
    // NotComplex, whose .Numeric is a COMPLEX — must keep answering "no such
    // method" here, because that refusal is what sends numValueOf on to
    // `.Numeric` and keeps the imaginary part.
    if (m == "Bridge" && inv.t == VT::Object && inv.obj() && inv.obj()->cls &&
        !inv.obj()->cls->findMethod("Bridge")) {
        bool isReal = false;
        for (ClassInfo* c = inv.obj()->cls.get(); c && !isReal; c = c->parent.get()) {
            if (c->name == "Real" || c->nativeParent == "Real") isReal = true;
            if (c->doneRoles.count("Real")) isReal = true;
        }
        if (isReal) return Value::number(methodCall(inv, "Num", ValueList{}).toNum());
    }
    // `has $.b handles *` — the CATCH-ALL delegation, and only that: it is a
    // fallback for names nothing else answers, so it belongs at the end of the
    // ladder. Named delegations (`handles <m1 m2>`) are real methods and are
    // resolved up front, in methodCallPart2's user-object block.
    if (auto r = catchAllDelegation(inv, m, args, rwArgs)) return r;
    // Real-role bridge: an object whose class defines .Bridge (`class F does Real
    // { method Bridge() {…} }`) answers unknown methods through the bridged
    // value — .succ/.Int/.Bool/.sqrt/… all come from Real via the bridge.
    if (inv.t == VT::Object && inv.obj() && inv.obj()->cls && m != "Bridge") {
        if (Value* br = inv.obj()->cls->findMethod("Bridge")) {
            Value bv = invokeMethod(*br, inv, {});
            return methodCall(bv, m, std::move(args), rwArgs);
        }
    }
    // `.emit` / `.take` inside a supply/react block (or gather) act on the topic:
    // `.emit` == `emit $_`, `.take` == `take $_`. Cro emits its response with
    // `.emit; done;`. Only a fallback — `.done` is NOT routed (it is a real method
    // on Supplier/Channel/Promise, and Cro uses the `done` statement, not `.done`).
    if ((m == "emit" || m == "take") &&
        (!tctx().tapStack.empty() || !reactStack_.empty() || !tctx().gatherStack.empty())) {
        auto it = builtins_.find(m);
        if (it != builtins_.end()) { ValueList a2{inv}; return it->second(*this, a2); }
    }
    // Universal fallbacks from Mu/Any, reached only once nothing above claimed
    // the name — so a real .join/.Capture/.bless still wins.
    //
    // `.tree` of a non-Iterable — a scalar, a type object, Nil — is the value
    // itself: there is nothing to descend into (Nil-Any sheet NA-44).
    if (m == "tree" && inv.t != VT::Array && inv.t != VT::Range && inv.t != VT::Hash)
        return inv;
    // `.ACCEPTS` is the smartmatch's right-hand side asking about its left, so
    // `$x.ACCEPTS($y)` IS `$y ~~ $x`. Every built-in matcher (Bool, the
    // numerics, a type object, a Regex) has its own arm earlier; this is Mu's,
    // reached only when nothing claimed the name, and it is how an instance of
    // a user class answers at all — it used to be a missing method
    // (Nil-Any sheet NA-46). Nil keeps its own answer: roast's nil.t asserts
    // `Nil.ACCEPTS(Any) === Nil`, and the trailing Nil fallback gives it.
    if (m == "ACCEPTS" && !args.empty() && inv.t != VT::Nil)
        return smartmatchValue("~~", args[0], inv);
    // `Any.join` treats the invocant as the ONE-element list it is: `3.join("-")`
    // is "3", and the separator never gets a chance to appear.
    // …and a TYPE OBJECT joins to the empty string (with the uninitialized
    // warning strOf raises), exactly as the one-element list of it would:
    // `Any.join` is "" (Nil-Any sheet NA-41). It used to be a missing method.
    if (m == "join") {
        if (!args.empty() && (args[0].t == VT::Type || args[0].t == VT::Any || args[0].t == VT::Nil))
            throw RakuError{Value::typeObj("X::TypeCheck::Binding::Parameter"),
                "Type check failed in binding to parameter '$separator'; expected Str but got " +
                args[0].typeName() + " (" + args[0].gist() + ")"};
        return Value::str(strInStrContext(inv));
    }
    // `Any.Capture` unpacks a value into its parts: an undefined one has none,
    // a Complex is its :re/:im, a Blob its bytes, an object its public
    // attributes. Only a plain scalar has nothing to unpack, and Rakudo says so
    // rather than inventing an empty Capture.
    if (m == "Capture") {
        Value c = Value::array(); c.hashKind = "Capture"; c.itemized = true;
        // code, Whatevers and Failures have nothing to unpack either
        if (inv.t == VT::Whatever || inv.t == VT::Code ||
            (inv.t == VT::Type && inv.s == "Failure") ||
            (inv.t == VT::Hash && inv.hashKind == "Failure"))
            throw RakuError{Value::typeObj("X::Cannot::Capture"),
                            "Cannot unpack or Capture `" + inv.gist() + "`."};
        if (inv.t == VT::Any || inv.t == VT::Nil || inv.t == VT::Type) return c;
        if (inv.t == VT::Complex) {
            Value im = Value::pair("im", Value::number(inv.im())); im.namedArg = true;
            Value re = Value::pair("re", Value::number(inv.n)); re.namedArg = true;
            c.arr()->push_back(im); c.arr()->push_back(re);
            return c;
        }
        if (inv.t == VT::Str && (inv.hashKind == "Buf" || inv.hashKind == "Blob"))
            { *c.arr() = inv.blobList(); return c; }
        // a Pair unpacks like any object, into its public attributes:
        // `('OH' => 'HAI').Capture` is `\(:key<OH>, :value<HAI>)` (Rakudo;
        // S02-types/capture.t reads `$c<key>`). It used to be the "cannot
        // unpack" error below.
        if (inv.t == VT::Pair) {
            Value k = Value::pair("key", Value::str(inv.s)); k.namedArg = true;
            Value v = Value::pair("value", inv.pairVal() ? *inv.pairVal() : Value::any()); v.namedArg = true;
            c.arr()->push_back(k); c.arr()->push_back(v);
            return c;
        }
        if (inv.t == VT::Object && inv.obj()) {
            std::vector<std::string> names;
            for (auto&& kv : inv.obj()->attrs) names.push_back(kv.first);
            std::sort(names.begin(), names.end());
            for (auto& n : names) { Value np = Value::pair(n, inv.obj()->attrs[n]); np.namedArg = true; c.arr()->push_back(std::move(np)); }
            return c;
        }
        // the builtin classes unpack like any object, into their public
        // attributes — each read through its accessor (S02-types/capture.t)
        static const std::map<std::string, std::vector<const char*>> kPublicAttrs = {
            {"Rat", {"denominator", "numerator"}},
            {"RatStr", {"denominator", "numerator"}},
            {"FatRat", {"denominator", "numerator"}},
            {"DateTime", {"day", "hour", "minute", "month", "second", "timezone", "year"}},
            {"Date", {"day", "month", "year"}},
            {"Duration", {"tai"}}, {"Instant", {"tai"}},
            {"Promise", {"status"}},
            {"IO::Path", {"CWD", "path"}},
            {"Proc", {"command", "exitcode", "pid", "signal"}},
            {"IO::Handle", {"chomp", "encoding", "nl-in", "nl-out", "path"}},
        };
        auto pa = kPublicAttrs.find(inv.typeName());
        if (pa != kPublicAttrs.end()) {
            for (const char* n : pa->second) {
                Value v;
                try { v = methodCall(inv, n, ValueList{}); } catch (RakuError&) { continue; }
                Value p = Value::pair(n, v); p.namedArg = true;
                c.arr()->push_back(p);
            }
            return c;
        }
        // a Channel or Supply is the list of what it delivers
        if (inv.typeName() == "Channel" || inv.typeName() == "Supply")
            return methodCall(methodCall(inv, "list", ValueList{}), "Capture", ValueList{});
        throw RakuError{Value::typeObj("X::Cannot::Capture"),
                        "Cannot unpack or Capture `" + inv.gist() + "`."};
    }
    // `.Failure` wraps the value in an unthrown Failure carrying it as the
    // payload of an X::AdHoc — `fail $x` spelled as a coercion. It lives on
    // Cool, and only on Cool: Roast's currying helpers ask `$code.can('Failure')`
    // to decide whether a Failure was mixed in, so answering for a Code made
    // every priming test take the failure branch.
    if (m == "Failure" &&
        (inv.isNumeric() || inv.t == VT::Str || inv.t == VT::Match ||
         inv.t == VT::Array || inv.t == VT::Range || inv.t == VT::Complex ||
         (inv.t == VT::Hash && (inv.hashKind.empty() || inv.hashKind == "Hash" || inv.hashKind == "Map")))) {
        Value f = rakuppNewFailure();
        (*f.hash())["exception"] = Value::typeObj("X::AdHoc");
        (*f.hash())["message"] = Value::str(strOf(inv));
        (*f.hash())["payload"] = inv;
        return f;
    }
    // `Mu.bless` on a built-in value makes a fresh, default instance of its type
    // — `3.bless` is 0, not "no such method".
    if (m == "bless") return methodCall(Value::typeObj(inv.typeName()), "new", std::move(args), rwArgs);
    return std::nullopt;   // not handled here — fall through to the caller's tail
}

} // namespace rakupp
