// What natively compiled code needs from the interpreter to take its fast lanes
// for objects. Free functions, kept apart from Codegen.cpp, which is at its
// size ceiling (tools/source-helpers/budget.txt).
//
// The interpreter's lanes for a class the program declared — the plain fill of
// `.new`, the accessor read, the objects a loop kernel holds as slots — ask
// the class's `decl`, and answer a method call from what the call's site has
// learned of the invocant's class. Compiled code had neither: its classes had
// no `decl`, and its calls no site, so each `.new` took the general build and
// each call methodCall's general path (raku-bench, 2026-12-22: a `.new` cost
// 2.6x the interpreter's instructions, an accessor 7.5x).
#include "../Ast.h"
#include <string>
#include <unordered_set>
#include <vector>

namespace rakupp {

// What a compiled class's ClassInfo gets for its `decl` (rtClassDecl,
// AotModules.cpp): the declaration's own facts, its methods by name.
std::string codegenClassDecl(const ClassDecl* cd, std::string (*cesc)(const std::string&)) {
    auto list = [&](const std::vector<std::string>& xs) {
        std::string o = "{";
        for (auto& x : xs) o += cesc(x) + ", ";
        return o + "}";
    };
    std::vector<std::string> ms;
    for (auto& m : cd->methods) if (m) ms.push_back(m->name);
    return "rtClassDecl(" + cesc(cd->name) + ", " + std::to_string(cd->line) + ", " + cesc(cd->parent) + ", " +
           (cd->parentIsDoes ? "true" : "false") + ", " + list(cd->extraParents) + ", " + list(cd->roles) + ", " + list(ms) + ")";
}

// The start of a compiled method call `inv.name(args)` up to its invocant,
// `\1` (Codegen's inOrder): through a site of its own (rtSiteMethod,
// SiteCache.cpp) where the interpreter's lean call would ask its site
// (leanCallShape), else the general rtCallMethod as before.
std::string codegenSiteCall(const MethodCall* m, const std::string& name, std::string (*cesc)(const std::string&)) {
    static const std::unordered_set<std::string> special = {   // (leanCallShape's, InterpreterBinding.cpp)
        "map", "grep", "name", "dynamic", "make", "freeze", "splice", "subst-mutate", "DEFINITE", "VAR",
        "WHAT", "WHO", "HOW", "WHERE", "BIND-POS", "BIND-KEY", "ASSIGN-POS", "ASSIGN-KEY"};
    const bool site = !m->meta && !m->bang && !m->hyper && !m->maybe && !m->mutate && !m->allMode && !m->methodExpr &&
                      m->methodQual.empty() && !name.empty() && name[0] != '&' && name[0] != '!' && name[0] != '^' &&
                      name.find("::") == std::string::npos && name.rfind("write-", 0) != 0 && !special.count(name);
    if (!site) return "rtCallMethod(RT, \1, " + cesc(name);
    return "rtSiteMethod(RT, ([]() -> MethodCall* { static MethodCall* const __s = rtSiteNode(" + cesc(name) + ", " +
           std::to_string(m->args.size()) + "); return __s; }()), \1";
}

}  // namespace rakupp
