// The tier-up harness — docs/dev/plans/CNP-PLAN.md (and JIT-PLAN.md, where it
// began).
//
// Off unless `--cnp` was given. `jit::g_on` is the single gate; every call site
// in the interpreter tests `jit::on()` before it reaches anything here, so a
// default run pays one never-taken branch per loop iteration and touches none
// of this code.
//
// The pipeline, once a loop proves hot:
//
//   eligibility walk  ->  cnp::compile (lower, copy, patch)  ->  cnp::run
//
// This file is the walk, the counters and the entry guards; Cnp.cpp is the
// machine code. There was a second backend until 2026-12-10, `--jit`, which
// emitted the loop as C++ through the `--exe` Codegen, ran a compiler and
// dlopen'd the result. The names here (`jit::`, `jitSite`) are from then.
#include "Jit.h"
#include "Ast.h"
#include "Cnp.h"
#include "Interpreter.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <iostream>
#include <mutex>
#include <utility>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace rakupp {
namespace jit {

bool g_on = false;
bool onSlow() { return g_on; }

namespace {

Options g_opt;
std::mutex g_mu;               // guards the site list and a site's examination

// ---- statistics (--cnp=stats) ---------------------------------------------
std::atomic<unsigned> g_examined{0}, g_eligible{0}, g_compiled{0},
                      g_failed{0}, g_entered{0};

const char* tag() { return "[cnp] "; }

void note(const std::string& s) {
    if (g_opt.verbose) std::cerr << tag() << s << "\n";
}

// ---- the kernel ------------------------------------------------------------

enum State : int { StNew = 0, StEligible = 1, StCompiling = 2, StReady = 3,
                   StIneligible = -1, StFailed = -2 };

}  // namespace

struct Site {
    Stmt* loop = nullptr;
    // What the lowerer walks. For a `while` or a C-style `loop`
    // it is `loop` itself. For a `for` over an Int Range it is the synthetic
    // counted loop built below: the interpreter is standing in a ForStmt, but
    // what tiers up is the `loop (; $i <= END; $i++)` that its fast path is
    // already running. Line numbers and every message stay with `loop`, so
    // `--cnp=verbose` names the line the user wrote.
    Stmt* emit = nullptr;
    bool countedFor = false;          // `emit` is synthetic; entry binds two extra names
    std::atomic<unsigned> count{0};
    std::atomic<int> state{StNew};
    std::atomic<bool> requested{false};
    std::vector<std::string> slots;   // written before state becomes Compiling; read-only after
    std::vector<bool> slotWritten;    // parallel to slots: does the kernel STORE to it?
    std::string why;                  // ineligibility reason, for --cnp=verbose
    std::atomic<cnp::Kernel*> cnpKernel{nullptr};   // the kernel, once lowered
    std::atomic<bool> notedThreads{false};   // the "a worker is live" line, said once
    // a variable another thread can reach refused it while workers were live;
    // asked again only once they are gone (see runIfReady)
    std::atomic<bool> threadsRefused{false};
    // The slot the kernel OWNS: a counted `for`'s loop variable, which the
    // synthetic `$i++` writes. -1 for every other loop shape. See the entry
    // guard in runIfReady for why it is singled out.
    int counterSlot = -1;
    std::vector<std::string> opKeys;         // routine names that would overload this loop's operators
    std::atomic<bool> opsChecked{false};     // …looked for once, at the first entry
    std::vector<std::string> callNames;      // routines a copy-and-patch kernel calls (TYPES-PLAN N5)
    std::set<std::string> arrays;            // `@name` slots it indexes, checked plain at entry
    std::map<std::string, const Callable*> inlined;   // subs compiled in place, checked the same at entry
    // What every entry asks, decided when the site is: the routine names as
    // the scope spells them (`&f`), and per slot whether the kernel indexes it
    // as an array ('@') or a hash ('%'), so an entry builds no string and
    // walks no set.
    std::vector<std::string> callKeys;                              // parallel to callNames
    std::vector<std::pair<std::string, const Callable*>> inlinedKeys;   // `inlined`, keyed `&f`
    std::vector<char> slotIndexed;                                  // parallel to slots
};

// The name a counted `for`'s synthetic condition reads its end bound from. It
// is defined by the interpreter in a frame of its own at kernel entry and dies
// with that frame, so it shadows anything of the same name for the kernel's
// duration and is invisible before and after. A body that spells this name
// itself would bind to the bound instead of its own variable — which is why it
// is spelled like nothing anyone writes.
const char* kCountedForEnd = "$__jit_for_end";
// The index a `for @a` kernel walks (synthArrayLoop): a slot the kernel owns,
// as a counted `for`'s loop variable is.
const char* kArrayForIdx = "$__jit_for_idx";
// The operator of synthArrayLoop's `@row = @a[$i]` for a `-> @row` loop
// variable: a BIND, which the interpreter's `for` does (no copy, no list
// assignment). Spelled so no program can write it; the walk admits it for the
// bound variable only, and the lowering moves the element into its register.
const char* kBindOp = "\x01bind";
const char* countedForEndSlot() { return kCountedForEnd; }
const char* arrayForIndexSlot() { return kArrayForIdx; }

namespace {

std::vector<Site*>& siteList() { static std::vector<Site*> v; return v; }
// The candidate loops currently executing on THIS thread, outermost first. A
// tripped counter attributes the tier-up to the outermost eligible entry: in a
// nest it is the inner loop that gets hot and the outer one that is worth
// compiling, and an outer kernel swallows every loop inside it.
thread_local std::vector<Site*> t_stack;

// ---- the whitelist ---------------------------------------------------------
//
// Deliberately far narrower than what Codegen accepts. It is not a statement
// about what the technique can do: it is the smallest set that makes a kernel
// PROVABLY unable to reach interpreter state while it runs, which is what
// "cannot break the interpreter" has to mean. Above all it admits no calls of
// any kind, and that single rule is what pins the slot pointers — with nothing
// in the kernel able to insert into a scope it did not create, a `Value*` taken
// at entry stays valid for the whole loop. Every later widening has to answer
// that question again.
const std::set<std::string>& binOps() {
    static const std::set<std::string> s = {
        "+", "-", "*", "/", "%", "**", "div", "mod", "%%", "gcd", "lcm",
        "<", "<=", ">", ">=", "==", "!=", "<=>",
        "eq", "ne", "lt", "gt", "le", "ge", "leg", "cmp",
        "~", "x", "&&", "||", "//", "and", "or", "^^", "xor",
        "+&", "+|", "+^", "+<", "+>", "min", "max",
    };
    return s;
}
const std::set<std::string>& unOps() {
    static const std::set<std::string> s = { "-", "+", "!", "?", "~", "++", "--", "not", "+^" };
    return s;
}
const std::set<std::string>& asgOps() {
    static const std::set<std::string> s = {
        "=", "+=", "-=", "*=", "/=", "%=", "**=", "~=", "x=",
        "//=", "||=", "&&=", "min=", "max=", "div=", "mod=",
        "+&=", "+|=", "+^=", "+<=", "+>=",
    };
    return s;
}

// A plain lexical scalar: `$name`, no twigil, not `$_`, not a special.
// A plain `@name` — copy-and-patch kernels read and index them (never assign
// the variable itself); checked at entry to be a plain Array.
bool plainArray(const std::string& n) {
    if (n.size() < 2 || n[0] != '@') return false;
    char c = n[1];
    if (!(std::isalpha((unsigned char)c) || c == '_')) return false;
    return n.find("::") == std::string::npos;
}

bool plainHash(const std::string& n) {
    if (n.size() < 2 || n[0] != '%') return false;
    char c = n[1];
    if (!(std::isalpha((unsigned char)c) || c == '_')) return false;
    return n.find("::") == std::string::npos;
}

bool plainScalar(const std::string& n) {
    if (n.size() < 2 || n[0] != '$') return false;
    char c = n[1];
    if (!(std::isalpha((unsigned char)c) || c == '_')) return false;  // excludes $*x $!x $.x $?x $/ $0
    if (n == "$_") return false;                                      // the topic is frame state, not a lexical
    return n.find("::") == std::string::npos;
}

LoopStmt* nestedForLoopImpl(ForStmt* fs);   // below: a nested `for` as the loop it lowers as
struct WalkFacts { std::vector<std::string> names; std::set<std::string> written; };
const WalkFacts* walkFactsOf(Stmt* s);      // below: what a statement left to the tree walk uses

// A value that is one scalar whatever it computes: stored through `$x`, it is
// what the expression itself would have stored (a list would be itemized)
bool scalarValued(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::InterpStr: return true;
        case NK::VarExpr: return plainScalar(static_cast<const VarExpr*>(e)->name);
        case NK::Unary:   return true;   // (unOps: every one of them answers a scalar)
        case NK::Binary: {
            // (`&&`, `||`, `//`, `min`, `max` and their kind answer an operand, which may be a list)
            const std::string& op = static_cast<const Binary*>(e)->op;
            return binOps().count(op) && op != "&&" && op != "||" && op != "//" && op != "and" && op != "or" &&
                   op != "^^" && op != "xor" && op != "min" && op != "max";
        }
        default: return false;
    }
}

// The node kind's name, for a refusal that has no better one.
static const char* nkName(NK k) {
    static const char* const n[] = {"IntLit", "NumLit", "StrLit", "InterpStr", "BoolLit", "VarExpr", "ListExpr", "Assign", "Binary", "Unary", "Call", "MethodCall", "Index", "Ternary", "Range", "Pair", "BlockExpr", "ArrayLit", "HashLit", "NameTerm", "RegexLit", "SubstLit", "ChainExpr", "SymbolicRef", "AllomorphLit", "NqpOp", "ExprStmt", "VarDecl", "SubDecl", "IfStmt", "WhileStmt", "ForStmt", "LoopStmt", "Block", "ReturnStmt", "LastStmt", "NextStmt", "RedoStmt", "UseStmt", "EmptyStmt", "GivenStmt", "WhenStmt", "RepeatStmt", "Whatever", "ClassDecl", "SelfTerm", "EnumDecl", "NamedRegexDecl", "SubsetDecl"};
    const size_t i = (size_t)k;
    return i < sizeof n / sizeof *n ? n[i] : "?";
}

struct Scan {
    std::string err;
    // How a `my` in the OUTERMOST loop's header is treated. A kernel is entered
    // at an iteration boundary, which for a C-style `loop (my $i = 0; …)` is
    // AFTER the interpreter has run the init and declared `$i` in the enclosing
    // frame — so `$i` is a slot the kernel writes through, never a local it
    // redeclares. `declIsSlot` is set only while that one expression is walked.
    bool declIsSlot = false;
    // Anywhere else in a loop header a declaration would give the kernel a local
    // that shadows a variable the interpreter has already made, leaving a stale
    // value behind after the loop. Refused instead.
    bool declRefused = false;
    std::vector<std::set<std::string>> scopes;  // declared names, innermost last
    std::set<std::string> seen;                 // slot names already recorded
    std::vector<std::string> slots;             // slot names, in first-reference order
    // Names the kernel ASSIGNS to. A slot the kernel only READS needs none of
    // the container guards at entry: a native width, a readonly binding, a
    // coercion and an `is rw` write-through all describe what happens when
    // something is STORED, and nothing is stored. Reading `$n` from a readonly
    // parameter is the single most common shape there is — `sub f($n) { while
    // $i < $n {…} }` — and refusing it cost every loop in a routine.
    std::set<std::string> written;
    // Every operator spelling the loop uses, as the routine name a user would
    // have to declare to overload it. A kernel emits the BUILT-IN operator for
    // each of these, so a program that overloads one cannot have this loop
    // compiled — see the note at the lookup in runIfReady.
    std::set<std::string> opKeys;
    std::set<std::string> callNames;   // copy-and-patch only: checked at entry (is rw / is raw)
    std::set<std::string> arrays;      // `@name`s the kernel indexes — checked at entry
    // `@a[$i]`, `@g[$y][$x]`: one scalar index, no adverb, rooted at a plain `@name`
    bool plainIndex(Expr* e) {
        if (!e || e->kind != NK::Index) return false;
        auto* ix = static_cast<Index*>(e);
        if (ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() || !ix->index) return false;
        NK k = ix->index->kind;
        if (k == NK::ListExpr || k == NK::Range || k == NK::Whatever) return false;
        Expr* b = ix->base.get();
        if (b->kind == NK::Index) return plainIndex(b);
        if (b->kind != NK::VarExpr || static_cast<VarExpr*>(b)->declare) return false;
        const std::string& bn = static_cast<VarExpr*>(b)->name;
        return ix->isHash ? plainHash(bn) : plainArray(bn);
    }
    void useOp(const char* kind, const std::string& op) {
        opKeys.insert(std::string("&") + kind + ":<" + op + ">");
    }
    // The counted `for`'s loop variable. `$_` is refused everywhere else —
    // plainScalar says so, because the topic is frame state and not a lexical —
    // but for `for 1 .. N { … $_ … }` the interpreter hands the kernel a frame
    // of its own with the topic defined in it, and nothing else can reach that
    // frame, because the whitelist admits no calls. So here, and only here, the
    // topic IS a lexical. Empty for every other loop shape.
    std::string countedVar;
    std::string boundVar;     // a `for @a` kernel's loop variable, `$_` included (synthArrayLoop)

    void fail(const std::string& m) { if (err.empty()) err = m; }
    bool declaredHere(const std::string& n) const {
        for (auto it = scopes.rbegin(); it != scopes.rend(); ++it)
            if (it->count(n)) return true;
        return false;
    }
    void useName(const std::string& n) {
        if (declaredHere(n)) return;            // a local of the kernel
        if (seen.insert(n).second) slots.push_back(n);
    }
    void expr(Expr* e);
    void headerExpr(Expr* e);
    void stmt(Stmt* s);
    void block(Block* b, bool ownScope);
};

void Scan::expr(Expr* e) {
    if (!err.empty()) return;
    if (!e) return;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::BoolLit: return;
        case NK::StrLit: return;
        case NK::ChainExpr: {
            // `a < b < c`, over the plain
            // comparisons (rk_cnp_chain): a user `is assoc<chain>` operator,
            // a smartmatch or a Whatever curries or calls instead
            auto* ch = static_cast<ChainExpr*>(e);
            static const std::set<std::string> kOk = {"<", "<=", ">", ">=", "==", "!=",
                                                      "eq", "ne", "lt", "gt", "le", "ge"};
            for (auto& o : ch->ops) if (!kOk.count(o)) { fail("operator '" + o + "' in a chain"); return; }
            for (auto& o : ch->ops) useOp("infix", o);   // (a user one answers each link, as for a Binary)
            for (auto& o : ch->operands) { expr(o.get()); if (!err.empty()) return; }
            return;
        }
        case NK::InterpStr: {
            // `"even"` is an InterpStr, not a StrLit — every double-quoted
            // string in Raku is an interpolation that happens to have nothing
            // to interpolate. One with a variable or an expression in it
            // stringifies at run time, which can reach a user-written .Str, so
            // the interpolation runs as a call (rk_cnp_call), with the loop's
            // variables written back around it whenever a part is an object.
            for (auto& part : static_cast<InterpStr*>(e)->parts) {
                if (!part) { fail("an interpolated string"); return; }
                if (part->kind == NK::StrLit) continue;
                expr(part.get());
                if (!err.empty()) return;
            }
            return;
        }
        case NK::VarExpr: {
            auto* v = static_cast<VarExpr*>(e);
            const bool isCounted = (!countedVar.empty() && v->name == countedVar) ||
                                   (!boundVar.empty() && v->name == boundVar);
            if ((plainArray(v->name) || plainHash(v->name)) && !v->declare) {
                // a `my @x` of the kernel's own is a register, not a container
                // to check at entry
                if (!declaredHere(v->name)) arrays.insert(v->name);
                useName(v->name);
                return;
            }
            // …and a kernel may declare one: a bare `my @x`, a fresh
            // empty Array each time the declaration runs (rk_cnp_newarr)
            const bool cnpArrayDecl = v->declare && plainArray(v->name);
            // (and a nested `for`'s `$_`, a local of the kernel: nestedForLoop)
            const bool localTopic = v->name == "$_" && (v->declare || declaredHere(v->name));
            if (!plainScalar(v->name) && !isCounted && !cnpArrayDecl && !localTopic) { fail("variable " + v->name); return; }
            if (v->declare && declRefused) { fail("a declaration in this loop's header, or under a modifier"); return; }
            if (v->declare && declIsSlot) { useName(v->name); return; }
            if (v->declare) {
                // Anything beyond a bare `my $x` changes what an assignment
                // means (a type check, a coercion, a container trait, `our`/
                // `state` storage), and the kernel writes the container
                // directly. Refuse the lot.
                if (v->d().declScope != "my" && !v->d().declScope.empty()) { fail("a " + v->d().declScope + " declaration"); return; }
                // …except a full-width native: `my int $k`
                // and `my num $t` are registers of that kind, and the lowering
                // checks and wraps every store to them as the interpreter does
                const bool cnpNative = v->d().declType == "int" || v->d().declType == "int64" ||
                                       v->d().declType == "num" || v->d().declType == "num64";
                if ((!v->d().declType.empty() && !cnpNative) || !v->d().declCoerce.empty() || v->d().declDefault ||
                    v->d().declDynamic || v->d().declExport || !v->d().containerIs.empty() ||
                    v->d().declShape || v->d().declTypeExpr || v->pkgSymbol || v->viaPseudoPkg) {
                    fail("a declaration with a type or trait"); return;
                }
                if (scopes.empty()) { fail("a declaration outside any scope"); return; }
                scopes.back().insert(v->name);
                return;
            }
            useName(v->name);
            return;
        }
        case NK::Assign: {
            auto* a = static_cast<Assign*>(e);
            if (a->op == kBindOp) {   // synthArrayLoop's `-> @row` (see kBindOp)
                if (a->target->kind != NK::VarExpr || static_cast<VarExpr*>(a->target.get())->name != boundVar) {
                    fail("a bind the JIT did not make"); return;
                }
                written.insert(boundVar);
                expr(a->value.get());
                expr(a->target.get());
                return;
            }
            if (!asgOps().count(a->op)) { fail("assignment operator '" + a->op + "'"); return; }
            if (a->containerSigil) { fail("a container-sigil assignment"); return; }
            // `$x += $y` is `$x = $x + $y` and consults `infix:<+>`.
            // (by the name written: `×=` consults `infix:<×>`, not `infix:<*>`)
            if (a->op.size() > 1) useOp("infix", a->written().substr(0, a->written().size() - 1));
            if (a->target->kind == NK::VarExpr) {
                const std::string& tn = static_cast<VarExpr*>(a->target.get())->name;
                if (tn.size() && (tn[0] == '@' || tn[0] == '%')) { fail("an assignment to a whole array or hash"); return; }
                written.insert(tn);
            }
            // The VALUE is scanned first, so that `my $x = $x` records the OUTER
            // `$x` as a slot before the declaration shadows it — which is the
            // order Raku evaluates them in and the one the emitter assumes.
            if (a->target->kind == NK::MethodCall) {   // `$obj.name = V`, `$obj.name -= V` (Lower::attrAssign)
                auto* m = static_cast<MethodCall*>(a->target.get());
                const bool opOk = a->op == "=" || a->op == "+=" || a->op == "-=" || a->op == "*=" || a->op == "/=";
                const bool plain = m->inv && m->inv->kind == NK::VarExpr && !static_cast<VarExpr*>(m->inv.get())->declare &&
                                   static_cast<VarExpr*>(m->inv.get())->name[0] == '$' && m->args.empty() &&
                                   m->methodQual.empty() && !m->method.empty() && !m->methodExpr && !m->maybe &&
                                   !m->allMode && !m->bang && !m->mutate && !m->hyper && !m->meta;
                if (!plain || !opOk || a->userOp || (a->op == "=" && !scalarValued(a->value.get()))) {
                    fail("an assignment through a method call of this form"); return;
                }
                expr(a->value.get());
                expr(m->inv.get());
                return;
            }
            expr(a->value.get());
            if (a->target->kind == NK::Index) { expr(a->target.get()); return; }   // an element store
            if (a->target->kind != NK::VarExpr) { fail("assignment to a non-variable"); return; }
            expr(a->target.get());
            return;
        }
        case NK::Binary: {
            auto* b = static_cast<Binary*>(e);
            if (!binOps().count(b->op)) { fail("operator '" + b->op + "'"); return; }
            useOp("infix", b->written());
            expr(b->lhs.get()); expr(b->rhs.get());
            return;
        }
        case NK::Unary: {
            auto* u = static_cast<Unary*>(e);
            if (!unOps().count(u->op)) { fail("operator '" + u->op + "'"); return; }
            if (u->op == "++" || u->op == "--") {
                // These are their own routines in both positions, and each of
                // them ALSO reaches infix:<+> — the interpreter runs them as
                // `$x = $x + 1`, so an overloaded `+` changes what they mean.
                useOp(u->postfix ? "postfix" : "prefix", u->op);
                useOp("infix", "+");
                if (u->operand->kind == NK::Index) { expr(u->operand.get()); return; }   // `@a[$i]++`
                if (u->operand->kind != NK::VarExpr) { fail("++/-- on a non-variable"); return; }
                written.insert(static_cast<VarExpr*>(u->operand.get())->name);
            }
            else useOp("prefix", u->op);
            expr(u->operand.get());
            return;
        }
        case NK::Ternary: {
            auto* t = static_cast<Ternary*>(e);
            expr(t->cond.get()); expr(t->then.get()); expr(t->els.get());
            return;
        }
        case NK::Index: {
            // An element read or store goes through the runtime's own
            // indexing (rtIndexGet / rtIndexRef), the same the compiled
            // programs use, into the array itself.
            if (!plainIndex(e)) { fail("an index of this shape (a slice, an adverb, a hash, or not on a plain @array)"); return; }
            auto* ix = static_cast<Index*>(e);
            expr(ix->base.get());
            expr(ix->index.get());
            return;
        }
        case NK::MethodCall: {
            // As a sub call: write back, call through the
            // interpreter, reload. Not the forms that act on the variable or the
            // caller rather than on a value.
            auto* m = static_cast<MethodCall*>(e);
            if (m->method.empty() || m->methodExpr || m->maybe || m->allMode || m->bang ||
                m->mutate || m->hyper || m->meta || !m->inv) { fail("a method call of this form"); return; }
            static const std::set<std::string> deny = {"VAR", "EVAL", "callsame", "nextsame", "WHERE"};
            if (deny.count(m->method)) { fail("the method ." + m->method); return; }
            expr(m->inv.get());
            for (auto& a : m->args) {
                if (!a || a->kind == NK::Pair) { fail("a method call with a named argument"); return; }
                expr(a.get());
            }
            return;
        }
        case NK::Call: {
            // TYPES-PLAN N5: the kernel writes the loop's variables back
            // before the call, runs it through the interpreter, and reloads
            // them after, so a callee sees and changes what it would have.
            auto* c = static_cast<Call*>(e);
            if (c->name.empty() || c->callee) { fail("a call through a code value"); return; }
            // Routines that act on the CALLER — its frame, its routine, its
            // dispatch — or evaluate code in it. The kernel's frame is not one.
            static const std::set<std::string> deny = {
                "EVAL", "EVALFILE", "callframe", "callsame", "callwith", "nextsame", "nextwith",
                "samewith", "nextcallee", "lastcall", "return", "return-rw", "take", "take-rw",
                "succeed", "proceed", "leave", "emit", "done", "require", "caller",
                "temp", "let", "lazy"};   // (these three take their argument as an EXPRESSION)
            if (deny.count(c->name) || c->name.find("::") != std::string::npos) { fail("a call to " + c->name); return; }
            for (auto& a : c->args) {
                if (!a || a->kind == NK::Pair) { fail("a call with a named argument"); return; }
                expr(a.get());
            }
            callNames.insert(c->name);
            return;
        }
        default: fail(std::string("an expression the kernel whitelist does not cover (") + nkName(e->kind) + ")"); return;
    }
}

// A C-style loop's init and step, where a COMMA is a sequence of side effects
// rather than a list value: `loop ($r = $c, $i = $C, $k = 0; …; …)`. The list
// itself is discarded in both positions, so what has to be whitelisted is each
// element, and nothing here admits a list into a scalar slot — a `ListExpr`
// anywhere else is still refused. This is the shape the Parrot-descended
// Mandelbrot in examples/ is written in, and it was the only thing standing
// between its innermost loop (where nearly all of its time goes) and a kernel.
void Scan::headerExpr(Expr* e) {
    if (!err.empty() || !e) return;
    if (e->kind == NK::ListExpr) {
        for (auto& it : static_cast<ListExpr*>(e)->items) { expr(it.get()); if (!err.empty()) return; }
        return;
    }
    expr(e);
}

void Scan::block(Block* b, bool ownScope) {
    if (!b) return;
    if (!b->phaser.empty() || b->isCatch) { fail("a phaser or CATCH block"); return; }
    if (ownScope) scopes.push_back({});
    for (auto& s : b->stmts) { stmt(s.get()); if (!err.empty()) break; }
    if (ownScope) scopes.pop_back();
}

void Scan::stmt(Stmt* s) {
    if (!err.empty()) return;
    if (!s) return;
    switch (s->kind) {
        case NK::EmptyStmt: return;
        case NK::ExprStmt: expr(static_cast<ExprStmt*>(s)->e.get()); return;
        case NK::LastStmt:
            if (!static_cast<LastStmt*>(s)->target.empty()) fail("a labelled `last`");
            return;
        case NK::NextStmt:
            if (!static_cast<NextStmt*>(s)->target.empty()) fail("a labelled `next`");
            return;
        case NK::IfStmt: {
            auto* f = static_cast<IfStmt*>(s);
            if (!f->thenVar.empty() || !f->elseVar.empty() || !f->elseParams.empty()) { fail("an `if` binder"); return; }
            for (auto& bv : f->branchVars) if (!bv.empty()) { fail("an `elsif` binder"); return; }
            for (auto& bp : f->branchParams) if (!bp.empty()) { fail("an `if` destructuring binder"); return; }
            for (auto& br : f->branches) {
                expr(br.first.get());
                // A postfix `STMT if COND` has no block of its own: a `my` in it
                // declares in the ENCLOSING scope, so it must not get one here.
                // It is declared there whether or not COND holds, undefined when
                // it does not, which a register is not: refused.
                const bool was = declRefused;
                declRefused = was || f->modifier;
                block(br.second.get(), !f->modifier);
                declRefused = was;
                if (!err.empty()) return;
            }
            if (f->elseBlock) block(f->elseBlock.get(), !f->modifier);
            return;
        }
        case NK::Block: block(static_cast<Block*>(s), true); return;
        case NK::WhileStmt: {
            auto* w = static_cast<WhileStmt*>(s);
            if (!s->label.empty()) { fail("a labelled loop"); return; }
            if (w->modifier) { fail("a postfix `while`"); return; }
            if (w->asExpr) { fail("a loop in expression position"); return; }
            if (!w->var.empty() || !w->params.empty()) { fail("`while EXPR -> $x`"); return; }
            expr(w->cond.get());
            block(w->body.get(), true);
            return;
        }
        case NK::ForStmt: {
            // a nested `for` over a numeric range (nestedForLoop)
            auto* fs = static_cast<ForStmt*>(s);
            LoopStmt* lp = nestedForLoopImpl(fs);
            const WalkFacts* wf = !lp || guardedFrom(fs) ? walkFactsOf(fs) : nullptr;
            if ((!lp || guardedFrom(fs)) && !wf) { fail("a nested `for` of this shape"); return; }
            if (wf) {
                for (auto& n : wf->names) useName(n);
                for (auto& n : wf->written) written.insert(n);
            }
            if (!lp) return;   // the walk's, every time
            const Param* cp = countedForParam(fs);
            const std::string var = cp ? cp->name : fs->vars.empty() ? "$_" : fs->vars[0];
            Scan pre;
            pre.scopes.push_back({var});
            pre.block(fs->body.get(), true);
            if (pre.err.empty() && pre.written.count(var)) {
                fail("an assignment to a nested `for`'s loop variable, which it binds read-only"); return;
            }
            stmt(lp);
            return;
        }
        case NK::LoopStmt: {
            auto* l = static_cast<LoopStmt*>(s);
            if (!s->label.empty()) { fail("a labelled loop"); return; }
            if (l->asExpr) { fail("a loop in expression position"); return; }
            // The init declares into the scope the loop's own body sees, and a
            // nested `loop` is lowered WITH its init, so it needs a scope of its
            // own. The outermost loop's init is not lowered at all (the
            // interpreter has already run it), but its names are still locals
            // of the kernel, which this models correctly.
            scopes.push_back({});
            headerExpr(l->init.get());
            expr(l->cond.get());
            headerExpr(l->incr.get());
            block(l->body.get(), true);
            scopes.pop_back();
            return;
        }
        default: fail(std::string("a statement the kernel whitelist does not cover (") + nkName(s->kind) + ")"); return;
    }
}

// `for 1 .. N -> $i { … }` is `loop (; $i <= N; $i++) { … }` with the init
// already run: the interpreter's own Range fast path walks a `long long` from
// `lo` to `hi`, which is a counted loop in every respect but its spelling. This
// builds that spelling once per loop node, so the scan and the copy-and-patch
// lowerer both see a shape they already handle and neither needs to learn a
// new statement kind.
//
// The node is LEAKED, exactly as the Site that owns it is, and that is what
// makes the borrowed body safe: `body` points at the real ForStmt's block, and
// running ~LoopStmt would free a block the interpreter is still executing. No
// destructor ever runs, so it never happens. Anything that later gives Sites a
// destructor has to release this pointer first.
LoopStmt* synthCountedLoop(ForStmt* fs, const std::string& var) {
    // VarExpr's constructor takes the name: it primes the attribute cache from
    // it, which assigning to `name` afterwards would not.
    auto mkVar = [&](const std::string& n) {
        auto* v = new VarExpr(n);
        v->line = fs->line;
        return v;
    };
    auto* cond = new Binary();
    cond->op = "<=";
    cond->line = fs->line;
    cond->lhs.reset(mkVar(var));
    cond->rhs.reset(mkVar(kCountedForEnd));
    auto* incr = new Unary();
    incr->op = "++";
    incr->postfix = true;
    incr->line = fs->line;
    incr->operand.reset(mkVar(var));
    auto* lp = new LoopStmt();
    lp->line = fs->line;
    lp->cond.reset(cond);
    lp->incr.reset(incr);
    lp->body.reset(fs->body.get());   // BORROWED — see above
    return lp;
}

// `for @a -> $x { BODY }` is
//
//     loop (; $i < @a.elems; $i++) { $x = @a[$i]; { BODY } }
//
// with `$i` the hidden kArrayForIdx. The interpreter's array path walks the
// real storage by index and asks for the size again every iteration, so a
// body that pushes keeps it going; `@a.elems` in the condition is that same
// question, and the element is read where the interpreter reads it, at the
// top of each iteration. BODY is its own block, so its `my`s stay scoped as
// they are. Leaked like synthCountedLoop's node, for the same reason: the
// body block is borrowed.
LoopStmt* synthArrayLoop(ForStmt* fs, const std::string& var, const std::string& arr) {
    auto mkVar = [&](const std::string& n) {
        auto* v = new VarExpr(n);
        v->line = fs->line;
        return v;
    };
    auto* elems = new MethodCall();
    elems->line = fs->line;
    elems->inv.reset(mkVar(arr));
    elems->method = "elems";
    auto* cond = new Binary();
    cond->op = "<";
    cond->line = fs->line;
    cond->lhs.reset(mkVar(kArrayForIdx));
    cond->rhs.reset(elems);
    auto* incr = new Unary();
    incr->op = "++";
    incr->postfix = true;
    incr->line = fs->line;
    incr->operand.reset(mkVar(kArrayForIdx));
    auto* idx = new Index();
    idx->line = fs->line;
    idx->base.reset(mkVar(arr));
    idx->index.reset(mkVar(kArrayForIdx));
    auto* asg = new Assign();
    asg->line = fs->line;
    asg->op = var[0] == '@' ? kBindOp : "=";
    asg->target.reset(mkVar(var));
    asg->value.reset(idx);
    auto* st = new ExprStmt();
    st->line = fs->line;
    st->e.reset(asg);
    auto* body = new Block();
    body->line = fs->line;
    body->stmts.emplace_back(st);
    body->stmts.emplace_back(fs->body.get());   // BORROWED — see synthCountedLoop
    auto* lp = new LoopStmt();
    lp->line = fs->line;
    lp->cond.reset(cond);
    lp->incr.reset(incr);
    lp->body.reset(body);
    return lp;
}

// A range's start the kernel may evaluate and then hand back: no side effect,
// no call, so the tree walk can evaluate it again
bool repeatable(const Expr* e) {
    if (!e) return false;
    if (e->kind == NK::IntLit) return static_cast<const IntLit*>(e)->big.empty();
    if (e->kind == NK::VarExpr) return !static_cast<const VarExpr*>(e)->declare && plainScalar(static_cast<const VarExpr*>(e)->name);
    if (e->kind != NK::Binary) return false;
    auto* b = static_cast<const Binary*>(e);
    return (b->op == "+" || b->op == "-" || b->op == "*") && repeatable(b->lhs.get()) && repeatable(b->rhs.get());
}

// A `for` the tree walk may run inside a kernel: `EXPR for @a`, which has no
// lowering, and the loop whose computed start turns out to be no machine Int
// (guardedFrom). The walk over it is the eligibility walk, so it holds no
// closure, no phaser and nothing that acts on the caller; what it finds free
// is what the kernel has to lend it.
const WalkFacts* walkFactsOf(Stmt* s) {
    static std::mutex mu;
    static std::map<const Stmt*, std::unique_ptr<WalkFacts>> cache;
    { std::lock_guard<std::mutex> lk(mu);
      auto it = cache.find(s);
      if (it != cache.end()) return it->second.get(); }
    std::unique_ptr<WalkFacts> out;
    if (s && s->kind == NK::ForStmt) {
        auto* fs = static_cast<ForStmt*>(s);
        Expr* lo = guardedFrom(fs);
        const bool overArray = fs->modifier && fs->vars.empty() && fs->list && fs->list->kind == NK::VarExpr &&
                               plainArray(static_cast<VarExpr*>(fs->list.get())->name);
        if ((lo || overArray) && fs->params.empty() && !fs->rwVars && !fs->destructure && !fs->asExpr && !fs->hyper &&
            fs->label.empty() && fs->body) {
            Scan w;
            w.scopes.push_back({});
            if (lo) { auto* r = static_cast<RangeExpr*>(fs->list.get()); w.expr(r->from.get()); w.expr(r->to.get()); }
            else w.expr(fs->list.get());
            w.scopes.push_back({fs->vars.empty() ? std::string("$_") : fs->vars[0]});
            w.block(fs->body.get(), true);
            if (w.err.empty()) {
                out = std::make_unique<WalkFacts>();
                out->names = w.slots;
                for (auto& n : w.slots) if (w.written.count(n)) out->written.insert(n);
            }
        }
    }
    std::lock_guard<std::mutex> lk(mu);
    return cache.emplace(s, std::move(out)).first->second.get();
}

// A `for` NESTED in a copy-and-patch kernel's body:
//
//     for ^N -> $j { BODY }          for LIT ..^ N -> $j { BODY }
//
// lowers as `loop (my $j = LO, my $e = HI; $j < $e; $j++) { BODY }` (`<=` for
// an inclusive end), the shape the lowering already takes. Only where the
// range is NUMERIC whatever HI holds at run time, because a kernel cannot fall
// back to the interpreter half way: `^N` numifies N, and an Int literal start
// makes the range numeric; `'a' .. 'e'` and a Num start keep the loop
// interpreted, and a computed start is guarded (guardedFrom). HI is evaluated once, as the range is; the loop variable is a
// read-only binding, so a body that writes it is refused by the walk. Leaked
// and cached per node like synthCountedLoop's (BODY is borrowed); null cached
// for a shape that does not qualify.
LoopStmt* nestedForLoopImpl(ForStmt* fs) {
    static std::mutex mu;
    static std::map<const ForStmt*, LoopStmt*> cache;
    std::lock_guard<std::mutex> lk(mu);
    auto it = cache.find(fs);
    if (it != cache.end()) return it->second;
    LoopStmt* lp = nullptr;
    // (`-> int $j` lowers as `my int $j`, a native register: countedForParam)
    const Param* cp = countedForParam(fs);
    const std::string var = cp ? cp->name : fs->vars.empty() ? "$_" : fs->vars[0];
    Expr* lo = nullptr; Expr* hi = nullptr; bool exTo = false;
    if (fs->list && fs->list->kind == NK::Unary) {
        auto* u = static_cast<Unary*>(fs->list.get());
        if (u->op == "^" && !u->postfix) { hi = u->operand.get(); exTo = true; }
    } else if (fs->list && fs->list->kind == NK::Range) {
        auto* r = static_cast<RangeExpr*>(fs->list.get());
        if (!r->exFrom && r->from && r->from->kind == NK::IntLit &&
            static_cast<IntLit*>(r->from.get())->big.empty()) {
            lo = r->from.get(); hi = r->to.get(); exTo = r->exTo;
        }
        else if (guardedFrom(fs)) { lo = r->from.get(); hi = r->to.get(); exTo = r->exTo; }
    }
    const bool shapeOk = hi && fs->label.empty() && !fs->asExpr && !fs->modifier && !fs->destructure &&
                         !fs->rwVars && (fs->params.empty() || cp) && fs->vars.size() <= 1 && fs->body &&
                         (var == "$_" || plainScalar(var));
    if (shapeOk) {
        auto mkVar = [&](const std::string& n, bool decl) {
            auto* v = new VarExpr(n);
            v->line = fs->line;
            if (decl) { v->declare = true; v->dm().declScope = "my"; }
            return v;
        };
        const std::string endName = "$__jit_end_" + std::to_string((unsigned long long)(uintptr_t)fs);
        auto* init = new ListExpr();
        init->line = fs->line;
        auto* a1 = new Assign(); a1->line = fs->line; a1->op = "=";
        a1->target.reset(mkVar(var, true));
        if (cp && cp->type != "Int") static_cast<VarExpr*>(a1->target.get())->dm().declType = cp->type;
        if (lo && lo->kind != NK::IntLit) a1->value.reset(lo);   // BORROWED (guardedFrom)
        else if (lo) { auto* l = new IntLit(static_cast<IntLit*>(lo)->v); l->line = fs->line; a1->value.reset(l); }
        else { auto* z = new IntLit(0); z->line = fs->line; a1->value.reset(z); }
        auto* a2 = new Assign(); a2->line = fs->line; a2->op = "=";
        a2->target.reset(mkVar(endName, true));
        a2->value.reset(hi);                    // BORROWED, as the body is
        init->items.emplace_back(a1);
        init->items.emplace_back(a2);
        auto* cond = new Binary();
        cond->op = exTo ? "<" : "<=";
        cond->line = fs->line;
        cond->lhs.reset(mkVar(var, false));
        cond->rhs.reset(mkVar(endName, false));
        auto* incr = new Unary();
        incr->op = "++"; incr->postfix = true; incr->line = fs->line;
        incr->operand.reset(mkVar(var, false));
        lp = new LoopStmt();
        lp->line = fs->line;
        lp->init.reset(init);
        lp->cond.reset(cond);
        lp->incr.reset(incr);
        lp->body.reset(fs->body.get());         // BORROWED
    }
    cache[fs] = lp;
    return lp;
}

// ---- eligibility (interpreter thread) --------------------------------------

// Walk a candidate loop and record what its kernel will bind. Runs on the
// interpreter thread. Two threads can reach the same site together, and this
// writes `slots` and `slotWritten` before releasing
// the state that makes them readable — so it takes the lock and re-checks,
// rather than letting two walks interleave over one Site's fields.
void examine(Site* s) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (s->state.load(std::memory_order_acquire) != StNew) return;
    g_examined.fetch_add(1, std::memory_order_relaxed);
    Stmt* loop = s->loop;
    Scan sc;
    sc.scopes.push_back({});          // the kernel's own outermost scope
    if (loop->kind == NK::WhileStmt) {
        auto* w = static_cast<WhileStmt*>(loop);
        if (!loop->label.empty() || w->modifier || w->asExpr || !w->var.empty() || !w->params.empty())
            sc.fail("a loop shape the JIT does not take");
        else {
            sc.declRefused = true;            // `while (my $l = …)` — see Scan
            sc.expr(w->cond.get());
            sc.declRefused = false;
            sc.block(w->body.get(), true);
        }
    } else if (loop->kind == NK::LoopStmt) {
        auto* l = static_cast<LoopStmt*>(loop);
        if (!loop->label.empty() || l->asExpr) sc.fail("a loop shape the JIT does not take");
        else {
            // The init is NOT lowered — the interpreter ran it before the
            // kernel was entered — so the variables it declared already exist
            // in the frame and the kernel binds them as slots.
            sc.declIsSlot = true;
            sc.headerExpr(l->init.get());
            sc.declIsSlot = false;
            sc.declRefused = true;
            sc.expr(l->cond.get());
            sc.headerExpr(l->incr.get());
            sc.declRefused = false;
            sc.block(l->body.get(), true);
        }
    } else if (loop->kind == NK::ForStmt) {
        // The interpreter installs a site here ONLY from its counted Int-Range
        // fast path, so the source of the iteration is already known to be a
        // range of machine integers. What is left to ask about is the BINDING.
        auto* fs = static_cast<ForStmt*>(loop);
        // `-> int $i` / `-> Int $i` is bound from the same counted path as
        // `-> $i` (countedForParam), and over a Range only
        const Param* cp = countedForParam(fs);
        const std::string var = cp ? cp->name : fs->vars.empty() ? "$_" : fs->vars[0];
        // `for @a`: the interpreter installs a site for it from its array path
        // only (see synthArrayLoop)
        const bool overArray = fs->list && fs->list->kind == NK::VarExpr &&
                               plainArray(static_cast<VarExpr*>(fs->list.get())->name);
        if (!loop->label.empty() || fs->asExpr || fs->modifier || fs->destructure ||
            fs->rwVars || (!fs->params.empty() && (!cp || overArray)) || fs->vars.size() > 1)
            sc.fail("a loop shape the JIT does not take");
        // (the counter of `-> int $i` is a native cell: runIfReady's fullNative)
        else if (overArray && var != "$_" && !plainScalar(var) && !plainArray(var))
            sc.fail("loop variable " + var);
        else if (overArray) {
            const std::string arr = static_cast<VarExpr*>(fs->list.get())->name;
            // The loop variable is a read-only binding (`$_` an alias the body
            // may write through): a body that writes it is refused, and so is
            // one that writes the array's own name — the walk is by index
            // over storage a rebinding would swap out.
            Scan pre;
            pre.scopes.push_back({});
            pre.boundVar = var;
            pre.block(fs->body.get(), true);
            const bool mentionsArr = pre.arrays.count(arr) ||
                std::find(pre.slots.begin(), pre.slots.end(), arr) != pre.slots.end();
            if (!pre.err.empty())
                sc.fail(pre.err);
            else if (pre.written.count(var))
                sc.fail("an assignment to the loop variable, which a `for` binds read-only");
            // The body may not name the array at all. A write through it is
            // where the two disagree: the interpreter aliases `$_` to the
            // element and stores it back after the body, over anything the
            // body stored there itself; a kernel reads the element once. And a
            // push or a splice is a change of the walk itself.
            else if (mentionsArr)
                sc.fail("a body that uses the array the loop walks");
            else {
                LoopStmt* lp = synthArrayLoop(fs, var, arr);
                sc.countedVar = kArrayForIdx;
                sc.boundVar = var;
                sc.declRefused = true;
                sc.expr(lp->cond.get());
                sc.headerExpr(lp->incr.get());
                sc.declRefused = false;
                sc.block(lp->body.get(), true);
                if (sc.err.empty()) { s->emit = lp; s->countedFor = true; }
            }
        }
        else if (var != "$_" && !plainScalar(var))
            sc.fail("loop variable " + var);
        else {
            LoopStmt* lp = synthCountedLoop(fs, var);
            sc.countedVar = var;
            // The BODY is walked first, before the synthetic header marks the
            // loop variable written, so that `written` can answer one question
            // the other loop shapes never have to: a `for` variable is a
            // READ-ONLY binding (`for 1..3 -> $i { $i = 9 }` is an error), and
            // the kernel would assign it like any other slot. A body that
            // writes it is refused rather than quietly given a mutable one.
            sc.block(lp->body.get(), true);
            if (sc.err.empty() && sc.written.count(var))
                sc.fail("an assignment to the loop variable, which a `for` binds read-only");
            sc.declRefused = true;
            sc.expr(lp->cond.get());
            sc.headerExpr(lp->incr.get());
            sc.declRefused = false;
            if (sc.err.empty()) { s->emit = lp; s->countedFor = true; }
        }
    } else {
        sc.fail("not a while/loop");
    }
    if (!sc.err.empty()) {
        s->why = sc.err;
        s->state.store(StIneligible, std::memory_order_release);
        note("loop at line " + std::to_string(loop->line) + " not eligible: " + sc.err);
        return;
    }
    s->slots = sc.slots;
    if (s->countedFor && !sc.countedVar.empty())
        for (size_t k = 0; k < sc.slots.size(); k++)
            if (sc.slots[k] == sc.countedVar) { s->counterSlot = (int)k; break; }
    s->opKeys.assign(sc.opKeys.begin(), sc.opKeys.end());
    s->callNames.assign(sc.callNames.begin(), sc.callNames.end());
    s->arrays = sc.arrays;
    s->slotWritten.clear();
    for (const std::string& n : sc.slots) s->slotWritten.push_back(sc.written.count(n) != 0);
    s->callKeys.clear();
    for (const std::string& nm : s->callNames) s->callKeys.push_back("&" + nm);
    s->slotIndexed.clear();
    for (const std::string& n : sc.slots)
        s->slotIndexed.push_back(sc.arrays.count(n) && (n[0] == '@' || n[0] == '%') ? n[0] : 0);
    s->state.store(StEligible, std::memory_order_release);
    g_eligible.fetch_add(1, std::memory_order_relaxed);
    note("loop at line " + std::to_string(loop->line) + " is eligible, " +
         std::to_string(s->slots.size()) + " slot(s)");
}

void startCompile(Site* s) {
    if (s->requested.exchange(true, std::memory_order_acq_rel)) return;
    s->state.store(StCompiling, std::memory_order_release);
    // Microseconds, so it happens right here: no thread, no subprocess, no
    // file. That is also why the threshold is as low as 100.
    std::string why;
    // The subs this loop calls that can be compiled in place, resolved in
    // the scope the loop is running in (this is the interpreter's thread)
    s->inlined.clear();
    if (Env* env = Interpreter::tctx().cur.get())
        for (const std::string& nm : s->callNames)
            if (Value* f = env->find("&" + nm))
                if (f->t == VT::Code && f->code() && cnp::inlineBody(*f->code(), env))
                    s->inlined[nm] = f->code();
    s->inlinedKeys.clear();
    for (auto& kv : s->inlined) s->inlinedKeys.emplace_back("&" + kv.first, kv.second);
    cnp::Kernel* k = cnp::compile(s->emit, s->slots, why, &s->inlined);
    if (!k) {
        s->why = why;
        s->state.store(StFailed, std::memory_order_release);
        g_failed.fetch_add(1, std::memory_order_relaxed);
        note("loop at line " + std::to_string(s->loop->line) + " did not lower: " + why);
        return;
    }
    s->cnpKernel.store(k, std::memory_order_release);
    s->state.store(StReady, std::memory_order_release);
    g_compiled.fetch_add(1, std::memory_order_relaxed);
    note("loop at line " + std::to_string(s->loop->line) + " lowered to " +
         std::to_string(cnp::opCount(k)) + " ops, " + std::to_string(cnp::regCount(k)) +
         " registers, " + std::to_string(cnp::codeBytes(k)) + " bytes");
}

}  // namespace

// (see nestedForLoopImpl)
LoopStmt* nestedForLoop(ForStmt* fs) { return nestedForLoopImpl(fs); }
Expr* guardedFrom(ForStmt* fs) {
    if (!fs || fs->hyper || fs->modifier || !fs->params.empty() || !fs->list || fs->list->kind != NK::Range) return nullptr;
    auto* r = static_cast<RangeExpr*>(fs->list.get());
    if (r->exFrom || !r->from || r->from->kind == NK::IntLit || !repeatable(r->from.get()) || !repeatable(r->to.get()))
        return nullptr;
    return r->from.get();
}
const std::vector<std::string>* walkNames(Stmt* s) {
    const WalkFacts* w = walkFactsOf(s);
    return w ? &w->names : nullptr;
}

// ---- the public surface ----------------------------------------------------

// `--cnp[=SPEC]`: a comma-separated list of words. The threshold is 100
// because a kernel costs microseconds to produce, so waiting longer to decide
// would throw away most of what there is to win.
std::string parseSpec(const std::string& spec, Options& out) {
    out.on = true;
    if (spec.empty()) return "";
    size_t i = 0;
    while (i <= spec.size()) {
        size_t j = spec.find(',', i);
        std::string w = spec.substr(i, j == std::string::npos ? std::string::npos : j - i);
        if (!w.empty()) {
            if (w == "off") out.on = false;
            else if (w == "on") out.on = true;
            else if (w == "verbose") out.verbose = true;
            else if (w == "stats") out.stats = true;
            else if (w.rfind("threshold=", 0) == 0) {
                std::string n = w.substr(10);
                if (n.empty() || n.find_first_not_of("0123456789") != std::string::npos)
                    return "--cnp: threshold= wants a number, got '" + n + "'";
                out.threshold = (unsigned)std::strtoul(n.c_str(), nullptr, 10);
            } else {
                return "--cnp: unknown spec word '" + w + "' (known: off, on, verbose, "
                       "stats, threshold=N)";
            }
        }
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return "";
}

void configure(const Options& o) {
    g_opt = o;
    if (!o.on || g_race) { g_on = false; return; }   // (the race detector has no hooks in compiled loops)
    // Nothing to look for on the machine: the stencils were compiled into
    // this binary. The only question is whether this build has any.
    if (!cnp::available()) {
        std::cerr << "--cnp: " << cnp::unavailableReason() << " — running interpreted\n";
        g_on = false;
        return;
    }
    g_on = true;
    note(std::string("on — copy-and-patch for ") + cnp::arch() + ", threshold " +
         std::to_string(g_opt.threshold));
}

// Refused, or its build failed. Neither state is ever left, so a settled site
// is one the interpreter can stop asking about (Jit.h, siteFor and tick).
static bool settled(const Site* s) {
    int st = s->state.load(std::memory_order_acquire);
    return st == StIneligible || st == StFailed;
}

Site* siteFor(Stmt* loop) {
    if (loop->kind != NK::WhileStmt && loop->kind != NK::LoopStmt &&
        loop->kind != NK::ForStmt) return nullptr;
    if (Site* s = (Site*)loop->jitSite.get()) return settled(s) ? nullptr : s;
    // Two threads can meet the same loop node at once under RAKUPP_PARALLEL.
    // `publish` is a compare-exchange, so exactly one Site is ever installed and
    // the loser frees the one it built rather than leaking it — the same shape
    // every other PublishedOnce slot in this tree uses.
    Site* mine = new Site();
    mine->loop = loop;
    mine->emit = loop;                // replaced by the synthetic loop for a `for`
    Site* won = (Site*)loop->jitSite.publish(mine);
    if (won != mine) { delete mine; return won; }
    std::lock_guard<std::mutex> lk(g_mu);
    siteList().push_back(mine);       // never freed after this, by design
    return mine;
}

void pushLoop(Site* s) { if (s) t_stack.push_back(s); }
void popLoop(Site* s) {
    if (!s) return;
    for (size_t i = t_stack.size(); i-- > 0;)
        if (t_stack[i] == s) { t_stack.erase(t_stack.begin() + i); return; }
}

// Whether `inner` is written inside `outer`'s body — reached through
// statements only. A loop in a routine the outer loop CALLS is not: an outer
// kernel runs that call through the interpreter and subsumes nothing in it.
static bool stmtContains(const Stmt* st, const Stmt* inner);
static bool blockContains(const Block* b, const Stmt* inner) {
    if (!b) return false;
    for (auto& x : b->stmts) if (stmtContains(x.get(), inner)) return true;
    return false;
}
static bool stmtContains(const Stmt* st, const Stmt* inner) {
    if (!st) return false;
    if (st == inner) return true;
    switch (st->kind) {
        case NK::Block: return blockContains(static_cast<const Block*>(st), inner);
        case NK::IfStmt: { auto* i = static_cast<const IfStmt*>(st);
            for (auto& br : i->branches) if (blockContains(br.second.get(), inner)) return true;
            return blockContains(i->elseBlock.get(), inner); }
        case NK::WhileStmt: return blockContains(static_cast<const WhileStmt*>(st)->body.get(), inner);
        case NK::RepeatStmt: return blockContains(static_cast<const RepeatStmt*>(st)->body.get(), inner);
        case NK::ForStmt: return blockContains(static_cast<const ForStmt*>(st)->body.get(), inner);
        case NK::LoopStmt: return blockContains(static_cast<const LoopStmt*>(st)->body.get(), inner);
        case NK::GivenStmt: { auto* g = static_cast<const GivenStmt*>(st);
            return blockContains(g->body.get(), inner) || blockContains(g->elseBody.get(), inner); }
        case NK::WhenStmt: return blockContains(static_cast<const WhenStmt*>(st)->body.get(), inner);
        default: return false;
    }
}

bool tick(Site* s) {
    if (!s) return false;
    int st = s->state.load(std::memory_order_acquire);
    if (st == StIneligible || st == StFailed) return false;
    if (st == StCompiling || st == StReady) return true;
    unsigned n = s->count.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= g_opt.threshold) return true;
    // Hot. Pick the OUTERMOST eligible candidate on this thread's loop stack —
    // in a nest the inner loop is what trips and the outer one is what is worth
    // compiling, because an outer kernel subsumes every loop inside it. An
    // outer loop that is NOT eligible is skipped, and the search falls through
    // to the loop that actually tripped.
    //
    // …and so is one the tripping loop is not written inside. Since kernels
    // may call routines (TYPES-PLAN N5), a loop whose body only CALLS the sub
    // holding the hot loop is eligible too, and it took the trip: its kernel
    // ran the call through the interpreter, so the hot loop lost the kernel
    // it had (examples/roman.raku: 31 kernel entries down to 1, once `for @a`
    // got a site of its own).
    Site* target = nullptr;
    for (Site* c : t_stack) {
        if (c != s && !stmtContains(c->loop, s->loop)) continue;
        int cs = c->state.load(std::memory_order_acquire);
        if (cs == StNew) { examine(c); cs = c->state.load(std::memory_order_acquire); }
        if (cs == StEligible) { target = c; break; }
        // An enclosing loop already has a kernel, which contains THIS loop.
        // A kernel costs microseconds, though, and the enclosing one is
        // entered only on its loop's NEXT iteration — never, for a loop that
        // runs once around a hot inner one (`for 1..1 { while … }` stayed
        // interpreted). So the loop that tripped gets a kernel of its own as
        // well.
        if (cs == StCompiling || cs == StReady) {
            if (c == s) return true;
            break;
        }
    }
    if (!target) {
        if (s->state.load(std::memory_order_acquire) == StNew) examine(s);
        if (s->state.load(std::memory_order_acquire) != StEligible) return !settled(s);
        target = s;
    }
    startCompile(target);
    return !settled(s);
}

// A pad layout's index for a slot's name, remembered per thread. Both halves
// of the key live as long as the program and never change — a layout is
// complete before any frame of its body runs (a pad never grows), and a
// site's slot names are fixed once it is examined — so a remembered answer
// is the answer, and an entry finds a pad slot without hashing its name
// (WINDFALL-PLAN W4-4). A collision only costs the lookup it would have made.
struct PadIndexMemo { const PadLayout* layout; const std::string* name; int idx; };
static thread_local PadIndexMemo t_padIndexMemo[64];

static int padIndexOf(PadIndexMemo* memo, const PadLayout* L, const std::string& n) {
    PadIndexMemo& m = memo[(((uintptr_t)L >> 4) ^ ((uintptr_t)&n >> 3)) & 63];
    if (m.layout == L && m.name == &n) return m.idx;
    auto it = L->byName.find(n);
    m = {L, &n, it == L->byName.end() ? -1 : it->second};
    return m.idx;
}

// A kernel that cannot be entered HERE is retired, not retried. Without this the
// bind ran again on every iteration — the lookups, the guards and (under
// --cnp=verbose) a line of output per iteration — which is slower than simply
// interpreting the loop, and was measured as exactly that.
bool refuse(Site* s, const std::string& why) {
    s->why = why;
    s->state.store(StIneligible, std::memory_order_release);
    note(why + " — staying interpreted");
    return false;
}

// Bind the kernel's slots against the live frame and run it.
//
// Every slot is looked up ONCE here, and the pointer has to stay good for the
// whole loop. Two things make that true: the whitelist admits no calls, so
// nothing inside the kernel can insert into a scope the kernel did not create
// (an insert is the only thing that moves a map entry, and a pad never grows at
// all); and each slot is refused below unless its container is a plain one.
// Is a kernel published for this site? The counted-`for` entry has to know
// before it builds the frame the kernel wants, because building that frame
// costs an allocation and the answer is "no" on every iteration but one.
bool isReady(Site* s) {
    return s && s->state.load(std::memory_order_acquire) == StReady;
}

bool runIfReady(Site* s, Interpreter& I, Env* env) {
    if (!s) return false;
    if (s->state.load(std::memory_order_acquire) != StReady) return false;
    cnp::Kernel* ck = s->cnpKernel.load(std::memory_order_acquire);
    if (!ck) return false;
    // A kernel HOISTS its slots: it unboxes them into registers
    // at entry and writes them back at exit, which is where its speed comes
    // from. That is unobservable only while nothing else can touch those
    // containers. Nothing on THIS thread can — the whitelist admits no calls —
    // and `liveWorkers_ == 0` is what says nothing on any other thread can
    // either.
    //
    // Found by the corpus gate, not by reasoning: `my $stop = False; start {
    // until $stop {…} }; $stop = True` hung, because the kernel read `$stop`
    // once and the write it was waiting for landed in the container.
    //
    // The test comes BEFORE the slot binding on purpose: a refusal has to cost
    // one relaxed load, because the interpreter asks again on every iteration.
    // The site is not retired — a program that joins its workers gets its
    // kernel back at the next entry.
    // Both counters, because that pair is what the rest of the engine means by
    // "is there concurrent work": a cued job is not a live worker yet, but it
    // becomes one without this thread doing anything.
    //
    // PARALLEL-SCALING-PLAN P5: while another thread is live, the kernel may
    // still hoist variables that no other thread can reach (cellPrivate), as
    // the loop kernels do, provided it indexes no array (another thread may
    // hold the same one) and calls nothing. A kernel that calls is held to
    // the per-variable rule even with no other thread live: the callee may
    // start one after this gate, and that thread may reach what it shares.
    const bool threads = I.liveWorkers_.load(std::memory_order_acquire) > 0 ||
                         I.cuedLoads_.load(std::memory_order_acquire) > 0;
    if (threads) {
        const char* why = s->threadsRefused.load(std::memory_order_relaxed) ? "its variables are shared"
                        : !s->arrays.empty() ? "it indexes an array"
                        : !s->callNames.empty() || cnp::makesCalls(ck) ? "it makes a call" : nullptr;
        if (why) {
            if (!s->notedThreads.exchange(true, std::memory_order_relaxed))
                note("loop at line " + std::to_string(s->loop->line) +
                     " not entered while another thread is live — " + why);
            return false;
        }
    }
    else if (s->threadsRefused.load(std::memory_order_relaxed))
        s->threadsRefused.store(false, std::memory_order_relaxed);
    const bool mustBePrivate = threads || !s->callNames.empty() || cnp::makesCalls(ck);

    // A user-declared `infix:<+>` SHADOWS the built-in for the operand shapes it
    // has candidates for, and a kernel emits the built-in: `--exe` learned to
    // consult the user's routine (rtUserInfix), but a kernel cannot: it emits
    // the operator in line, so there is nowhere to put the call. The loop stays interpreted instead, which
    // is the answer the program would have given anyway.
    //
    // Looked up the way the interpreter does, from the live frame, so the two
    // cannot disagree about which declarations are in scope. Once per site: a
    // refusal retires it, so the only repeat is the clean case.
    if (!s->opKeys.empty() && !s->opsChecked.load(std::memory_order_acquire)) {
        for (const std::string& key : s->opKeys)
            for (Env* e = env; e; e = e->parent.get())
                if (e->find(key))
                    return refuse(s, "the program declares " + key.substr(1) +
                                     ", which shadows an operator this loop uses");
        s->opsChecked.store(true, std::memory_order_release);
    }
    // A routine the kernel calls must take its arguments as VALUES: the kernel
    // passes each one in a scratch variable, so an `is rw` / `is raw`
    // parameter would write into that instead of the caller's variable.
    // Checked every entry (a name can be rebound), candidates of a multi too.
    // A sub compiled in place must still be the sub this name finds: a
    // rebinding (`&f = …`, or another loop entering from a scope where `f` is
    // someone else's) keeps the loop interpreted.
    for (auto& kv : s->inlinedKeys) {
        const Value* f = env ? env->find(kv.first) : nullptr;
        if (!f || f->t != VT::Code || f->code() != kv.second)
            return refuse(s, "the loop compiled " + kv.first.substr(1) + " in place, and the name now finds another routine");
    }
    for (size_t c = 0; c < s->callNames.size(); c++) {
        const std::string& nm = s->callNames[c];
        const Value* f = env ? env->find(s->callKeys[c]) : nullptr;   // (find walks the whole chain)
        if (!f || f->t != VT::Code || !f->code()) continue;   // a builtin, or not a routine
        auto rwParams = [](const Value& v) {
            if (v.t != VT::Code || !v.code() || !v.code()->ci().params) return false;
            for (auto& p : *v.code()->ci().params) if (p.isRw || p.isRaw) return true;
            return false;
        };
        bool bad = rwParams(*f);
        if (f->code()->ci().isMultiDispatcher)
            for (auto& c : f->code()->cold().candidates) bad = bad || rwParams(c);
        if (bad) return refuse(s, "the loop calls " + nm + ", which binds an argument `is rw` or `is raw`");
    }

    // (a loop has a handful of slots: they are bound into a buffer on the
    // stack, and only a long list takes one on the heap)
    const size_t nslots = s->slots.size();
    Value* slotBuf[16];
    std::vector<Value*> slotHeap;
    Value** slots = slotBuf;
    if (nslots > 16) { slotHeap.resize(nslots); slots = slotHeap.data(); }
    PadIndexMemo* padMemo = nslots ? t_padIndexMemo : nullptr;
    for (size_t k = 0; k < nslots; k++) {
        const std::string& n = s->slots[k];
        Value* cell = nullptr;
        Env* owner = nullptr;
        // (Env::find's walk, map first, then the pad by remembered index)
        for (Env* e = env; e; e = e->parent.get()) {
            if (!e->vars.empty()) {
                auto it = e->vars.find(n);
                if (it != e->vars.end()) { cell = it->second.deref(); owner = e; break; }
            }
            if (e->layout)
                if (Value* p = e->padSlotIfLive(padIndexOf(padMemo, e->layout, n))) { cell = p->deref(); owner = e; break; }
        }
        if (!cell) return refuse(s, "slot " + n + " is not in scope at kernel entry");
        // A `for` kernel's loop variable and bound are in the frame the
        // interpreter made for this entry and gave to nobody else, so no scope
        // holds them — unless the program reads callers' frames, where the
        // loop variable would be looked for. `$_` over an array stays refused:
        // it is the element, and a method may write through it.
        const bool kernelsOwn = s->countedFor && owner == env && I.privateSlots_ != 0 &&
                                !I.privateSlotsOff_.load(std::memory_order_relaxed) &&
                                !(n == "$_" && s->counterSlot >= 0 && s->slots[(size_t)s->counterSlot] == kArrayForIdx);
        if (mustBePrivate && !kernelsOwn) {
            std::string why;
            if (!I.cellPrivate(owner, cell, &why)) {
                if (!threads)   // a static verdict, or an escape that stays: for good
                    return refuse(s, "the loop calls out and " + n + " may be shared (" + why + ")");
                s->threadsRefused.store(true, std::memory_order_relaxed);
                if (!s->notedThreads.exchange(true, std::memory_order_relaxed))
                    note("loop at line " + std::to_string(s->loop->line) +
                         " not entered while another thread is live — " + n + " may be shared (" + why + ")");
                return false;
            }
        }
        // An array the kernel indexes must be a plain one: typed, native,
        // shaped, lazy or `is default` arrays store differently, and a List is
        // immutable. Anything else keeps the loop interpreted. A full-width
        // `int`/`num` array is the exception (PACKED-ARRAY-PLAN
        // batch 3): its element stores are the plain ones but for Nil, which
        // rk_cnp_idxset resets to the array's zero as the interpreter does,
        // and a packed one is read and written as words.
        const std::string& aty = cell->ofType();
        const bool fullNativeArr = aty == "int" || aty == "int64" || aty == "num" || aty == "num64";
        if (s->slotIndexed[k] == '@' &&
            (cell->t != VT::Array || cell->isList || (!aty.empty() && !fullNativeArr) || cell->shape() ||
             cell->ext() || !cell->hashKind.empty() || cell->elemDefault()))
            return refuse(s, "array " + n + " is not a plain Array (typed, native, shaped, lazy or a List)");
        // …and a hash a plain Hash: not a Set/Bag/Map, typed, object-keyed or `is default`
        if (s->slotIndexed[k] == '%' &&
            (cell->t != VT::Hash || !cell->hash() || !cell->hashKind.empty() || cell->objKeyed ||
             !cell->ofType().empty() || cell->elemDefault()))
            return refuse(s, "hash " + n + " is not a plain Hash (a Set/Bag/Map, typed or object-keyed)");
        // Only a slot the kernel STORES to has to be a plain container. Every
        // guard below describes what a store must honour — a native width to
        // wrap at, a readonly binding to refuse, a coercion or default to
        // apply, an `is rw` caller slot to write through — and the kernel
        // assigns the container directly, so it would honour none of them. A
        // slot the kernel only reads is unaffected by all of it.
        if (!s->slotWritten[k]) { slots[k] = cell; continue; }
        // A counted `for`'s loop variable is the one slot the kernel DRIVES
        // rather than merely assigns, and `readonly` on it describes the
        // interpreter's own binding, not behaviour a store would skip: the
        // interpreter rebinds that variable from its counter on every
        // iteration, and the synthetic `$i++` is the kernel doing the same
        // thing by another mechanism. So the readonly bit is not an objection
        // here — it is the binding working as intended.
        //
        // It became one when the interpreter started enforcing the binding
        // (773537d): every counted-`for` kernel was built and then thrown away
        // at entry, so the whole feature that had landed two commits earlier
        // was dead and only the gate's tier-up count said so.
        //
        // The exemption is exactly one bit wide. A native width still refuses,
        // because a `my int8` counter would have to wrap and the kernel would
        // not; the container-trait checks below still run; and a BODY that
        // writes the loop variable was refused during the eligibility walk,
        // before the synthetic header marked it written, so nothing that this
        // skips can reach a body assignment.
        const bool ownCounter = (int)k == s->counterSlot;
        // A full-width `int` or `num` is a register of that kind: its lowering
        // wraps native operations and checks every store as the interpreter
        // does, and the write-back keeps the tags. A sized native (`int8`,
        // `num32`, `uint`) would have to wrap at another width.
        const bool fullNative = cell->natBits() == 64 &&
            ((cell->natFloat) || (!cell->natFloat && cell->natSigned));
        if ((cell->natBits() != 0 && !fullNative) || (cell->natFloat && !fullNative) ||
            (cell->readonly && !ownCounter))
            return refuse(s, "slot " + n + " is a native or readonly container the kernel would write");
        if (owner->ex) {
            const EnvExtras& x = *owner->ex;
            // (the loop kernels' list, writableCell in IntKernel.cpp: a `where`
            // or a smiley is a check every store makes, which a write-back
            // does not — `my $w where * < 5` counted on to 20)
            if (x.varDefault.count(n) || x.varCoerce.count(n) || x.varDynamic.count(n) ||
                x.varSmiley.count(n) || x.varWhere.count(n) || x.varConstant.count(n) ||
                x.varValueBound.count(n) || x.rwCelled.count(n) ||
                x.rwLinks.count(n) || x.rwDirect.count(n) || x.rwRoots.count(n) ||
                x.rwSynced.count(n) || x.rwDead.count(n))
                return refuse(s, "slot " + n + " has container traits the kernel would have to honour");
        }
        slots[k] = cell;
    }
    g_entered.fetch_add(1, std::memory_order_relaxed);
    // A kernel does not advance the interpreter's statement line, so a fault
    // raised inside one would be reported at whatever line ran LAST before it.
    // Pointing it at the loop is cheap (once per entry) and true.
    I.restoreTestLine(s->loop->line);
    // A kernel that will not bind HERE is retired rather than retried — `run`
    // answers false for exactly one thing the guards above cannot see, two
    // names sharing a single container.
    std::string why;
    if (!cnp::run(ck, I, nslots ? slots : nullptr, s->slotWritten, why))
        return refuse(s, why);
    return true;
}

}  // namespace jit

// A bundled binary has no option surface of its own — every argument after the
// executable belongs to the embedded program, which is the whole contract of
// `--bundle`. So the backend is decided when the bundle is BUILT (`rakupp
// --bundle --cnp prog.raku`) and baked into the stub, and one run can still be
// steered with RAKUPP_CNP: `0` off, `1` on, anything else a `--cnp` spec.
//
// (`selfExe` is the stub's argument from when a kernel cache was keyed on the
// binary; nothing reads it now.)
void rakuppCnpBundled(bool on, const std::string& /*selfExe*/) {
    std::string spec;
    if (const char* e = std::getenv("RAKUPP_CNP")) {
        std::string v = e;
        if (v == "0" || v == "off") return;
        on = true;
        if (v != "1") spec = v;
    }
    if (!on) return;
    jit::Options o;
    std::string err = jit::parseSpec(spec, o);
    if (!err.empty()) { std::cerr << err << "\n"; return; }
    jit::configure(o);
}

namespace jit {

void report() {
    if (!g_opt.stats || !g_on) return;
    std::cerr << tag() << "examined " << g_examined.load() << ", eligible " << g_eligible.load()
              << ", compiled " << g_compiled.load()
              << ", failed " << g_failed.load() << ", kernels entered " << g_entered.load() << "\n";
}

}  // namespace jit
}  // namespace rakupp
