// Which.cpp — the one home for identity: what `.WHICH` answers, whether that is
// an ObjAt or a ValueObjAt, and the key a Set, Bag or Mix files an element under.
// Split out of Builtins.cpp, whose size it was; `===`, `.unique`, object hashes
// and `(elem)` all ask whichOf.
#include "BuiltinsParts.h"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>

namespace rakupp {

// An object's WHICH is a SERIAL, not its address. Bodies come back from the
// slab pool, so a temporary's address was the next one's: `(1,2).WHICH eq
// ('1','2').WHICH` and `Foo.new.WHICH eq Foo.new.WHICH` were True, and
// `(^3).map({ [$_].WHICH }).unique` had one element, where Rakudo's three
// (#221). A body gets its serial the first time a WHICH asks for it and keeps
// it while it lives; its death (whichForget, from the release path, which the
// kPayWhichId bit sends here) gives the address back without the serial. The
// table is never destroyed: bodies still die during static destruction.
static std::atomic<std::uint64_t> g_whichSerial{0};
std::uint64_t nextWhichSerial() noexcept { return g_whichSerial.fetch_add(1, std::memory_order_relaxed) + 1; }
static std::mutex& whichMut() { static auto* m = new std::mutex; return *m; }
static std::unordered_map<const Payload*, std::uint64_t>& whichIds() {
    static auto* t = new std::unordered_map<const Payload*, std::uint64_t>;
    return *t;
}
static std::uint64_t bodySerial(const Payload* p) {
    std::lock_guard<std::mutex> lk(whichMut());
    if (p->pflags_.load(std::memory_order_relaxed) & kPayWhichId) {
        auto it = whichIds().find(p);
        if (it != whichIds().end()) return it->second;
    }
    const std::uint64_t id = nextWhichSerial();
    whichIds()[p] = id;
    p->pflags_.fetch_or(kPayWhichId, std::memory_order_relaxed);
    return id;
}
void whichForget(Payload* p) noexcept {
    try { std::lock_guard<std::mutex> lk(whichMut()); whichIds().erase(p); } catch (...) {}
}
// The body an Array identifies by: its payload, or, once packed words have
// unpacked, the list the body answers with — which a holder that has settled
// on it (Value::packedSettle) holds directly, so both name one Array.
static const Payload* arrayIdBody(const Value& v) {
    if (v.pk_ == PK::Packed && !v.packedLive()) return v.packed()->boxed.slot().get();
    return v.p_.get();
}
// An Array keeps its identity when its storage changes form: `from`'s serial,
// if a WHICH ever asked for one, is `to`'s from here on. A list assignment
// that packs the Array (arrayStore) and the one-time unpack call it.
static void whichMoveBody(const Payload* from, const Payload* to) noexcept {
    if (!from || !to || from == to || !(from->pflags_.load(std::memory_order_relaxed) & kPayWhichId)) return;
    try {
        std::lock_guard<std::mutex> lk(whichMut());
        auto it = whichIds().find(from);
        if (it == whichIds().end()) return;
        whichIds()[to] = it->second;
        whichIds().erase(it);
        to->pflags_.fetch_or(kPayWhichId, std::memory_order_relaxed);
        from->pflags_.fetch_and(~kPayWhichId, std::memory_order_relaxed);
    } catch (...) {}
}
void whichCarry(const Value& from, const Value& to) noexcept {
    if (from.t == VT::Array && to.t == VT::Array) whichMoveBody(arrayIdBody(from), arrayIdBody(to));
}
void whichCarryUnpacked(const Value& packedHolder) noexcept {
    if (packedHolder.pk_ == PK::Packed) whichMoveBody(packedHolder.p_.get(), packedHolder.packed()->boxed.slot().get());
}
// `Type|serial`, as Rakudo's `Array|2340682431952` reads
static std::string serialWhich(const std::string& type, std::uint64_t id) { return type + "|" + std::to_string(id); }

// The canonical identity of a value — what `.WHICH` answers and what a Set/Bag/Mix
// keys on. Two values are the same element exactly when these agree, so it has to
// separate things that merely LOOK alike when stringified:
//   * an allomorph carries BOTH of its halves (`IntStr|Int|42|Str|42`), which is
//     what keeps `<42>` distinct from `42` and from `"42"`;
//   * a Rat identifies by its exact numerator/denominator (`Rat|421/10`), not by
//     its decimal rendering;
//   * a Complex by its two parts;
//   * a Bool by 1/0.
// Is this value's identity its OWN (an ObjAt), rather than its content (a
// ValueObjAt)? Measured against Rakudo 2026.08: Array, List, Seq, Hash, Buf,
// Instant, IO::Path, Code and every user object are ObjAt; Int, Rat, Num, Str,
// Bool, Range, the Setty/Baggy family, Date, Complex, a type object and Nil are
// ValueObjAt (sheet LA-36). A PAIR is whichever its parts are (sheet HM-19):
// `(a => 1)` is a value, `(a => [1])` is an object, because the Array inside it
// is one — which is why two such pairs are not `===` and `.unique` keeps both.
// …unless its class writes its own `method WHICH` answering a ValueObjAt.
static bool userWhichIsValue(const Value& v) {
    std::string w; bool isValue = false;
    return g_userWhich && g_userWhich(v, w, isValue) && isValue;
}
// The built-in objects that keep their state in a Hash payload: each `.new` is
// a different object however alike their fields read, so they identify by the
// payload (its serial). Rendering the fields made every fresh Promise
// `Promise|status Planned`, so `.unique`, a Set or an object hash merged them,
// and the WHICH moved when the Promise was kept. (Rakudo 2026.09: all ObjAt.)
static bool hashIsIdentity(const Value& v) {
    if (v.t != VT::Hash || !v.hash()) return false;
    static const char* const kinds[] = {
        "Promise", "Channel", "Supplier", "Supply", "Tap", "Lock", "Lock::Async",
        "Lock::ConditionVariable", "Semaphore", "Thread", "Cancellation", "Proc", "Proc::Async",
        "Failure",
        // the handles: IO::Handle and IO::Pipe, IO::Socket::INET, IO::Socket::Async
        "FileHandle", "ProcIn", "Socket", "AsyncSocket"};
    for (const char* k : kinds) if (v.hashKind == k) return true;
    return false;
}
bool whichIsObjAt(const Value& v) {
    if (v.t == VT::Pair)
        return v.pairLive() ||   // a live container inside: the Pair is an object (pair.t)
               (v.hasPairKey() && whichIsObjAt(v.nonStrKey())) ||
               (v.pairVal() && whichIsObjAt(*v.pairVal()));
    return (v.t == VT::Array && v.hashKind != "Capture" && v.enumName().empty()) ||
           (v.t == VT::Hash && v.hashKind.empty()) ||
           (v.t == VT::Hash && (v.hashKind == "Hash" || v.hashKind == "SetHash" ||
                                v.hashKind == "BagHash" || v.hashKind == "MixHash")) ||
           hashIsIdentity(v) ||
           (v.t == VT::Str && (v.hashKind == "Buf" || v.hashKind == "IO")) ||
           (v.isNumeric() && (v.hashKind == "Instant" || v.hashKind == "Duration")) ||
           v.t == VT::Code || v.t == VT::Match || (v.t == VT::Object && !userWhichIsValue(v));
}
// (a container is never the key or the identity: what it holds is)
std::string whichOf(const Value& v) {
    if (Value held; proxyHeld(v, held)) return whichOf(held);
    auto ratPart = [](const Value& r) {
        if (r.ratN() && r.ratD()) return r.ratN()->toString() + "/" + r.ratD()->toString();
        return r.toStr();
    };
    // a Buf/Instant/Duration is a reference type wearing a scalar's clothes: its
    // identity is the token stamped at construction (see identify() in Value.h),
    // not its bytes or its seconds. Without this `Buf.new(1,2).WHICH` was the
    // useless "Buf|" — the bytes are unprintable — for every buffer alive.
    // A token-less one (a construction site that predates the stamp) keeps the
    // old value rendering rather than claiming to be a different object.
    if (identityScalar(v) && v.ext())
        return serialWhich(v.typeName(), static_cast<const IdentityToken*>(v.ext().get())->id);
    if (v.isAllomorph()) {
        // the numeric half is the same value with the string side dropped
        Value num = v; num.hashKind.clear(); num.s.clear();
        std::string numName = v.typeName() == "IntStr"     ? "Int"
                            : v.typeName() == "RatStr"     ? "Rat"
                            : v.typeName() == "NumStr"     ? "Num"
                            : v.typeName() == "ComplexStr" ? "Complex" : "Num";
        std::string numId = numName == "Rat" ? ratPart(num) : num.toStr();
        if (numName == "Complex") numId = Value::number(num.n).toStr() + "|" + Value::number(num.im()).toStr();
        return v.typeName() + "|" + numName + "|" + numId + "|Str|" + v.s;
    }
    // A Date identifies by its DAYCOUNT — Rakudo's is "Date|57385". A
    // `:formatter` changes how it PRINTS, and the default arm below builds the
    // identity out of exactly that rendering, so a formatted Date stopped being
    // `===` to the same day unformatted. (A DateTime's WHICH *is* its .Str,
    // formatter and all — that is Rakudo's too, so it keeps the default arm;
    // what makes the two eqv regardless is valueEqv, which skips the key.)
    if (v.t == VT::Hash && v.hashKind == "Date" && v.hash())
        return "Date|" + std::to_string((long long)dateNumeric(v));
    switch (v.t) {
        case VT::Bool:    return "Bool|" + std::string(v.b ? "1" : "0");
        case VT::Rat:     return "Rat|" + ratPart(v);
        case VT::Complex: return "Complex|" + Value::number(v.n).toStr() + "|" + Value::number(v.im()).toStr();
        // An OBJECT is identified by being itself, not by its contents — two
        // instances with equal attributes are different elements of a Set. This
        // lived only in the `.WHICH` arm, so `.WHICH` said they differed while
        // baggyKeyStr (which keys on the RENDERING, `A<obj>` for every instance
        // of A) merged them: `set($x, $y).elems` was 1.
        // …and so is a ROUTINE: two closures of one `sub { … }` or `my token` are two
        // (Rakudo's `Sub|<serial>`), where the rendering made every `sub { ... }` one.
        // A named built-in operator stays its name: `&infix:<+>` is one routine (===).
        case VT::Code:    if (v.code() && !(v.code()->ci().builtin && !v.code()->ci().isRegexRoutine && !v.code()->ci().name.empty()))
                              return serialWhich(v.typeName(), bodySerial(v.p_.get()));
                          return v.typeName() + "|" + v.toStr();
        case VT::Object:  if (v.obj()) {
                              std::string w; bool isV = false;
                              if (g_userWhich && g_userWhich(v, w, isV)) return w;
                              return serialWhich(v.typeName(), bodySerial(v.p_.get()));
                          }
                          return v.typeName() + "|<null>";
        // a Range's identity is its GIST, exclusion markers and all — expanding
        // it makes `1..^5` and `1..4` the same value, and builds a huge string
        // for a large range on the way
        case VT::Range:   return "Range|" + v.gist();
        // A MATCH is an object: two matches of the same text are two nodes of
        // the tree (issue #109), and a copy of one is still it — the payload
        // every copy shares, which is what `===` compares
        case VT::Match:   if (v.p_) return serialWhich(v.typeName(), bodySerial(v.p_.get()));
                          return v.typeName() + "|" + v.toStr();
        // A Pair identifies by its PARTS — but only while both are values. With
        // an Array (or any other reference type) inside, the Pair is an object
        // and identifies by BEING itself: the payload it was built with, which
        // every copy of the Pair shares and no other Pair has.
        case VT::Pair:    if (whichIsObjAt(v) || (v.pairValRO && v.i)) {
                              // (a FROZEN container pair keeps the identity it had)
                              char buf[24];
                              std::snprintf(buf, sizeof buf, "|%p",
                                            v.pairValRO && v.i ? (void*)(intptr_t)v.i : (void*)v.pairVal());
                              return "Pair" + std::string(buf);
                          }
                          return "Pair|" + (v.hasPairKey() ? whichOf(v.nonStrKey()) : "Str|" + v.s) +
                                 "|" + (v.pairVal() ? whichOf(*v.pairVal()) : "Any|");
        // a CAPTURE is a VALUE — `\(1,2) === \(1,2)` is True in Rakudo, alone
        // among the Arrays — so it identifies by its PARTS, each with its own
        // identity. Rendering them (the old "Capture|1 2") merged `\(1)` with
        // `\("1")` and `\(:a)` with a positional "a".
        // A Hash — and a Map — is an OBJECT: it identifies by BEING itself, the
        // payload every copy of the value shares. A refill (`%h = …`) and a
        // write into a nested Hash both leave that payload where it is, so the
        // WHICH holds still, as Rakudo's `Map|…`/`Hash|…` does (S32-hash/map.t).
        // So is a SetHash, a BagHash or a MixHash. A Set, a Bag or a Mix is a VALUE: its
        // elements' identities and their weights, whatever order they were put in.
        case VT::Hash:    if (v.hash() && (v.hashKind.empty() || v.hashKind == "Hash" || v.hashKind == "Map" ||
                                       v.hashKind == "SetHash" || v.hashKind == "BagHash" || v.hashKind == "MixHash" ||
                                       hashIsIdentity(v)))
                              return serialWhich(v.typeName(), bodySerial(v.p_.get()));
                          if (v.hash() && (v.hashKind == "Set" || v.hashKind == "Bag" || v.hashKind == "Mix")) {
                              std::vector<std::string> parts;
                              parts.reserve(v.hash()->size());
                              for (auto& kv : *v.hash()) {
                                  // (each with its length: `<a b>` is not `("a b",)`)
                                  std::string part = std::to_string(kv.first.size()) + ":" +
                                                     (kv.first[0] == '\x01' ? kv.first.substr(1) : kv.first);
                                  if (v.hashKind != "Set") part += "(" + kv.second.toStr() + ")";
                                  parts.push_back(std::move(part));
                              }
                              std::sort(parts.begin(), parts.end());
                              std::string id = v.hashKind + "|";
                              for (auto& p : parts) id += p + " ";
                              return id;
                          }
                          return v.typeName() + "|" + v.toStr();
        case VT::Array:   if (!v.enumType().empty() && v.enumName().empty()) goto typeObject; // an enum's type
                          if (v.hashKind == "Capture") {
                              std::string pos;
                              std::vector<std::string> named; // named parts are unordered
                              if (v.arr()) for (auto& e : *v.arr()) {
                                  if (e.t == VT::Pair && e.namedArg)
                                      named.push_back(":" + e.s + "(" +
                                                      (e.pairVal() ? whichOf(*e.pairVal()) : "") + ")");
                                  else pos += (e.hashKind == "Proxy" ? "(Scalar|" : "(") + whichOf(e) + ")";   // (`\($a)` holds the container, `\(42)` the value)
                              }
                              std::sort(named.begin(), named.end());
                              for (auto& nm : named) pos += nm;
                              return "Capture|" + pos;
                          }
                          // a JUNCTION is a value too: its kind and its eigenstates, so
                          // two `any(True, True)` are one key of a Mu-keyed hash and
                          // `any(True, False)` another (classify.t)
                          if (v.arr() && (v.enumName() == "any" || v.enumName() == "all" ||
                                          v.enumName() == "one" || v.enumName() == "none")) {
                              std::string s = "Junction|" + v.enumName().str() + "(";
                              for (auto& e : *v.arr()) s += whichOf(e) + ";";
                              return s + ")";
                          }
                          // An Array, a List or a Seq is an OBJECT, as `===` says: it
                          // identifies by its payload, which every copy shares and a push
                          // or a refill leaves where it is (a packed one is not unpacked
                          // to ask). Its rendering made two equal arrays one Set element
                          // and `[1,2]` the same as `["1","2"]` (#221). `Empty` is the one
                          // empty Slip, however it was built; `my Int @a` is an Array[Int].
                          if (v.s == "Slip" && v.arr() && v.arr()->empty()) return "Slip|Empty";
                          if (!v.p_) return v.typeName() + "|<null>";
                          return serialWhich(v.typeName() + (v.ofType().empty() ? "" : "[" + v.ofType() + "]"),
                                             bodySerial(arrayIdBody(v)));
        // a TYPE OBJECT is undefined, and Rakudo marks that with a `U` before
        // the type's own number: `Rat|U4360041773904`. The number here is the
        // name's hash, so it is stable for the run and distinct per type.
        case VT::Type: case VT::Any: case VT::Nil: typeObject: {
            std::string nm = v.typeName();
            uint64_t h = 1469598103934665603ULL;               // FNV-1a
            for (unsigned char c : nm) { h ^= c; h *= 1099511628211ULL; }
            return nm + "|U" + std::to_string(h % 9000000000000ULL + 1000000000000ULL);
        }
        default:          return v.typeName() + "|" + v.toStr();
    }
}

// --- The key a Set, Bag or Mix keeps an element under ---
//
// Two elements are one exactly when their `.WHICH` agrees, so the key IS the
// element's identity: `1`, `"1"`, `1e0` and `<1>` are four elements, however
// alike they print. The payload indexes by string, and a plain Str, by far the
// commonest element, keeps its own text as its key. Every other identity is
// marked by a first byte no other key has (kElemMark; a Str that itself begins
// with that byte is marked too), so the Str `"Int|42"` is never the Int 42.
//
// A key is for looking up and for nothing else: the element itself rides beside
// the weight (baggyKey) and is asked for through quantElem, never read back out
// of the key. Whoever makes a key makes it here.
static constexpr char kElemMark = '\x01';
static bool plainStrElem(const Value& v) {
    return v.t == VT::Str && v.hashKind.empty() && v.enumName().empty();
}
std::string strElemKey(std::string s) {
    if (s.empty() || s[0] != kElemMark) return s;
    return kElemMark + ("Str|" + s);
}
std::string baggyKeyStr(const Value& v) {
    if (Value held; proxyHeld(v, held)) return baggyKeyStr(held);
    if (plainStrElem(v)) return strElemKey(v.s.copyText());
    // (what whichOf says of a machine Int, without the strings it builds)
    if (v.t == VT::Int && v.pk_ == PK::None && !v.x_ && v.hashKind.empty() && !v.natBits()) {
        char buf[32] = {kElemMark, 'I', 'n', 't', '|'};
        return std::string(buf, std::to_chars(buf + 5, buf + sizeof buf, (long long)v.i).ptr);
    }
    return kElemMark + whichOf(v);
}
// The key a Pair's key has as an element: `(1 => 2).Bag` holds the Int 1.
std::string pairElemKey(const Value& p) {
    return p.hasPairKey() ? baggyKeyStr(p.nonStrKey()) : strElemKey(p.s.copyText());
}
// The element to keep beside its weight: null when the key is the element's
// own text, as a plain Str's is.
std::shared_ptr<Value> baggyKey(const Value& v) {
    if (Value held; proxyHeld(v, held)) return baggyKey(held);
    if (plainStrElem(v) && (v.s.empty() || v.s.copyText()[0] != kElemMark)) return nullptr;
    auto cell = std::make_shared<Value>(v);
    cell->itemized = false;   // (the element, not the variable it came in)
    return cell;
}
// The element behind one entry of a Set, Bag or Mix: null when it is the plain
// Str its key spells. It rides on the weight, or, where a weight was written
// through a reference to its slot, in the hash's table of key objects.
std::shared_ptr<Value> quantElem(const ValueHash& h, const std::string& key, const Value& weight) {
    if (weight.elemKey()) return weight.elemKey();
    if (const Value* k = h.objKey(key); k && !(plainStrElem(*k) && k->s == key)) return std::make_shared<Value>(*k);
    return nullptr;
}

void quantPairKey(Value& pair, const Value& h, const std::string& key, const Value& entry) {
    if (!quantValueType(h.hashKind.str())) return;
    auto el = quantElem(*h.hash(), key, entry);
    if (!el) return;
    pair.s = IStr(el->toStr());
    pair.pairKeyRawM() = std::move(el);
}

} // namespace rakupp
