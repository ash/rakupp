// What a statement modifier declares. It has no scope of its own: the `$n` of
// `my $n = 4 if $y` belongs to the scope around the statement, declared there
// whether or not the statement runs. The C++ of the statement is inside the
// braces of an `if` or a loop, so Codegen declares these names in front of it
// (hoistModifierDecls), and what cannot do that (an unboxed lane, an integer
// kernel, the loop-kernel bridge) declines the statement. Free functions, kept
// apart from Codegen.cpp, which is at its size ceiling
// (tools/source-helpers/budget.txt).
#include "../Ast.h"
#include "../Codegen.h"
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace rakupp {

// The blocks that hold the statement a modifier governs; none for any other.
std::vector<Block*> modifierBodies(Stmt* s) {
    std::vector<Block*> out;
    if (!s) return out;
    auto add = [&](const std::unique_ptr<Block>& b) { if (b) out.push_back(b.get()); };
    switch (s->kind) {
        case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s); if (f->modifier) for (auto& br : f->branches) add(br.second); break; }
        case NK::GivenStmt: { auto* g = static_cast<GivenStmt*>(s); if (g->modifier) add(g->body); break; }
        case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s); if (f->modifier) add(f->body); break; }
        case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s); if (w->modifier) add(w->body); break; }
        default: break;
    }
    return out;
}

// The variables declared in them, each with its declared type, through a
// modifier inside a modifier (`my $n = $_ if $_ for @a`). `why` gets the reason
// when one is a declaration that cannot be made ahead of its statement.
std::vector<std::pair<std::string, std::string>> modifierDecls(Stmt* s, const char** why) {
    std::vector<std::pair<std::string, std::string>> out;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n) return;
        switch (n->kind) {
            case NK::BlockExpr: case NK::SubDecl: case NK::ClassDecl: return;   // a scope of its own
            case NK::Assign: {
                auto* a = static_cast<Assign*>(n);
                if (why && a->op == ":=" && a->target && a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->declare)
                    *why = "a binding declaration under a statement modifier";
                break;
            }
            case NK::VarExpr: {
                auto* v = static_cast<VarExpr*>(n);
                const std::string& nm = v->name;
                const std::string& sc = v->d().declScope;
                if (!v->declare || !(sc.empty() || sc == "my") || (nm.size() == 1 && std::strchr("$@%&", nm[0])) ||
                    (nm.size() > 1 && nm[1] == '*'))
                    break;
                if (why && (nm.empty() || !std::strchr("$@%", nm[0]) || v->d().declShape))
                    *why = "a sigilless, `&` or shaped declaration under a statement modifier";
                out.emplace_back(nm, v->d().declType);
                break;
            }
            default: break;
        }
        forEachAstChild(n, walk);
    };
    for (Block* b : modifierBodies(s))
        for (auto& st : b->stmts) {
            if (!st) continue;
            if (st->kind == NK::ExprStmt) walk(st.get());
            else for (auto& d : modifierDecls(st.get(), why)) out.push_back(std::move(d));
        }
    return out;
}

bool declaresUnderModifier(Stmt* s) { return !modifierDecls(s, nullptr).empty(); }

// `my $c = do { $c = 2; $c + 1 }`: a declaration whose initialiser names the
// variable, in a `do` or in a closure. As a C++ initialiser it would use the
// local before it exists, so Codegen declares it first and then assigns
// (hoistExprDecls). `why` gets the reason when it cannot be declared ahead.
bool declNamesItself(Expr* e, const char** why) {
    if (!e || e->kind != NK::Assign) return false;
    auto* a = static_cast<Assign*>(e);
    if (!a->target || a->target->kind != NK::VarExpr) return false;
    auto* v = static_cast<VarExpr*>(a->target.get());
    const std::string& nm = v->name;
    const std::string& sc = v->d().declScope;
    if (!v->declare || !(sc.empty() || sc == "my") || nm.size() < 2 || !std::strchr("$@%", nm[0]) || nm[1] == '*')
        return false;
    bool found = false;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || found) return;
        if (n->kind == NK::VarExpr && !static_cast<VarExpr*>(n)->declare && static_cast<VarExpr*>(n)->name == nm) { found = true; return; }
        forEachAstChild(n, walk);
    };
    walk(a->value.get());
    if (found && why && v->d().declShape) *why = "a shaped declaration whose initialiser names it";
    return found;
}

// The names this body declares, or takes as parameters of a loop or a block, at
// any depth short of a sub of its own. One that is also a file-level variable's
// hides it, so a closure reading the name captures a local, not the C++ global.
// The mainline's own statements (`fileLevel`) declare the globals themselves:
// there only what stands in a block of them counts.
void collectHidingNames(const std::vector<StmtPtr>& body, bool fileLevel, std::set<std::string>& out) {
    std::set<const Node*> open;   // a modifier's body: no scope, so as deep as its statement
    std::function<void(Node*, bool)> walk = [&](Node* n, bool nested) {
        if (!n || n->kind == NK::SubDecl || n->kind == NK::ClassDecl) return;
        if (n->kind == NK::Block || n->kind == NK::BlockExpr) nested = nested || !open.count(n);
        auto params = [&](const std::vector<Param>& ps) { for (auto& p : ps) if (!p.name.empty()) out.insert(p.name); };
        if (n->kind == NK::ForStmt) {
            for (auto& v : static_cast<ForStmt*>(n)->vars) out.insert(v);
            params(static_cast<ForStmt*>(n)->params);
        }
        if (n->kind == NK::BlockExpr) params(static_cast<BlockExpr*>(n)->params);
        if (n->kind == NK::GivenStmt && !static_cast<GivenStmt*>(n)->var.empty()) out.insert(static_cast<GivenStmt*>(n)->var);
        if (n->kind == NK::VarDecl && nested) for (auto& v : static_cast<VarDecl*>(n)->names) out.insert(v);
        if (n->kind == NK::VarExpr && nested && static_cast<VarExpr*>(n)->declare) out.insert(static_cast<VarExpr*>(n)->name);
        if (n->kind == NK::IfStmt || n->kind == NK::ForStmt || n->kind == NK::WhileStmt || n->kind == NK::GivenStmt)
            for (Block* b : modifierBodies(static_cast<Stmt*>(n))) open.insert(b);
        forEachAstChild(n, [&](Node* c) { walk(c, nested); });
    };
    for (auto& st : body) walk(st.get(), !fileLevel);
}

}  // namespace rakupp
