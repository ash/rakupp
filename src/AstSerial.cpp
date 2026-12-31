// Binary (de)serialization of the parsed AST — see AstSerial.h for what it is
// for and what it deliberately omits.
//
// THE ONE STRUCTURAL IDEA: every node type has exactly ONE `visit(io, node)`
// listing its fields, and that function is instantiated twice — once with a
// Writer, once with a Reader. `io(x)` writes x or fills x depending on which.
// So a field cannot be saved but not restored (or the reverse): the two
// directions are the same source line. That matters more here than anywhere
// else in the codebase, because the failure mode of a hand-written pair of
// walkers is a field that silently drops and a program that then behaves
// almost right. `--aot`'s emitter has exactly that bug today: it rebuilds only
// the fields it happens to mention, so `my Int(Str) $x` loses its coercion.
#include "AstSerial.h"
#include "RatNum.h"
#include <cstring>
#include <type_traits>

namespace rakupp {
namespace {

constexpr char kMagic[4] = {'R', 'K', 'A', 'S'};

// ---- primitive streams -------------------------------------------------

struct Writer {
    std::string buf;
    static constexpr bool reading = false;
    // FMT-PLAN's semantic gate compares the blob of the input against the blob
    // of the formatted output, and formatting legitimately MOVES lines — that
    // is most of what it does. With this set the writer emits 0 wherever it
    // would emit a node's line, so the blob describes the program and nothing
    // about its layout. Off for the precomp cache, which wants the real lines
    // for backtraces.
    bool stripLines = false;

    void raw(const void* p, size_t n) { buf.append(static_cast<const char*>(p), n); }
    void u8(uint8_t v) { buf.push_back((char)v); }
    // LEB128: most values here are small (kinds, counts, line numbers), so a
    // varint costs one byte where a fixed u32 costs four.
    void uvar(uint64_t v) { do { uint8_t b = v & 0x7f; v >>= 7; if (v) b |= 0x80; u8(b); } while (v); }
    void ivar(int64_t v) { uvar((uint64_t)((v << 1) ^ (v >> 63))); } // zigzag
};

struct Reader {
    const char* p;
    const char* end;
    static constexpr bool reading = true;

    void need(size_t n) const { if ((size_t)(end - p) < n) throw AstSerialError{"truncated AST cache"}; }
    void raw(void* d, size_t n) { need(n); std::memcpy(d, p, n); p += n; }
    uint8_t u8() { need(1); return (uint8_t)*p++; }
    uint64_t uvar() {
        uint64_t v = 0; int sh = 0;
        for (;;) {
            uint8_t b = u8();
            v |= (uint64_t)(b & 0x7f) << sh;
            if (!(b & 0x80)) break;
            sh += 7;
            if (sh > 63) throw AstSerialError{"corrupt varint in AST cache"};
        }
        return v;
    }
    int64_t ivar() { uint64_t u = uvar(); return (int64_t)(u >> 1) ^ -(int64_t)(u & 1); }
    // element count for a container about to be resize()d: every element costs
    // at least one byte, so a count past the remaining bytes is corruption —
    // throw the typed error the callers catch (cache miss + reparse) instead of
    // letting resize() die with length_error/bad_alloc.
    size_t count() {
        uint64_t n = uvar();
        if (n > (uint64_t)(end - p)) throw AstSerialError{"corrupt count in AST cache"};
        return (size_t)n;
    }
};

// The third stream: it writes nowhere and hands each node to a visitor
// (walkAst). It takes the WRITE direction of every field list.
struct Walker {
    AstVisitor& v;
    static constexpr bool reading = false;
    bool stripLines = false;
    void raw(const void*, size_t) {}
    void u8(uint8_t) {}
    void uvar(uint64_t) {}
    void ivar(int64_t) {}
};

// ---- scalar field operations, one overload set per direction ------------

template <class T> inline void io_(Walker&, const T&) {}
inline void io_(Walker& w, const std::string& s) { w.v.str(s); }

inline void io_(Writer& w, bool v)              { w.u8(v ? 1 : 0); }
inline void io_(Reader& r, bool& v)             { v = r.u8() != 0; }
inline void io_(Writer& w, char v)              { w.u8((uint8_t)v); }
inline void io_(Reader& r, char& v)             { v = (char)r.u8(); }
inline void io_(Writer& w, signed char v)       { w.u8((uint8_t)v); }
inline void io_(Reader& r, signed char& v)      { v = (signed char)r.u8(); }
inline void io_(Writer& w, unsigned char v)     { w.u8(v); }
inline void io_(Reader& r, unsigned char& v)    { v = r.u8(); }
inline void io_(Writer& w, int v)               { w.ivar(v); }
inline void io_(Reader& r, int& v)              { v = (int)r.ivar(); }
inline void io_(Writer& w, long long v)         { w.ivar(v); }
inline void io_(Reader& r, long long& v)        { v = r.ivar(); }
inline void io_(Writer& w, double v)            { w.raw(&v, sizeof v); }       // exact bits: a literal must not drift
inline void io_(Reader& r, double& v)           { r.raw(&v, sizeof v); }
inline void io_(Writer& w, NqpOpc v)            { w.uvar((uint64_t)v); }
inline void io_(Reader& r, NqpOpc& v)           { v = (NqpOpc)r.uvar(); }

inline void io_(Writer& w, const std::string& s) { w.uvar(s.size()); w.raw(s.data(), s.size()); }
inline void io_(Reader& r, std::string& s) {
    size_t n = (size_t)r.uvar();
    r.need(n);
    s.assign(r.p, n);
    r.p += n;
}

} // namespace

// ---- cooperative labelled last/next (Ast.h LastStmt::coop) --------------
// Here rather than in the parser because the AST reader needs it too, and a
// --slim binary may carry the reader without the parser.
namespace {
// A CONTROL block sees every control exception raised in the statements beside
// it (`A: for 1 { for 1 { last A }; CONTROL { default { die $_ } } }` dies with
// the CX::Last — S04-statements/label.t): what runs where one stands keeps
// the exception form.
bool hasControlBlock(const Block* b) {
    for (auto& x : b->stmts)
        if (x && x->kind == NK::Block && static_cast<const Block*>(x.get())->isCatch &&
            static_cast<const Block*>(x.get())->phaser == "CONTROL")
            return true;
    return false;
}
void markCoop(Stmt* s, const std::string& label) {
    if (!s) return;
    auto block = [&](Block* b) {
        if (b && !hasControlBlock(b)) for (auto& x : b->stmts) markCoop(x.get(), label);
    };
    switch (s->kind) {
        case NK::LastStmt: { auto* l = static_cast<LastStmt*>(s); if (l->target == label) l->coop = true; return; }
        case NK::NextStmt: { auto* n = static_cast<NextStmt*>(s); if (n->target == label) n->coop = true; return; }
        // a phaser or CATCH runs with the flags saved and cleared around it,
        // so a control inside one keeps the exception form
        case NK::Block: { auto* b = static_cast<Block*>(s); if (!b->isCatch && b->phaser.empty()) block(b); return; }
        case NK::IfStmt: {
            auto* f = static_cast<IfStmt*>(s);
            for (auto& br : f->branches) block(br.second.get());
            block(f->elseBlock.get());
            return;
        }
        case NK::GivenStmt: { auto* g = static_cast<GivenStmt*>(s); block(g->body.get()); block(g->elseBody.get()); return; }
        case NK::WhenStmt: block(static_cast<WhenStmt*>(s)->body.get()); return;
        // a loop in VALUE position would hand its partial list on to the
        // expression around it: only statement loops are passed through
        case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s); if (!f->asExpr) block(f->body.get()); return; }
        case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s); if (!w->asExpr) block(w->body.get()); return; }
        case NK::LoopStmt: { auto* l = static_cast<LoopStmt*>(s); if (!l->asExpr) block(l->body.get()); return; }
        case NK::RepeatStmt: block(static_cast<RepeatStmt*>(s)->body.get()); return;
        default: return;   // an expression, a routine, a class: none passed through
    }
}
} // namespace

void markCoopLoopControl(Stmt* loop) {
    if (!loop || loop->label.empty()) return;
    Block* body = nullptr;
    switch (loop->kind) {
        case NK::ForStmt: body = static_cast<ForStmt*>(loop)->body.get(); break;
        case NK::WhileStmt: body = static_cast<WhileStmt*>(loop)->body.get(); break;
        case NK::LoopStmt: body = static_cast<LoopStmt*>(loop)->body.get(); break;
        case NK::RepeatStmt: body = static_cast<RepeatStmt*>(loop)->body.get(); break;
        default: return;
    }
    if (body && !hasControlBlock(body)) for (auto& x : body->stmts) markCoop(x.get(), loop->label);
}

// ---- a block that says `next` or `last` (Ast.h stmtsSayLoopCtl) ------------
// An unlabelled `next` or `last` among a block's statements, where it can be
// the flag a loop reads: as a statement, or as the end of an expression
// statement. The scan follows the statements markCoop follows, bar the loops,
// whose `next` is their own.
// (`$ok or next`, `$c ?? $v !! last`: down the steps ctlOnPath may take)
static bool exprSaysLoopCtl(const Expr* e) {
    for (int depth = 0; e && depth < 64; depth++) {
        switch (e->kind) {
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                return !u->operand && (u->op == "next" || u->op == "last");
            }
            case NK::Binary: e = static_cast<const Binary*>(e)->rhs.get(); break;
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                if (exprSaysLoopCtl(t->then.get())) return true;
                e = t->els.get();
                break;
            }
            case NK::Assign: e = static_cast<const Assign*>(e)->value.get(); break;
            default: return false;
        }
    }
    return false;
}
static bool stmtSaysLoopCtl(const Stmt* s) {
    if (!s) return false;
    auto block = [](const Block* b) { return b && stmtsSayLoopCtl(b->stmts); };
    switch (s->kind) {
        case NK::LastStmt: return static_cast<const LastStmt*>(s)->target.empty();
        case NK::NextStmt: return static_cast<const NextStmt*>(s)->target.empty();
        case NK::ExprStmt: return exprSaysLoopCtl(static_cast<const ExprStmt*>(s)->e.get());
        case NK::Block: { auto* b = static_cast<const Block*>(s); return !b->isCatch && b->phaser.empty() && block(b); }
        case NK::IfStmt: {
            auto* f = static_cast<const IfStmt*>(s);
            for (auto& br : f->branches) if (block(br.second.get())) return true;
            return block(f->elseBlock.get());
        }
        case NK::GivenStmt: { auto* g = static_cast<const GivenStmt*>(s); return block(g->body.get()) || block(g->elseBody.get()); }
        case NK::WhenStmt: return block(static_cast<const WhenStmt*>(s)->body.get());
        default: return false;   // (a loop's are its own; an expression's are thrown)
    }
}
bool stmtsSayLoopCtl(const std::vector<StmtPtr>& ss) {
    for (auto& s : ss) if (stmtSaysLoopCtl(s.get())) return true;
    return false;
}

// A lone `for` parameter that binds a machine Int AS ITSELF: typed `int`,
// `int64` or `Int`, with nothing else on it to check, convert or alias. Its
// type sends it to `params` (Parser.cpp, pointyParamNeedsBinding), but over a
// Range of machine integers binding changes no value — a full-width native's
// wrap of an Int that fits is only its tags — so the counted-range path takes
// it as it takes `-> $i`, asking the binder once for those tags, and so do the
// loop kernels and the --cnp site (FORTRAN-LESSONS-2026-10-15, 1a).
const Param* countedForParam(const ForStmt* fs) {
    if (fs->destructure || fs->rwVars || fs->params.size() != 1 || !fs->vars.empty()) return nullptr;
    const Param& p = fs->params[0];
    if (p.sigil != '$' || p.name.size() < 2 ||
        !(ascii::isalpha((unsigned char)p.name[1]) || p.name[1] == '_') ||   // (no twigil)
        !(p.type == "int" || p.type == "int64" || p.type == "Int") ||
        p.named || p.slurpy || p.invocant || p.optional || p.defaultVal || p.litVal ||
        p.whereExpr || p.hadWhere || p.defConstraint || p.coerce || p.subSig || p.codeSig ||
        p.isRw || p.isRaw || p.isCopy || p.typeCapture || p.typeFromCapture ||
        !p.captureName.empty() || !p.userTraits.empty() || !p.shapeDims.empty())
        return nullptr;
    return &p;
}

// ---- the node visitors -------------------------------------------------
//
// Declared before use so the mutually recursive ones (an Expr holding a Stmt
// holding an Expr) resolve.
namespace {

template <class IO> void ioExpr(IO& io, ExprPtr& e);
template <class IO> void ioStmt(IO& io, StmtPtr& s);
template <class IO> void ioBlock(IO& io, std::unique_ptr<Block>& b);
template <class IO> void ioSubDecl(IO& io, std::unique_ptr<SubDecl>& d);
template <class IO> void ioParams(IO& io, std::vector<Param>& ps);

// vector<T> of a scalar type
template <class IO, class T>
void ioVec(IO& io, std::vector<T>& v) {
    if constexpr (IO::reading) {
        size_t n = io.count();
        v.clear(); v.resize(n);
        for (auto& x : v) io_(io, x);
    } else {
        io.uvar(v.size());
        for (auto& x : v) io_(io, x);
    }
}

// vector<ExprPtr> / vector<StmtPtr>
template <class IO> void ioExprVec(IO& io, std::vector<ExprPtr>& v) {
    if constexpr (IO::reading) {
        size_t n = io.count(); v.clear(); v.resize(n);
        for (auto& x : v) ioExpr(io, x);
    } else {
        io.uvar(v.size());
        for (auto& x : v) ioExpr(io, x);
    }
}
// an expression a shared_ptr owns (a variable's `where`): written through a
// non-owning ExprPtr, released however the write ends
template <class IO> void ioSharedExpr(IO& io, std::shared_ptr<Expr>& sp) {
    if constexpr (IO::reading) { ExprPtr e; ioExpr(io, e); sp = std::move(e); }
    else {
        ExprPtr e(sp.get());
        struct Lend { ExprPtr& e; ~Lend() { (void)e.release(); } } lend{e};
        ioExpr(io, e);
    }
}
template <class IO> void ioStmtVec(IO& io, std::vector<StmtPtr>& v) {
    if constexpr (IO::reading) {
        size_t n = io.count(); v.clear(); v.resize(n);
        for (auto& x : v) ioStmt(io, x);
    } else {
        io.uvar(v.size());
        for (auto& x : v) ioStmt(io, x);
    }
}

// A scalar field, written or read through the same call.
template <class IO, class T> void F(IO& io, T& x) {
    if constexpr (IO::reading) io_(io, x);
    else io_(io, const_cast<const T&>(x));
}
// bool/char/int/double need the by-value writer overloads
template <class IO> void F(IO& io, bool& x)        { if constexpr (IO::reading) io_(io, x); else io_(io, (bool)x); }
template <class IO> void F(IO& io, char& x)        { if constexpr (IO::reading) io_(io, x); else io_(io, (char)x); }
template <class IO> void F(IO& io, signed char& x) { if constexpr (IO::reading) io_(io, x); else io_(io, (signed char)x); }
template <class IO> void F(IO& io, int& x)         { if constexpr (IO::reading) io_(io, x); else io_(io, (int)x); }
template <class IO> void F(IO& io, long long& x)   { if constexpr (IO::reading) io_(io, x); else io_(io, (long long)x); }
template <class IO> void F(IO& io, double& x)      { if constexpr (IO::reading) io_(io, x); else io_(io, (double)x); }
template <class IO> void F(IO& io, NqpOpc& x)      { if constexpr (IO::reading) io_(io, x); else io_(io, (NqpOpc)x); }

// ---- Param and the other plain records ----

template <class IO> void ioParam(IO& io, Param& p) {
    F(io, p.name); F(io, p.sigil); F(io, p.type); F(io, p.typeShown);
    ioExpr(io, p.whereExpr); ioExpr(io, p.litVal); ioExpr(io, p.defaultVal);
    F(io, p.defaultRaku); F(io, p.hadWhere); F(io, p.typeCapture); F(io, p.captureName); F(io, p.typeMayBeUndeclared);
    F(io, p.typeIsSetting);
    F(io, p.namedKey); F(io, p.aliasBoth); ioVec(io, p.aliasKeys);
    F(io, p.pod); F(io, p.slurpyKind); F(io, p.named); F(io, p.slurpy);
    F(io, p.optional); F(io, p.required); F(io, p.invocant);
    F(io, p.defConstraint); F(io, p.coerce); F(io, p.coerceFrom);
    F(io, p.isRw); F(io, p.isCopy); F(io, p.isRaw);
    // subSig: optional nested signature
    if constexpr (IO::reading) {
        if (io.u8()) { p.subSig = std::make_shared<std::vector<Param>>(); ioParams(io, *p.subSig); }
        else p.subSig.reset();
    } else {
        io.u8(p.subSig ? 1 : 0);
        if (p.subSig) ioParams(io, *p.subSig);
    }
}

template <class IO> void ioParams(IO& io, std::vector<Param>& ps) {
    if constexpr (IO::reading) {
        size_t n = io.count(); ps.clear(); ps.resize(n);
        for (auto& p : ps) ioParam(io, p);
    } else {
        io.uvar(ps.size());
        for (auto& p : ps) ioParam(io, p);
    }
}

template <class IO> void ioAttr(IO& io, AttrDecl& a) {
    F(io, a.name); F(io, a.sigil); F(io, a.containerIs); F(io, a.pub); F(io, a.rw);
    F(io, a.required); F(io, a.built); F(io, a.requiredWhy); F(io, a.type);
    F(io, a.coerce); ioVec(io, a.handles); ioVec(io, a.handlesTo); F(io, a.defConstraint);
    F(io, a.objKeyed); F(io, a.inlined); F(io, a.twigilWritten);
    ioVec(io, a.doesRoles);
    F(io, a.coerceFrom);
    F(io, a.pod); F(io, a.podTrail); F(io, a.declLine);
    if constexpr (IO::reading) {
        size_t n = io.count();
        a.userTraits.clear(); a.userTraits.resize(n);
        for (auto& ut : a.userTraits) { F(io, ut.first); ioExpr(io, ut.second); }
    } else {
        io.uvar(a.userTraits.size());
        for (auto& ut : a.userTraits) { F(io, ut.first); ioExpr(io, ut.second); }
    }
    ioExpr(io, a.def);
    ioExpr(io, a.whereExpr);
}

template <class IO> void ioRule(IO& io, GrammarRuleDecl& g) {
    F(io, g.name); F(io, g.pattern); F(io, g.kind); ioVec(io, g.params); ioVec(io, g.lits);
}

template <class IO> void ioTrait(IO& io, SubTraitSpec& t) { F(io, t.name); ioExpr(io, t.arg); }

// ---- the per-kind field lists ----
//
// One function per node type. Adding a field to Ast.h means adding it here,
// once, and both directions follow.

template <class IO> void visit(IO& io, IntLit& n)   { F(io, n.v); F(io, n.big); F(io, n.raw); }
template <class IO> void visit(IO& io, NumLit& n)   { F(io, n.v); F(io, n.imaginary); F(io, n.raw);
                                                      F(io, n.isRat); F(io, n.ratNum); F(io, n.ratDen);
                                                      F(io, n.bigNum); F(io, n.bigDen); }
// `v` is written after construction here, so the constructor's normalization
// missed it — normalize on the way in. (Both fields stay in the format so an
// existing cache still reads.)
template <class IO> void visit(IO& io, StrLit& n)   { F(io, n.v); F(io, n.nfcDone); F(io, n.wordQuote); F(io, n.numWord);
                                                      if (IO::reading) n.normalize(); }
template <class IO> void visit(IO& io, BoolLit& n)  { F(io, n.v); }
template <class IO> void visit(IO& io, AllomorphLit& n) { ioExpr(io, n.num); F(io, n.str); }
template <class IO> void visit(IO& io, RegexLit& n) { F(io, n.pattern); F(io, n.isRx); F(io, n.isM); F(io, n.declKind); }
template <class IO> void visit(IO& io, SubstLit& n) { F(io, n.pattern); F(io, n.repl); F(io, n.nonMut); }
template <class IO> void visit(IO& io, ChainExpr& n){ ioExprVec(io, n.operands); ioVec(io, n.ops); }
template <class IO> void visit(IO& io, InterpStr& n){ ioExprVec(io, n.parts); }
// The declaration's fields (VarDeclInfo) are written from the node's block,
// or as the defaults when it has none, in the order they always had; read
// back into a block of their own that the node keeps only when one of them
// is set, so a cached unit's plain variable reads carry none, as a parsed
// program's do.
template <class IO> void visit(IO& io, VarExpr& n)  {
    VarDeclInfo scratch;
    VarDeclInfo& d = (IO::reading || !n.hasDecl()) ? scratch : n.dm();
    F(io, n.name); F(io, n.declare); F(io, d.declScope);
    F(io, d.declType); F(io, d.declCoerce);
    ioExpr(io, d.declDefault);
    F(io, d.declDynamic); F(io, d.declExport); ioVec(io, d.exportTags); F(io, n.pkgSymbol);
    F(io, d.containerIs); F(io, d.containerOf);
    ioExpr(io, d.declShape); F(io, d.namedBind);
    F(io, n.processScoped);
    F(io, n.synthTopic);      // P1 surface fact
    // …and the two that were never written at all: a cached
    // unit came back with `$::($n)` reading as an ordinary
    // lexical, which is a different program. Found while the
    // version was bumping anyway, so users pay ONE cache
    // invalidation rather than two.
    F(io, n.viaPseudoPkg); F(io, d.pseudoPkg);
    ioExpr(io, d.declTypeExpr);
    F(io, n.nativeStrRead); F(io, n.nativeIntRead);
    F(io, n.nativeNumRead);
    F(io, n.lexResolved); F(io, d.readType);
    F(io, n.bareParam);
    // its `where`: without it a cached module's `my $x where * < 10` took any
    // value, and so did a bundled program's compiled routine, read from here
    F(io, d.declHasWhere); ioSharedExpr(io, d.declWhereOwn);
    // …and the rest the run reads: a cached `my Int:D $x` took Int, `my
    // Int(Str) $x` a Rat, `(state @a) = …` was assigned once, a `my constant`
    // became a package symbol, `my ::foo $x` held Any, and a bare `my S $s`
    // of a subset with no type object to start from held one
    F(io, d.declSmiley); F(io, d.declCoerceFrom); F(io, d.stateInParens);
    F(io, d.declMyConstant); F(io, d.declInCode); F(io, d.declStubType); F(io, d.declBare);
    // …and a use's of its declaration's `:D`/`:U` and `where`, which a routine
    // compiled from here checks its stores by
    F(io, d.readSmiley); ioSharedExpr(io, d.readWhereOwn);
    if constexpr (IO::reading) {
        d.declWhereExpr = d.declWhereOwn.get();
        if (!d.declScope.empty() || !d.declType.empty() || !d.declCoerce.empty() || d.declDefault ||
            d.declDynamic || d.declExport || !d.exportTags.empty() || !d.containerIs.empty() || !d.containerOf.empty() ||
            d.declShape || d.namedBind || !d.pseudoPkg.empty() || d.declTypeExpr || !d.readType.empty() ||
            d.declWhereOwn || d.declHasWhere || d.declSmiley || !d.declCoerceFrom.empty() || d.stateInParens ||
            d.declMyConstant || !d.declStubType.empty() || d.declBare || d.readSmiley || d.readWhereOwn)
            n.dm() = std::move(scratch);
    }
    n.syncAttrCache(); }  // derived from `name`, not stored
template <class IO> void visit(IO& io, NameTerm& n) { F(io, n.name); F(io, n.ofType); F(io, n.defConstraint); F(io, n.noAutoQuote); F(io, n.pkgSelf); }
template <class IO> void visit(IO& io, ListExpr& n) { ioExprVec(io, n.items); F(io, n.parenned); F(io, n.semicolon); }
template <class IO> void visit(IO& io, SymbolicRef& n) { ioExpr(io, n.nameExpr); ioExprVec(io, n.segs);
                                                         F(io, n.pkg); F(io, n.sigil); F(io, n.globalStash); }
template <class IO> void visit(IO& io, ArrayLit& n) { ioExprVec(io, n.items); F(io, n.isList); F(io, n.fromCommaList); }
template <class IO> void visit(IO& io, HashLit& n)  { ioExprVec(io, n.items); }
template <class IO> void visit(IO& io, Assign& n)   { ioExpr(io, n.target); F(io, n.op); ioExpr(io, n.value); F(io, n.containerSigil);
                                                      F(io, n.uniSpelled); }
template <class IO> void visit(IO& io, Binary& n)   { F(io, n.op); ioExpr(io, n.lhs); ioExpr(io, n.rhs); F(io, n.parenned);
                                                      F(io, n.uniSpelled);
                                                      F(io, n.curryClosed); }   // `(( … ))` finishes a WhateverCode
template <class IO> void visit(IO& io, Unary& n)    { F(io, n.op); F(io, n.postfix); ioExpr(io, n.operand); }
template <class IO> void visit(IO& io, Call& n)     { F(io, n.name); ioExpr(io, n.callee); ioExprVec(io, n.args);
                                                      F(io, n.parenned);    // P1 surface fact
                                                      F(io, n.fatalExempt); }
// The parser decides these flags and records them nowhere else, so a cached
// module that dropped them ran differently from the second load on: `.+m`
// called one candidate, `((*.flip))` curried on, and `so f()` under `use fatal`
// threw.
template <class IO> void visit(IO& io, MethodCall& n) { ioExpr(io, n.inv); F(io, n.method); F(io, n.methodQual);
                                                        ioExpr(io, n.methodExpr); ioExprVec(io, n.args);
                                                        F(io, n.maybe); F(io, n.bang); F(io, n.mutate);
                                                        F(io, n.hyper); F(io, n.meta);
                                                        F(io, n.allMode); F(io, n.curryClosed);
                                                        F(io, n.fatalExempt); }
template <class IO> void visit(IO& io, Index& n)    { ioExpr(io, n.base); ioExpr(io, n.index); F(io, n.isHash);
                                                      F(io, n.multiDim); F(io, n.semicolonSub); F(io, n.adverb);
                                                      F(io, n.angleKey); }  // P1 surface fact
template <class IO> void visit(IO& io, Ternary& n)  { ioExpr(io, n.cond); ioExpr(io, n.then); ioExpr(io, n.els); }
template <class IO> void visit(IO& io, NqpOp& n)    { F(io, n.op); ioExprVec(io, n.args); }
template <class IO> void visit(IO& io, RangeExpr& n){ ioExpr(io, n.from); ioExpr(io, n.to); F(io, n.exFrom); F(io, n.exTo); }
template <class IO> void visit(IO& io, PairExpr& n) { F(io, n.key); F(io, n.colonForm); F(io, n.quotedKey);
                                                      F(io, n.parenned);   // ( :k(v) ) is POSITIONAL
                                                      ioExpr(io, n.keyExpr); ioExpr(io, n.value); }
template <class IO> void visit(IO& io, BlockExpr& n){ ioParams(io, n.params); ioStmtVec(io, n.body);
                                                      F(io, n.isSub); F(io, n.isMethodTerm); F(io, n.isSubmethodTerm); F(io, n.isPointy);
                                                      F(io, n.phaser);
                                                      F(io, n.retType);
                                                      // `is rw` on an ANONYMOUS routine term, consumed by the
                                                      // parser into this flag and recorded nowhere else — the
                                                      // same staleness hole SubDecl.retRw had. PDF::COS::Tie's
                                                      // generated accessors are `sub (\obj) is rw {…}`, and a
                                                      // cached load made every one of them unassignable.
                                                      F(io, n.retRw);
                                                      if constexpr (IO::reading) {
                                                          size_t k = io.count(); n.userTraits.clear(); n.userTraits.resize(k);
                                                          for (auto& t : n.userTraits) ioTrait(io, t);
                                                      } else {
                                                          io.uvar(n.userTraits.size());
                                                          for (auto& t : n.userTraits) ioTrait(io, t);
                                                      } }
template <class IO> void visit(IO&, SelfTerm&)      {}
template <class IO> void visit(IO& io, WhateverExpr& n) { F(io, n.hyper); F(io, n.curryClosed); F(io, n.src); }

template <class IO> void visit(IO& io, ExprStmt& n) { ioExpr(io, n.e); }
template <class IO> void visit(IO& io, NamedRegexDecl& n) { F(io, n.name); F(io, n.pattern); F(io, n.kind); }
template <class IO> void visit(IO& io, VarDecl& n)  { F(io, n.scope); ioVec(io, n.names); F(io, n.op); ioExpr(io, n.init); }
template <class IO> void visit(IO& io, SubDecl& n)  {
    F(io, n.name); ioExpr(io, n.nameExpr); ioParams(io, n.params);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.altParams.clear(); n.altParams.resize(k);
        for (auto& a : n.altParams) ioParams(io, a);
    } else {
        io.uvar(n.altParams.size());
        for (auto& a : n.altParams) ioParams(io, a);
    }
    ioStmtVec(io, n.body);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.traits.clear(); n.traits.resize(k);
        for (auto& t : n.traits) ioTrait(io, t);
    } else {
        io.uvar(n.traits.size());
        for (auto& t : n.traits) ioTrait(io, t);
    }
    ioExpr(io, n.retLiteral); F(io, n.retLiteralPresent);
    F(io, n.isMulti); F(io, n.isProto); F(io, n.hadSig); F(io, n.isMethod);
    F(io, n.isSubmethod); F(io, n.isPrivate);
    F(io, n.retTypeSpell);   // P1 surface fact
    ioExprVec(io, n.immediateArgs); F(io, n.immediateCall);
    F(io, n.isExport); ioVec(io, n.exportTags); F(io, n.isOur); F(io, n.retType); F(io, n.pod); F(io, n.podTrail);
    F(io, n.pkgOfExport);   // a package's own `sub EXPORT`, which `use` must not call
    F(io, n.isNative); F(io, n.nativeLib); F(io, n.nativeLibSub);
    ioExpr(io, n.nativeLibExpr); F(io, n.nativeSym); ioExpr(io, n.nativeSymExpr);
    // `is raw`/`is rw` on the ROUTINE. The trait itself is not in n.traits (the
    // parser consumes it into this flag), so a cached module came back with the
    // flag off and every `self.AT-KEY($k) = $v` through an `is raw` accessor
    // assigned to a COPY — Hash::Ordered took its writes only on the run that
    // wrote the cache, and answered empty on every run that read it.
    F(io, n.retRw);
    // `method loader handles <load-delegate>` — also a parser-consumed trait
    ioVec(io, n.handles);
    // …and `is DEPRECATED(…)`, which a cached module otherwise forgot:
    // its calls went unreported on every run after the first (precompilation.t)
    F(io, n.deprecated); ioExpr(io, n.deprecatedWith);
    // `is nodal`, parser-consumed as well: a hyper over a cached module's
    // nodal routine would descend into every node
    F(io, n.isNodal);
    F(io, n.hiddenBt);
    ioVec(io, n.precTraits);   // `is equiv(…)`, `is assoc<…>`: parser-consumed too, read by `.prec`
}
template <class IO> void visit(IO& io, ClassDecl& n) {
    F(io, n.name); F(io, n.parent); ioVec(io, n.extraParents); ioVec(io, n.roles);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.attrs.clear(); n.attrs.resize(k);
        for (auto& a : n.attrs) ioAttr(io, a);
        k = io.count(); n.methods.clear(); n.methods.resize(k);
        for (auto& m : n.methods) ioSubDecl(io, m);
        k = io.count(); n.rules.clear(); n.rules.resize(k);
        for (auto& r : n.rules) ioRule(io, r);
    } else {
        io.uvar(n.attrs.size());   for (auto& a : n.attrs) ioAttr(io, a);
        io.uvar(n.methods.size()); for (auto& m : n.methods) ioSubDecl(io, m);
        io.uvar(n.rules.size());   for (auto& r : n.rules) ioRule(io, r);
    }
    F(io, n.isRole); F(io, n.parentIsDoes); F(io, n.isGrammar); F(io, n.isAugment);
    F(io, n.isStubDecl); F(io, n.pod); F(io, n.podTrail); F(io, n.parameterized); F(io, n.isMy);
    ioExpr(io, n.nameExpr);
    F(io, n.ver); F(io, n.auth); F(io, n.api);
    ioExpr(io, n.verExpr); ioExpr(io, n.authExpr); ioExpr(io, n.apiExpr);
    F(io, n.repr); ioParams(io, n.roleParams);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.roleArgs.clear(); n.roleArgs.resize(k);
        for (auto& ra : n.roleArgs) { F(io, ra.first); ioExprVec(io, ra.second); }
    } else {
        io.uvar(n.roleArgs.size());
        for (auto& ra : n.roleArgs) { F(io, ra.first); ioExprVec(io, ra.second); }
    }
    F(io, n.isPackage); F(io, n.bracedBody); ioStmtVec(io, n.body);
    F(io, n.isMonitor);
    F(io, n.isModuleDecl);
    F(io, n.classRw);
    F(io, n.howName);
    F(io, n.isExport); ioVec(io, n.exportTags);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.userTraits.clear(); n.userTraits.resize(k);
        for (auto& ut : n.userTraits) { F(io, ut.first); ioExpr(io, ut.second); }
    } else {
        io.uvar(n.userTraits.size());
        for (auto& ut : n.userTraits) { F(io, ut.first); ioExpr(io, ut.second); }
    }
}
template <class IO> void visit(IO& io, Block& n)    { ioStmtVec(io, n.stmts); F(io, n.isCatch);
                                                      F(io, n.phaser); F(io, n.stmtForm); }
template <class IO> void visit(IO& io, EnumDecl& n) { F(io, n.name); ioExpr(io, n.values); F(io, n.isExport); ioVec(io, n.exportTags); F(io, n.pod); F(io, n.podTrail); F(io, n.ofType); F(io, n.isMy); }
template <class IO> void visit(IO& io, IfStmt& n)   {
    F(io, n.thenVar);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.branches.clear(); n.branches.resize(k);
        for (auto& br : n.branches) { ioExpr(io, br.first); ioBlock(io, br.second); }
    } else {
        io.uvar(n.branches.size());
        for (auto& br : n.branches) { ioExpr(io, br.first); ioBlock(io, br.second); }
    }
    ioVec(io, n.branchVars); F(io, n.elseVar); ioBlock(io, n.elseBlock);
    F(io, n.isUnless); F(io, n.modifier);
    if constexpr (IO::reading) {
        size_t k = io.count(); n.branchParams.clear(); n.branchParams.resize(k);
        for (auto& bp : n.branchParams) ioParams(io, bp);
    } else {
        io.uvar(n.branchParams.size());
        for (auto& bp : n.branchParams) ioParams(io, bp);
    }
    ioParams(io, n.elseParams);
}
template <class IO> void visit(IO& io, WhileStmt& n){ ioExpr(io, n.cond); ioBlock(io, n.body); F(io, n.isUntil);
                                                      F(io, n.var); F(io, n.asExpr); F(io, n.modifier);
                                                      ioParams(io, n.params); }
template <class IO> void visit(IO& io, ForStmt& n)  { ioExpr(io, n.list); ioVec(io, n.vars);
                                                      ioVec(io, n.varTraits); F(io, n.rwVars);
                                                      F(io, n.destructure); ioParams(io, n.params);
                                                      ioBlock(io, n.body); F(io, n.asExpr); F(io, n.modifier);
                                                      F(io, n.hyper); }
template <class IO> void visit(IO& io, ReturnStmt& n) { ioExpr(io, n.value); F(io, n.isRw); }
template <class IO> void visit(IO& io, LastStmt& n) { F(io, n.target); }
template <class IO> void visit(IO& io, NextStmt& n) { F(io, n.target); }
template <class IO> void visit(IO& io, RedoStmt& n) { F(io, n.target); }
template <class IO> void visit(IO& io, UseStmt& n)  { F(io, n.module); F(io, n.arg); F(io, n.fromLang); ioVec(io, n.importArgs);
                                                      ioExpr(io, n.argExpr); F(io, n.isNo); F(io, n.isNeed); F(io, n.emptyImport);
                                                      F(io, n.verReq);   // dropping the :ver<…> constraint from the
                                                                         // cache made run 2 load ANY version
                                                      F(io, n.authReq);
                                                      ioExpr(io, n.ifCond);   // :if(EXPR) — same lesson
                                                      F(io, n.isRequire); F(io, n.isImport); }   // (dropped, a `require` came back a `use`: #310)
template <class IO> void visit(IO&, EmptyStmt&)     {}
template <class IO> void visit(IO& io, SubsetDecl& n) {
    F(io, n.name); F(io, n.baseType); F(io, n.defConstraint); F(io, n.coerceBase); ioExpr(io, n.where); F(io, n.isMy); F(io, n.isExport); ioVec(io, n.exportTags);
    if constexpr (IO::reading) { size_t k = io.count(); n.traits.clear(); n.traits.resize(k); }
    else io.uvar(n.traits.size());
    for (auto& t : n.traits) ioTrait(io, t);
}
template <class IO> void visit(IO& io, GivenStmt& n){ ioExpr(io, n.topic); F(io, n.var); F(io, n.modifier);
                                                      ioBlock(io, n.body); F(io, n.defGuard); F(io, n.hasElse);
                                                      ioBlock(io, n.elseBody); F(io, n.elseVar);
                                                      ioParams(io, n.params); ioParams(io, n.elseParams);
                                                      F(io, n.elseOuterTopic); }
template <class IO> void visit(IO& io, WhenStmt& n) { ioExpr(io, n.cond); F(io, n.isDefault); ioBlock(io, n.body); }
template <class IO> void visit(IO& io, LoopStmt& n) { ioExpr(io, n.init); ioExpr(io, n.cond); ioExpr(io, n.incr);
                                                      ioBlock(io, n.body); F(io, n.asExpr); }
template <class IO> void visit(IO& io, RepeatStmt& n) { ioExpr(io, n.cond); F(io, n.isUntil); ioBlock(io, n.body); }

// ---- polymorphic dispatch ----
//
// A null child is encoded as kind 0xFF, so an optional field costs one byte.
constexpr uint8_t kNull = 0xFF;

#define EXPR_KINDS(X) \
    X(IntLit, IntLit) X(NumLit, NumLit) X(StrLit, StrLit) X(InterpStr, InterpStr) \
    X(BoolLit, BoolLit) X(VarExpr, VarExpr) X(ListExpr, ListExpr) X(Assign, Assign) \
    X(Binary, Binary) X(Unary, Unary) X(Call, Call) X(MethodCall, MethodCall) \
    X(Index, Index) X(Ternary, Ternary) X(Range, RangeExpr) X(Pair, PairExpr) \
    X(BlockExpr, BlockExpr) X(ArrayLit, ArrayLit) X(HashLit, HashLit) X(NameTerm, NameTerm) \
    X(RegexLit, RegexLit) X(SubstLit, SubstLit) X(ChainExpr, ChainExpr) \
    X(SymbolicRef, SymbolicRef) X(AllomorphLit, AllomorphLit) X(NqpOp, NqpOp) \
    X(SelfTerm, SelfTerm) X(Whatever, WhateverExpr)

#define STMT_KINDS(X) \
    X(ExprStmt, ExprStmt) X(VarDecl, VarDecl) X(SubDecl, SubDecl) X(IfStmt, IfStmt) \
    X(WhileStmt, WhileStmt) X(ForStmt, ForStmt) X(LoopStmt, LoopStmt) X(Block, Block) \
    X(ReturnStmt, ReturnStmt) X(LastStmt, LastStmt) X(NextStmt, NextStmt) X(RedoStmt, RedoStmt) \
    X(UseStmt, UseStmt) X(EmptyStmt, EmptyStmt) X(GivenStmt, GivenStmt) X(WhenStmt, WhenStmt) \
    X(RepeatStmt, RepeatStmt) X(ClassDecl, ClassDecl) X(EnumDecl, EnumDecl) \
    X(NamedRegexDecl, NamedRegexDecl) X(SubsetDecl, SubsetDecl)

// Some node types need a constructor argument; make one uniformly.
template <class T> std::unique_ptr<T> makeNode();
template <> std::unique_ptr<IntLit>  makeNode() { return std::make_unique<IntLit>(0); }
template <> std::unique_ptr<NumLit>  makeNode() { return std::make_unique<NumLit>(0.0); }
template <> std::unique_ptr<StrLit>  makeNode() { return std::make_unique<StrLit>(std::string()); }
template <> std::unique_ptr<BoolLit> makeNode() { return std::make_unique<BoolLit>(false); }
template <> std::unique_ptr<RegexLit> makeNode() { return std::make_unique<RegexLit>(std::string()); }
template <> std::unique_ptr<SubstLit> makeNode() { return std::make_unique<SubstLit>(std::string(), std::string()); }
template <> std::unique_ptr<VarExpr> makeNode() { return std::make_unique<VarExpr>(std::string()); }
template <> std::unique_ptr<NameTerm> makeNode() { return std::make_unique<NameTerm>(std::string()); }
template <> std::unique_ptr<NqpOp>   makeNode() { return std::make_unique<NqpOp>(NqpOpc::Stmts); }
template <class T> std::unique_ptr<T> makeNode() { return std::make_unique<T>(); }

template <class IO> void ioExpr(IO& io, ExprPtr& e) {
    if constexpr (IO::reading) {
        uint8_t k = io.u8();
        if (k == kNull) { e.reset(); return; }
        uint64_t lp = io.uvar();   // the line, shifted, over the blockPart and inParens bits
        int line = (int)(lp >> 2);
        switch ((NK)k) {
#define X(K, T) case NK::K: { auto n = makeNode<T>(); n->line = line; n->inParens = lp & 1; n->blockPart = lp & 2; visit(io, *n); e = std::move(n); break; }
            EXPR_KINDS(X)
#undef X
            default: throw AstSerialError{"unknown expression kind in AST cache"};
        }
    } else {
        if (!e) { io.u8(kNull); return; }
        if constexpr (std::is_same_v<IO, Walker>) io.v.expr(*e);
        io.u8((uint8_t)e->kind);
        uint64_t line = io.stripLines ? 0 : (uint64_t)(e->line < 0 ? 0 : e->line);
        io.uvar(line << 2 | (e->blockPart ? 2 : 0) | (e->inParens ? 1 : 0));
        switch (e->kind) {
#define X(K, T) case NK::K: visit(io, static_cast<T&>(*e)); break;
            EXPR_KINDS(X)
#undef X
            default: throw AstSerialError{"unserializable expression kind"};
        }
        if constexpr (std::is_same_v<IO, Walker>) io.v.exprDone(*e);
    }
}

template <class IO> void ioStmt(IO& io, StmtPtr& s) {
    if constexpr (IO::reading) {
        uint8_t k = io.u8();
        if (k == kNull) { s.reset(); return; }
        int line = (int)io.uvar();
        std::string label; io_(io, label);
        switch ((NK)k) {
#define X(K, T) case NK::K: { auto n = makeNode<T>(); n->line = line; n->label = label; visit(io, *n); s = std::move(n); break; }
            STMT_KINDS(X)
#undef X
            default: throw AstSerialError{"unknown statement kind in AST cache"};
        }
        if (!label.empty()) markCoopLoopControl(s.get());   // derived, as the parser derives it
    } else {
        if (!s) { io.u8(kNull); return; }
        if constexpr (std::is_same_v<IO, Walker>) io.v.stmt(*s);
        io.u8((uint8_t)s->kind);
        io.uvar(io.stripLines ? 0 : (uint64_t)(s->line < 0 ? 0 : s->line));
        io_(io, s->label);
        switch (s->kind) {
#define X(K, T) case NK::K: visit(io, static_cast<T&>(*s)); break;
            STMT_KINDS(X)
#undef X
            default: throw AstSerialError{"unserializable statement kind"};
        }
        if constexpr (std::is_same_v<IO, Walker>) io.v.stmtDone(*s);
    }
}

// Block and SubDecl appear as concretely-typed members too.
template <class IO> void ioBlock(IO& io, std::unique_ptr<Block>& b) {
    if constexpr (IO::reading) {
        if (io.u8() == kNull) { b.reset(); return; }
        b = std::make_unique<Block>();
        b->line = (int)io.uvar();
        io_(io, b->label);
        visit(io, *b);
    } else {
        if (!b) { io.u8(kNull); return; }
        if constexpr (std::is_same_v<IO, Walker>) io.v.stmt(*b);
        io.u8(0);
        io.uvar(io.stripLines ? 0 : (uint64_t)(b->line < 0 ? 0 : b->line));
        io_(io, b->label);
        visit(io, *b);
        if constexpr (std::is_same_v<IO, Walker>) io.v.stmtDone(*b);
    }
}
template <class IO> void ioSubDecl(IO& io, std::unique_ptr<SubDecl>& d) {
    if constexpr (IO::reading) {
        if (io.u8() == kNull) { d.reset(); return; }
        d = std::make_unique<SubDecl>();
        d->line = (int)io.uvar();
        io_(io, d->label);
        visit(io, *d);
    } else {
        if (!d) { io.u8(kNull); return; }
        if constexpr (std::is_same_v<IO, Walker>) io.v.stmt(*d);
        io.u8(0);
        io.uvar(io.stripLines ? 0 : (uint64_t)(d->line < 0 ? 0 : d->line));
        io_(io, d->label);
        visit(io, *d);
        if constexpr (std::is_same_v<IO, Walker>) io.v.stmtDone(*d);
    }
}

} // namespace

// ---- the public entry points -------------------------------------------

std::string serializeAst(const Program& prog, bool stripLines) {
    Writer w;
    w.stripLines = stripLines;
    w.raw(kMagic, 4);
    w.uvar(kAstSerialVersion);
    // const_cast: the visitors are one code path for both directions, and the
    // WRITE direction never mutates. Keeping two mirrored const/non-const
    // hierarchies is exactly the duplication this design exists to avoid.
    auto& stmts = const_cast<std::vector<StmtPtr>&>(prog.stmts);
    ioStmtVec(w, stmts);
    return std::move(w.buf);
}

void walkAst(Program& prog, AstVisitor& v) {
    Walker w{v};
    ioStmtVec(w, prog.stmts);
}

void deserializeAst(const std::string& blob, Program& out) {
    if (blob.size() < 5 || std::memcmp(blob.data(), kMagic, 4) != 0)
        throw AstSerialError{"not an AST cache blob"};
    if (blob.find("RAT-OVERFLOW") != std::string::npos) ratnum::overflowNamed = true;   // RatNum.h: a cached unit names it
    Reader r{blob.data() + 4, blob.data() + blob.size()};
    if (r.uvar() != kAstSerialVersion) throw AstSerialError{"AST cache version mismatch"};
    out.stmts.clear();
    ioStmtVec(r, out.stmts);
    if (r.p != r.end) throw AstSerialError{"trailing bytes in AST cache"};
    // The blob carries the STATEMENTS, not the Program's own scalar fields, and
    // `usesRakuAst` is the one a cached unit cannot do without: it is read
    // before the unit's subs are hoisted, so losing it stamps every routine of
    // a cached RakuAST module as though the pragma were absent — the module
    // then refuses its own names on the second run and every run after, while
    // the first run works. Recovered from the statements themselves, where the
    // pragma is an ordinary `use`, so a deserialized Program answers exactly as
    // a freshly parsed one does without a format bump.
    // …and `langRev`, which has exactly the same hole and a wider blast radius:
    // a module whose header says `use v6.e.PREVIEW` (or `use v6.*`) was hoisted
    // under the IMPORTER's revision once it came from the cache, so every 6.e
    // routine in it silently ran with 6.d semantics from the second run onward.
    // Needle::Compile is where that surfaced — `use v6.*; # Until 6.e is default`
    // at the top, and `.AST` inside refused as experimental on run 2 and never
    // on run 1. The rule below is the parser's, character for character.
    for (auto& s : out.stmts) {
        if (!s || s->kind != NK::UseStmt) continue;
        auto* u = static_cast<UseStmt*>(s.get());
        if (u->isNo) continue;
        if (u->module == "experimental")
            for (auto& tag : u->importArgs) { if (tag == "rakuast") out.usesRakuAst = true; }
        else if (u->module.size() >= 2 && u->module[0] == 'v' && u->module[1] >= '0' && u->module[1] <= '9') {
            if (u->module.find("6.c") != std::string::npos)      out.langRev = 0;
            else if (u->module.find("6.d") != std::string::npos) out.langRev = 1;
            else if (u->module.find('.') == std::string::npos)   out.langRev = 1;  // bare `v6`
            else                                                 out.langRev = 2;  // 6.e and later
        }
    }
}

} // namespace rakupp
