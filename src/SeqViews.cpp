// The Seqs that are VIEWS of another list: `.unique`, `.squish`, `.repeated`,
// `.toggle`, `.produce`, `.head(*-N)`, `.slice` and the two-list operators
// `Z` and `roundrobin`.
//
// A view reads its source when it is read itself, one element a pull, as
// Rakudo's iterators do: `for $src.unique {…}` runs the source and then the
// body for each element, `.first` and `[0]` run it as far as their answer, and
// a view nobody reads runs nothing. One reader (Pull) and one constructor
// (viewOver) for all of them, so a view streams over whatever produces its
// source (an endless list, a gather, a handle's lines, a map over an Array)
// without saying so, and what it has read is dropped the way a map's is.
//
// The member that cannot work this way says so where it is asked: a method
// that needs the end of the list first (`sort`, `reverse`, `tail`) is no view,
// and seqViewMethod answers false for it.
#include "MethodCallSegment.h"

namespace rakupp {

namespace {

// One reader of a list, an element a pull, by its own count. Over a list with
// a producer it asks for no more than it hands out, and what it has handed out
// goes when nobody else holds the source (lazyViewSource); over a list that is
// all there it counts along its elements.
struct Pull {
    Interpreter* I = nullptr;
    Value src;            // the list with a producer, or
    ValueList items;      // the elements of one that is all there
    bool lazy = false;
    size_t i = 0;
    // How many more elements the source may be asked for in one go: what the
    // view's own reader asked it for, when the view only computes (viewOver).
    // A gather hands them over in one switch instead of one each.
    size_t want = 1;
    // the element `ahead` places past the next one, without taking it
    bool peek(Value& out, size_t ahead = 0) {
        if (!lazy) {
            if (i + ahead >= items.size()) return false;
            out = items[i + ahead];
            return true;
        }
        // (asked for `want` only when the one wanted is not in hand: topping the
        // buffer up by one on every call is a switch an element again)
        const bool inHand = i + ahead - static_cast<LazySeqState*>(src.ext().get())->dropped < src.arr()->size();
        const size_t off = lazyViewSource(*I, src, i, inHand ? ahead + 1 : std::max(ahead + 1, want));
        if (i + ahead - off >= src.arr()->size()) return false;
        out = (*src.arr())[i + ahead - off];
        return true;
    }
    bool next(Value& out) {
        if (!peek(out)) return false;
        i++;
        return true;
    }
};
using PullP = std::shared_ptr<Pull>;

PullP pullOf(Interpreter& I, const Value& inv, ValueList* items) {
    auto p = std::make_shared<Pull>();
    p->I = &I;
    if (items) p->items = std::move(*items);
    else { p->src = inv; p->src.itemized = false; p->lazy = true; }
    return p;
}

// A callback of the producer the program could watch run: a block, a routine
// of its own, compiled or not. (An operator handed over as itself has nothing
// to watch.)
bool watchable(const Value& fn) {
    return fn.t == VT::Code && fn.code() && fn.code()->ci().programCode();
}

} // namespace

// How many values a reducer takes a step: its required positionals, or its
// placeholders. Two is the plain fold; more is N-1 new elements a step.
size_t reducerArity(const Value& fn) {
    size_t arity = 0;
    if (!fn.code()) return arity;
    if (fn.code()->ci().params && !fn.code()->ci().params->empty()) {
        for (auto& pp : *fn.code()->ci().params)
            if (!pp.named && !pp.slurpy && !pp.optional && !pp.defaultVal) arity++;
    } else
        for (auto& ph : fn.code()->ci().placeholders)
            if (!ph.empty() && ph.find(':') == std::string::npos) arity++;
    return arity;
}
// A RIGHT-associative operator folds from the right: `.reduce(&[**])` is
// 2**(3**4), not (2**3)**4. `&[OP]` callables carry their name, which is the
// only place the associativity is recorded.
bool Interpreter::foldsFromRight(const Value& f) {
    if (f.t != VT::Code || !f.code()) return false;
    if (f.code()->ci().assocRight) return true;   // `sub f is assoc<right>`
    const std::string& n = f.code()->ci().name;
    if (n.rfind("infix:<", 0) != 0 || n.size() < 9) return false;
    const std::string op = n.substr(7, n.size() - 8);
    return op == "**" || op == "=>" || rightAssocOps_.count(op) > 0;
}

// What a view IS follows from what it reads. `kind` says how its end relates
// to its source's:
//   'e'  one answer (or more) for each element: endless over an endless source
//   's'  some of the elements: over an endless source it may end, or not
//   'x'  it ends by its own count: never endless, never lazy
void LazySeqState::viewOf(const LazySeqState* src, char kind) {
    dropsRead = true;
    if (!src) {   // a list that is all there: not lazy, and read whole by whatever wants a list
        finiteChain = mapView = true;
        return;
    }
    const bool endless = src->infinite || src->overEndless;
    streaming = src->streaming; finiteSource = src->finiteSource;
    if (kind == 'x') {
        gatherSeq = src->gatherSeq && !src->exhausted;
        finiteChain = mapView = !gatherSeq;
        return;
    }
    gatherSeq = src->gatherSeq; declaredLazy = src->declaredLazy; finiteChain = src->finiteChain;
    mapView = src->finiteChain;
    if (kind == 'e') { infinite = endless; overEndless = src->overEndless; }
    else overEndless = endless;
}

namespace {

using Step = std::function<bool(Pull&, ValueList&)>;

// `batch`: the view only computes, and yields no more than it reads, so the
// source may be read as far ahead as the view's reader has asked the view for
// (never past what that reader will need, and nothing shows the difference).
Value viewOver(const Value& inv, const PullP& pull, char kind, Step step, bool batch = false) {
    Value out = Value::array(); out.isList = true; out.s = "Seq";
    auto st = std::make_shared<LazySeqState>();
    st->viewOf(pull->lazy ? static_cast<const LazySeqState*>(inv.ext().get()) : nullptr, kind);
    LazySeqState* stp = st.get();
    st->appendNext = [pull, stp, batch, step = std::move(step)](ValueList& cache) -> bool {
        pull->want = batch ? std::max<size_t>(1, std::min<size_t>(stp->pullHint, 4096)) : 1;
        stp->pullHint = 0;
        return step(*pull, cache);
    };
    out.extM() = st;
    return out;
}

// `:as` and `:with`, as `.unique`, `.squish` and `.repeated` take them
struct KeyFns {
    Value asF, withF;
    explicit KeyFns(const ValueList& args) {
        for (auto& a : args)
            if (a.t == VT::Pair && a.pairVal() && a.pairVal()->t == VT::Code) {
                if (a.s == "as") asF = *a.pairVal();
                else if (a.s == "with") withF = *a.pairVal();
            }
    }
    bool any() const { return asF.t == VT::Code || withF.t == VT::Code; }
    Value keyOf(Interpreter& I, const Value& v) const { return asF.t == VT::Code ? I.callCallable(asF, ValueList{v}) : v; }
};

} // namespace

// The view `m` makes of `inv`, in `out`; false when `m` is no view, or not one
// with these arguments. `items` are the elements of a list that is all there
// (they are taken); without them `inv` is a list with a producer.
//
// A view of a list that is all there, with no callback the program could
// watch, has nothing to show for being read later: it is read here, at once.
bool Interpreter::seqViewMethod(const Value& inv, ValueList* items, std::string_view m, const ValueList& args, Value& out) {
    Interpreter* I = this;
    bool watched = false;   // a callback the program could watch run
    // The view, from its step: over a list that is all there with nothing to
    // watch, the step run to its end here; otherwise a Seq that runs it as it
    // is read (reading its source ahead only when it has no callback: `batch`).
    auto finish = [&](char kind, Step step, const char* type) {
        if (items && !watched) {
            Pull p; p.I = this; p.items = std::move(*items);
            Value v = Value::array(); v.isList = true; v.s = type;
            while (step(p, *v.arr())) {}
            out = std::move(v);
            return true;
        }
        out = viewOver(inv, pullOf(*this, inv, items), kind, std::move(step), kind != 'x' && !watched);
        return true;
    };
    if (m == "unique" || m == "repeated") {
        // `:as(&mapper)` compares mapped keys; `:with(&eq)` is the comparison
        // itself, a scan of what was kept. Without it identity decides (===:
        // 1, "1" and 1.0 are three).
        struct St { KeyFns f; std::set<std::string> seen; ValueList kept; bool dups; St(const ValueList& a, bool d) : f(a), dups(d) {} };
        auto s = std::make_shared<St>(args, m == "repeated");
        watched = s->f.any();
        return finish('s', [I, s](Pull& p, ValueList& o) {
            Value v;
            while (p.next(v)) {
                Value k = s->f.keyOf(*I, v);
                bool dup = false;
                if (s->f.withF.t == VT::Code) {
                    for (auto& kk : s->kept) {
                        // (`.unique` asks (new, kept), `.repeated` (kept, new))
                        if (I->callCallable(s->f.withF, s->dups ? ValueList{kk, k} : ValueList{k, kk}).truthy()) { dup = true; break; }
                    }
                    if (!dup) s->kept.push_back(k);
                }
                else dup = !s->seen.insert(whichOf(k)).second;
                if (dup == s->dups) { o.push_back(std::move(v)); return true; }
            }
            return false;
        }, m == "repeated" ? "Seq" : "");
    }
    if (m == "squish") {
        // adjacent duplicates collapse; `:with` is called (PREVIOUS, CURRENT),
        // once a pair, and `:as` once an element (squish.t counts both)
        struct St { KeyFns f; bool first = true; Value prev; explicit St(const ValueList& a) : f(a) {} };
        auto s = std::make_shared<St>(args);
        watched = s->f.any();
        return finish('s', [I, s](Pull& p, ValueList& o) {
            Value v;
            while (p.next(v)) {
                Value k = s->f.keyOf(*I, v);
                const bool keep = s->first ||
                    !(s->f.withF.t == VT::Code ? I->callCallable(s->f.withF, ValueList{s->prev, k}).truthy()
                                               : applyArith("===", k, s->prev).truthy());
                s->prev = std::move(k); s->first = false;
                if (keep) { o.push_back(std::move(v)); return true; }
            }
            return false;
        }, "");
    }
    if (m == "toggle") {
        // ON: hand on while cond(v) is true; the first false value flips OFF
        // (not handed on) and uses the condition up. OFF: skip while false;
        // the first true value flips ON (handed on) and uses it up. Out of
        // conditions the state stays: ON hands on the rest, OFF is the end.
        struct St { bool on = true; ValueList conds; size_t ci = 0; };
        auto s = std::make_shared<St>();
        for (auto& a : args) {
            if (a.t == VT::Pair && a.s == "off") s->on = !(a.pairVal() && a.pairVal()->truthy());
            else if (a.t == VT::Code) { s->conds.push_back(a); watched = watched || watchable(a); }
        }
        // (it may end before its source does, so it is no endless list even over one: 'x')
        return finish('x', [I, s](Pull& p, ValueList& o) {
            Value v;
            while (s->on || s->ci < s->conds.size()) {
                if (!p.next(v)) return false;
                if (s->ci < s->conds.size()) {
                    const bool c = predAnswerTruthy(*I, I->callCallable(s->conds[s->ci], ValueList{v}), v);
                    if (s->on) { if (!c) { s->on = false; s->ci++; continue; } }
                    else if (c) { s->on = true; s->ci++; }
                    else continue;
                }
                o.push_back(std::move(v));
                return true;
            }
            return false;
        }, "");
    }
    // (an N-ary producer, and one that folds from the right, need the list's end: no view)
    if (m == "produce" && !args.empty() && args[0].t == VT::Code && reducerArity(args[0]) <= 2 && !foldsFromRight(args[0])) {
        // The running reductions, one BEHIND what has been computed, as
        // Rakudo's: a pull reads the next element and reduces it in before it
        // hands on the value before. So `last` in the block ends the list and
        // drops the value it was called with: `(2, 3, 4, 5).produce({ last if
        // $^a > 7; $^a + $^b })` is (2 5).
        struct St { Value fn, acc; bool started = false, done = false; };
        auto s = std::make_shared<St>();
        s->fn = args[0];
        watched = watchable(s->fn);
        return finish('e', [I, s](Pull& p, ValueList& o) {
            if (s->done) return false;
            if (!s->started) {
                if (!p.next(s->acc)) { s->done = true; return false; }
                s->started = true;
            }
            Value v;
            if (!p.next(v)) { s->done = true; o.push_back(s->acc); return true; }
            Value nxt;
            try { nxt = I->callCallable(s->fn, ValueList{s->acc, v}); }
            catch (LastEx& le) { if (!le.label.empty()) throw; s->done = true; return false; }
            o.push_back(std::move(s->acc));
            s->acc = std::move(nxt);
            return true;
        }, "Seq");
    }
    if (items) return false;   // (the rest are views of a list with a producer: one that is all there has arms of its own)
    if (m == "head" && args.size() == 1 && args[0].t == VT::Int) {   // the first n, read as they are asked for
        const size_t n = (size_t)std::max(0LL, args[0].toInt());
        out = viewOver(inv, pullOf(*this, inv, nullptr), 'x', [n](Pull& p, ValueList& o) {
            Value v;
            if (p.i >= n || !p.next(v)) return false;
            o.push_back(std::move(v));
            return true;
        });
        return true;
    }
    if (m == "head" && args.size() == 1 && args[0].t == VT::Code) {
        // `.head(*-N)`: all but the last N. An element goes on once N more
        // have been read behind it.
        const long long back = -callCallable(args[0], ValueList{Value::integer(0)}).toInt();
        if (back < 0) return false;
        out = viewOver(inv, pullOf(*this, inv, nullptr), 'e', [back](Pull& p, ValueList& o) {
            Value v;
            if (!p.peek(v, (size_t)back) || !p.next(v)) return false;
            o.push_back(std::move(v));
            return true;
        });
        return true;
    }
    if (m == "tail" && args.size() == 1 && args[0].t == VT::Int) {
        // the last n: nothing is read until it is read itself, and then all of
        // its source is (one that may never end refuses, where it always did)
        auto* src = static_cast<const LazySeqState*>(inv.ext().get());
        if (src->infinite || src->overEndless || src->declaredLazy || src->iterObj.t == VT::Object) return false;
        const size_t n = (size_t)std::max(0LL, args[0].toInt());
        auto last = std::make_shared<ValueList>();
        auto at = std::make_shared<size_t>(SIZE_MAX);
        out = viewOver(inv, pullOf(*this, inv, nullptr), 'x', [n, last, at](Pull& p, ValueList& o) {
            if (*at == SIZE_MAX) {
                Value v;
                p.want = 4096;
                while (p.next(v)) { last->push_back(std::move(v)); if (last->size() > 2 * n + 64) last->erase(last->begin(), last->end() - (std::ptrdiff_t)n); }
                *at = last->size() > n ? last->size() - n : 0;
            }
            if (*at >= last->size()) return false;
            o.push_back((*last)[(*at)++]);
            return true;
        });
        return true;
    }
    if (m == "slice" && !args.empty()) {
        // the elements at these positions, when they are asked for in order:
        // read as far as each one, and no further than the last
        auto want = std::make_shared<std::vector<size_t>>();
        for (auto& a : args) {
            if (a.t != VT::Int || a.toInt() < 0 || (!want->empty() && (size_t)a.toInt() <= want->back())) return false;
            want->push_back((size_t)a.toInt());
        }
        auto k = std::make_shared<size_t>(0);
        out = viewOver(inv, pullOf(*this, inv, nullptr), 'x', [want, k](Pull& p, ValueList& o) {
            Value v;
            if (*k >= want->size()) return false;
            while (p.i < (*want)[*k]) if (!p.next(v)) return false;
            if (!p.next(v)) return false;
            ++*k;
            o.push_back(std::move(v));
            return true;
        });
        return true;
    }
    return false;
}

} // namespace rakupp
