// The scopes `OUTER::` counts, corrected for the statements the parser builds
// out of other statements — see OuterHops.h.
#include "OuterHops.h"
#include "AstSerial.h"
#include <memory>
#include <string>
#include <unordered_set>
#include <utility>

namespace rakupp::outerhops {

thread_local bool seen = false;

namespace {

bool isModifier(const Stmt& s) {
    switch (s.kind) {
        case NK::ForStmt: return static_cast<const ForStmt&>(s).modifier;
        case NK::IfStmt: return static_cast<const IfStmt&>(s).modifier;
        case NK::WhileStmt: return static_cast<const WhileStmt&>(s).modifier;
        case NK::GivenStmt: return static_cast<const GivenStmt&>(s).modifier;
        default: return false;
    }
}

// Walks a statement, knowing how many scopes inside it each node stands. Every
// lookup that steps out of the statement gets `by` more steps.
struct Shift : AstVisitor {
    int by = 0;             // 0: only look
    bool found = false;     // a lookup that steps out of the statement
    bool declares = false;  // a declaration of the statement's own
    int depth = 0;
    std::unordered_set<const Stmt*> noScope;   // the block of a statement modifier, which runs where it stands

    void lookup(long long& hops) {
        // (at -1 a step to the statement's own edge is not one out of it)
        if (hops < depth + (by > 0 ? 0 : 1)) return;
        found = true;
        hops += by;
    }
    void hopsArg(Call& c, size_t at) {
        if (c.args.size() <= at || c.args[at]->kind != NK::IntLit) return;
        lookup(static_cast<IntLit&>(*c.args[at]).v);
    }
    // `OUTER::OUTER::MY`: a chain that begins at this scope
    void chain(std::string& s) {
        long long hops = 0;
        size_t p = 0;
        while (s.compare(p, 7, "OUTER::") == 0) { hops++; p += 7; }
        std::string rest = s.substr(p);
        if (rest == "OUTER") { hops++; rest = "MY"; }
        else if (rest == "OUTERS") { hops++; rest = "LEXICAL"; }
        else if (rest != "MY" && rest.compare(0, 4, "MY::") != 0 && rest != "LEXICAL") return;
        const long long was = hops;
        lookup(hops);
        if (hops == was) return;
        s.clear();
        for (; hops > 0; hops--) s += "OUTER::";
        s += rest;
    }

    void expr(Expr& e) override {
        if (e.kind == NK::BlockExpr) { depth++; return; }
        if (e.kind == NK::VarExpr && depth == 0 && static_cast<VarExpr&>(e).declare) declares = true;
        if (e.kind != NK::Call) return;
        auto& c = static_cast<Call&>(e);
        if (c.name == "__sym-lookup" || c.name == "__sym-exists" || c.name == "__sym-pair") {
            // (`UNIT::<$x>:exists` counts from the unit)
            if (c.args.size() > 2 && c.args[2]->kind == NK::StrLit) {
                const std::string& pkg = static_cast<StrLit&>(*c.args[2]).v;
                if (pkg != "MY" && pkg != "OUTER" && pkg != "LEXICAL") return;
            }
            hopsArg(c, 1);
        }
        else if (c.name == "__pseudo-stash" && !c.args.empty() && c.args[0]->kind == NK::StrLit)
            chain(static_cast<StrLit&>(*c.args[0]).v);
    }
    void exprDone(Expr& e) override { if (e.kind == NK::BlockExpr) depth--; }

    void stmt(Stmt& s) override {
        if (s.kind == NK::SubDecl && depth == 0) declares = true;
        if (isModifier(s)) {
            if (s.kind == NK::ForStmt) noScope.insert(static_cast<ForStmt&>(s).body.get());
            else if (s.kind == NK::WhileStmt) noScope.insert(static_cast<WhileStmt&>(s).body.get());
            else if (s.kind == NK::GivenStmt) noScope.insert(static_cast<GivenStmt&>(s).body.get());
            else for (auto& br : static_cast<IfStmt&>(s).branches) noScope.insert(br.second.get());
        }
        if (scope(s)) depth++;
    }
    void stmtDone(Stmt& s) override { if (scope(s)) depth--; }
    bool scope(const Stmt& s) const {
        return s.kind == NK::SubDecl || (s.kind == NK::Block && !noScope.count(&s));
    }
};

void walk(std::vector<StmtPtr>& stmts, Shift& v) {
    Program p;
    p.stmts.swap(stmts);
    walkAst(p, v);
    p.stmts.swap(stmts);
}

} // namespace

void forModifier(ForStmt& fs) {
    if (!seen || !fs.body || fs.body->stmts.size() != 1 || !fs.body->stmts[0]) return;
    // `{ … } for LIST`: the block is the loop's scope, and it is there
    const Stmt& only = *fs.body->stmts[0];
    if (only.kind == NK::Block) return;
    if (only.kind == NK::ExprStmt)
        if (const Expr* e = static_cast<const ExprStmt&>(only).e.get(); e && e->kind == NK::BlockExpr) return;
    Shift look;
    walk(fs.body->stmts, look);
    if (!look.found) return;
    // With a real block the count is right as it stands, and the scope outside
    // still has its own `$_`. A `my` in EXPR belongs outside, though, so such a
    // statement stays as it is and counts one step less.
    if (!look.declares) { fs.modifier = false; return; }
    Shift v;
    v.by = -1;
    walk(fs.body->stmts, v);
}

void doWrapper(BlockExpr& be, bool bodyToo) {
    if (!seen || be.body.size() != 1 || !be.body[0]) return;
    Shift v;
    v.by = 1;
    if (bodyToo) {
        Stmt& s = *be.body[0];
        Block* b = s.kind == NK::GivenStmt ? static_cast<GivenStmt&>(s).body.get() : nullptr;
        if (b) walk(b->stmts, v);
    }
    walk(be.body, v);
}

} // namespace rakupp::outerhops
