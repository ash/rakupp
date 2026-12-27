// The interpreter's loop kernels for natively compiled code. A loop of plain
// Int, Num and Str arithmetic over the program's variables runs in the
// interpreter as a loop kernel (IntKernel.cpp), on machine words; `--exe` code
// ran the same loop on boxed Values and was up to 9x slower than the
// interpreter on such loops (arrayops, rats, time-parts in raku-bench,
// 2026-12-22). So a compiled loop asks the kernel first: the loop's statement
// is serialized into the binary, and at run time rtKernelLoop (IntKernel.cpp)
// hands it to the interpreter's own tryLoopKernel with the native locals it
// reads copied in. When the kernel declines, nothing has run and the native
// loop that follows the bridge runs as it always did.
//
// The kernel sees the program only through those copies and the interpreter's
// state, so a loop is bridged only when that view is the compiled program's
// own: every name it reads from outside is a plain lexical `$`, `@` or `%`
// local (no type, smiley, `where` or native type, whose checks are the
// compiled code's), it calls none of the program's routines or operators
// (native code, which the kernel cannot see and would take for the
// built-ins), and it leaves only by its own end (no `return`, no label). A
// loop the kernel could never take costs one test of its decision per entry.
// Nor is a loop bridged whose time goes to code faster than the kernel
// (codegenBridgeUnlessFast).
// Free functions, kept apart from Codegen.cpp, which is at its size ceiling
// (tools/source-helpers/budget.txt).
#include "../Ast.h"
#include "../AstSerial.h"
#include "../Codegen.h"
#include <algorithm>
#include <cstring>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace rakupp {

bool declaresUnderModifier(Stmt* s);   // ModifierDecls.cpp

namespace {

// Is `n` a plain variable name — a sigil and a letter or `_` after it, not a
// twigil, a special or `$_`?
bool plainName(const std::string& n) {
    if (n.size() < 2 || (n[0] != '$' && n[0] != '@' && n[0] != '%')) return false;
    const unsigned char c = (unsigned char)n[1];
    if (n == "$_" || n == "@_" || n == "%_") return false;
    return c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

struct Scan {
    const std::function<bool(const std::string&)>& declared;
    std::set<std::string> decl;              // declared in the scope being walked
    std::vector<const VarExpr*> uses;        // the variables read there, declared in it or further out
    std::set<std::string> bound;             // every name a scope inside the loop declared or bound
    bool ok = true;
    bool blocks = false;                     // a chain's stages: a block's `$_` and parameter are its own
    bool routine = false;                    // a method's body: its `return` is its own
    const std::function<SubDecl*(const std::string&)>* twinSub = nullptr;   // a program sub the loop may call
    std::vector<SubDecl*> subs;              // …the ones it calls
    std::set<std::string> terms;             // every bare name it reads (a constant's, perhaps)

    void op(const std::string& kind, const std::string& o) {
        if (declared(kind + ":<" + o + ">")) ok = false;
    }
    // A scope inside the loop: `body` walks it and `binds` are the names its
    // header binds (`for … -> $x`, `if … -> $x`). What it declares hides an
    // outer variable of the name inside it and nowhere else, so its reads of
    // any other name are the enclosing scope's. A statement modifier has no
    // scope of its own but for what it binds: `leaks` leaves its `my`s outside.
    void scoped(const std::set<std::string>& binds, bool leaks, const std::function<void()>& body) {
        std::set<std::string> outerDecl;
        std::vector<const VarExpr*> outerUses;
        outerDecl.swap(decl);
        outerUses.swap(uses);
        body();
        bound.insert(binds.begin(), binds.end());
        bound.insert(decl.begin(), decl.end());
        for (const VarExpr* v : uses)
            if (!binds.count(v->name) && (leaks || !decl.count(v->name))) outerUses.push_back(v);
        if (leaks) outerDecl.insert(decl.begin(), decl.end());
        decl.swap(outerDecl);
        uses.swap(outerUses);
    }
    // A block with what its header binds: a name, a signature, the topic. A
    // signature with a check, a default or a nested one is none the kernels take.
    void block(Block* b, const std::string& var, const std::vector<Param>& params, bool topic, bool leaks = false) {
        if (!b || !ok) return;
        if (b->isCatch || !b->phaser.empty()) { ok = false; return; }
        std::set<std::string> binds;
        if (!var.empty()) binds.insert(var);
        if (topic) binds.insert("$_");
        for (auto& p : params) {
            if (p.defaultVal || p.whereExpr || p.litVal || p.subSig) { ok = false; return; }
            binds.insert(p.name);
        }
        scoped(binds, leaks, [&] { for (auto& st : b->stmts) walk(st.get()); });
    }
    void walk(Node* n) {
        if (!n || !ok) return;
        static const std::vector<Param> none;
        switch (n->kind) {
            case NK::VarExpr: {
                auto* v = static_cast<VarExpr*>(n);
                if (v->name.size() > 1 && v->name[0] == '&' && declared(v->name.substr(1))) { ok = false; return; }
                if (v->declare) decl.insert(v->name);
                else uses.push_back(v);
                break;
            }
            case NK::Call: {
                auto* c = static_cast<Call*>(n);
                if (!c->name.empty() && declared(c->name)) {
                    SubDecl* d = twinSub && !c->callee ? (*twinSub)(c->name) : nullptr;
                    if (!d) { ok = false; return; }
                    if (std::find(subs.begin(), subs.end(), d) == subs.end()) subs.push_back(d);
                }
                break;
            }
            case NK::NameTerm:
                if (declared(static_cast<NameTerm*>(n)->name)) { ok = false; return; }
                terms.insert(static_cast<NameTerm*>(n)->name);
                break;
            case NK::Binary: op("infix", static_cast<Binary*>(n)->op); break;
            case NK::Assign: {
                const std::string& o = static_cast<Assign*>(n)->op;
                if (o.size() > 1 && o.back() == '=') op("infix", o.substr(0, o.size() - 1));
                break;
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(n);
                op(u->postfix ? "postfix" : "prefix", u->op);
                static const std::set<std::string> ctl = {"return", "return-rw", "take", "take-rw", "emit",
                                                          "done", "succeed", "proceed", "leave"};
                if (ctl.count(u->op) && !(routine && u->op == "return")) ok = false;
                break;
            }
            // what leaves the loop past its end, or is a routine of its own
            case NK::BlockExpr: {
                auto* b = static_cast<BlockExpr*>(n);
                if (!blocks || b->isSub || !b->phaser.empty()) { ok = false; return; }
                std::set<std::string> binds{"$_"};
                for (auto& p : b->params) binds.insert(p.name);
                scoped(binds, false, [&] { forEachAstChild(n, [this](Node* c) { walk(c); }); });
                return;
            }
            case NK::ReturnStmt: if (routine) break; ok = false; return;
            case NK::SubDecl: case NK::ClassDecl: case NK::EnumDecl: case NK::SubsetDecl:
            case NK::NamedRegexDecl: case NK::UseStmt: case NK::SymbolicRef: case NK::NqpOp:
                ok = false; return;
            case NK::LastStmt: if (!static_cast<LastStmt*>(n)->target.empty()) { ok = false; return; } break;
            case NK::NextStmt: if (!static_cast<NextStmt*>(n)->target.empty()) { ok = false; return; } break;
            case NK::RedoStmt: ok = false; return;
            case NK::Block: block(static_cast<Block*>(n), "", none, false); return;
            // the statements whose header binds a name for their block (all else
            // in a header is read, and declares, in the scope around it)
            case NK::ForStmt: {
                auto* f = static_cast<ForStmt*>(n);
                if (f->destructure || f->vars.size() > 1) { ok = false; return; }
                walk(f->list.get());
                block(f->body.get(), f->vars.empty() ? "" : f->vars[0], f->params, f->vars.empty() && f->params.empty(), f->modifier);
                return;
            }
            case NK::IfStmt: {
                auto* i = static_cast<IfStmt*>(n);
                for (size_t k = 0; k < i->branches.size(); k++) {
                    walk(i->branches[k].first.get());
                    block(i->branches[k].second.get(),
                          k < i->branchVars.size() && !i->branchVars[k].empty() ? i->branchVars[k] : k ? "" : i->thenVar,
                          k < i->branchParams.size() ? i->branchParams[k] : none, false, i->modifier);
                }
                block(i->elseBlock.get(), i->elseVar, i->elseParams, false);
                return;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(n);
                walk(w->cond.get());
                block(w->body.get(), w->var, w->params, false, w->modifier);
                return;
            }
            case NK::RepeatStmt: {
                auto* r = static_cast<RepeatStmt*>(n);
                walk(r->cond.get());
                block(r->body.get(), r->var, none, false);
                return;
            }
            case NK::GivenStmt: {
                auto* g = static_cast<GivenStmt*>(n);
                walk(g->topic.get());
                block(g->body.get(), g->var, g->params, true, g->modifier);
                block(g->elseBody.get(), g->elseVar, g->elseParams, !g->elseOuterTopic);
                return;
            }
            default: break;
        }
        forEachAstChild(n, [this](Node* c) { walk(c); });
    }
};

// What both bridges open with: the node, serialized into the binary and read
// back once (`__ks`), and the native locals it reads by name (`__kn`, `__kv`,
// `__kc` of them); "" when one of those is not a plain local.
std::string bridgeHead(const Scan& sc, const std::set<std::string>& own, Node* node, const char* kind,
                       std::string (*mangleVar)(const std::string&), std::string (*cesc)(const std::string&),
                       const std::vector<std::pair<std::string, std::string>>& extra = {}) {
    std::vector<std::string> names;
    std::set<std::string> seen;
    for (const VarExpr* v : sc.uses) {
        if (own.count(v->name) || sc.decl.count(v->name)) continue;
        if (!plainName(v->name)) return "";
        const VarDeclInfo& d = v->d();
        if ((v->name[0] == '$' && !v->lexResolved) || !d.readType.empty() || d.readSmiley || d.readWhereOwn ||
            v->nativeIntRead || v->nativeNumRead || v->nativeStrRead || v->pkgSymbol || v->viaPseudoPkg || v->processScoped)
            return "";
        if (seen.insert(v->name).second) names.push_back(v->name);
    }
    Program p;   // (a statement; an expression goes in as one)
    const bool stmt = std::string(kind) == "Stmt";
    if (stmt) p.stmts.emplace_back(static_cast<Stmt*>(node));
    else { auto es = std::make_unique<ExprStmt>(); es->e.reset(static_cast<Expr*>(node)); p.stmts.push_back(std::move(es)); }
    std::string blob;
    try { blob = serializeAst(p); } catch (...) { blob.clear(); }
    if (stmt) p.stmts[0].release();   // the program's AST still owns it
    else static_cast<ExprStmt*>(p.stmts[0].get())->e.release();
    if (blob.empty()) return "";
    std::ostringstream o;
    o << "static const unsigned char __kb[] = {";
    for (size_t i = 0; i < blob.size(); i++) o << (i ? "," : "") << (unsigned)(unsigned char)blob[i];
    o << "}; static " << kind << "* const __ks = rtAot" << (stmt ? "Stmt" : "Node") << "(__kb, sizeof __kb); ";
    if (names.empty() && extra.empty()) o << "const char* const* __kn = nullptr; Value** __kv = nullptr; ";
    else {
        o << "const char* const __kn[] = {";
        for (auto& n : names) o << cesc(n) << ", ";
        for (auto& x : extra) o << cesc(x.first) << ", ";
        o << "}; Value* __kv[] = {";
        for (auto& n : names) o << "&" << mangleVar(n) << ", ";
        for (auto& x : extra) o << x.second << ", ";
        o << "}; ";
    }
    o << "const std::size_t __kc = " << names.size() + extra.size() << "; ";
    return o.str();
}

// The program's top-level `constant`s of sigilless names: the ones the kernel
// folds into a sub's body (a term it finds in the global scope, among the
// interpreter's constantNames_), which compiled code keeps as file statics.
std::set<std::string> topConstants(const Program* prog) {
    std::set<std::string> out;
    for (size_t i = 0; prog && i < prog->stmts.size(); i++) {
        Stmt* st = prog->stmts[i].get();
        Expr* e = st && st->kind == NK::ExprStmt ? static_cast<ExprStmt*>(st)->e.get() : nullptr;
        auto* a = e && e->kind == NK::Assign ? static_cast<Assign*>(e) : nullptr;
        auto* v = a && a->op == "=" && a->target && a->target->kind == NK::VarExpr ? static_cast<VarExpr*>(a->target.get()) : nullptr;
        if (v && v->declare && v->d().declScope == "constant" && v->d().declType.empty() && !v->name.empty() &&
            !std::strchr("$@%&", v->name[0]))
            out.insert(v->name);
    }
    return out;
}

// A program sub a bridged loop calls, serialized for its KERNEL TWIN
// (rtSubTwin, AotModules.cpp), or "" for one the kernel could never take or
// whose body reads a name the global scope it closes over does not hold:
// anything but its parameters, its own `my`s and top-level constants (`used`
// gets those). It calls no routine of the program's: a twin's calls resolve
// in the global scope, where compiled code registers none.
std::string subTwinBlob(SubDecl* d, const std::function<bool(const std::string&)>& declared,
                        const std::set<std::string>& consts, std::set<std::string>& used) {
    if (d->isMethod || d->isMulti || d->isProto || d->isNative || d->name.empty() || d->body.empty() || d->body.size() > 16 ||
        !d->traits.empty() || d->deprecated || d->testAssertion || !d->retType.empty() || d->retRw || !d->hadSig ||
        !d->altParams.empty() || d->immediateCall)
        return "";
    std::set<std::string> own;
    for (auto& p : d->params) {
        if (p.sigil != '$' || p.named || p.slurpy || p.optional || p.invocant || p.defaultVal || p.subSig ||
            p.whereExpr || p.coerce || p.isRw || p.isRaw || !plainName(p.name))
            return "";
        own.insert(p.name);
    }
    Scan sc{declared};
    sc.routine = true;
    for (auto& st : d->body) sc.walk(st.get());
    if (!sc.ok) return "";
    for (const VarExpr* v : sc.uses)
        if (!own.count(v->name) && !sc.decl.count(v->name)) return "";
    for (auto& t : sc.terms) if (consts.count(t)) used.insert(t);
    Program p;
    p.stmts.emplace_back(d);
    std::string blob;
    try { blob = serializeAst(p); } catch (...) { blob.clear(); }
    p.stmts[0].release();   // the program still owns it
    return blob;
}

// Is `d` the program's only routine of its name, at any depth? A sub of that
// name in a block or class body, a `&name` parameter or a named regex could
// be what a call in some scope reaches, which the twin in the loop's scope
// would hide.
bool onlyRoutineOfName(const Program* prog, const SubDecl* d) {
    int seen = 0;
    auto params = [&](const std::vector<Param>& ps) {
        for (auto& p : ps) if (p.name.size() > 1 && p.name[0] == '&' && p.name.compare(1, std::string::npos, d->name) == 0) seen += 2;
    };
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || seen > 1) return;
        if (n->kind == NK::SubDecl) {
            auto* s = static_cast<SubDecl*>(n);
            if (!s->isMethod && s->name == d->name) seen += s == d ? 1 : 2;
            params(s->params);
        }
        if (n->kind == NK::NamedRegexDecl && static_cast<NamedRegexDecl*>(n)->name == d->name) seen += 2;
        if (n->kind == NK::BlockExpr) params(static_cast<BlockExpr*>(n)->params);
        forEachAstChild(n, walk);
    };
    for (size_t i = 0; prog && i < prog->stmts.size(); i++) walk(prog->stmts[i].get());
    return seen == 1;
}

std::string byteList(const std::string& blob) {
    std::ostringstream o;
    for (size_t i = 0; i < blob.size(); i++) o << (i ? "," : "") << (unsigned)(unsigned char)blob[i];
    return o.str();
}

}  // namespace

// Does the loop read a variable from outside it whose name a scope inside it
// declares as well (`for ^9 { if $_ { my $n = 1 }; $s += $n }`)? The unboxed
// lane has one C++ local for a name, so it cannot hold both.
bool codegenLoopReusesName(Stmt* s) {
    const std::function<bool(const std::string&)> none = [](const std::string&) { return false; };
    Scan sc{none};
    sc.routine = true;
    sc.walk(s);
    if (!sc.ok) return true;
    for (const VarExpr* v : sc.uses)
        if (!sc.decl.count(v->name) && sc.bound.count(v->name)) return true;
    return false;
}

namespace {

// Is a loop's native form the faster one? `laned` answers for a loop emitted
// as an unboxed lane and, under -O, for a statement or condition emitted as a
// guarded int lane: both are C++ on machine words, which the kernel's own ops
// do not match, while everything boxed is slower than the kernel.
struct FastLoop {
    const std::function<bool(const Node*)>& laned;

    static bool scalar(const Expr* e) {
        return e && e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->name[0] == '$';
    }
    static bool literal(const Expr* e) {
        return e && (e->kind == NK::IntLit || e->kind == NK::NumLit || e->kind == NK::BoolLit);
    }
    static bool isLoop(const Stmt* s) {
        return s->kind == NK::ForStmt || s->kind == NK::WhileStmt || s->kind == NK::LoopStmt || s->kind == NK::RepeatStmt;
    }
    static const Block* bodyOf(const Stmt* s) {
        switch (s->kind) {
            case NK::ForStmt: return static_cast<const ForStmt*>(s)->body.get();
            case NK::WhileStmt: return static_cast<const WhileStmt*>(s)->body.get();
            case NK::LoopStmt: return static_cast<const LoopStmt*>(s)->body.get();
            case NK::RepeatStmt: return static_cast<const RepeatStmt*>(s)->body.get();
            default: return nullptr;
        }
    }
    // `for ^3 { … }`: too few turns for the inner loop to outweigh what is
    // around it, which the kernel runs faster.
    static bool fewTurns(const Stmt* s) {
        if (s->kind != NK::ForStmt) return false;
        const Expr* l = static_cast<const ForStmt*>(s)->list.get();
        const Expr *from = nullptr, *to = nullptr;
        if (l && l->kind == NK::Range) { from = static_cast<const RangeExpr*>(l)->from.get(); to = static_cast<const RangeExpr*>(l)->to.get(); }
        else if (l && l->kind == NK::Unary && static_cast<const Unary*>(l)->op == "^") to = static_cast<const Unary*>(l)->operand.get();
        if (!to || to->kind != NK::IntLit || (from && from->kind != NK::IntLit)) return false;
        const long long a = from ? static_cast<const IntLit*>(from)->v : 0, b = static_cast<const IntLit*>(to)->v;
        return b < 16 || (a > 0 && b - a < 16);
    }
    bool cond(const Expr* e) const {
        if (!e || laned(e) || scalar(e) || e->kind == NK::BoolLit) return true;
        if (e->kind == NK::Binary) {
            auto* b = static_cast<const Binary*>(e);
            return (b->op == "&&" || b->op == "||") && cond(b->lhs.get()) && cond(b->rhs.get());
        }
        return e->kind == NK::Unary && static_cast<const Unary*>(e)->op == "!" && cond(static_cast<const Unary*>(e)->operand.get());
    }
    // An innermost loop's statement: a lane, or a literal into a scalar.
    bool cheap(const Stmt* s) const {
        switch (s->kind) {
            case NK::EmptyStmt: case NK::LastStmt: case NK::NextStmt: return true;
            case NK::ExprStmt: {
                const Expr* e = static_cast<const ExprStmt*>(s)->e.get();
                if (!e || laned(e)) return true;
                auto* a = e->kind == NK::Assign ? static_cast<const Assign*>(e) : nullptr;
                return a && a->op == "=" && scalar(a->target.get()) && literal(a->value.get());
            }
            case NK::Block: return cheap(static_cast<const Block*>(s));
            case NK::IfStmt: {
                auto* i = static_cast<const IfStmt*>(s);
                for (auto& b : i->branches) if (!cond(b.first.get()) || !cheap(b.second.get())) return false;
                return cheap(i->elseBlock.get());
            }
            default: return false;
        }
    }
    bool cheap(const Block* b) const {
        if (b) for (auto& st : b->stmts) if (!cheap(st.get())) return false;
        return true;
    }
    // A number's method the kernel has an op for (IntKernel.cpp's NK::MethodCall):
    // the native form of one costs a few boxed operations (ops) and no more,
    // where a program's own method is work the kernel compiles in place.
    static bool numeric(const MethodCall* m) {
        static const std::set<std::string> names = {"Num", "Int", "abs", "sign", "sqrt", "numerator", "denominator"};
        return m->args.empty() && m->methodQual.empty() && !m->methodExpr && !m->maybe && !m->allMode && !m->bang &&
               !m->mutate && !m->hyper && !m->meta && names.count(m->method);
    }
    // Plain arithmetic on scalars around an inner loop. Any other call, a string
    // or an array there is work the kernel may do many times faster.
    static bool arith(const Expr* e) {
        if (!e || scalar(e) || literal(e) || e->kind == NK::NameTerm) return true;
        if (e->kind == NK::Assign) {
            auto* a = static_cast<const Assign*>(e);
            return a->op != "~=" && a->op != "x=" && scalar(a->target.get()) && arith(a->value.get());
        }
        if (e->kind == NK::Unary) {
            auto* u = static_cast<const Unary*>(e);
            return (u->op == "-" || u->op == "+" || u->op == "!" || u->op == "++" || u->op == "--") && arith(u->operand.get());
        }
        if (e->kind == NK::MethodCall) {
            auto* m = static_cast<const MethodCall*>(e);
            return numeric(m) && arith(m->inv.get());
        }
        if (e->kind == NK::Ternary) {
            auto* t = static_cast<const Ternary*>(e);
            return arith(t->cond.get()) && arith(t->then.get()) && arith(t->els.get());
        }
        if (e->kind != NK::Binary) return false;
        static const std::set<std::string> ops = {"+", "-", "*", "/", "%", "**", "div", "mod", "%%", "<", "<=", ">", ">=",
                                                  "==", "!=", "&&", "||", "and", "or"};
        auto* b = static_cast<const Binary*>(e);
        return ops.count(b->op) && arith(b->lhs.get()) && arith(b->rhs.get());
    }
    // What stands around the inner loops; `inner` counts the operations of
    // those every turn reaches (one under an `if` may never run).
    bool around(const Block* b, bool always, int& inner) const {
        if (b) for (auto& st : b->stmts) if (!around(st.get(), always, inner)) return false;
        return true;
    }
    bool around(const Stmt* s, bool always, int& inner) const {
        if (isLoop(s)) {
            if (!loop(s)) return false;
            if (always && !fewTurns(s)) inner += ops(s, false);
            return true;
        }
        switch (s->kind) {
            case NK::EmptyStmt: case NK::LastStmt: case NK::NextStmt: return true;
            case NK::ExprStmt: return arith(static_cast<const ExprStmt*>(s)->e.get());
            case NK::Block: return around(static_cast<const Block*>(s), always, inner);
            case NK::IfStmt: {
                auto* i = static_cast<const IfStmt*>(s);
                for (auto& b : i->branches) if (!arith(b.first.get()) || !around(b.second.get(), false, inner)) return false;
                return around(i->elseBlock.get(), false, inner);
            }
            default: return false;
        }
    }
    // The operations written under `n`; with `boxed`, only those that run on
    // boxed Values, and none of an inner loop's. A native method call costs
    // what about twenty of the kernel's operations do. It counts as eight: an
    // inner loop often turns more than the four times loop() takes for granted,
    // and a loop left to the kernel wrongly loses more with every turn, where
    // one kept native wrongly loses the call and no more.
    int ops(const Node* n, bool boxed) const {
        if (!n || (boxed && laned(n))) return 0;
        int c = n->kind == NK::MethodCall ? (boxed ? 8 : 1)
              : n->kind == NK::Binary || n->kind == NK::Unary || n->kind == NK::Assign || n->kind == NK::Ternary;
        forEachAstChild(const_cast<Node*>(n), [&](Node* k) {
            if (!(boxed && (k->kind == NK::ForStmt || k->kind == NK::WhileStmt || k->kind == NK::LoopStmt || k->kind == NK::RepeatStmt)))
                c += ops(k, boxed);
        });
        return c;
    }
    bool loop(const Stmt* s) const {
        if (laned(s)) return true;
        const Expr* c = s->kind == NK::WhileStmt ? static_cast<const WhileStmt*>(s)->cond.get()
                      : s->kind == NK::RepeatStmt ? static_cast<const RepeatStmt*>(s)->cond.get()
                      : s->kind == NK::LoopStmt ? static_cast<const LoopStmt*>(s)->cond.get() : nullptr;
        // (a `loop`'s step is emitted boxed, in the C++ `for`'s header)
        const bool step = s->kind == NK::LoopStmt && static_cast<const LoopStmt*>(s)->incr;
        if (!step && cond(c) && cheap(bodyOf(s))) return true;
        // An inner loop's turns are not known here: four are taken to pay for
        // as many boxed operations around it as it has of its own.
        int inner = 0;
        return arith(c) && around(bodyOf(s), true, inner) && inner && inner * 4 >= ops(s, true);
    }
    // The scalars from outside `s` that its int lanes read: a lane is the fast
    // one only while they hold Ints (`$i < 1000.5` runs its boxed form).
    void laneReads(const Node* n, bool in, std::set<std::string>& reads, std::set<std::string>& own) const {
        if (!n) return;
        in = in || laned(n);
        if (n->kind == NK::VarExpr) {
            auto* v = static_cast<const VarExpr*>(n);
            if (v->declare) own.insert(v->name);
            else if (in && v->name[0] == '$') reads.insert(v->name);
        }
        forEachAstChild(const_cast<Node*>(n), [&](Node* k) { laneReads(k, in, reads, own); });
    }
};

}  // namespace

// `bridge` (codegenKernelBridge's) for a loop just emitted, or what its native
// form leaves of it: "" when that beats the kernel, which otherwise took the
// whole of it, inner loops and all, and ran a Mandelbrot count or a sieve 2-4x
// slower than the lanes inside. A loop of int lanes, whose Ints are not known
// to be Ints until it runs, asks them first and the kernel when one is not.
std::string codegenBridgeUnlessFast(const Stmt* loop, const std::string& bridge, std::string (*mangleVar)(const std::string&),
                                    const std::function<bool(const Node*)>& laned) {
    const FastLoop f{laned};
    if (bridge.empty() || !f.loop(loop)) return bridge;
    std::set<std::string> reads, own;
    if (loop->kind == NK::ForStmt) {
        auto* fs = static_cast<const ForStmt*>(loop);
        own.insert(fs->vars.empty() ? "$_" : fs->vars[0]);
        for (auto& p : fs->params) own.insert(p.name);
    }
    int inner = 0;
    if (!f.laned(loop) && !(f.around(FastLoop::bodyOf(loop), true, inner) && inner)) f.laneReads(loop, false, reads, own);
    std::string ints;
    for (auto& n : reads) if (!own.count(n)) ints += (ints.empty() ? "" : " && ") + ("rtIntBox(" + mangleVar(n) + ")");
    return ints.empty() ? "" : "if ((" + ints + ") || " + bridge.substr(4);   // (`if (!(…)) `)
}

// The bridge in front of a native loop, as the prefix `if (!(…)) ` of the
// statement that runs it, or "" when the loop is not one to bridge. `range`
// is the C++ name of the Value a `for` iterates (the native loop's own, so it
// is evaluated once), "" for any other loop. `declared(name)` says whether the
// program declares a routine or operator of that name; `mangleVar` and `cesc`
// are Codegen's own spellings of a local and a string literal.
std::string codegenKernelBridge(Stmt* s, const std::string& range,
                                const std::function<bool(const std::string&)>& declared,
                                std::string (*mangleVar)(const std::string&), std::string (*cesc)(const std::string&),
                                const Program* prog, const std::function<SubDecl*(const std::string&)>& twinSub) {
    if (declaresUnderModifier(s)) return "";   // (its variable is the program's, and the kernel's copy of it would be lost)
    Scan sc{declared};
    sc.twinSub = &twinSub;
    std::set<std::string> own;   // the loop's own variables
    switch (s->kind) {
        case NK::ForStmt: {
            auto* f = static_cast<ForStmt*>(s);
            if (range.empty() || f->asExpr || f->hyper || f->destructure || f->rwVars || !f->label.empty() ||
                f->vars.size() > 1 || (!f->params.empty() && !countedForParam(f)))
                return "";
            if (const Param* cp = f->params.empty() ? nullptr : countedForParam(f)) own.insert(cp->name);
            else own.insert(f->vars.empty() ? std::string("$_") : f->vars[0]);
            sc.walk(f->body.get());
            break;
        }
        case NK::WhileStmt: {
            auto* w = static_cast<WhileStmt*>(s);
            if (w->asExpr || w->modifier || !w->var.empty() || !w->params.empty() || !w->label.empty()) return "";
            sc.walk(w->cond.get());
            sc.walk(w->body.get());
            break;
        }
        case NK::LoopStmt: {   // (its init has run natively: what it declares is a local the loop reads)
            auto* l = static_cast<LoopStmt*>(s);
            if (l->asExpr || !l->label.empty()) return "";
            sc.walk(l->cond.get());
            sc.walk(l->incr.get());
            sc.walk(l->body.get());
            break;
        }
        case NK::RepeatStmt: {
            auto* r = static_cast<RepeatStmt*>(s);
            if (!r->var.empty() || !r->label.empty() || !r->cond) return "";
            sc.walk(r->cond.get());
            sc.walk(r->body.get());
            break;
        }
        default: return "";
    }
    if (!sc.ok) return "";
    // the program subs it calls, as twins in the loop's scope, and the
    // constants their bodies read, which rtKernelLoop publishes
    std::string twins;
    std::vector<std::pair<std::string, std::string>> extra;
    std::set<std::string> used;
    if (!sc.subs.empty()) {
        const std::set<std::string> consts = topConstants(prog);
        for (size_t i = 0; i < sc.subs.size(); i++) {
            std::string blob = onlyRoutineOfName(prog, sc.subs[i]) ? subTwinBlob(sc.subs[i], declared, consts, used) : "";
            if (blob.empty()) return "";
            const std::string n = std::to_string(i);
            twins += "static const unsigned char __sb" + n + "[] = {" + byteList(blob) + "}; static Value __st" + n +
                     " = rtSubTwin(RT, __sb" + n + ", sizeof __sb" + n + "); ";
            extra.emplace_back("&" + sc.subs[i]->name, "&__st" + n);
        }
    }
    std::string head = bridgeHead(sc, own, s, "Stmt", mangleVar, cesc, extra);
    if (head.empty()) return "";
    std::string cn = "nullptr, nullptr, 0";
    if (!used.empty()) {
        std::string names, vals;
        for (auto& c : used) { names += cesc(c) + ", "; vals += "&" + mangleVar(c) + ", "; }
        twins += "const char* const __cn[] = {" + names + "}; const Value* const __cv[] = {" + vals + "}; ";
        cn = "__cn, __cv, " + std::to_string(used.size());
    }
    return "if (!([&]() -> bool { " + twins + head + "return rtKernelLoop(RT, __ks, __kn, __kv, __kc, " +
           (range.empty() ? std::string("nullptr") : "&" + range) + ", " + cn + "); }())) ";
}

// The bridge in front of a native `.map`/`.grep` chain over a Range (the
// interpreter's ChainKernel.cpp): a call `B(&r)` that is true when the kernel
// answered the chain into r, or "" when the call is not one to bridge.
std::string codegenChainBridge(MethodCall* m, const std::function<bool(const std::string&)>& declared,
                               std::string (*mangleVar)(const std::string&), std::string (*cesc)(const std::string&)) {
    // the shape ChainKernel's planFor takes, roughly: a `.sum`, or what an
    // `@x =` reads whole, of `.map`s and `.grep`s over a Range written there
    // (planFor decides at run time; this keeps every other call as it was)
    if (!(m->method == "sum" && m->args.empty() && m->inv && m->inv->kind == NK::MethodCall) && !m->eagerList) return "";
    const Expr* e = m->method == "sum" ? m->inv.get() : m;
    int stages = 0;
    for (; e && e->kind == NK::MethodCall; e = static_cast<const MethodCall*>(e)->inv.get(), stages++) {
        auto* c = static_cast<const MethodCall*>(e);
        if ((c->method != "map" && c->method != "grep") || c->args.size() != 1) return "";
    }
    if (!stages || !e || !(e->kind == NK::Range || (e->kind == NK::Unary && static_cast<const Unary*>(e)->op == "^"))) return "";
    Scan sc{declared};
    sc.blocks = true;
    sc.walk(m);
    if (!sc.ok) return "";
    std::string head = bridgeHead(sc, {}, m, "Expr", mangleVar, cesc);
    if (head.empty()) return "";
    return std::string("([&](Value* __r) -> bool { ") + head + "return rtKernelChain(RT, __ks, " +
           (m->eagerList ? "true" : "false") + ", __kn, __kv, __kc, *__r); }(&__r))";
}

// A compiled method's KERNEL TWIN (rtMethodTwin, AotModules.cpp): the loop
// kernels compile a method's body in place, and a compiled method has none to
// give them, so `$p.shift(1).len2` in a loop made the loop decline. The
// method's declaration goes into the binary, and the kernel gets an
// interpreted copy of it that nothing else calls, as the statement
// `_c.code()->coldM().kernelTwin = …;`, or "" for a method the kernel could
// never take or whose body reads a name the global scope it closes over does
// not hold: anything but its parameters, `self` and attributes.
std::string codegenMethodTwin(SubDecl* md, const std::string& cls,
                              const std::function<bool(const std::string&)>& declared,
                              std::string (*cesc)(const std::string&)) {
    if (md->isMulti || md->isSubmethod || md->isPrivate || md->name.empty() || md->body.empty() || md->body.size() > 16 ||
        !md->traits.empty() || md->deprecated || !md->retType.empty() || md->retRw)
        return "";
    std::set<std::string> own;
    for (auto& p : md->params) {
        if (p.sigil != '$' || p.named || p.slurpy || p.optional || p.invocant || p.defaultVal || p.subSig ||
            p.whereExpr || p.coerce || p.isRw || p.isCopy || p.isRaw || !plainName(p.name))
            return "";
        own.insert(p.name);
    }
    Scan sc{declared};
    sc.routine = true;
    for (auto& st : md->body) sc.walk(st.get());
    if (!sc.ok) return "";
    for (const VarExpr* v : sc.uses) {
        const std::string& n = v->name;
        if (own.count(n) || sc.decl.count(n)) continue;
        if (n.size() > 2 && (n[0] == '$' || n[0] == '@' || n[0] == '%') && (n[1] == '!' || n[1] == '.')) continue;
        return "";
    }
    Program p;
    p.stmts.emplace_back(md);
    std::string blob;
    try { blob = serializeAst(p); } catch (...) { blob.clear(); }
    p.stmts[0].release();   // the class still owns it
    if (blob.empty()) return "";
    std::ostringstream o;
    o << " _c.code()->coldM().kernelTwin = +[]() -> Callable* { static const unsigned char __mb[] = {";
    for (size_t i = 0; i < blob.size(); i++) o << (i ? "," : "") << (unsigned)(unsigned char)blob[i];
    o << "}; static Callable* const __t = rtMethodTwin(RT, __mb, sizeof __mb, " << cesc(cls) << "); return __t; };";
    return o.str();
}

}  // namespace rakupp
