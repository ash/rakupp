// How Codegen spells a store into an element, `C[k] = v`, `C[k] op= v`, `C[k]++`:
// through RtElem and RtElemRw (Interpreter.h), which ask the container when it
// has anything to say about what it holds.
#pragma once
#include <functional>
#include <set>
#include <string>
#include "HeldPlaces.h"
#include <map>

namespace rakupp {
std::string containerNameOf(const Expr* e, char sigil);   // (InterpreterBinding.cpp)

// `Value& R = PLACE;`: an element's goes through an RtElemRw, whose container
// may judge what R comes to
inline std::string placeRef(const std::string& r, const std::string& place) {
    return place.compare(0, 8, "RtElemRw") ? "Value& " + r + " = " + place
                                           : "RtElemRw __w" + place.substr(8) + "; Value& " + r + " = __w.r";
}
// …and what the operation answers: the store is made first, since a SetHash's
// element is then a Bool whatever the operator left
inline std::string placeDone(const std::string& ref, const std::string& r) {
    return ref.compare(0, 8, "RtElemRw") ? " return " + r + ";" : " return __w.done();";
}
// A module routine's `C[k] = __kv`, through a kept List's item (rtKeptAssign)
inline std::string keptStore(const std::string& place) {
    return place.compare(0, 7, "rtElem(") ? "t_keptItem = {}; return rtKeptAssign(RT, " + place + ", std::move(__kv));"
                                          : "return " + place + ".kept(std::move(__kv));";
}
// The container's name, for a refusal's message
// A text literal; the key of `%h<42>` is an IntStr, made once (StrLit::numWord)
inline std::string strLitCode(const StrLit* s, const std::string& quoted) {
    const std::string text = "Value::str(" + quoted + ")";
    return s->numWord ? "([]() -> const Value& { static const Value v = valAllomorph(" + text + "); return v; }())" : text;
}
inline std::string elemName(const Index* ix) { return containerNameOf(ix->base.get(), ix->isHash ? '%' : '@'); }
inline std::string stepOpName(const Unary* u) { return std::string(u->postfix ? "postfix" : "prefix") + ":<" + u->op + ">"; }
// The place itself: '=' is for an assignment, 'w' for `op=` and the steps, 0
// for any other use, which takes the slot as it is
inline std::string elemCall(char use, const std::string& base, const std::string& key, bool isHash,
                            const std::string& name, const std::string& stepOp, bool keyFirst = false) {
    if (use && use != '=' && keyFirst)
        return "RtElemRw{RT, RtKeyFirst{}, " + key + ", " + base + (isHash ? ", true, " : ", false, ") + name + (stepOp.empty() ? "" : ", " + stepOp) + "}";
    return (use == '=' ? "rtElem(RT, " : use ? "RtElemRw(RT, " : "rtIndexRef(") + base + ", " + key +
           (isHash ? ", true" : ", false") + (use ? ", " + name : "") + (stepOp.empty() ? "" : ", " + stepOp) + ")";
}
// What `cas` and `⚛=` ask of the value they store in `t` (Interpreter::atomicOn):
// the store `=` makes there, of `__s`, as `scalar` and `attr` spell it, and an
// element's by its container, which `place` names. Empty: no such store is known.
inline std::string atomicSuits(const std::string& op, const Expr* t, const std::function<std::string(const VarExpr*)>& scalar,
                               const std::function<std::string(const VarExpr*)>& attr, const std::function<std::string(const Index*)>& place) {
    if (op != "cas" && op != "atomic-assign") return "{}";
    auto check = [](const std::string& store) { return "[&](Value& __s) { __s = " + store + "; }"; };
    if (t->kind == NK::VarExpr) {
        auto* v = static_cast<const VarExpr*>(t);
        if (v->name.size() < 2 || v->name[0] != '$') return "{}";
        return check(v->name[1] == '!' || v->name[1] == '.' ? attr(v) : scalar(v));
    }
    auto* ix = t->kind == NK::Index ? static_cast<const Index*>(t) : nullptr;
    if (!ix || !ix->base || ix->base->kind != NK::VarExpr) return "";
    return check("rtElemSuits(RT, " + place(ix) + ", std::move(__s))");
}
// Whether running `e` can reach no container: literals, variables, elements
// and the operators over them, unless the program declares the operator
bool calmExpr(const Expr* e, const std::function<bool(const std::string&)>& declared);   // (codegen/Operators.cpp)
// The call `call`, whose \1, \2, … stand for `args`, running them left to
// right. C++ does not promise that (codegen/Reread.cpp says who breaks it)
std::string inOrder(const std::string& call, const std::vector<std::string>& args, bool byValue = false);
// …and `fn` with `n` arguments; `boxed` is their ValueList
std::string inOrder(const std::string& fn, size_t n, const std::function<std::string(size_t)>& arg, const std::string& boxed);
// The spelling of a program's own operator (`infix:<avg>` among the names of its
// subs) that the code blocks of a pattern may use, or ""
std::string opInCode(const std::string& pat, const std::map<std::string, int>& subs, const std::set<std::string>& multis);
bool builtinWordInfix(const std::string& name);   // `infix:<gcd>`, `infix:<eq>`: the built-in ones spelled as words
// A subscript's key that is a slice when it holds a list: a name that holds one
// as itself (`$_`, a sigilless name, a `$` in `bound`), a ternary with such an arm
bool keyMayHoldList(const Expr* k, const std::set<std::string>& bound);   // (codegen/Operators.cpp)
// The operators whose own arithmetic starts an undefined left side right
inline bool opStartsItself(const std::string& op) { return op == "+" || op == "-" || op == "~" || op == "+|" || op == "+^"; }
// `C[k] op= EXPR` through RtElemOp, `via` the code that applies an operator of
// the program's own. Codegen's part: a container's place, the same under
// `@$h`, a subscript's key, and the note that an element is written
struct ElemOpWith {
    std::function<std::string(Expr*)> place;
    std::function<std::string(Index*)> deref, key;
    std::function<void(const Expr*)> note;
};
const char* elemOpRefusal(const Index* ix);
std::string elemOpText(Index* ix, const char* fn, const std::string& op, const std::string& name, const std::string& rhs,
                       const std::string& via, const ElemOpWith& w);   // (codegen/Operators.cpp)
// The keys that run code on the way to `places`, taken into locals before what
// `emit` writes, which names them through `held` (ex() asks it): the compiled
// side of HeldPlaces.cpp
using HeldKeys = std::map<const Expr*, std::string>;
std::string withHeldKeys(const std::vector<Expr*>& places, bool ownKey, HeldKeys& held, const std::function<std::string()>& fresh,
                         const std::function<std::string(Expr*)>& ex, const std::function<std::string()>& emit);
// An assignment's: an `=` into an element, any into an attribute. The element's
// own key comes before a right side that runs code (a call's: runtimeSlice).
std::vector<Expr*> storePlaces(const Assign* a);
bool ownKeyFirst(const Assign* a);
// The `is rw` arguments of `c` such keys name; `why` when one would run before
// an argument ahead of it
std::vector<int> rwArgsAt(const Call* c, const std::vector<int>& rw);   // where its `is rw` positionals are written
std::vector<Expr*> heldArgs(const Call* c, const std::vector<int>& rw, const HeldKeys& held, const char*& why);
// The keys a named parameter answers to, the one that wins first (codegen/CallSites.cpp)
std::vector<std::string> namedParamKeys(const Param& p);
}  // namespace rakupp
