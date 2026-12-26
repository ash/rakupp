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
#include "../CodegenElem.h"
#include <algorithm>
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

// `:x(:$v)` answers x and v, and `:x(:y(:z($a)))` all three: given several, the
// innermost wins, as in the interpreter's binder (passedName). `:x($v)` renames,
// so there the variable's own name does not answer.
std::vector<std::string> namedParamKeys(const Param& p) {
    const bool twigil = p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.');
    const std::string bare = twigil ? p.name.substr(2) : p.name.size() > 1 ? p.name.substr(1) : "";
    std::vector<std::string> keys;
    auto add = [&](const std::string& k) { if (std::find(keys.begin(), keys.end(), k) == keys.end()) keys.push_back(k); };
    if (p.aliasBoth && !bare.empty()) add(bare);
    for (size_t k = p.aliasKeys.size(); k-- > 0;) add(p.aliasKeys[k]);
    add(p.namedKey.empty() ? bare : p.namedKey);
    return keys;
}

// The check of a compiled routine's named arguments, emitted after its arity
// check: the names it takes, `,a,b,`, and those it cannot do without, each
// `,name=key,key`. Nothing for one that takes any name (`*%h`, `|c`, `%_`).
unsigned bodyImplicitArgs(const std::vector<StmtPtr>& body);   // InterpreterCalls.cpp
std::string codegenNamesCheck(const std::vector<Param>& ps, const std::vector<StmtPtr>& body, std::string (*cesc)(const std::string&)) {
    if (bodyImplicitArgs(body) & 2) return "";
    std::string takes = ",", must;
    for (auto& p : ps) {
        if (p.sigil == '|' || (p.slurpy && (p.sigil == '%' || p.sigil == '\\'))) return "";
        if (!p.named) continue;
        const std::vector<std::string> keys = namedParamKeys(p);
        for (auto& k : keys) takes += k + ",";
        if (!p.required || keys.empty()) continue;
        must += (!p.namedKey.empty() ? p.namedKey : p.name.size() > 1 ? p.name.substr(1) : keys[0]) + "=";
        for (auto& k : keys) must += k + ",";
        must += ";";
    }
    return " rtNamesCheck(__a, " + cesc(takes) + ", " + cesc(must) + ");";
}
}  // namespace rakupp
