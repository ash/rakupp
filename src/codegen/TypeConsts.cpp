// The program's `constant N = SomeType`s, and every type it spells with one
// rewritten to that type, before Codegen reads any: moved out of
// transpileToCpp's pre-pass (Codegen.cpp sits at its size ceiling). It reads
// and rewrites the tree only. So does whereScalarNames, moved here too.
#include "../AsciiCtype.h"
#include "../Ast.h"
#include "../Codegen.h"
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>

namespace rakupp {

void resolveTypeConsts(Program& prog, std::map<std::string, std::string>& consts, std::set<std::string>& unresolved) {
    // Every `constant N = SomeType`, at any depth: N names that type wherever a
    // signature or a `-->` spells it (the pass below). A name declared twice, or
    // holding what is no plain type name (`Int:D`, `Array[Int]`), is one only
    // the interpreter can resolve in its scope.
    { std::function<void(Node*)> w = [&](Node* n) {
          if (!n) return;
          if (n->kind == NK::Assign) {
              auto* a = static_cast<Assign*>(n);
              if (a->target && a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->declare &&
                  static_cast<VarExpr*>(a->target.get())->d().declScope == "constant") {
                  const std::string& nm = static_cast<VarExpr*>(a->target.get())->name;
                  Expr* v = a->value.get();
                  if (!nm.empty() && !std::strchr("$@%&", nm[0]) && v && v->kind == NK::NameTerm) {
                      auto* t = static_cast<NameTerm*>(v);
                      auto had = consts.find(nm);
                      if (t->defConstraint || !t->ofType.empty() || (had != consts.end() && had->second != t->name))
                          unresolved.insert(nm);
                      else consts[nm] = t->name;
                  }
              }
          }
          forEachAstChild(n, w); };
      for (auto& st : prog.stmts) w(st.get());
      for (auto& nm : unresolved) consts.erase(nm); }
    // …and every type the program spells with one is that type, in the AST,
    // before anything reads it: the binder's descriptor, a typed store, a
    // multi's guard, `.type` and `.returns` all take a NAME, which the runtime
    // resolves in its own scope, and a compiled constant is a C++ global no
    // scope holds (`constant Al = Int; sub g(Al $x)` bound a Str). The
    // interpreter resolves the name where it was written; Rakudo at compile
    // time. Only the leading name is rewritten: one inside a type's arguments
    // (`Array[Al]`, `Int(Al)`) is the interpreter's to read.
    if (!consts.empty() || !unresolved.empty()) {
        auto isConst = [&](const std::string& n) { return consts.count(n) || unresolved.count(n); };
        auto identChar = [](char c) { return ascii::isalnum((unsigned char)c) || c == '_' || (unsigned char)c >= 0x80; };
        auto alias = [&](std::string& t) {
            if (t.empty()) return;
            size_t e = 0;
            while (e < t.size() && (identChar(t[e]) || t[e] == '-' || (t[e] == ':' && e + 1 < t.size() && t[e + 1] == ':' && ++e))) e++;
            for (size_t i = e; i < t.size(); ) {
                if (!identChar(t[i]) || (i > 0 && identChar(t[i - 1]))) { i++; continue; }
                size_t j = i; while (j < t.size() && (identChar(t[j]) || t[j] == '-')) j++;
                if (isConst(t.substr(i, j - i)))
                    throw CodegenError{"a type argument named by a constant (" + t + ")"};
                i = j;
            }
            const std::string head = t.substr(0, e);
            if (unresolved.count(head))
                throw CodegenError{"a type named by a constant declared twice, or holding a type expression (" + head + ")"};
            if (auto tc = consts.find(head); tc != consts.end()) t = tc->second + t.substr(e);
        };
        std::function<void(std::vector<Param>&)> params = [&](std::vector<Param>& ps) {
            for (auto& p : ps) {
                alias(p.type); alias(p.coerceFrom);
                if (p.subSig) params(*p.subSig);
            }
        };
        std::function<void(Node*)> w = [&](Node* n) {
            if (!n) return;
            switch (n->kind) {
                case NK::SubDecl: { auto* d = static_cast<SubDecl*>(n); params(d->params); for (auto& a : d->altParams) params(a); alias(d->retType); break; }
                case NK::BlockExpr: { auto* b = static_cast<BlockExpr*>(n); params(b->params); alias(b->retType); break; }
                case NK::IfStmt: { auto* i = static_cast<IfStmt*>(n); for (auto& ps : i->branchParams) params(ps); params(i->elseParams); break; }
                case NK::WhileStmt: params(static_cast<WhileStmt*>(n)->params); break;
                case NK::ForStmt: params(static_cast<ForStmt*>(n)->params); break;
                case NK::GivenStmt: params(static_cast<GivenStmt*>(n)->params); params(static_cast<GivenStmt*>(n)->elseParams); break;
                case NK::ClassDecl: { auto* c = static_cast<ClassDecl*>(n); params(c->roleParams); for (auto& a : c->attrs) { alias(a.type); alias(a.coerceFrom); } break; }
                case NK::VarExpr: { auto* v = static_cast<VarExpr*>(n); if (v->hasDecl()) { alias(v->dm().declType); alias(v->dm().declCoerce); alias(v->dm().declCoerceFrom); alias(v->dm().readType); } break; }
                default: break;
            }
            forEachAstChild(n, w);
        };
        for (auto& st : prog.stmts) w(st.get());
    }
}

std::set<std::string> whereScalarNames(const Program& p) {
    std::set<std::string> out;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n) return;
        if (n->kind == NK::VarExpr) {
            auto* v = static_cast<VarExpr*>(n);
            if (v->declare && v->d().declWhereExpr && v->name.size() > 1 && v->name[0] == '$') out.insert(v->name);
        }
        forEachAstChild(n, walk);
    };
    for (auto& s : p.stmts) walk(s.get());
    return out;
}

} // namespace rakupp
