// How Codegen spells a store into an element, `C[k] = v`, `C[k] op= v`, `C[k]++`:
// through RtElem and RtElemRw (Interpreter.h), which ask the container when it
// has anything to say about what it holds.
#pragma once
#include <string>
#include "Ast.h"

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
inline std::string elemName(const Index* ix) { return containerNameOf(ix->base.get(), ix->isHash ? '%' : '@'); }
inline std::string stepOpName(const Unary* u) { return std::string(u->postfix ? "postfix" : "prefix") + ":<" + u->op + ">"; }
// The place itself: '=' is for an assignment, 'w' for `op=` and the steps, 0
// for any other use, which takes the slot as it is
inline std::string elemCall(char use, const std::string& base, const std::string& key, bool isHash,
                            const std::string& name, const std::string& stepOp) {
    return (use == '=' ? "rtElem(RT, " : use ? "RtElemRw(RT, " : "rtIndexRef(") + base + ", " + key +
           (isHash ? ", true" : ", false") + (use ? ", " + name : "") + (stepOp.empty() ? "" : ", " + stepOp) + ")";
}
}  // namespace rakupp
