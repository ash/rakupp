#include "DeclCheck.h"
#include "AsciiCtype.h"
#include "Ast.h"
#include "Parser.h"      // rakuppFindModuleSource
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

bool isSpecialVar(const std::string& n);  // Interpreter.cpp — the runtime's own exemption list
bool isPragmaName(const std::string& n);  // Interpreter.cpp — `use` names with no file behind them

namespace {

// A name this pass may judge. isSpecialVar is the interpreter's own predicate
// for "usable without a `my`" — twigils, $_ $/ $! $0…, @_ %_, $a/$b, every
// `&`-sigil name, anything package-qualified — so deferring to it is what keeps
// the static answer and the runtime answer the same answer.
bool checkable(const std::string& n) {
    return n.size() >= 2 && (n[0] == '$' || n[0] == '@' || n[0] == '%') && !isSpecialVar(n);
}

struct Checker {
    std::vector<std::set<std::string>> scopes;
    std::vector<UndeclaredVar> out;
    std::set<std::string> reported;      // one finding per name, at its first use
    std::set<std::string> imports;       // non-pragma module names the unit `use`s
    std::vector<std::string> extraLibs;  // literal `use lib` directories
    bool standDown = false;
    // The `strict` pragma is LEXICAL — `no strict` holds from the statement
    // that asks for it to the end of the scope that holds it, and does NOT leak
    // to the scopes around it (`use strict` inside a lax file turns the check
    // back on the same way). noStrictSaved keeps the enclosing scope's answer
    // for each scope this pass has open, so popScope can put it back.
    bool noStrict = false;
    std::vector<char> noStrictSaved;
    std::set<std::string> lax;           // names used where the pragma was off
    int curLine = 0;                     // enclosing statement, when a node carries no line

    int lineOf(const Node* n) const { return n && n->line ? n->line : curLine; }

    // Only `$`/`@`/`%` names are ever asked about — `&foo` is exempt by
    // isSpecialVar — so registering anything else is work nobody reads.
    static bool worthTracking(const std::string& n) {   // (an `&name` is never checked, only suggested)
        return n.size() > 1 && (n[0] == '$' || n[0] == '@' || n[0] == '%' || n[0] == '&');
    }
    // Every lexical scope this pass opens goes through these two, so that a
    // `no strict` inside one is undone at its closing brace.
    void pushScope() {
        scopes.push_back({});
        noStrictSaved.push_back(noStrict ? 1 : 0);
    }
    void popScope() {
        scopes.pop_back();
        noStrict = noStrictSaved.back() != 0;
        noStrictSaved.pop_back();
    }
    void declare(const std::string& n) {
        if (worthTracking(n)) scopes.back().insert(n);
    }
    // `our` installs into the PACKAGE, so a sibling scope sees it — and the
    // parser rewrites the `$OUR::x` spelling of it down to a bare `$x`. Both
    // are answered by registering it at unit level rather than where it stands.
    void declareOur(const std::string& n) {
        if (worthTracking(n)) scopes.front().insert(n);
    }
    // A placeholder parameter names its own variable: `$^bb` IS the declaration
    // of `$bb` in the block that mentions it, and the rest of that block then
    // says `$bb`. Same for the named form `$:bb`.
    void declarePlaceholder(const std::string& n) {
        if (n.size() > 2 && (n[1] == '^' || n[1] == ':'))
            declare(n.substr(0, 1) + n.substr(2));
    }
    bool visible(const std::string& n) const {
        for (auto it = scopes.rbegin(); it != scopes.rend(); ++it)
            if (it->count(n)) return true;
        return false;
    }

    void use(const VarExpr* v) {
        // A package-symbol slot, a pseudo-package lookup and a PROCESS:: write
        // all ANSWER about a name rather than demanding one — the interpreter
        // lets each of them through, so this must too.
        if (v->pkgSymbol || v->viaPseudoPkg || v->processScoped) return;
        if (!checkable(v->name)) return;
        if (v->heredocOuter) {   // a heredoc body: visible from the scope its line ended in
            bool seen = false;
            size_t skip = v->heredocOuter;
            for (size_t i = scopes.size(); i-- > 0 && !seen; )
                if (scopes.size() - 1 - i >= skip && scopes[i].count(v->name)) seen = true;
            if (seen) return;
        }
        else if (visible(v->name)) return;
        // Under the pragma the name is not a finding, it is an auto-vivification
        // — which the native backend has to be told about, because it emits a
        // C++ local for every variable and this one has no declaration to emit.
        if (noStrict) { lax.insert(v->name); return; }
        if (!reported.insert(v->name).second) return;
        UndeclaredVar u{v->name, lineOf(v), {}};
        u.heredoc = v->heredocOuter != 0;
        for (auto it = scopes.rbegin(); it != scopes.rend() && u.inScope.size() < 256; ++it)
            for (auto& n : *it) u.inScope.push_back(n);
        out.push_back(std::move(u));
    }

    // ---- declaration collection -----------------------------------------
    //
    // Run over a statement list BEFORE walking it, so a closure that captures a
    // variable declared further down resolves. Only names that land in THIS
    // scope are collected: nested blocks, routine bodies and closures own
    // theirs, and are not descended into. The exceptions are the constructs
    // that deliberately share the enclosing scope — statement modifiers
    // (`my $x = 1 if $c` declares $x here even when $c is false) and the
    // statement form of a phaser (`INIT my $x = …`).

    void collectExpr(const Expr* e) {
        if (!e) return;
        switch (e->kind) {
            case NK::VarExpr: {
                auto* v = static_cast<const VarExpr*>(e);
                if (v->declare) (v->d().declScope == "our" ? declareOur(v->name) : declare(v->name));
                declarePlaceholder(v->name);
                collectExpr(v->d().declDefault.get());
                collectExpr(v->d().declShape.get());
                collectExpr(v->d().declTypeExpr.get());
                return;
            }
            case NK::Assign: {
                auto* a = static_cast<const Assign*>(e);
                collectExpr(a->target.get()); collectExpr(a->value.get()); return;
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                collectExpr(b->lhs.get()); collectExpr(b->rhs.get()); return;
            }
            case NK::Unary: collectExpr(static_cast<const Unary*>(e)->operand.get()); return;
            case NK::Call: {
                auto* c = static_cast<const Call*>(e);
                collectExpr(c->callee.get());
                for (auto& a : c->args) collectExpr(a.get());
                return;
            }
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                collectExpr(m->inv.get()); collectExpr(m->methodExpr.get());
                for (auto& a : m->args) collectExpr(a.get());
                return;
            }
            case NK::Index: {
                auto* i = static_cast<const Index*>(e);
                collectExpr(i->base.get()); collectExpr(i->index.get()); return;
            }
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                collectExpr(t->cond.get()); collectExpr(t->then.get()); collectExpr(t->els.get());
                return;
            }
            case NK::Range: {
                auto* r = static_cast<const RangeExpr*>(e);
                collectExpr(r->from.get()); collectExpr(r->to.get()); return;
            }
            case NK::Pair: {
                auto* p = static_cast<const PairExpr*>(e);
                collectExpr(p->keyExpr.get()); collectExpr(p->value.get()); return;
            }
            case NK::ListExpr:  for (auto& x : static_cast<const ListExpr*>(e)->items) collectExpr(x.get()); return;
            case NK::ArrayLit:  for (auto& x : static_cast<const ArrayLit*>(e)->items) collectExpr(x.get()); return;
            case NK::HashLit:   for (auto& x : static_cast<const HashLit*>(e)->items) collectExpr(x.get()); return;
            case NK::InterpStr: for (auto& x : static_cast<const InterpStr*>(e)->parts) collectExpr(x.get()); return;
            case NK::ChainExpr: for (auto& x : static_cast<const ChainExpr*>(e)->operands) collectExpr(x.get()); return;
            case NK::NqpOp:     for (auto& x : static_cast<const NqpOp*>(e)->args) collectExpr(x.get()); return;
            // BlockExpr owns its scope; literals and regex text declare nothing.
            default: return;
        }
    }

    void collectStmt(const Stmt* s) {
        if (!s) return;
        auto sharedBody = [&](const Block* b) { if (b) for (auto& x : b->stmts) collectStmt(x.get()); };
        switch (s->kind) {
            case NK::ExprStmt: collectExpr(static_cast<const ExprStmt*>(s)->e.get()); return;
            case NK::VarDecl: {
                auto* d = static_cast<const VarDecl*>(s);
                for (auto& n : d->names) d->scope == "our" ? declareOur(n) : declare(n);
                collectExpr(d->init.get());
                return;
            }
            case NK::SubDecl: {     // a `&name` is exempt, but it is in scope: `$frob` suggests `&frob`
                auto* d = static_cast<const SubDecl*>(s);
                if (!d->name.empty() && !d->isMethod) declare("&" + d->name);
                return;
            }
            case NK::NamedRegexDecl: return;
            case NK::Block: {
                auto* b = static_cast<const Block*>(s);
                if (b->stmtForm) sharedBody(b);  // `INIT my $x = …` declares out here
                return;
            }
            // The condition/topic/list of a statement runs in the ENCLOSING
            // scope, so `if my $line = $fh.get { … }` declares $line here.
            case NK::IfStmt: {
                auto* f = static_cast<const IfStmt*>(s);
                for (auto& br : f->branches) {
                    collectExpr(br.first.get());
                    if (f->modifier) sharedBody(br.second.get());
                }
                if (f->modifier) sharedBody(f->elseBlock.get());
                return;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<const WhileStmt*>(s);
                collectExpr(w->cond.get());
                if (w->modifier) sharedBody(w->body.get());
                return;
            }
            case NK::ForStmt: {
                auto* f = static_cast<const ForStmt*>(s);
                collectExpr(f->list.get());
                if (f->modifier) sharedBody(f->body.get());
                return;
            }
            case NK::GivenStmt: {
                auto* g = static_cast<const GivenStmt*>(s);
                collectExpr(g->topic.get());
                if (g->modifier) sharedBody(g->body.get());
                return;
            }
            case NK::RepeatStmt: collectExpr(static_cast<const RepeatStmt*>(s)->cond.get()); return;
            case NK::WhenStmt:   collectExpr(static_cast<const WhenStmt*>(s)->cond.get()); return;
            case NK::ReturnStmt: collectExpr(static_cast<const ReturnStmt*>(s)->value.get()); return;
            case NK::UseStmt:    collectExpr(static_cast<const UseStmt*>(s)->argExpr.get()); return;
            case NK::EnumDecl:   collectExpr(static_cast<const EnumDecl*>(s)->values.get()); return;
            case NK::SubsetDecl: collectExpr(static_cast<const SubsetDecl*>(s)->where.get()); return;
            // `loop (my $i = 0; …)` builds no implicit block, so its init declares
            // into THIS scope and `$i` outlives the loop (S04, no-implicit-block.t).
            case NK::LoopStmt: {
                auto* l = static_cast<const LoopStmt*>(s);
                collectExpr(l->init.get()); collectExpr(l->cond.get()); collectExpr(l->incr.get());
                return;
            }
            default: return;
        }
    }

    // ---- the walk --------------------------------------------------------

    void params(const std::vector<Param>& ps) {
        for (auto& p : ps) {
            declare(p.name);
            if (!p.namedKey.empty()) declare(std::string(1, p.sigil) + p.namedKey);
            if (p.subSig) params(*p.subSig);
        }
    }
    // Defaults and `where` clauses see the signature's own names, so they are
    // walked once the whole signature is declared.
    void paramExprs(const std::vector<Param>& ps) {
        for (auto& p : ps) {
            walkExpr(p.defaultVal.get());
            walkExpr(p.whereExpr.get());
            walkExpr(p.litVal.get());
            if (p.subSig) paramExprs(*p.subSig);
        }
    }

    // A routine's own signature declares its names LEFT TO RIGHT: a default or
    // `where` sees the parameters before it (and its own), never a later one —
    // `sub foo($x where { $x == $y }, $y)` is X::Undeclared in Rakudo.
    void paramsInOrder(const std::vector<Param>& ps) {
        for (auto& p : ps) {
            declare(p.name);
            if (!p.namedKey.empty()) declare(std::string(1, p.sigil) + p.namedKey);
            if (p.subSig) paramsInOrder(*p.subSig);
            walkExpr(p.defaultVal.get());
            walkExpr(p.whereExpr.get());
            walkExpr(p.litVal.get());
        }
    }

    void walkBody(const std::vector<Param>& ps, const std::vector<StmtPtr>& body,
                  const std::vector<std::vector<Param>>* alts = nullptr,
                  const Expr* retLiteral = nullptr) {
        pushScope();
        paramsInOrder(ps);
        if (alts) for (auto& a : *alts) params(a);   // `(sig1) | (sig2)` share the body
        walkStmts(body);
        walkExpr(retLiteral);                        // `--> $x` sees the signature
        popScope();
    }

    void walkStmts(const std::vector<StmtPtr>& stmts) {
        for (auto& s : stmts) collectStmt(s.get());
        for (auto& s : stmts) {
            if (s && s->line) curLine = s->line;
            walkStmt(s.get());
        }
    }

    void walkBlock(const Block* b) {
        if (!b) return;
        if (b->stmtForm) { walkStmts(b->stmts); return; }  // already collected out here
        pushScope();
        walkStmts(b->stmts);
        popScope();
    }

    void walkExpr(const Expr* e) {
        if (!e || standDown) return;
        switch (e->kind) {
            case NK::VarExpr: {
                auto* v = static_cast<const VarExpr*>(e);
                walkExpr(v->d().declDefault.get());
                walkExpr(v->d().declShape.get());
                walkExpr(v->d().declTypeExpr.get());
                if (v->declare) { declare(v->name); return; }
                use(v);
                return;
            }
            case NK::SymbolicRef:
                // `::($name)` can name anything at run time, and assigning
                // through one CREATES a symbol. Nothing here is knowable.
                standDown = true;
                return;
            case NK::Call: {
                auto* c = static_cast<const Call*>(e);
                if (nameEvalsCode(c->name)) { standDown = true; return; }
                walkExpr(c->callee.get());
                for (auto& a : c->args) walkExpr(a.get());
                return;
            }
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                if (nameEvalsCode(m->method)) { standDown = true; return; }
                walkExpr(m->inv.get()); walkExpr(m->methodExpr.get());
                for (auto& a : m->args) walkExpr(a.get());
                return;
            }
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                // `require Foo` imports at run time, from a name this pass has
                // no way to resolve to a set of symbols.
                if (u->op == "require") { standDown = true; return; }
                walkExpr(u->operand.get());
                return;
            }
            case NK::Assign: {
                auto* a = static_cast<const Assign*>(e);
                walkExpr(a->target.get()); walkExpr(a->value.get()); return;
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                walkExpr(b->lhs.get()); walkExpr(b->rhs.get()); return;
            }
            case NK::Index: {
                auto* i = static_cast<const Index*>(e);
                walkExpr(i->base.get()); walkExpr(i->index.get()); return;
            }
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                walkExpr(t->cond.get()); walkExpr(t->then.get()); walkExpr(t->els.get()); return;
            }
            case NK::Range: {
                auto* r = static_cast<const RangeExpr*>(e);
                walkExpr(r->from.get()); walkExpr(r->to.get()); return;
            }
            case NK::Pair: {
                auto* p = static_cast<const PairExpr*>(e);
                walkExpr(p->keyExpr.get()); walkExpr(p->value.get()); return;
            }
            case NK::BlockExpr: {
                auto* be = static_cast<const BlockExpr*>(e);
                walkBody(be->params, be->body);
                return;
            }
            case NK::ListExpr:  for (auto& x : static_cast<const ListExpr*>(e)->items) walkExpr(x.get()); return;
            case NK::ArrayLit:  for (auto& x : static_cast<const ArrayLit*>(e)->items) walkExpr(x.get()); return;
            case NK::HashLit:   for (auto& x : static_cast<const HashLit*>(e)->items) walkExpr(x.get()); return;
            case NK::InterpStr: for (auto& x : static_cast<const InterpStr*>(e)->parts) walkExpr(x.get()); return;
            case NK::ChainExpr: for (auto& x : static_cast<const ChainExpr*>(e)->operands) walkExpr(x.get()); return;
            case NK::NqpOp:     for (auto& x : static_cast<const NqpOp*>(e)->args) walkExpr(x.get()); return;
            // A regex body is kept as raw pattern text, never parsed into an
            // AST, so it contributes no references to check — and `:my $*x`
            // inside one declares nothing this pass can see either.
            default: return;
        }
    }

    void walkStmt(const Stmt* s) {
        if (!s || standDown) return;
        switch (s->kind) {
            case NK::ExprStmt: walkExpr(static_cast<const ExprStmt*>(s)->e.get()); return;
            case NK::VarDecl:  walkExpr(static_cast<const VarDecl*>(s)->init.get()); return;
            case NK::SubDecl: {
                auto* sd = static_cast<const SubDecl*>(s);
                walkExpr(sd->nameExpr.get());
                for (auto& t : sd->traits) walkExpr(t.arg.get());
                for (auto& a : sd->immediateArgs) walkExpr(a.get());
                walkExpr(sd->nativeLibExpr.get());
                walkExpr(sd->nativeSymExpr.get());
                walkBody(sd->params, sd->body, &sd->altParams, sd->retLiteral.get());
                return;
            }
            case NK::Block: walkBlock(static_cast<const Block*>(s)); return;
            case NK::IfStmt: {
                auto* f = static_cast<const IfStmt*>(s);
                for (size_t i = 0; i < f->branches.size(); i++) {
                    walkExpr(f->branches[i].first.get());
                    pushScope();
                    declare(f->thenVar);                                   // `if E -> $x { }`
                    if (i < f->branchVars.size()) declare(f->branchVars[i]);
                    if (i < f->branchParams.size()) {                      // `if E -> ($a,$b) { }`
                        params(f->branchParams[i]);
                        paramExprs(f->branchParams[i]);
                    }
                    walkBlock(f->branches[i].second.get());
                    popScope();
                }
                pushScope();
                declare(f->elseVar);
                params(f->elseParams); paramExprs(f->elseParams);
                walkBlock(f->elseBlock.get());
                popScope();
                return;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<const WhileStmt*>(s);
                walkExpr(w->cond.get());
                pushScope();
                declare(w->var);
                params(w->params);
                paramExprs(w->params);
                walkBlock(w->body.get());
                popScope();
                return;
            }
            case NK::RepeatStmt: {
                auto* r = static_cast<const RepeatStmt*>(s);
                // `repeat { my $x = … } while $x` — the condition is evaluated
                // inside the body's scope, and Raku says so.
                pushScope();
                if (r->body) walkStmts(r->body->stmts);
                walkExpr(r->cond.get());
                popScope();
                return;
            }
            case NK::ForStmt: {
                auto* f = static_cast<const ForStmt*>(s);
                walkExpr(f->list.get());
                pushScope();
                for (auto& v : f->vars) declare(v);
                params(f->params);
                paramExprs(f->params);
                walkBlock(f->body.get());
                popScope();
                return;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<const LoopStmt*>(s);
                walkExpr(l->init.get());            // already collected into this scope
                walkExpr(l->cond.get());
                walkExpr(l->incr.get());
                walkBlock(l->body.get());
                return;
            }
            case NK::GivenStmt: {
                auto* g = static_cast<const GivenStmt*>(s);
                walkExpr(g->topic.get());
                pushScope();
                declare(g->var);
                params(g->params); paramExprs(g->params);
                walkBlock(g->body.get());
                popScope();
                pushScope();
                declare(g->elseVar);
                params(g->elseParams); paramExprs(g->elseParams);
                walkBlock(g->elseBody.get());
                popScope();
                return;
            }
            case NK::WhenStmt: {
                auto* w = static_cast<const WhenStmt*>(s);
                walkExpr(w->cond.get());
                walkBlock(w->body.get());
                return;
            }
            case NK::ReturnStmt: walkExpr(static_cast<const ReturnStmt*>(s)->value.get()); return;
            case NK::EnumDecl:   walkExpr(static_cast<const EnumDecl*>(s)->values.get()); return;
            case NK::SubsetDecl: walkExpr(static_cast<const SubsetDecl*>(s)->where.get()); return;
            case NK::UseStmt: {
                auto* u = static_cast<const UseStmt*>(s);
                walkExpr(u->argExpr.get());
                walkExpr(u->ifCond.get());
                // `no strict` turns an undeclared variable into an auto-vivified
                // one, which is the whole point of it. It is a LEXICAL pragma:
                // standing the whole pass down here let it out of its block, so
                // `{ no strict; $a = 5 }; $b = 7` compiled — Rakudo rejects $b.
                // `use strict` is the same switch the other way: inside a lax
                // file it turns the check back on for its own scope, which is
                // the only thing the pragma has ever had to do (strict is the
                // default, so at the top of a file it is a no-op).
                if (u->module == "strict") { noStrict = u->isNo; return; }
                // `use lib 'dir'` widens where an import will be found, so it
                // widens where this pass looks for one. A COMPUTED path
                // (`use lib $?FILE.IO.parent`) names a directory only the run
                // can know, and any module could be hiding in it.
                if (u->module == "lib") {
                    if (!u->arg.empty()) extraLibs.push_back(u->arg);
                    for (auto& a : u->importArgs) extraLibs.push_back(a);
                    if (u->argExpr && u->arg.empty()) standDown = true;
                    return;
                }
                if (!u->isNeed && !u->module.empty() && !isPragmaName(u->module))
                    imports.insert(u->module);
                return;
            }
            case NK::ClassDecl: {
                auto* c = static_cast<const ClassDecl*>(s);
                walkExpr(c->nameExpr.get());
                walkExpr(c->verExpr.get()); walkExpr(c->authExpr.get()); walkExpr(c->apiExpr.get());
                pushScope();
                params(c->roleParams);
                paramExprs(c->roleParams);
                // The package body's own lexicals are in scope for the attribute
                // defaults written above them (`my %H = …; has $.g = %H;`), so
                // they are registered before anything in this class is walked.
                for (auto& x : c->body) collectStmt(x.get());
                for (auto& a : c->attrs) {
                    // `has $x` (no twigil) is read as a plain `$x` throughout the
                    // class. The AST does not record which spelling was written,
                    // so the bare name is registered for every attribute — the
                    // safe direction, since the twigil forms are exempt anyway.
                    // (…unless the twigil WAS written: `has $.name` names no `$name`)
                    if (!a.twigilWritten) declare(std::string(1, a.sigil) + a.name);
                    // the `$!x` form too — never itself checked (twigils are exempt),
                    // but in scope for a "Did you mean '$!x'?" on a bare `$x`
                    declare(std::string(1, a.sigil) + "!" + a.name);
                    // `has $.x` is reached as `$!x`/`$.x` — twigil forms the
                    // runtime exempts and checks by its own route.
                    walkExpr(a.def.get());
                    walkExpr(a.whereExpr.get());
                    for (auto& t : a.userTraits) walkExpr(t.second.get());
                }
                for (auto& ra : c->roleArgs) for (auto& x : ra.second) walkExpr(x.get());
                // The body first: a lexical the package declares must be in
                // scope for the methods that call it, whichever order they sit in.
                walkStmts(c->body);
                for (auto& m : c->methods) {
                    if (!m) continue;
                    if (m->line) curLine = m->line;
                    walkStmt(m.get());
                }
                popScope();
                return;
            }
            default: return;  // Last/Next/Redo/Empty/NamedRegexDecl — no expressions to walk
        }
    }
};

// Is the place before `s[at]` inside a name? `-` and `'` join two parts of one
// only when a letter follows them: `'&foo'` in quotes names `foo`.
bool inName(std::string_view s, size_t at) {
    if (!at || at >= s.size()) return false;
    const auto word = [](char c) { return ascii::isalnum((unsigned char)c) || c == '_'; };
    const auto joins = [&](size_t i) {
        return (s[i] == '-' || s[i] == '\'') && i && word(s[i - 1]) && i + 1 < s.size() &&
               (ascii::isalpha((unsigned char)s[i + 1]) || s[i + 1] == '_');
    };
    return (word(s[at - 1]) && (word(s[at]) || joins(at))) || joins(at - 1);
}
bool wordAt(const std::string& hay, const std::string& word) {
    for (size_t p = hay.find(word); p != std::string::npos; p = hay.find(word, p + 1)) {
        if (inName(hay, p) || inName(hay, p + word.size())) continue;
        return true;
    }
    return false;
}
// `hay` mentions the WHOLE sigilled name, not merely something starting with
// it. Without the trailing boundary `$s` matches inside `$setting`, and any
// short name would be cleared by any module large enough to contain it.
bool nameIn(const std::string& hay, const std::string& name) {
    for (size_t p = hay.find(name); p != std::string::npos; p = hay.find(name, p + 1)) {
        size_t e = p + name.size();
        if (!inName(hay, e)) return true;
    }
    return false;
}
// …and mentions it where it EXPORTS it: `our $Q is export = 1`, `my @L is
// export(:tag)`. Only an exported name reaches the importer — a module's plain
// `our $Q` does not, and the run dies X::Undeclared on it (#282). The trait
// stands between the name and its initializer, or the statement's end.
bool exportedIn(const std::string& hay, const std::string& name) {
    for (size_t p = hay.find(name); p != std::string::npos; p = hay.find(name, p + 1)) {
        size_t e = p + name.size();
        if (inName(hay, e)) continue;
        size_t stop = hay.find_first_of(";={}", e);
        if (hay.substr(e, (stop == std::string::npos ? hay.size() : stop) - e).find("is export") != std::string::npos)
            return true;
    }
    return false;
}

// The last word on whether a name is declared: does the SOURCE ever spell it as
// one? The AST is not always able to say. rakupp's parser drops binders it
// cannot yet model — a `repeat … -> $x` binding, a destructuring `with … -> ($x)`
// — and erases the pseudo-package qualifier from `$OUR::x`, `$CALLER::y` down to
// a bare name; each of those makes a properly declared variable look undeclared,
// and refusing to run such a program would be much worse than the late error
// this check replaces. So a candidate is dropped unless the text agrees.
//
// The cost is the cross-scope case: a name declared in one routine and used in
// another is no longer reported. What is bought is that every finding means
// "this name is declared NOWHERE in this file", which no gap in the parser can
// falsify. The AST pass is still what produces the candidates — it knows about
// placeholder parameters and signatures, which no text scan could — this only
// ever removes them.
bool textDeclares(const std::string& src, const std::string& name) {
    if (src.empty() || name.size() < 2) return true;   // nothing to check against
    const std::string bare = name.substr(1);
    // Written package-qualified somewhere — `$OUR::x`, `$Foo::x`, `CALLER::<$x>`.
    if (nameIn(src, "::" + bare)) return true;
    for (size_t p = src.find(name); p != std::string::npos; p = src.find(name, p + 1)) {
        size_t e = p + name.size();
        if (inName(src, e)) continue;      // a longer name
        // What stands before it, back to the nearest statement or block
        // boundary — far enough to cover `my Int $x`, `sub f(Str $x where …`
        // and a signature that wrapped onto its own line. Comments are not
        // stripped, so a `# set my counter` above the file's FIRST statement
        // can clear a name it does not really declare; every other position has
        // a `;`/`{`/`}` between it and the comment. Left as is deliberately —
        // stripping could remove a real declarator that followed a `#` inside a
        // string, and losing a finding beats refusing a working program.
        size_t from = p > 240 ? p - 240 : 0;
        std::string pre = src.substr(from, p - from);
        size_t cut = pre.find_last_of(";{}");
        if (cut != std::string::npos) pre = pre.substr(cut + 1);
        if (pre.find("->") != std::string::npos) return true;   // a pointy signature
        for (const char* kw : {"sub", "method", "multi", "submethod"})
            if (wordAt(pre, kw)) return true;
        // …and a variable declarator declares what stands before its initializer
        // only: `my $y = $x` (or `:=`, `.=`) declares $y, and leaves $x a finding
        const auto assigns = [](std::string_view s) {
            for (size_t i = 0; i < s.size(); i++)
                if (s[i] == '=' && (i + 1 == s.size() || !std::strchr("=>~", s[i + 1])) && (i == 0 || !std::strchr("=!<>~", s[i - 1])))
                    return true;
            return false;
        };
        for (std::string_view kw : {"my", "our", "state", "has", "constant"})
            for (size_t k = pre.find(kw); k != std::string::npos; k = pre.find(kw, k + 1))
                if (!inName(pre, k) && !inName(pre, k + kw.size()) &&
                    !assigns(std::string_view(pre).substr(k + kw.size())))
                    return true;
    }
    return false;
}

// A candidate survives only if no imported module could have supplied the name.
// The scan is deliberately blunt: an imported module's source is searched for
// the name as written with `is export` after it, and any such hit clears the
// candidate. It runs only
// once a candidate exists — i.e. on the way to refusing the program — so the
// file reads cost a working run nothing. A module whose source cannot be found,
// or one with a `sub EXPORT` that can export anything it likes, ends the check.
bool clearedByImports(std::vector<UndeclaredVar>& cands,
                      const std::set<std::string>& imports,
                      const std::vector<std::string>& searchPath, bool sixE) {
    for (auto& mod : imports) {
        // A module the COMPILER answers has no source to scan: it hands out
        // builtins directly, and the names it provides are known exactly. Ask
        // for them rather than reading a file — the file may not even exist,
        // and when it does exist (an installed copy this engine will not load)
        // reading it is 10 ms for nothing.
        if (rakuppCompilerAnswersModule(mod)) {
            std::set<std::string> given;
            rakuppCompilerAnsweredNames(mod, given);
            cands.erase(std::remove_if(cands.begin(), cands.end(),
                                       [&](const UndeclaredVar& c) { return given.count(c.name) != 0; }),
                        cands.end());
            if (cands.empty()) return true;
            continue;
        }
        std::string path, src;
        if (!rakuppFindModuleSource(mod, searchPath, path, src, sixE)) return false;
        // (an EXPORT:: package, written out by hand, exports what it holds)
        if (src.find("sub EXPORT") != std::string::npos || src.find("EXPORT::") != std::string::npos) return false;
        // A `unit` package keeps its `our` names to itself; what stands before
        // it, or in a file with NO package of its own, is declared in GLOBAL,
        // which the importer sees, so there any mention still clears the name
        size_t own = std::string::npos;
        for (const char* kw : {"unit module", "unit package", "unit class", "unit role", "unit grammar", "unit monitor"})
            for (size_t p = src.find(kw); p != std::string::npos && p < own; p = src.find(kw, p + 1))
                if (!inName(src, p) && !inName(src, p + std::strlen(kw))) { own = p; break; }
        const std::string before = src.substr(0, own);
        cands.erase(std::remove_if(cands.begin(), cands.end(),
                                   [&](const UndeclaredVar& c) { return nameIn(before, c.name) || (own != std::string::npos && exportedIn(src, c.name)); }),
                    cands.end());
        if (cands.empty()) return true;
    }
    return true;
}

} // namespace

// Does the text name the operator `name` (`infix:<|>>`), in whichever brackets
// it is written there: `infix:«|>»`, `infix:['|>']`?
size_t readOpName(const std::string& src, size_t open, std::string& name);   // OperatorNames.cpp
static bool spellsOperator(const std::string& src, const std::string& name) {
    const size_t c = name.find(":<");
    if (c == std::string::npos || name.back() != '>') return false;
    const std::string cat = name.substr(0, c + 1), op = name.substr(c + 2, name.size() - c - 3);
    for (size_t p = src.find(cat); p != std::string::npos; p = src.find(cat, p + 1)) {
        std::string there;
        if (readOpName(src, p + cat.size(), there) != std::string::npos && there == op) return true;
    }
    return false;
}

// The same blunt scan for a ROUTINE name, for the compile-time call check
// (CallCheck.cpp): could an imported module be what supplies `name` — a
// shadowing sub, or multi candidates beside the unit's own? Any doubt answers
// yes: a module whose source cannot be found, or one with a `sub EXPORT`.
bool importsMaySupplyName(const std::set<std::string>& imports, const std::vector<std::string>& searchPath,
                          bool sixE, const std::string& name) {
    for (auto& mod : imports) {
        if (rakuppCompilerAnswersModule(mod)) {
            std::set<std::string> given;
            rakuppCompilerAnsweredNames(mod, given);
            if (given.count(name) || given.count("&" + name)) return true;
            continue;
        }
        std::string path, src;
        if (!rakuppFindModuleSource(mod, searchPath, path, src, sixE)) return true;
        if (src.find("sub EXPORT") != std::string::npos || wordAt(src, name) || spellsOperator(src, name)) return true;
        // (an EXPORT:: package filled under computed names: `OUR::{"&$_"} := …`)
        if (src.find("EXPORT::") != std::string::npos)
            for (const char* fill : {"OUR::{", "OUR::.", ".WHO", "BIND-KEY"}) if (src.find(fill) != std::string::npos) return true;
        // an exported enum's COMPUTED members are named nowhere in its text (#297):
        // `enum Square is export (1..8 X[R~] "a".."h")` supplies `e1`
        for (size_t at = src.find("enum"); at != std::string::npos; at = src.find("enum", at + 4)) {
            const size_t end = src.find(';', at);
            const std::string decl = src.substr(at, end == std::string::npos ? std::string::npos : end - at);
            if (decl.find("is export") != std::string::npos && decl.find('(') != std::string::npos) return true;
        }
    }
    return false;
}

std::vector<UndeclaredVar> findUndeclaredVars(const Program& prog, const std::string& src,
                                              const std::vector<std::string>& searchPath, bool scoped) {
    Checker C;
    C.pushScope();   // unit scope
    C.walkStmts(prog.stmts);
    C.popScope();
    if (C.standDown || C.out.empty()) return {};
    if (!scoped)
        C.out.erase(std::remove_if(C.out.begin(), C.out.end(),
                                   [&](const UndeclaredVar& c) { return !c.heredoc && textDeclares(src, c.name); }),
                    C.out.end());
    if (C.out.empty()) return {};
    if (!C.imports.empty()) {
        std::vector<std::string> sp(C.extraLibs.begin(), C.extraLibs.end());
        sp.insert(sp.end(), searchPath.begin(), searchPath.end());
        if (!clearedByImports(C.out, C.imports, sp, prog.langRev >= 2)) return {};
    }
    std::sort(C.out.begin(), C.out.end(),
              [](const UndeclaredVar& a, const UndeclaredVar& b) {
                  if (a.line != b.line) return a.line < b.line;
                  return a.name < b.name;
              });
    return C.out;
}

LaxVars findLaxVars(const Program& prog, const std::string& src) {
    Checker C;
    C.pushScope();   // unit scope
    C.walkStmts(prog.stmts);
    C.popScope();
    LaxVars r;
    r.complete = !C.standDown;
    // The same last word the report gets: a name the source spells as a
    // declaration anywhere is one the backend may well declare, so it is not
    // ours to route through the runtime.
    for (auto& n : C.lax)
        if (!textDeclares(src, n)) r.names.insert(n);
    return r;
}

bool declCheckEnabled() {
    const char* off = std::getenv("RAKUPP_NO_DECLCHECK");
    return !(off && *off && std::string(off) != "0");
}

// The routines Rakudo 2026.09's core setting holds as lexicals (`CORE::.keys`
// that start with `&`, its operators aside, which no variable's spelling comes
// near): an undeclared variable's suggestions take them in, as Rakudo's
// suggest_lexicals does, so `$prnt` suggests `&print` and `$nope` `&none` and
// `&note`. Generated from that release; a routine Raku++ has and Rakudo's core
// lacks is not suggested, nor the other way round.
const std::vector<std::string>& coreRoutineNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> v;
        const std::string all =
        "DEFINITE DYNAMIC-FALLBACK EVAL EVALFILE HOW NYI REPR RUN-MAIN VAR WHAT WHERE WHICH WHO abs "
        "acos acosec acosech acosh acotan acotanh all any append asec asech asin asinh atan atan2 "
        "atanh atomic-add-fetch atomic-assign atomic-dec-fetch atomic-fetch atomic-fetch-add "
        "atomic-fetch-dec atomic-fetch-inc atomic-fetch-sub atomic-inc-fetch atomic-sub-fetch await "
        "bag cache callframe callsame callwith cas categorize ceiling chars chdir chmod chomp chop "
        "chown chr chrs cis classify close comb combinations copy cos cosec cosech cosh cotan cotanh "
        "cross deepmap defined die dir done duckmap elems emit end exit exp expmod fail fc first flat "
        "flip floor full-barrier get getc gist goto grep hash head index indices indir infix:«(<)» "
        "infix:«(<+)» infix:«(<=)» infix:«(>)» infix:«(>+)» infix:«(>=)» infix:«+<» infix:«+>» "
        "infix:«<=>» infix:«<=» infix:«<» infix:«=>» infix:«>=» infix:«>» infix:«~<» infix:«~>» "
        "is-prime item join keys kv last lastcall lc leave lines link list log log10 log2 lsb make "
        "map max min minmax mix mkdir move msb next nextcallee nextsame nextwith nodemap none not "
        "note one open ord ords pair pairs parse-base parse-names permutations pick pop prepend print "
        "printf proceed produce prompt push put rand redo reduce rename repeated repl return "
        "return-rw reverse rindex rmdir roll roots rotate round roundrobin run samecase samemark "
        "samewith say sec sech set shell shift sign signal sin sinh skip sleep sleep-timer "
        "sleep-until slip slurp so sort splice split sprintf spurt sqrt squish srand subbuf-rw substr "
        "substr-rw succeed sum symlink tail take take-rw tan tanh tc tclc trim trim-leading "
        "trim-trailing truncate uc undefine unimatch uniname uninames uniparse uniprop uniprops "
        "unique unival univals unlink unpolar unshift val values warn wordcase words zip ";
        for (size_t i = 0, e; i < all.size(); i = e + 1) {
            e = all.find(' ', i); if (e == std::string::npos) e = all.size();
            if (e > i) v.push_back("&" + all.substr(i, e - i));
        }
        return v;
    }();
    return names;
}

int reportUndeclaredVars(const std::vector<UndeclaredVar>& findings,
                         const std::string& fileName, const std::string& src) {
    // The source split lazily: only a reported line is ever looked up.
    auto sourceLine = [&](int line) -> std::string {
        if (src.empty() || line <= 0) return "";
        size_t pos = 0;
        for (int i = 1; i < line; i++) {
            pos = src.find('\n', pos);
            if (pos == std::string::npos) return "";
            pos++;
        }
        size_t end = src.find('\n', pos);
        std::string s = src.substr(pos, end == std::string::npos ? end : end - pos);
        while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
        size_t lead = s.find_first_not_of(" \t");
        return lead == std::string::npos ? "" : s.substr(lead);
    };
    // A variable inside an interpolated string is built by a sub-parser that
    // knows nothing of the file's line numbering, so its node carries none and
    // the finding lands on the line the STATEMENT started. Walk forward to the
    // first line that actually spells the name — for a single-line statement
    // that is the same line, and for a wrapped one it is the right one.
    auto locate = [&](const UndeclaredVar& f) {
        for (int l = f.line; l < f.line + 200; l++) {
            std::string ln = sourceLine(l);
            if (ln.empty() && l > f.line) continue;
            if (ln.find(f.name) != std::string::npos) return l;
        }
        return f.line;
    };
    std::cerr << "===SORRY!=== Error while compiling " << fileName << "\n";
    for (auto& f : findings) {
        int line = locate(f);
        std::vector<std::string> cands = f.inScope;
        cands.insert(cands.end(), coreRoutineNames().begin(), coreRoutineNames().end());
        std::cerr << undeclaredVariableMessage(f.name, variableSuggestions(f.name, cands)) << "\n"
                  << "at " << fileName << ":" << line << "\n";
        std::string ln = sourceLine(line);
        if (ln.empty()) continue;
        // Point at the variable itself when the line says where it is; the AST
        // carries no column, so the name is located by searching the line.
        size_t at = ln.find(f.name);
        if (at != std::string::npos)
            std::cerr << "------> " << ln.substr(0, at) << "\u23CF" << ln.substr(at) << "\n";
        else
            std::cerr << "------> " << ln << "\n";
    }
    return 1;
}

} // namespace rakupp
