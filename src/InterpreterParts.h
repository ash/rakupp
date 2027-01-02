// InterpreterParts.h — what the Interpreter*.cpp files share
//
// What the parts of the interpreter share: every type, helper and variable
// that one Interpreter.cpp-family file defines and another one uses. The parts:
//   Interpreter.cpp            shared helpers, construction, the mainline run, the precompiled-module cache, --exe bundling
//   InterpreterModules.cpp     module loading, EVAL, the REPL's hooks, statements and declarations
//   InterpreterBinding.cpp     closures, signatures and parameter binding, multi dispatch, NativeCall
//   InterpreterCalls.cpp       calls, method invocation, lvalues and the assignment helpers
//   InterpreterRegex.cpp       regexes, substitution, grammars and hyperoperators
//   InterpreterOperators.cpp   operators, mixins, phasers, gather, reductions and subscripts
//   Pads.cpp                   the pad pass: slot layouts and the references annotated with them, which slots another thread may reach
//   InterpreterCore.cpp        the hot paths: every function the perf-guard kernels spend time in, kept together so they inline into each other and reach tctx() directly
#pragma once
#include "CNumeric.h"
#include "AsciiCtype.h"
#include "Interpreter.h"
#include "Jit.h"
#include "Digest.h"
#include "Runtime.h"           // consoleAnsi: does an escape sequence reach a terminal that obeys it
#include <functional>
#include <tuple>
#include <memory>
#include <cstring>
#include <limits>
#include "Platform.h"
#include <sys/stat.h>
#ifndef _WIN32
#include <pwd.h>              // getpwuid: $*USER's string face
#include <grp.h>              // getgrgid: $*GROUP's string face
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>      // _NSGetExecutablePath: the running binary's identity
#endif
#ifdef __APPLE__
#include <crt_externs.h>
static inline char** rakupp_environ() { return *_NSGetEnviron(); }
#elif defined(_WIN32)
static inline char** rakupp_environ() { return _environ; }
#else
extern char** environ;
static inline char** rakupp_environ() { return environ; }
#endif
#include "Regex.h"
#include "Profiler.h"
#include "Ffi.h"
#include "Lexer.h"
#include "Parser.h"
#include "Unicode.h"
#include "BuiltinsShared.h"
#include "RakuAstClasses.h"
#include "Coro.h"
#include <algorithm>
#include <climits>
#include <cctype>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <chrono>
#include <filesystem>
#include "AstSerial.h"
#include "JsonLite.h"
#include <thread>
#include <ctime>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include "Pod.h"
#include "DeclCheck.h"
#include <sstream>
#if !defined(_WIN32)
#include <dirent.h>   // Windows gets the FindFirstFile-based shim from Platform.h
#endif
#if defined(__OpenBSD__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
#include <signal.h>      // stack_t (used by pthread_stackseg_np's out-param)
#include <pthread_np.h>  // pthread_stackseg_np (OpenBSD) / pthread_attr_get_np (Free/Net/DragonFly)
#endif

// A branch that is almost never taken (a warning path in a hot operator).
// MSVC has no __builtin_expect, so there it is only the condition.
#ifndef RAKUPP_UNLIKELY   // (Interpreter.h defines it too)
#if defined(__GNUC__) || defined(__clang__)
#define RAKUPP_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define RAKUPP_UNLIKELY(x) (x)
#endif
#endif

namespace rakupp {

// A block scope's owner is done with it, however it leaves. When a routine made
// in the scope keeps it, the two may be a cycle nothing else will find, so what
// it holds is offered to the collector here; a scope nobody kept simply dies.
struct ScopeLetGo {
    const std::shared_ptr<Env>& scope;
    ~ScopeLetGo() { if (scope && scope.use_count() > 1) scope->cycleNoteKeptSlots(); }
};
std::vector<ClassInfo*> c3Linearize(ClassInfo* c, bool& ok);
static bool hasMultipleInheritance(ClassInfo* c);
bool seqIsLazy(const Value& v);   // lazy as Rakudo means it, not merely unpulled
bool isEndlessTailSource(const Value& src);   // slipped last, makes the list endless
bool pureSliceSubscript(const Expr* e);   // a slice subscript that is safe to evaluate again (InterpreterCalls.cpp)

// A `{ ... }` / `{ !!! }` body: the routine is a STUB. Was a lambda local to the
// class-declaration case and so was only ever asked about methods — `.yada` on a
// plain `sub f() { ... }` had no answer at all.
static inline bool stmtIsStub(const std::vector<StmtPtr>& body) {
    if (body.size() != 1 || body[0]->kind != NK::ExprStmt) return false;
    Expr* e = static_cast<ExprStmt*>(body[0].get())->e.get();
    if (!e || e->kind != NK::Call) return false;
    auto* c = static_cast<Call*>(e);
    return (c->name == "..." || c->name == "!!!") && c->args.empty() && !c->callee;
}
// --trace (bash -x): a plain global read on every statement — the same cost
// the profiler's hooks were measured at, nothing.
extern bool g_traceStmts;

// --stagestats: the module-load collector. Loads can nest (a module's own
// `use`) and can happen on a worker thread, so a mutex and a per-thread depth.
extern bool g_stageStats;
extern std::mutex g_stageMu;
extern std::vector<StageModuleLoad> g_stageLoads;
[[noreturn]] static void throwCodeNumeric(const Value& v); // `+&f`: code has no number
static void spCallsS(const Stmt* s, std::set<std::string>& out);   // the routine names a statement calls
[[noreturn]] void undeclaredRoutine(const std::string& name);
Value composeCode(const Value& fV, const Value& gV);

// Division by zero, and the two shapes it takes. Rakudo is not uniform here and
// Roast pins both: `10 div 0` and `10 % 0` SOFT-FAIL — they return a Failure,
// which throws only when something sinks or uses it (S03-operators/div.t's
// `fails-like`) — while `mod` and `%%` throw on the spot. Making them all throw
// looks tidier and breaks `fails-like`; making them all soft-fail loses the two
// that really do throw.
//
// Under 6.e, `mod` crosses to the soft-fail side: core.e redoes the div/mod
// candidates, and Rakudo 2026.08 answers a Failure for `1 mod 0` under the
// pragma while still throwing under 6.d. (That Rakudo also soft-fails `%%`
// under plain 6.d — roast's throws-like pins accept either shape, since a
// sunk Failure throws too — but `%%` is left eager here until that 6.d-side
// question is taken up on its own.) applyArith is a free function shared with
// compiled code, so the live revision is read through the same
// ctor-set-pointer pattern the NativeCall trampoline uses.
extern Interpreter* g_revInterp;
// g_objMethodStr (Value.h): a user class's own .gist/.raku for a nested object
bool objMethodStrHook(const Value& v, const char* method, std::string& out);
RAKUPP_CONSTINIT extern thread_local const Value* g_rxRoutine;

// A block used as a subscript dimension that is NOT a WhateverCode: `{0,1}`.
static inline bool isSliceBlock(const Value& k) {
    return k.t == VT::Code && k.code() && !k.code()->ci().isWhateverCode;
}
static inline bool isDefined(const Value& v) { return rtIsDefined(v); }
static inline bool isDefinite(const Value& v) { return rtIsDefinite(v); }
// A `state` name seeded ahead of its block's first run (see
// EnvExtras::statePreseeded): true once, the first time its initialiser runs.
static inline bool consumeStatePreseed(Env* stateEnv, const std::string& name) {
    return stateEnv && stateEnv->ex && stateEnv->ex->statePreseeded.erase(name) > 0;
}

// A parenthesised LIST LITERAL whose items sit at their own positions: no
// `|slip` shifts them, so item k is element k.
static inline bool plainListLiteral(const ListExpr* le) {
    if (!le || le->items.empty()) return false;
    for (auto& it : le->items)
        if (!it || (it->kind == NK::Unary && static_cast<const Unary*>(it.get())->op == "|")) return false;
    return true;
}
std::string hashSubKey(const Value& k, const Value* base = nullptr);
extern std::function<Value*(const std::string&)> g_lexInfixLookup;
// A `*` or a WhateverCode: an operand that curries the operator it meets.
inline bool whateverish(const Value& v) {
    return v.t == VT::Whatever || (v.t == VT::Code && v.code() && v.code()->ci().isWhateverCode);
}
// `* OP x` as a WhateverCode running the built-in `op`, unless a user operator
// named `name` — looked up where the curry is written, then where it runs —
// takes the call. The two differ for `* × 2`: named `×`, built-in `*`
// (uniOpWritten). InterpreterOperators.cpp.
void setCurryText(Value& v, const Expr* e);   // a WhateverCode just made from `e` learns its source text (CurryText.cpp)
bool isMetaInfix(std::string_view op);   // `X~~`, `Zmin`, `R-`, `»+»`, `X`, `Z` (InterpreterOperators.cpp)
Value whateverInfixCurry(const std::string& name, const std::string& op, const Value& l, const Value& r, bool overUserOp = false);

// `Any` has two spellings inside the interpreter: an untyped slot with nothing
// in it holds VT::Any (the default-constructed Value), while the TERM `Any`
// parses to VT::Type with s == "Any". They denote one object, and everything
// that looks at them already agrees — .WHAT, .defined, .gist, .raku, and
// whichOf(), which renders "Any|" for either. Only the identity operators
// disagreed, because both open by rejecting a tag mismatch, so the extremely
// ordinary `my $x; $x === Any` answered False while `my Int $y; $y === Int`
// (a typed slot, which stores the type object) answered True.
//
// Fixed here rather than by making every undefined slot store the type object:
// VT::Any IS the default-constructed Value, so it arrives from hundreds of
// places — a missing hash key, an empty return, an extension's rk_any(). The
// piecemeal approach was already tried and is visibly incomplete: the subscript
// miss at "the TYPE OBJECT (`Str` for `my Str @s`, `Any` untyped)" normalises
// its own result for exactly this reason, and `%h<nope> === Any` was still
// False. One rule where identity is decided beats a normalisation at every
// site that can produce an undefined value.
//
// NOT applied to =:=, which is container identity: `my $x; $x =:= Any` is
// False on Rakudo too, and a container is not the object it holds.
static bool syntacticNamedArg(const Expr* a, const Value& v);

static inline bool isAnyTypeObject(const Value& v) {
    return v.t == VT::Any || (v.t == VT::Type && v.s == "Any" && v.ofType().empty());
}

int ncScalarWidth(const std::string& t, bool& sign, bool& isFloat);
bool valueEqv(const Value& a, const Value& b);
// The private method `self!name` reaches from the package the call is written
// in (rakudo#2663), or null for the ordinary lookup (InterpreterCore.cpp)
Value* privateInCallerPackage(Interpreter& I, const Value& inv, std::string_view name);
// A type object of one of the program's own classes (`A`, not `Int`): the
// program's `multi infix:<op>` is asked about it before anything treats it as an
// undefined operand (rakudo#6860: `"A: " ~ A` with `multi infix:<~>(Str() $a, A $b)`)
inline bool userClassTypeObj(const Interpreter& I, const Value& v) {
    return v.t == VT::Type && I.classes_.count(std::string(v.s.c_str())) != 0;
}
bool isSetOpStr(const std::string& o);
bool reduceKeepsOperands(const std::string& op);   // [Z]/[X]/minmax/set-op reduce: operands stay whole
// `min`/`max` of three or more keeps the first of equal numbers, as `.min` and
// `.max` do (`[max] 0, 0e0, 0.0` is 0); of two it is the infix, whose own rule
// applyArith has
inline bool extremeTie(const std::string& op, const Value& a, const Value& b) {
    return (op == "min" || op == "max") && a.isNumeric() && b.isNumeric() && valueCmp(a, b) == 0;
}
void reduceArrayElems(const std::string& op, const Value& arr, ValueList& items);   // ONE Array operand's elements (InterpreterOperators.cpp)
std::vector<std::string> opPropsFromTraits(Interpreter& I, const std::string& name, const std::vector<std::string>& traits);   // an operator's `.prec`, as its traits set it (OperatorProps.cpp)
class Lexer;
class Parser;
void noteScopeOps(Interpreter& I, Lexer& lexer);
std::string opParseKey(const Value* v);   // how a declared operator parses, for a kept EVAL
bool opParsesAs(const Value* v, const std::string& key);
void seedScopeOps(Interpreter& I, Parser& parser, bool routines = true);   // what an EVAL's parser is told of the operators around it
std::vector<std::string> opPropsOfHash(const Value& h);   // …as `is prec(%p)` sets it
std::optional<Value> codePrecMethod(Interpreter& I, const Value& inv, const std::string& m, const ValueList& args);   // …and `.prec`, `.precedence`, `.associative`, `.thunky`, `.iffy`
const std::vector<std::string>* builtinExAttrOrder(const std::string& t);   // Rakudo's attribute order for a built-in exception (InterpreterOperators.cpp)
Value typedHyperResult(Interpreter& I, const Value& l, const Value& r, Value res);   // a hyper's answer: its operands' type and container (InterpreterOperators.cpp)
static bool boxedIteration(const Value& v);
void spDeclaredInRaw(const std::vector<StmtPtr>& body, std::vector<const VarExpr*>& out);
bool pureSubscriptBase(const Expr* b);

// What a user `infix:<OP>` threw when `OP=` tried it: true when it only
// DECLINED these operands (no candidate, or its signature did not bind), which
// is what lets `OP=` fall back to the built-in operator. Anything else is the
// operator's own error — a `die` in its body was swallowed with the rest, and
// `$x += 1` then quietly did the built-in's arithmetic.
inline bool infixDeclined(const RakuError& e) {
    return isMultiNoMatch(e) || (e.payload.t == VT::Object && e.payload.typeName().rfind("X::TypeCheck::Binding", 0) == 0);
}

// An array element lvalue() answered, kept FINDABLE while code that can grow
// the array runs: a push moves the storage, and a Value* taken before it then
// points into the freed block — `@a[0] += do { @a.push(…); 5 }` wrote there.
// The caller clears ExecContext::lastLvalueElemArr, asks lvalue(), take()s at
// once, and asks now() for the element when that code has run.
struct ElemHome {
    PRef<ValueList> arr; size_t idx = 0; mutable Value gone;
    void take(ExecContext& t, Value* lv) {
        ValueList* h = t.lastLvalueElemArr; t.lastLvalueElemArr = nullptr;
        const size_t i = (size_t)t.lastLvalueElemIdx;
        if (h && lv && i < h->size() && &(*h)[i] == lv) { arr = PRef<ValueList>::fromObject(h); idx = i; }
    }
    // `lv` itself when it never was an element; a container nothing holds when
    // the array no longer reaches that far (`@a[0] += do { @a = (); 5 }`
    // leaves @a empty, as on Rakudo)
    Value* now(Value* lv) const { return !arr ? lv : idx < arr->size() ? &(*arr)[idx] : &gone; }
};

bool valueEqv(const Value& a, const Value& b);

static inline Value defaultFor(char sigil) {
    if (sigil == '@') return Value::array();
    if (sigil == '%') return Value::makeHash();
    return Value::any();
}
// default value for a typed declaration: native lowercase types (num/int/str) have
// concrete defaults; a named type (`my Int $x`) defaults to that type object.
Value typedDefault(const std::string& type, char sigil);

// What a DECLARATION starts its variable at. Normally the declared type's empty
// container, but a PARAMETERIZED type is carried as the expression `Type[args]`
// too (VarExpr.declTypeExpr): its textual name is only source text, so
// `my BinaryHeap::MinHeap[{ $^a.tail <=> $^b.tail }] $h` — Graph's priority
// queues — named no registered class and every method on `$h` fell through to a
// built-in. Running the expression yields the real parameterized type object,
// which is what `$h.push` then dispatches on.
// A type NAME that is really a type CAPTURE bound in scope — `sub f(::T $x) {
// my T $y; … }`, `sub g(::T \t --> T)` — stands for the type the capture bound
// for THIS call, smiley and all (`f(Int:D)` binds Int:D). Not a name any type
// is declared under: a real type of that name wins.
// A type name the LEXICAL scope binds to a registered type under another
// registry name — an `import`ed `Bar` that means `Foo::Bar`, a `constant`
// naming a type — is that type, before the global registry's own `Bar`:
// Raku looks a name up lexically first (S11-modules/export.t).
static inline std::string lexicalTypeName(Interpreter& I, const std::string& n) {
    if (n.empty() || !Interpreter::tctx().cur) return n;
    Value* tv = Interpreter::tctx().cur->find(n);
    if (tv && tv->t == VT::Type && !tv->s.empty() && tv->s != n && I.classes_.count(tv->s))
        return tv->s.copyText();
    return n;
}
bool capturedType(Interpreter& I, Env* scope, const std::string& name, Value& out);
bool boundTypeFor(Interpreter& I, const std::string& n, Value& out);   // InterpreterCore.cpp

// ---- generic role bodies ---------------------------------------------------
// Every name a subtree MENTIONS — variables with their sigils, terms, routine
// names (bare and `&`), the words of a type spelled as text (`Array[T]`,
// `T:D`) — and every name it DECLARES. Deliberately generous: a name reported
// that is not really used only moves a role-body statement from "runs once"
// to "runs per parameterization".
namespace {
struct NameScan {
    std::set<std::string> refs, decls;
    bool dynamic = false;   // EVAL or a symbolic lookup: it may name anything
    void words(const std::string& s) {
        const size_t n = s.size();
        size_t i = 0;
        while (i < n) {
            const unsigned char ch = (unsigned char)s[i];
            if (ascii::isalpha(ch) || ch == '_' || ch >= 0x80) {
                size_t j = i;
                while (j < n) {
                    const unsigned char c = (unsigned char)s[j];
                    if (ascii::isalnum(c) || c == '_' || c == '-' || c == '\'' || c >= 0x80) { j++; continue; }
                    if (c == ':' && j + 2 < n && s[j + 1] == ':') { j += 2; continue; }
                    break;
                }
                refs.insert(s.substr(i, j - i));
                i = j;
            }
            else if ((ch == '$' || ch == '@' || ch == '%' || ch == '&') && i + 1 < n) {
                size_t j = i + 1;
                if (s[j] == '!' || s[j] == '.' || s[j] == '*' || s[j] == '?') j++;
                size_t k = j;
                while (k < n && (ascii::isalnum((unsigned char)s[k]) || s[k] == '_' || s[k] == '-' ||
                                 (unsigned char)s[k] >= 0x80)) k++;
                if (k > j) refs.insert(std::string(1, (char)ch) + s.substr(j, k - j));
                i = k > i + 1 ? k : i + 1;
            }
            else i++;
        }
    }
    void decl(const std::string& nm) {
        if (nm.empty()) return;
        decls.insert(nm);
        if (nm[0] == '\\' && nm.size() > 1) decls.insert(nm.substr(1));
    }
    void params(const std::vector<Param>& ps) {
        for (auto& p : ps) {
            words(p.type); words(p.coerceFrom);
            if (!p.captureName.empty()) decl(p.captureName);
            expr(p.whereExpr.get()); expr(p.litVal.get()); expr(p.defaultVal.get());
            for (auto& d : p.shapeDimExprs) expr(d.get());
            for (auto& t : p.userTraits) expr(t.second.get());
            if (p.subSig) params(*p.subSig);
            if (p.codeSig) params(*p.codeSig);
        }
    }
    void body(const std::vector<StmtPtr>& b) { for (auto& s : b) stmt(s.get()); }
    void expr(const Expr* e) {
        if (!e) return;
        switch (e->kind) {
        case NK::AllomorphLit: expr(static_cast<const AllomorphLit*>(e)->num.get()); break;
        case NK::RegexLit: words(static_cast<const RegexLit*>(e)->pattern); break;
        case NK::SubstLit: { auto* x = static_cast<const SubstLit*>(e); words(x->pattern); words(x->repl); break; }
        case NK::ChainExpr: for (auto& o : static_cast<const ChainExpr*>(e)->operands) expr(o.get()); break;
        case NK::InterpStr: for (auto& p : static_cast<const InterpStr*>(e)->parts) expr(p.get()); break;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            refs.insert(v->name);
            if (v->declare) decl(v->name);
            words(v->d().declType); words(v->d().declCoerce); words(v->d().declCoerceFrom);
            words(v->d().containerIs); words(v->d().containerOf);
            if (!v->d().declStubType.empty()) decl(v->d().declStubType);
            expr(v->d().declDefault.get()); expr(v->d().declShape.get()); expr(v->d().declTypeExpr.get());
            expr(v->d().declWhereExpr);
            break;
        }
        case NK::NameTerm: {
            auto* t = static_cast<const NameTerm*>(e);
            refs.insert(t->name); words(t->ofType);
            break;
        }
        case NK::ListExpr: for (auto& x : static_cast<const ListExpr*>(e)->items) expr(x.get()); break;
        case NK::ArrayLit: for (auto& x : static_cast<const ArrayLit*>(e)->items) expr(x.get()); break;
        case NK::HashLit: for (auto& x : static_cast<const HashLit*>(e)->items) expr(x.get()); break;
        case NK::SymbolicRef: {
            auto* x = static_cast<const SymbolicRef*>(e);
            dynamic = true;   // `::('$y')`: a name this scan cannot see
            words(x->pkg); expr(x->nameExpr.get());
            for (auto& sg : x->segs) expr(sg.get());
            break;
        }
        case NK::Assign: { auto* x = static_cast<const Assign*>(e); expr(x->target.get()); expr(x->value.get()); break; }
        case NK::Binary: { auto* x = static_cast<const Binary*>(e); expr(x->lhs.get()); expr(x->rhs.get()); break; }
        case NK::Unary: expr(static_cast<const Unary*>(e)->operand.get()); break;
        case NK::Call: {
            auto* x = static_cast<const Call*>(e);
            if (x->name == "EVAL" || x->name == "EVALFILE") dynamic = true;   // code compiled at run time
            if (!x->name.empty()) { refs.insert(x->name); refs.insert("&" + x->name); }
            expr(x->callee.get());
            for (auto& a : x->args) expr(a.get());
            break;
        }
        case NK::MethodCall: {
            auto* x = static_cast<const MethodCall*>(e);
            expr(x->inv.get()); expr(x->methodExpr.get()); words(x->methodQual);
            for (auto& a : x->args) expr(a.get());
            break;
        }
        case NK::Index: { auto* x = static_cast<const Index*>(e); expr(x->base.get()); expr(x->index.get()); break; }
        case NK::Ternary: {
            auto* x = static_cast<const Ternary*>(e);
            expr(x->cond.get()); expr(x->then.get()); expr(x->els.get());
            break;
        }
        case NK::Range: { auto* x = static_cast<const RangeExpr*>(e); expr(x->from.get()); expr(x->to.get()); break; }
        case NK::Pair: { auto* x = static_cast<const PairExpr*>(e); expr(x->keyExpr.get()); expr(x->value.get()); break; }
        case NK::NqpOp: for (auto& a : static_cast<const NqpOp*>(e)->args) expr(a.get()); break;
        case NK::BlockExpr: {
            auto* x = static_cast<const BlockExpr*>(e);
            params(x->params); body(x->body); words(x->retType);
            break;
        }
        default: break;
        }
    }
    void block(const Block* b) { if (b) body(b->stmts); }
    void stmt(const Stmt* s) {
        if (!s) return;
        switch (s->kind) {
        case NK::ExprStmt: expr(static_cast<const ExprStmt*>(s)->e.get()); break;
        case NK::VarDecl: {
            auto* x = static_cast<const VarDecl*>(s);
            for (auto& n : x->names) decl(n);
            expr(x->init.get());
            break;
        }
        case NK::SubDecl: {
            auto* x = static_cast<const SubDecl*>(s);
            if (!x->name.empty()) { decl(x->name); decl("&" + x->name); }
            expr(x->nameExpr.get());
            params(x->params);
            for (auto& ap : x->altParams) params(ap);
            body(x->body);
            words(x->retType);
            for (auto& t : x->traits) expr(t.arg.get());
            for (auto& a : x->immediateArgs) expr(a.get());
            expr(x->retLiteral.get()); expr(x->deprecatedWith.get());
            expr(x->nativeLibExpr.get()); expr(x->nativeSymExpr.get());
            break;
        }
        case NK::ClassDecl: {
            auto* x = static_cast<const ClassDecl*>(s);
            decl(x->name);
            expr(x->nameExpr.get());
            words(x->parent);
            for (auto& p : x->extraParents) words(p);
            for (auto& r : x->roles) words(r);
            for (auto& t : x->trustsNames) words(t);
            for (auto& ra : x->roleArgs) for (auto& a : ra.second) expr(a.get());
            for (auto& ut : x->userTraits) expr(ut.second.get());
            params(x->roleParams);
            for (auto& a : x->attrs) {
                words(a.type); words(a.containerIs); words(a.coerceFrom);
                expr(a.def.get()); expr(a.defaultTrait.get()); expr(a.whereExpr.get()); expr(a.shape.get());
                for (auto& ut : a.userTraits) expr(ut.second.get());
            }
            for (auto& m : x->methods) if (m) stmt(m.get());
            body(x->body);
            break;
        }
        case NK::Block: block(static_cast<const Block*>(s)); break;
        case NK::EnumDecl: {
            auto* x = static_cast<const EnumDecl*>(s);
            decl(x->name); expr(x->values.get()); words(x->ofType);
            break;
        }
        case NK::SubsetDecl: {
            auto* x = static_cast<const SubsetDecl*>(s);
            decl(x->name); words(x->baseType); words(x->coerceFrom); expr(x->where.get());
            break;
        }
        case NK::NamedRegexDecl: {
            auto* x = static_cast<const NamedRegexDecl*>(s);
            decl(x->name); words(x->pattern);
            break;
        }
        case NK::IfStmt: {
            auto* x = static_cast<const IfStmt*>(s);
            for (auto& br : x->branches) { expr(br.first.get()); block(br.second.get()); }
            for (auto& bp : x->branchParams) params(bp);
            params(x->elseParams);
            block(x->elseBlock.get());
            break;
        }
        case NK::WhileStmt: {
            auto* x = static_cast<const WhileStmt*>(s);
            expr(x->cond.get()); params(x->params); block(x->body.get());
            break;
        }
        case NK::ForStmt: {
            auto* x = static_cast<const ForStmt*>(s);
            expr(x->list.get()); params(x->params); block(x->body.get());
            break;
        }
        case NK::ReturnStmt: expr(static_cast<const ReturnStmt*>(s)->value.get()); break;
        case NK::UseStmt: {
            auto* x = static_cast<const UseStmt*>(s);
            expr(x->ifCond.get()); expr(x->fileExpr.get()); expr(x->argExpr.get());
            break;
        }
        case NK::GivenStmt: {
            auto* x = static_cast<const GivenStmt*>(s);
            expr(x->topic.get()); params(x->params); params(x->elseParams);
            block(x->body.get()); block(x->elseBody.get());
            break;
        }
        case NK::WhenStmt: {
            auto* x = static_cast<const WhenStmt*>(s);
            expr(x->cond.get()); block(x->body.get());
            break;
        }
        case NK::LoopStmt: {
            auto* x = static_cast<const LoopStmt*>(s);
            expr(x->init.get()); expr(x->cond.get()); expr(x->incr.get()); block(x->body.get());
            break;
        }
        case NK::RepeatStmt: {
            auto* x = static_cast<const RepeatStmt*>(s);
            expr(x->cond.get()); block(x->body.get());
            break;
        }
        default: break;
        }
    }
};

// Does a mentioned name fall in the tainted set? A qualified name is tainted
// by its first part: `G::A` is the package G's.
static inline bool taintedName(const std::set<std::string>& t, const std::string& r) {
    if (t.count(r)) return true;
    size_t c = r.find("::");
    return c != std::string::npos && c > 0 && t.count(r.substr(0, c)) > 0;
}
} // namespace

// What a NATIVE container refuses outright, before wrapNative truncates.
//
// Rakudo takes any Int it can unbox and truncates it to the container's width —
// `my int8 $x = 300` is 44 and `my uint8 $x = -1` is 255 — but a value too wide
// for a native int AT ALL is an error naming the bit count, and a Str is a type
// check failure however numeric its text. rakupp truncated both: `my int8 $x =
// 'foo'` stored 0 and `my int64 $x = 2**63` wrapped to the minimum
// (S02-types/int-uint.t; Int-Num-Rat sheet N-27).
//
// Nor is anything converted on the way in: a native int holds an Int (Bool
// and an Int-valued enum are Ints) and a native num holds a Num, so
// `my num $x = 1/2`, `my int $x = 7/2`, `my num $x = $some-int` and
// `my int $x = 1.5e0` all die at run time as they do in Rakudo — the literal
// spellings are refused at compile time already. rakupp stored 0.5 and 3.
//
// …except from ANOTHER native, which converts: `$an-int-native` into a num is
// its Num, a native num into an int truncates toward zero (saturating, NaN
// 0). A value carries a native's tags only when it is one — read from a
// native, or a native operation's result — since every boxed container drops
// them (dropNativeTags). Oracle-checked against Rakudo 2026.09.
static inline bool nativeRefusesKind(const Value& v, bool isFloat) {
    if (v.isNumeric() && (v.hashKind == "Duration" || v.hashKind == "Instant")) return true;
    switch (v.t) {
        case VT::Rat: case VT::Complex: return true;
        case VT::Num:                   return !isFloat && !(v.natBits() && v.natFloat);
        case VT::Int: case VT::Bool:    return isFloat && !(v.natBits() && !v.natFloat);
        // a Failure (`my num $r = 1e0 / $zero`) is no number either: it was
        // stored as its hash's size, 2, and the error it carried was lost
        case VT::Hash:                  return isFloat || v.hashKind != "Pointer";
        case VT::Str:                   return !v.isAllomorph();
        // …nor is a list, a Range, a Pair or a routine (`my int $n = (1, 2)` stored
        // its length), nor an object but of a class that is an Int or a Num
        case VT::Array: case VT::Range: case VT::Pair: case VT::Code: case VT::Regex: case VT::Match: return true;
        case VT::Object:                return !(v.obj() && v.obj()->hasBoxed && !nativeRefusesKind(v.obj()->boxed(), isFloat));
        default:                        return false;
    }
}

// The refusal, in Rakudo's words: the value cannot UNBOX to the native. Every
// number nativeRefusesKind turns away is a P6opaque (Interpreter::
// throwNativeUnbox words the other representations, for a parameter).
[[noreturn]] static inline void throwNativeKind(const Value& v, bool isFloat, bool sign) {
    throw RakuError{Value::typeObj("X::AdHoc"),
        std::string("This type cannot unbox to a native ") +
        (isFloat ? "number" : sign ? "integer" : "unsigned integer") + ": P6opaque, " + v.typeName()};
}
// An Int no machine word holds, into any native integer: the width is the
// value's bit length, as Rakudo counts it (2**70 is 71 bits wide).
[[noreturn]] static inline void throwNativeTooWide(const Value& v) {
    throw RakuError{Value::typeObj("X::AdHoc"),
        "Cannot unbox " + std::to_string(v.big()->bitLength()) +
        " bit wide bigint into native integer. Did you mix int and Int or literals?"};
}

// A value read from a native container carries its tags — operators and multi
// dispatch look at them — but a NON-native container that takes it must drop
// them, or it starts to wrap and refuse as a native would: `my $n = $an-int;
// $n = 1/2` stored 0 (and `$n /= 2` truncated) where Rakudo holds 0.5.
static inline void dropNativeTags(Value& v) { v.setNatBits(0); v.natSigned = v.natFloat = false; }


// A native container cannot hold a type object, Nil included: `my int $x = Nil`
// dies "Cannot unbox a type object (Nil) to int." rather than storing (Any).
// The declared type is on a DECLARING target; a sized native assigned later is
// known by its slot's natBits.
void nativeUndefCheck(const Value& rv, const Expr* target, const Value* slot);

// Truncate an integer value to a native type's bit width (wraparound), keeping the tag.
void wrapNative(Value& v, int bits, bool sign, bool isFloat = false);

// ---- placeholder ($^a) collection ----
void collectPHExpr(const Expr* e, std::set<std::string>& out);
static std::string privMixinKey(const std::string& name);
void collectPHStmt(const Stmt* s, std::set<std::string>& out);
bool ifCondValueUsed(const IfStmt* is);   // an if reads its condition's VALUE (IfStmt::condValueUsed)
bool isDimslipIndex(const Expr* e);   // `@a[|| …]`, a dimension slip
bool assignSpawns(const Assign* a);   // the initializer runs a `start` (cached per node)

void collectPHExpr(const Expr* e, std::set<std::string>& out);

// --- gather replay support -------------------------------------------------
// A lazy gather extends itself by RE-RUNNING its block with a larger take cap
// (there are no coroutines here). That only reproduces the earlier elements if
// the block is REPLAYABLE — a block that mutates state it did not declare
// resumes from the mutated variables instead, and the elements the re-run then
// skipped are lost without a word. Math::NumberTheory's accel-asc keeps its
// partition state in three variables of the enclosing sub and answered 64 of
// the 77 partitions of 12. So: find those variables, and restore them before
// every re-run.
//
// Over-collecting is safe (an extra variable is snapshotted and restored to the
// same value); under-collecting only returns to the old behaviour.
void gatherWritesExpr(const Expr* e, std::set<std::string>& writes,
                             std::set<std::string>& declared);
void gatherWritesStmt(const Stmt* s, std::set<std::string>& writes,
                             std::set<std::string>& declared);
void gatherWritesExpr(const Expr* e, std::set<std::string>& writes,
                             std::set<std::string>& declared);
void gatherWritesStmt(const Stmt* s, std::set<std::string>& writes,
                             std::set<std::string>& declared);

// One walk serves both hoisted phasers: `want` names the one being collected,
// INIT (run once before the mainline) or END (run once at program exit). Both
// leave their textual position behind, so both need the SAME whole-unit walk —
// statements and expressions alike, because a phaser can be buried under
// `say(gather(for … ))`. A node kind the walk does not model leaves its phaser
// uncollected, and an uncollected phaser keeps running where it is written:
// a gap degrades to the old behaviour, never to a phaser that vanishes.
void collectPhasersStmt(Stmt* s, const char* want, std::vector<Block*>& out, bool topLevel = false);
// The statement lists an END walk is currently inside, and the (list, END) edges
// it has found. An END is re-captured by the entry of EVERY block that lexically
// holds it, not just its own — Rakudo's compiler flattens the blocks between a
// phaser and its routine into one frame, so `sub f($n) { if $n == 1 { END say $n } }`
// called f(1), f(2) says 2 there even though the `if` body never ran a second
// time. Kept beside the walk rather than threaded through its forty call sites;
// thread-local because an EVAL on a worker registers its own unit. Only an END
// walk fills them, and registerEnds empties them.
extern thread_local std::vector<const std::vector<StmtPtr>*> g_endChain;
extern thread_local std::vector<Block*> g_endBlockChain;
extern thread_local std::vector<std::pair<const std::vector<StmtPtr>*, Block*>> g_endEdges;
void collectPhasersStmt(Stmt* s, const char* want, std::vector<Block*>& out, bool topLevel);

void failureDetonate(const Value& v); // (defined with the exception helpers below)
void tagTemporal(const std::string& op, const Value& l, const Value& r, Value& res); // Instant/Duration algebra
// A RakuError raised inside a regex/grammar block that must NOT leave the parse:
// the block's own compile error ("EVAL parse error" — a parser gap, kept quiet
// as before the Grand Review) and loop control the EVAL turned into
// X::ControlFlow (`{ last }` in a regex block — the enclosing loop cannot see it
// yet; ledger). A user's `die` is neither and propagates (Rakudo).
static inline bool regexBlockErrorStaysQuiet(const RakuError& e) {
    return e.message.rfind("EVAL parse error", 0) == 0 ||
           e.message.find(" without a supporting loop construct") != std::string::npos;
}
void collectPHStmt(const Stmt* s, std::set<std::string>& out);

// gather { … } for native codegen: same probe-and-double laziness as the
// interpreter's gather — run the block collecting takes up to a cap; if the cap
// is hit the result is lazy and extends by re-running with a doubled cap.
Value gatherSeqForNative(Interpreter& I, Value blockClosure);

// `'aa' .. 'bb'` — a MULTI-character string range, as an eager list.
//
// Rakudo does not climb by succ here at all: it delegates to the `...` sequence
// machinery, which cross-products the character positions, so ('ab'..'ba') is
// ("ab","aa","bb","ba") and not the 26-element succ chain we produce. That is a
// separate (large) piece of work; what this function owns is the part that is
// not about ORDER — when the range is EMPTY, and never running away.
//
//   * the emptiness guard is a plain whole-string compare of the RAW endpoints,
//     `min gt max`. It used to be length-first, so ("Y".."AB") yielded Y Z AA AB
//     (Rakudo: nothing) and, far worse, ('fig'..'banana') — 3 chars climbing
//     toward a 6-char endpoint it can never reach — ran to the 1,000,000 cap and
//     peaked at 952 MB of resident memory before answering.
//   * the length tests count CODEPOINTS, not bytes; on the byte count every
//     multi-byte character looked "longer" than its ASCII endpoint.
//   * strSucc leaves a non-magical string unchanged ('a!'.succ is 'a!'), which
//     made the loop re-push the same value until the cap. Rakudo genuinely hangs
//     on this input; we stop instead — a compiler that allocates a gigabyte, or
//     spins, is worse than one that gives up on a value succ cannot advance.
Value strRangeList(const std::string& min, const std::string& to, bool exFrom, bool exTo);

// `from .. to` for native codegen. Str endpoints follow the interpreter's NK::Range
// eval exactly — single-codepoint endpoints are a real Range VALUE, everything else
// the eager list above. The single-codepoint branch was missing here, so `'a'..'c'`
// A Range endpoint must be a single ordered value: a Range, a Complex or a Seq
// there is X::Range::InvalidArg, which names the offending type and carries it.
// (Rakudo's message is "<Type> objects are not valid endpoints for Ranges".)
// Does `$x..*` step by fractions? Only a FINITE Num or Rat start does: the
// elements are then x, x+1, x+2, … and not the integers around x. An Int start
// keeps the plain integer representation (the hot `1..*` path), and an infinite
// or NaN one has no fractional part to preserve.
static inline bool endlessFracStart(const Value& v) {
    return (v.t == VT::Num || v.t == VT::Rat) && std::isfinite(v.toNum());
}

// The integer field for a range's TOP endpoint. `Inf` saturates to the int64
// maximum on its own, which is the sentinel for "endless" — but `NaN.toInt()`
// is 0, so `1..NaN` came out as the empty `1..0` where Rakudo walks 1, 2, 3
// for ever (no comparison against NaN is ever true, so nothing stops it).
static inline long long rangeTopInt(const Value& v) {
    if (v.t == VT::Num && std::isnan(v.n)) return 9223372036854775807LL;
    return v.toInt();
}

Value strRangeList(const std::string& min, const std::string& to, bool exFrom, bool exTo);

// A MULTI-character string range is a Range VALUE: `.raku` is `"aa".."ad"`,
// `.min`/`.max`/`.minmax` are its endpoints and `~~` orders by string, while
// its ELEMENTS come from the successor walk above (g_strRangeElems, which
// Value::flatten calls). The integer fields hold the first codepoints only so
// code that reads them sees the right ordering of the two starts.
static inline Value strRangeVal(const Value& from, const Value& to, bool exFrom, bool exTo) {
    Value r = Value::range(u8FirstCp(from.s), u8FirstCp(to.s), exFrom, exTo);
    r.ofTypeM() = "Str";
    attachRangeEnds(r, Value::str(from.s), Value::str(to.s));
    return r;
}

// `"1"..9` — a STRING on the left and a number on the right. The right side is
// stringified rather than the left numified, so the elements are strings and
// the comparison is string order: `"a"..5` is empty because "a" comes after
// "5". Both endpoints are carried so `.min` is still the Str and `.raku` still
// shows the number on the right as a number.
static inline Value strLeftRange(const Value& from, const Value& to, bool exFrom, bool exTo) {
    std::string tos = to.toStr();
    if (u8CpLen(from.s) == 1 && u8CpLen(tos) == 1) {
        Value r = Value::range(u8FirstCp(from.s), u8FirstCp(tos), exFrom, exTo);
        r.ofTypeM() = "Str";
        attachRangeEnds(r, from, to);
        return r;
    }
    return strRangeList(from.s.copyText(), tos, exFrom, exTo);
}

static inline void checkRangeEndpoint(const Value& v) {
    const char* kind = nullptr;
    if (v.t == VT::Range) kind = "Range";
    else if (v.t == VT::Complex) kind = "Complex";
    else if (v.t == VT::Array && v.isList && v.s == "Seq") kind = "Seq";
    if (!kind) return;
    if (g_revInterp)
        g_revInterp->throwTypedV("X::Range::InvalidArg", {{"got", v}},
                                 std::string(kind) + " objects are not valid endpoints for Ranges");
    throw RakuError{Value::typeObj("X::Range::InvalidArg"),
                    std::string(kind) + " objects are not valid endpoints for Ranges"};
}

static inline Value hashToPairs(const Value& v) {
    Value out = Value::array(); out.isList = true;
    if (!v.hash()) return out;
    bool setty = v.hashKind == "Set" || v.hashKind == "SetHash";
    for (auto& kv : *v.hash()) {
        Value p = setty ? Value::pair(kv.first, Value::boolean(true)) : hashEntryPair(v, kv.first, kv.second);
        if (setty) quantPairKey(p, v, kv.first, kv.second);
        else if (!p.hasPairKey()) p.pairKeyRawM() = kv.second.elemKey();
        out.arr()->push_back(std::move(p));
    }
    return out;
}

// What a slurpy parameter is handed (InterpreterCalls.cpp): one argument's
// share of a `*@a`, and the single-argument rule of `+@a`.
void slurpySpread(const Value& x, ValueList& out);
bool slurpyLoneIterable(const Value& x);
void slurpyLoneElements(const Value& only, ValueList& out);
// (InterpreterCore.cpp) an argument that never ends makes the slurpy lazy from there
bool slurpyLazyTail(Interpreter& I, const ValueList& args, size_t from, Value& into);

bool isNativeScalarName(const std::string& t);
// A COPY's elements are values in fresh containers of its own, so the source's
// container state stays behind: an element bound to a VALUE (`@a[1] := 42`, which
// left it readonly) copies as a writable one, and an element bound to another
// container (a Proxy onto a shared cell, or any Proxy) copies as what it holds —
// `my %g = %h` after `%h<b> := $var` must not follow $var (S03-binding/hashes.t).
// One test of two bytes per element on the fresh, cache-hot buffer.
static inline void decontCopied(Value& e) {
    if (e.readonly | (e.t == VT::Hash) | e.unset_) {   // (…and a copied hole is a value: Any)
        if (e.t == VT::Hash && e.hash() && g_deproxy && e.hashKind == "Proxy") e = g_deproxy(e);
        e.readonly = e.immutableBind = e.unset_ = false;
    }
}
static inline void decontCopiedElems(ValueList& l) {
    for (auto& e : l) decontCopied(e);
}

Value coerceArray(const Value& v, bool nativeTarget = false, bool storeNil = false);
Value coerceArrayTake(Value& v, bool nativeTarget = false, bool storeNil = false);   // …taking a uniquely owned buffer
Value coerceArrayBare(const Value& v, bool nativeTarget = false, bool storeNil = false);   // …for a List: no element is itemized
Value coerceHash(const Value& v, bool store = false, bool objKeyed = false);
Value pairPlainValue(const Value& pair);           // …and its value there
std::string pairKeyText(const Value& pair);       // the Str a pair's key is in a plain hash (Interpreter.cpp)
bool enumMemberThrough(const std::string& name, Value& out);   // `E::Member` by what E is here (InterpreterCalls.cpp)
void mergeHash(Value& plain, const Value& from);   // `from`'s entries into a hash with Str keys (Interpreter.cpp)
extern Interpreter* g_cbInterp;

// the live interpreter's class registry, for free-function smartmatch on user
// type objects (applyArith has no Interpreter&); the newest instance wins
extern StrMap<std::shared_ptr<ClassInfo>>* g_matchClasses;
// …and the alias table beside it, for the identity operators (free functions)
extern const StrMap<std::string>* g_classAliases;
// subset check for free-function ~~ (`5 ~~ Five`): returns true and sets `out`
// when the RHS names a live subset; the newest interpreter instance wins
extern std::function<bool(std::string_view, const Value&, bool&)> g_subsetCheck;
// applyArith is a free function, but the Whatever-curry it builds has to resolve
// a shadowing `&infix:<op>` in the scope it is being written in — same shape as
// g_deproxy, and set from the same place.
extern std::function<Value*(const std::string&)> g_lexInfixLookup;

void rtSetAliasView(const StrMap<std::string>* a,
                    const StrMap<std::shared_ptr<ClassInfo>>* c); // defined near typeMatchesArg

// ---- a block's lexicals exist from the moment the block is ENTERED ---------
//
// hoistSubs (just below) puts a named sub in scope before the block's first
// statement runs, because a named sub is visible across its whole enclosing
// scope whatever its textual position. The CONTAINER it closes over has to be
// there just as early — Raku allocates a block's lexicals when the block is
// entered, not when the declaration statement executes — and a bare block did
// not do that. So
//
//     { say foo(); say foo(); my $a; sub foo { $a++ } }
//
// gave each call a freshly auto-vivified `$a` and answered 0 twice, where the
// IDENTICAL program at file scope answers 0, 1: the mainline has pre-declared
// its top-level `my`s all along (the loop beside the pad install in run()).
// Seven assertions of roast S02-names-vars/variables-and-packages.t are that
// difference, across three idioms — a plain `my $a`, one with an initialiser,
// and one filled by a BEGIN block.
//
// Only the names a hoisted sub MENTIONS are pre-declared, never every `my` in
// the block. hoistExprDecls says what a blanket hoist costs — it disturbs loop
// and gather per-iteration freshness — and the narrow rule needs no such
// argument to be made: the sub's own capture is the thing being repaired, so
// the sub's own free names are the whole of the list.

// Every variable a body MENTIONS without declaring, nested bodies included
// (an inner closure captures through its outer one just the same). Liberal on
// purpose, and safe for being so: a name that is really the sub's own local
// costs nothing, because only names the BLOCK declares are ever acted on, and
// a mention this misses (inside a regex literal, say) simply leaves that case
// as it was. Cheap because it runs once per block, for blocks with a sub.
void collectMentionedS(const Stmt* s, std::set<std::string>& out);
static inline void collectMentionedB(const Block* b, std::set<std::string>& out) {
    if (b) for (auto& s : b->stmts) collectMentionedS(s.get(), out);
}
void collectMentionedE(const Expr* e, std::set<std::string>& out);
void collectMentionedS(const Stmt* s, std::set<std::string>& out);

void sinkWarnStmt(Stmt* s, bool nilHint, std::vector<std::string>& out);

// The value of a body that ends in a CATCH or CONTROL (InterpreterCore.cpp;
// endBeforeHandlers and sunkTailOf are in Ast.h, for the compilers too)
bool tailIsSunk(const Stmt* s);
Value valueAfterSink(const Stmt* s, Value v);

// A search-path entry may be a repository SPEC rather than a plain directory —
// Rakudo's `use lib "inst#/prefix"` / `"file#/dir"` spellings, equally valid
// in RAKULIB and -I. inst# names a CURI installation store (what `rakupp
// install --to` writes): it belongs in the short/-index lookup, not the
// directory probe. file# is just the explicit spelling of the directory
// default. Before this, an inst# entry was probed as a literal directory
// named "inst#…" and silently found nothing.
static inline bool repoSpecStore(const std::string& entry, std::string& prefixOut) {
    if (entry.compare(0, 5, "inst#") == 0) { prefixOut = entry.substr(5); return true; }
    return false;
}
static inline std::string repoSpecDir(const std::string& entry) {
    if (entry.compare(0, 5, "file#") == 0) return entry.substr(5);
    return entry;
}
// A plain directory entry that is itself an installation store (it holds the
// three directories every CURI has) is one without the inst# too. It stays a
// directory as well: ~/.raku may have a lib/ of its own. `file#` says "only a
// directory", so it never gets here.
static inline bool dirIsStore(const std::string& dir) {
    for (const char* sub : {"/short", "/sources", "/dist"}) {
        struct ::stat st;
        if (::stat((dir + sub).c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) return false;
    }
    return true;
}
// The store prefixes one lookup consults: the stores on the search path first
// (an explicit `use lib` / -I / RAKULIB outranks the machine's defaults), then
// the default repos (~/.raku, the Rakudo installs' stores).
static inline std::vector<std::string> repoPrefixesFor(const std::vector<std::string>& searchPath) {
    std::vector<std::string> repos;
    std::string pre;
    for (auto& e : searchPath)
        if (repoSpecStore(e, pre)) repos.push_back(pre);
        else if (e.compare(0, 5, "file#") != 0 && dirIsStore(e)) repos.push_back(e);
    for (auto& r : rakuRepoPrefixes()) repos.push_back(r);
    return repos;
}
std::map<std::string, std::string>& embeddedModuleDist();

// BOTH OFF for now. On the measurements, `modules` is a clear win and turning it
// on by default would be defensible — but nothing writes to a user's disk until
// they ask, and this cache is young: every bug found in it so far has been in
// deciding whether to REUSE an entry, which is precisely the kind of thing a
// default makes everyone's problem. Flipping this one argument to `true` is the
// whole change when that confidence is there.
bool precompModulesEnabled();

std::string precompPath(const std::string& srcPath,
                               const std::vector<std::string>& searchPath);

bool precompRead(const std::string& path, const std::string& src,
                        std::string& blobOut, std::string& finishOut);

void precompWrite(const std::string& path, const std::string& srcPath,
                         const std::string& src,
                         const std::string& blob, const std::string& finish,
                         const std::vector<std::pair<std::string, std::string>>& deps);


// Modules compiled into this binary (see rakuppRegisterModule in Interpreter.h).
// Written once at startup by generated code, read-only thereafter, so no lock:
// registration happens before the program — and therefore any thread — runs.
struct EmbeddedModule { std::string blob, finish; };
std::map<std::string, EmbeddedModule>& embeddedModules();


// A `use` name with no file behind it: a pragma, or a version literal (`use
// v6.d`). Kept at file scope because the module BUNDLER needs the same answer —
// it must not try to embed `strict`. Sits next to the comment explaining why the
// list is explicit rather than "whatever failed to resolve".
//
// PRAGMAS have no file to find, so they must not be mistaken for a missing
// module now that missing is fatal. This list was short enough to reject real
// Raku pragmas: `use newline :lf` and `no precompilation` are both ordinary
// language features with no module behind them, and rejecting them cost three
// Roast files that Rakudo passes. rakupp ignores the ones it does not implement,
// which is right — they change compilation details, not semantics it can observe
// — but ignoring them must be a deliberate entry here rather than a side effect
// of the lookup failing.
bool isPragmaName(const std::string& name);

// ---- module bundling for --exe / --aot ---------------------------------
//
// Find a module's SOURCE the way loadModule does: the search path first (trying
// both <base>/ and <base>/lib/), then the installed zef/Rakudo repositories via
// their short-name index. Returns false when nothing matches.
// Module names are case-sensitive; a case-insensitive filesystem (APFS,
// NTFS) opens Config.raku as config.raku, so a stray lowercase file silently
// SHADOWS the real dist (a grammar demo named config.raku ate the ecosystem
// Config for an afternoon). realpath does NOT case-correct on APFS — compare
// the actual directory entry byte-exact. Both resolver loops use this.
bool dirEntryCaseExact(const std::string& cand);

// `use Foo:ver<...>` constraint check — defined below with the version
// helpers; the installed-dist picker needs it first.
bool verSatisfies(const std::string& have, const std::string& want);

// Version ORDER, for choosing among installed candidates: dot-separated
// segments compare numerically ("0.1.10" is newer than "0.1.9"), a missing
// segment is 0 — the same reading verSatisfies gives a segment. <0 / 0 / >0.
int verCmp(const std::string& a, const std::string& b);

// Pick ONE dist out of a short/<sha1(name)>/ index directory, which holds one
// 5-line entry file per installed dist providing the name (ver / auth / api /
// source-sha / dist-id). Several versions routinely COEXIST — installing a
// dependency pinned `:ver<0.1.7>` does not remove an already-installed 0.1.8 —
// and readdir order is filesystem-arbitrary (APFS hashes names), so taking the
// first entry loaded Statistics::Distributions as 0.1.7 or 0.1.8 by directory
// hash. The winner is chosen instead: the NEWEST version that satisfies
// verReq, which is how Rakudo resolves the same store. False when none does.
bool pickInstalledDist(const std::string& shortDir, const std::string& verReq,
                              std::string& entryOut, std::vector<std::string>& linesOut);

// Name → the export TAGS of an `is export(:foo :bar)` sub. Only tag-bearing subs
// are recorded; a plain `is export` (default) has no entry. A tag that is not
// DEFAULT/MANDATORY is a SELECTIVE export — published only when the importer
// asks for it (`use Mod :foo`), as in Rakudo. `sub prompt is export(:prompt)`.
void collectExportTagsByName(const std::vector<StmtPtr>& stmts,
                             std::map<std::string, std::vector<std::string>>& out);

// Does a candidate module version satisfy a `use Foo:ver<...>` constraint?
// Forms: "0.0.14+" (>= — the common ecosystem spelling), an exact version, or
// a prefix with ".*". Segments compare numerically; a missing segment is 0.
bool verSatisfies(const std::string& have, const std::string& want);

// The scopes EVALs are running in, innermost last: an EVAL's code runs in the
// scope that called it, and for as long as it runs that scope is its UNIT::.
extern thread_local std::vector<std::shared_ptr<Env>> g_evalUnits;
// the classes whose BODY is running right now, innermost last
extern thread_local std::vector<std::string> g_classBodies;

std::string btDisplayPath(const std::string& file, const std::string& srcAbs,
                                 const std::string& srcAsGiven); // defined with the backtrace renderer below
void blockDeclNames(const std::vector<StmtPtr>& stmts, std::vector<std::string>& out);
// The `my` names a statement list declares at ITS OWN level (an inner block's
// declarations belong to that block). Used to give a LEAVE/KEEP/UNDO body the
// slots its block would have had in a compile-time pad — see runLeavePhasers.
void blockDeclNames(const std::vector<StmtPtr>& stmts, std::vector<std::string>& out);

bool gatherCancelling();

// Does this subtree contain a `state` declaration the enclosing loop's state
// frame would host? CONSERVATIVE: any node kind the walk doesn't enumerate
// answers YES, so the loop keeps its frame; only provably state-free bodies
// skip it. The frame is one extra Env hop on EVERY lookup in the loop, which
// measured ~5% on the loopsum perf kernel — state-free hot loops shouldn't pay.
bool mayHaveStateDecl(const Expr* e);
bool mayHaveStateDecl(const Stmt* s);
static inline bool mayHaveStateDecl(const Block* b) {
    if (!b) return false;
    for (auto& st : b->stmts) if (mayHaveStateDecl(st.get())) return true;
    return false;
}
bool mayHaveStateDecl(const Expr* e);
bool mayHaveStateDecl(const Stmt* s);

void failureDetonate(const Value& v); // an unhandled Failure blows up when USED or SUNK

bool forTailVarsExpr(const Expr* e, std::vector<const void*>& out);

// A Pair argument counts as *named* only if it was written syntactically (k=>v / :k(v));
// a Pair that arrived as a value (from a variable, list, iteration, or return) is positional.
static inline bool isNamedArg(const Value& v) { return v.t == VT::Pair && v.namedArg; }

// `f(|@a)`, `f(|$capture)`, `f(|%h)`: once a `|` slip is among a call's
// arguments, argument k is no longer expression k, and the `rwArgs` indexing of
// setupRwLinks, copyOutRw and callNative stops lining up there. Before it
// (and before any named argument written ahead of it) nothing changes. From it
// on, this finds each argument's own container instead: its expression when it
// was written as one argument, else the element, entry or cell it was
// flattened from, which an `is rw` / `is raw` / `\x` parameter then binds to as
// bindArgCell binds one to a `$x`. Built per call; scanning the expressions is
// all it costs until a parameter there asks (InterpreterCalls.cpp). A
// routine's own `|c` forwarded on (`f(|c)`) is followed back to the call that
// made it, through callFrames: the Capture itself keeps no containers, so a
// wrapper that only forwards pays nothing for this.
class FlatRw {
public:
    struct Src {
        Expr* expr = nullptr;                 // written as one argument: its expression
        PRef<ValueList> arr; size_t idx = 0;  // …else an element of the plain Array it came out of
        PRef<ValueMap> map;                   // …or the plain Hash entry `key` names
        PRef<Value> cell;                     // …or a container a List or Capture held
        std::string key;                      // a named argument's name (empty: positional)
    };
    FlatRw(Interpreter& I, const std::vector<ExprPtr>* rwArgs, const ValueList* args, size_t argOff = 0);
    // positional argument `pi` lies past the point where expressions stop lining up
    bool at(size_t pi) const { return pi >= from_; }
    // …and short of it, where among the expressions it was written: the named
    // ones are no positions (`f(:k, $x)`: 0 is expression 1). Their count when
    // it is past the last.
    size_t written(size_t pi) const { return lead_ == kNone ? pi : writtenAfter(pi); }
    Expr* expr(size_t pi);           // its expression; null when it was flattened, or is unknown
    Value* cell(size_t pi);          // a flattened one's container, where a write to it goes
    bool bindPositional(const Param& p, size_t pi, std::shared_ptr<Env>& env);
    bool bindNamed(const Param& p, std::shared_ptr<Env>& env);   // false: leave it to linkNamedRw
    bool slurpy(const Param& p, size_t pi, std::shared_ptr<Env>& env); // false: leave it to the caller (a raw one)
    void keepContainers(Value& list);   // the list these arguments made (a Capture literal) holds their containers
    // The slots this gave a container go back to plain values: as the call
    // they were made for returns (restoreAfter, then unflatten in copyOutRw),
    // or now (restore, once callNative has written back).
    void restoreAfter(std::shared_ptr<Env>& env);
    void restore();
    static void unflatten(const std::shared_ptr<Env>& env);
    // …which a call frame's exit runs, however the frame is left. Not when
    // something KEPT the frame (a closure over the parameter, PooledFrame's
    // own test): its writes go on reaching the caller's element, as in Rakudo.
    struct Exit {
        std::shared_ptr<Env>& env;
        ~Exit() {
            if (env && env->ex && !env->ex->rwUnflatten.empty()) {
                if (env.use_count() > 1) env->ex->rwUnflatten.clear();
                else unflatten(env);
            }
        }
    };
    // the expression a parameter's rw link was made from (copyOutRw's backstop)
    static Expr* linked(const std::shared_ptr<Env>& env, const std::string& name);
private:
    static constexpr size_t kNone = static_cast<size_t>(-1);
    // the arguments of an OUTER call, read in its caller's scope (forwarded)
    FlatRw(Interpreter& I, const std::vector<ExprPtr>* rwArgs, Env* scope, size_t nPositional);
    size_t writtenAfter(size_t pi) const;
    void expand();
    void slip(const Expr* operand, size_t& unknownAt, bool& stop);
    bool forwarded(const std::string& name, const Value& cap);
    void elementIn(Env* scope, Index* ix, Src& s);
    PRef<Value> cellOf(Src& s, bool make = true);
    Interpreter& I_;
    const std::vector<ExprPtr>* rw_;
    const ValueList* args_;
    size_t argOff_;
    Env* scope_;              // where the argument expressions are read
    size_t have_ = kNone;     // the call's positional count, when there is no ValueList to count
    size_t from_ = kNone;
    size_t lead_ = kNone;     // the first named argument, when no slip follows it
    bool expanded_ = false;
    std::vector<Src> pos_, named_;
    std::vector<Src> made_;   // the sources whose slot cellOf gave a container
};

// Throw a typed exception as a real OBJECT carrying attributes, so
// throws-like matchers (`symbol => '$!bar'`) can introspect it. The class is
// registered on first use with exactly the attributes passed.
// An exception that IS an X::AdHoc — the class itself, or one of the engine's
// own names parented to it. X::AdHoc's whole content is `.payload`, so a handler
// written against Rakudo reads it: `CATCH { when X::AdHoc { note .payload } }`.
// Claiming the ancestry without carrying the attribute would make the claim a
// lie at exactly the point a program acts on it.
static inline bool isAdHocKind(const std::string& tn) {
    if (tn == "X::AdHoc") return true;
    for (auto& a : typeAncestry(tn)) if (a == "X::AdHoc") return true;
    return false;
}

// Value::natWidthOfType, memoised per parameter: it substr()s the type name, so
// calling it per bind allocated a std::string for every typed parameter of every
// call. Answer encoded as bits<<1 | signed (0 = not a native-width type).
int paramNatSpec(const Param& p);
// marks `out`, a list of `src`'s elements in the order `order` names (its
// `src` unset; `at(i)` an index into `src`), as a view a write through reaches
// the array by (ElemView; MethodCallTail.cpp)
void attachElemView(Value& out, const Value& src, ElemView order);
// …and what a write through `$_` asks of one: the Array's slot behind element
// i (null: no view, or the Array has moved), the list's copy made that slot's
// value again, a typed array's guard, the positions as a `for` loop's walk
Value* viewElemSlot(const Value& list, size_t i);
void viewElemSync(const Value& list, size_t i);
Value viewElemGuard(Interpreter& I, const Value& list);
std::shared_ptr<ArrayView> viewArrayView(const Value& list);
bool viewsElements(const Expr* e);   // `@a.list`, `@a[0, 1]`, `@$x`: a view of what another expression holds (NamedContainers.cpp)
// `@a = …` refills `src` in place: a kept `@a.head(n)` keeps its elements (keepEndsContainers)
extern std::atomic<bool> g_keptEndsLive;
void keptEndsRefillSlow(const ValueList* src);
// A reader of an Array's elements with some still to read (a map or grep
// nobody has read to its end, a `for` loop in its body) reads the elements the
// Array had when it was last FILLED: Rakudo's STORE gives the Array new
// containers, and an iterator made before it keeps the old ones. Here `=`
// refills the same storage, so such a reader says what it reads (reading), and
// a refill leaves every reader of that storage ONE list of what it held
// (arrayReadersRefillSlow), which each takes for its own at its next read
// (refilled, take). A push, a pop or an element write is no refill: the reader
// sees those. (t/siblings/families/reader-keeps-what-it-read)
struct ArrayReader {
    std::atomic<uint8_t> state{0};   // 0 not reading; 1 reading `src`; 2 refilled, `old` is what it held
    uint32_t slot = 0;               // (its place in the readers' table)
    // the storage, which the reader's owner holds; of an Array that packed
    // itself, its body until that unpacks (arrayReadersUnpacked: Value.cpp)
    const void* src = nullptr;
    PRef<ValueList> old;
    ArrayReader() = default;
    ArrayReader(const ArrayReader&) = delete;
    ArrayReader& operator=(const ArrayReader&) = delete;
    ~ArrayReader() { done(); }
    void reading(const void* storage);
    bool refilled() const { return RAKUPP_UNLIKELY(state.load(std::memory_order_acquire) == 2); }
    PRef<ValueList> take() { PRef<ValueList> o = std::move(old); old = nullptr; state.store(0, std::memory_order_release); return o; }
    void done() { if (state.load(std::memory_order_acquire) != 0) doneSlow(); }   // read to its end, or gone
    void doneSlow();
};
extern std::atomic<uint32_t> g_arrayReaders;   // the readers reading now
void arrayReadersRefillSlow(const ValueList* src);
inline void keptEndsRefill(const ValueList* src) {
    if (RAKUPP_UNLIKELY(g_keptEndsLive.load(std::memory_order_relaxed)) && src) keptEndsRefillSlow(src);
    if (RAKUPP_UNLIKELY(g_arrayReaders.load(std::memory_order_relaxed) != 0) && src) arrayReadersRefillSlow(src);
}
// isNativeTypeName(p.type), memoised per parameter (see Param::nativeName)
inline bool paramIsNative(const Param& p) {
    signed char n = p.nativeName;
    if (n < 0) { n = isNativeTypeName(p.type) ? 1 : 0; p.nativeName = n; }
    return n != 0;
}

bool typeNameConforms(const std::string& lnIn, const std::string& rn,
                             const std::string& lOfType, const std::string& rOfType);

// Does an argument satisfy a parameter type-constraint name?
// Package-relative short-name view for the type matchers (free/static functions):
// set by the Interpreter so `has Path $.path` accepts a URI::Path object when
// `Path` is an alias. Null in the compiled-runtime path (no aliasing there).
extern const StrMap<std::string>* s_classAliases;
extern const StrMap<std::shared_ptr<ClassInfo>>* s_classesForAlias;
void rtSetAliasView(const StrMap<std::string>* a,
                    const StrMap<std::shared_ptr<ClassInfo>>* c);
// resolve a type-constraint name through the alias table — only when no REAL
// class claims the short name (a later genuine `class Path` wins over the alias)
static inline const std::string& aliasType(const std::string& type) {
    if (!s_classAliases || (s_classesForAlias && s_classesForAlias->count(type))) return type;
    auto it = s_classAliases->find(type);
    return it != s_classAliases->end() ? it->second : type;
}


// A hash-BACKED built-in is not thereby Associative. DateTime and Date are
// stored as hashes here (year/month/day/... slots), so the structural answer
// below made `$dt ~~ Associative` True where Rakudo says False — DateTime and
// Date do Dateish and nothing else. BSON::Simple's encoder tests Associative
// BEFORE Dateish, so a DateTime was written out as a sub-document of its own
// accessors instead of the 8-byte BSON datetime, silently and byte-wrong.
// The same goes for the other built-ins that ride on a hash: a Promise, a
// handle or a Signature does not do Associative either.
static inline bool hashKindIsAssociative(const std::string& kind) {
    if (kind.empty()) return true;
    static const std::unordered_set<std::string> notAssoc = {
        "DateTime", "Date", "Promise", "Vow", "Lock", "Lock::ConditionVariable", "Semaphore", "Signature",
        "Parameter", "Attribute", "IO", "FileHandle", "CatHandle", "Socket", "AsyncSocket", "Tap",
        "Supply", "Supplier", "Channel", "Thread", "Scheduler", "Cancellation", "Proc",
        "Proc::Async", "Duration", "Instant", "Failure", "Version", "Iterator", "Encoding",
        "Encoder", "Decoder", "Label", "CallFrame", "BacktraceFrame", "Kernel", "VM", "Distro",
        "Compiler", "Format", "StrDistance", "Collation", "Variable", "HyperConfiguration",
        "Archetypes", "Raku", "Lock::Async", "DependencySpec", "WrapHandle", "CompUnit",
        "CompUnit::Handle", "ProcIn", "IterationBuffer"};
    return !notAssoc.count(kind);
}
// …and an Associative one is not thereby a Map: a Set, a Bag or a Mix (and their
// Hash forms) and an IO::Path::Parts do Associative but are no Map, so
// `set(1) ~~ Map` is False and a `Map $m` parameter refuses one.
static inline bool hashKindIsMap(const std::string& kind) {
    if (kind.empty()) return true;
    static const std::unordered_set<std::string> notMap = {
        "Set", "SetHash", "Bag", "BagHash", "Mix", "MixHash", "IO::Path::Parts"};
    return !notMap.count(kind) && hashKindIsAssociative(kind);
}


// The parameters of a type as the engine spells them, split into components
// with their definedness smileys reattached. A type object keeps `Array[Int:D]`
// as "Int,D" - the smiley rides as a trailing pseudo-parameter - and a hash's
// value and key types as "Int,Str", so "Int,D,Str" reads back as {"Int:D", "Str"}.
std::vector<std::string> typeParamParts(const std::string& ofType);

// One parameter's bare name and its smiley: "Int:D" is "Int" and "D".
static inline void splitTypeSmiley(const std::string& p, std::string& bare, std::string& smiley) {
    size_t c = p.rfind(':');
    if (c != std::string::npos && c + 2 == p.size() &&
        (p[c + 1] == 'D' || p[c + 1] == 'U' || p[c + 1] == '_')) {
        bare = p.substr(0, c); smiley = p.substr(c + 1);
    } else { bare = p; smiley.clear(); }
}

bool typeNameConforms(const std::string& lnIn, const std::string& rn,
                             const std::string& lOfType, const std::string& rOfType);

// Is the parameterized role `have` (as written: `R2[Int]`) a `want` (`R2[Cool]`)?
// The same role, and each argument of `have` conforms to the matching one of
// `want` — role parameters are covariant (`R1[Cool] ~~ R1[Any]`).
bool roleArgsCovariant(const std::string& have, const std::string& want);
bool roleArgAccepts(const std::string& have, const std::string& want);   // `Positional[Int] ~~ Positional[Mu]`'s arguments

// Does a container's parameter list satisfy a parameterized ROLE's - is an
// `Array[Int]` a `Positional[Cool]`? Its element type conforms to the role's
// (Int is Cool), a definedness smiley on the role's parameter narrows it
// (`Positional[Int:D]` refuses `Array[Int]`, while `Array[Int:D]` is a
// `Positional[Int]`), and an unparameterized container is not even a
// `Positional[Mu]`. A two-parameter spelling matches nothing a container
// does: a Hash[V,K] does Associative[V], never Associative[V,K]. Measured
// against Rakudo, each of them.
static inline bool roleParamConforms(const std::vector<std::string>& have,
                              const std::vector<std::string>& want) {
    if (want.size() != 1 || have.empty()) return false;
    std::string hb, hs, wb, ws;
    splitTypeSmiley(have[0], hb, hs); splitTypeSmiley(want[0], wb, ws);
    if (ws == "D" && hs != "D") return false;
    if (wb == "Mu") return true;
    if (wb == "Any") return hb != "Mu";
    return typeNameConforms(hb, wb, std::string(), std::string());
}

// Does the TYPE NAME `ln` conform to `rn`? The built-in "does" table, the
// numeric/string tower, and the user class/role ancestry — one answer, shared by
// the `~~` operator and by parameter dispatch. They used to disagree: `~~` knew
// all of this while dispatch answered a blanket true for any type object, so
// `uri-escape(Str)` bound a `Match $s` parameter.
bool typeNameConforms(const std::string& lnIn, const std::string& rn,
                             const std::string& lOfType, const std::string& rOfType);

bool typeMatchesArg(const Value& arg, const std::string& type);

// `try { …; CATCH {…} }` runs its block under `use fatal` (Rakudo): a Failure
// the block ENDS with is thrown inside it, where its own CATCH sees it. The try
// sets this for the one call it makes; that call consumes it on entry, so the
// block's own inner calls run as usual.
RAKUPP_CONSTINIT extern thread_local bool t_fatalTry;

// Per-thread stack accounting for the recursion guard. `t_stack.top` is a byte
// address near the top of this thread's stack (set once, lazily, from the first
// guarded frame); `t_stack.limit` is that thread's usable stack size. The main
// interpreter runs on a 1 GiB stack (Runtime.cpp) and workers on 256 MiB
// (BigStackThread) — a headroom check fits both, where a fixed frame count
// cannot. We stop with X::Recursion while ~2 MiB of stack remains, so the throw
// unwinds cleanly instead of the process taking SIGSEGV/SIGBUS (the latter
// wedging kill-proof under Rosetta).
// Both in one thread_local, so a guarded frame pays one thread-local lookup,
// not two.
struct StackBounds { char* top = nullptr; size_t limit = 0; };
RAKUPP_CONSTINIT extern thread_local StackBounds t_stack;
void ensureStackBounds(char* here);   // record t_stack from this frame if nothing has yet
// What ends a recursion is the stack: that headroom test. The count of guarded
// frames is only a backstop, far past the million levels a plain recursion is
// to reach (BOTTLENECK-PLAN 3.8). It was the limit at 100,000: a kernel's
// level takes 80 bytes, so the count stopped it with a hundredth of the stack
// used, and a multi takes two guarded frames a level, so it got half.
constexpr int kCallDepthBackstop = 4000000;
// …and for a kernel, whose frames are its own: the address they must stay
// above, where a guarded frame would be refused
char* kernelStackFloor(char* here);


// Does this expression contain a literal `*` (Whatever) term — walking only
// through composable expression forms, never into variables or calls? This is
// the syntactic test Whatever-currying keys on: `(* * 2).floor` composes,
// `my $d = * * 2; $d.floor` does not.
// `»`.method over a container: apply to each TOP-LEVEL element, preserving
// structure — a Hash keeps its keys and maps its values, and nothing deep-flattens.
// Shared by the direct `@a».m` path and the closure a `*.attr».m` WhateverCode
// curries into; the latter used to fall back to a plain method call, which
// dispatched to the CONTAINER ("No such method 'lang' for invocant of type 'Array'").
// The methods Rakudo marks `is nodal`: the ones that ask about a CONTAINER
// rather than about a value. A hyper applies those to each node and stops
// there; every other method reaches the LEAVES, descending through nested
// collections. Derived by running each name of Any/List/Array's method table
// through `[[1,2],]».NAME` under Rakudo and comparing the answer with the
// node's own and with the per-leaf one (scratch probe nodal2/nodal3).
bool isNodalMethod(const std::string& m);
[[noreturn]] void undeclaredRoutine(const std::string& name);

// Is this sequence LAZY in Rakudo's sense — endless, or lazy by declaration —
// rather than merely not reified yet? A gather, and a map/grep/skip view of
// one, is the second kind: `.is-lazy` says False, and whatever binds or
// assigns it reads it whole.
bool seqIsLazy(const Value& v);

// Rakudo words the two refusals differently, and the wording is the whole
// diagnosis: "readonly variable" says there IS a container and it is closed,
// "immutable value" says there is none to write to. See Value::immutableBind.
static inline const char* notWritableMsg(const Value& v) {
    return v.immutableBind ? "Cannot assign to an immutable value"
                           : "Cannot assign to a readonly variable or a value";
}
// …and BOTH of those are an X::AdHoc on Rakudo, not an X::Assignment::RO
// (sheet HM-06). The typed class is reserved there for "Cannot modify an
// immutable T (gist)" — a container that exists and refuses — while a slot with
// no container behind it, or a readonly one, carries the message alone.
[[noreturn]] static inline void throwNotWritable(const Value& v) {
    throw RakuError{Value::typeObj("X::AdHoc"), notWritableMsg(v)};
}

// what a MISSING (or deleted) element reads as: `is default(v)` beats the type default
static Value arrayMissingDefault(const Value& base);

// `$*VM.name` — `cpp` (the honest answer: this engine is a C++ tree-walking
// interpreter), unless RAKUPP_VM_NAME says otherwise. The ecosystem's build
// recipes gate on `moar` and have no other branch — LibraryMake's get-vars ends
// `else { die "Unknown VM; don't know how to build" }`, uniprop's `given
// $*VM.name` has a `default { die }`, and NativeHelpers::Blob's CompileTestLib
// the same — so a user who wants those distributions can say so at the call
// site: `RAKUPP_VM_NAME=moar rakupp …`. It is the USER asserting a compatibility
// dialect for one run, never this engine claiming an identity, and nothing sets
// it on their behalf: the ecosystem sweep must not, or the measurement inherits
// the claim. `rakupp install` already does the same thing scoped to a BUILD HOOK
// (tools/install.raku's vm-toolchain-shim); this is that, scoped to a process.
static inline std::string vmName() {
    if (const char* n = std::getenv("RAKUPP_VM_NAME"))
        if (*n) return std::string(n);
    return "cpp";
}

// Assignable slot for a dynamic/special variable (native codegen): the existing
// binding if one is visible, else a fresh one in the global env.
// One FRAME's view of a dynamic: this env up through its enclosing block
// scopes, stopping after the first ROUTINE activation (inclusive). That is
// the frame's own `my $*x` declarations — never the scopes it merely closes
// over, which is what full find() would leak in. A chain with no routine
// mark (mainline, top-level blocks) walks through to global.
// `stop`: a scope the walk must not enter — the one a gather's block was
// written in, when the block runs as a coroutine. Its dynamic variables are
// found through whoever is PULLING (the dynamic chain), not through the scope
// that happened to write the gather: Rakudo resolves a `$*x` in the block
// through the reifier, and the block may be read long after that scope left.
// Does a regex source carry a CODE block — `{ … }`, `<?{ … }>`, `<!{ … }>` —
// as opposed to a `{` inside a quoted atom (`"{NAME}"`, interpolated where it
// is spliced), an escape, or a repetition count (`** {2..3}`)? Such a regex
// runs its blocks in the scope it was written in (#147, regexClosingOver).
static inline bool rxHasCodeBlock(std::string_view p) {
    char q = 0;
    for (size_t i = 0; i < p.size(); i++) {
        char c = p[i];
        if (c == '\\') {   // an escape, and the `{…}` argument of `\x{…}`/`\p{…}`
            i++;
            if (i + 1 < p.size() && p[i + 1] == '{') { size_t e = p.find('}', i + 1); i = e == std::string::npos ? p.size() : e; }
            continue;
        }
        if (q) { if (c == q) q = 0; continue; }
        if (c == '\'' || c == '"') { q = c; continue; }
        if (c != '{') continue;
        size_t j = i;
        while (j > 0 && (p[j - 1] == ' ' || p[j - 1] == '\t')) j--;
        if (j >= 2 && p[j - 1] == '*' && p[j - 2] == '*') continue;
        return true;
    }
    return false;
}

// It is Env::local, minus the probes that cannot hit: a dynamic read from deep
// in a recursion passes every frame between it and the declaration, and two
// hash lookups at each made the read cost grow with the depth (#156).
static inline Value* dynInFrame(Env* e, const std::string& name, const Env* stop = nullptr) {
    for (; e && e != stop; e = e->parent.get()) {
        if (!e->vars.empty()) {
            auto it = e->vars.find(name);
            if (it != e->vars.end()) return it->second.deref();
        }
        // (a `$*x` cannot be in a pad that declares none; `$CALLER::x` and
        // the other plain names still look)
        if (e->layout && (e->layout->holdsDynamic || name.size() < 2 || name[1] != '*'))
            if (Value* p = e->padFind(name)) return p->deref();
        // an ACTIVATION's own scope ends the frame: a routine's, and a pointy
        // block's or a closure's too — what is outside a called block is where
        // it was WRITTEN, not who called it, and its caller is the next entry
        // of the dynamic chain (Rakudo: `sub mk { my $*X = 1; -> { $*X } }`,
        // the block called elsewhere does not see mk's $*X)
        if (e->routineFrame || e->callEnv) return nullptr;
    }
    return nullptr;
}
void dropGatedInScope(Interpreter& I, std::vector<struct DoomedCall>& dc);   // an EVAL sees its caller's `use Test` (InterpreterOperators.cpp)
bool callersSees(Interpreter& I, Env* frame, const std::string& name);   // a caller's `$_` CALLERS:: reaches (InterpreterOperators.cpp)
Env* gatherDynBoundary(GatherCoro* g);
size_t gatherDynBase(GatherCoro* g);

// The compiled-code face of `no strict`: a name with no declaration anywhere
// resolves through the live environment and is CREATED when nothing has it yet
// — with its sigil's empty default, so `@a.push(1)` on a lax name pushes onto
// an Array exactly as the interpreter's own undeclared-write path leaves it.
// Which names get here is decided at compile time by findLaxVars, so this is
// never reached for a name the program declares.
static std::string ourPublishedName(const std::string& name, const std::string& pkgPrefix); // defined with the `our` machinery below

// Value-level indexing for native codegen (no AST). Read returns Nil when absent.
// The default value for a missing element of a (possibly typed) container:
// a typed container answers its element type object, else Nil.
Value typedElemDefault(const Value& base);
static Value arrayMissingDefault(const Value& base);
static inline Value arrayMissingDefault(const Value& base) {
    if (base.elemDefault()) return *base.elemDefault(); // `is default(v)`
    return typedElemDefault(base);
}
// What a freshly GROWN slot of a container starts as. `is default(v)` wins over
// the element type: `my Int @a is default(0); @a[1] = 5` leaves @a[0] at 0, not
// at the (Int) type object — and `.raku` prints what a read would give
// (sheet LA-21). An untyped container grows empty holes.
Value containerFill(const Value& base);
// Grow `a` until index `i` exists, `fill()` making each new slot, under push's
// stripe: two workers auto-extending one array each realloc'd its buffer at
// once (t/stress/ub-indexed-grow). `named`, when this grew it, is what slot `i`
// starts as (`is default`). One compare and nothing else when `i` is there.
void growToIndexCheck(long long i);   // InterpreterCore.cpp: an index past the machine's memory is refused
template <class F>
inline void growToIndex(const Interpreter& I, ValueList& a, long long i, F fill, const Value* named = nullptr) {
    if ((long long)a.size() > i) return;
    if (i >= (1LL << 20)) growToIndexCheck(i);
    Interpreter::ParStripe gs(I, &a); raceLen(&a, RaceAcc::Write);   // (--race: a store past the end grows it)
    while ((long long)a.size() <= i) a.push_back(fill());
    if (named) a[(size_t)i] = *named;
}

// …and back out of whatever is carrying it.
static inline std::shared_ptr<BtRecord> btOf(const Value& v) {
    if (!v.ext()) return nullptr;
    auto r = std::static_pointer_cast<BtRecord>(v.ext());
    return r && !r->frames.empty() ? r : nullptr;
}

// A path as the reader should see it: the program as it was invoked, a module
// under the working directory relative to it, anything else absolute. (The
// `.file` the API answers stays absolute — Log::Async and backtrace-new.raku
// match on it by suffix.)
std::string btDisplayPath(const std::string& file, const std::string& srcAbs,
                                 const std::string& srcAsGiven);
// native scalar type → byte width and signedness (for is-rw copy-back, cglobal,
// Pointer.deref). 0 ⇒ not a plain native scalar.
int ncScalarWidth(const std::string& t, bool& sign, bool& isFloat);

// A libffi call interface prepared once and reused for every call with the same
// signature. It owns `atypes` because the prepared cif points into it.
struct NcCif {
    std::vector<ffi::Type*> atypes;
    ffi::Type*              rtype    = nullptr;
    bool                    variadic = false;
    unsigned                nfixed   = 0;
    ffi::Cif                cif;
};

bool argIsNeverContainer(const Expr* e);

// The lvalue TARGET of an rw write-back: `f(++$pos)` in Rakudo hands the
// CONTAINER through the increment, so the callee's writes land in $pos. Peel a
// prefix/postfix ++/-- (the increment already ran when the arg was evaluated)
// and aim at the variable underneath. `f($pos = $pos + 1)` (and `+=` …) hands
// the target's container the same way: peel the assignment too. lvalue() of the
// Assign would RUN it again — and that re-run writes through the caller's own
// rw link, so a write at depth d walked all d frames: JSON::Fast threads
// `int $pos is rw` down `parse-array($text, $pos = $pos + 1)`, and 10_000-deep
// input in its t/01-parse.t took minutes.
static inline Expr* peelIncDec(Expr* e) {
    for (;;) {
        if (e && e->kind == NK::Unary) {
            auto* u = static_cast<Unary*>(e);
            if (u->op != "++" && u->op != "--") break;
            e = u->operand.get();
            continue;
        }
        if (e && e->kind == NK::Assign) {
            auto* a = static_cast<Assign*>(e);
            const std::string& op = a->op;
            // `10 R+= $a` writes the value side; leave the odd forms to lvalue()
            if (op.empty() || op.back() != '=' || op[0] == 'R' || op == ":=" || op == "::=") break;
            Expr* t = a->target.get();
            if (!t || (t->kind != NK::VarExpr && t->kind != NK::Assign)) break;
            e = t;
            continue;
        }
        break;
    }
    return e;
}

bool argIsNeverContainer(const Expr* e);

// The C3 linearization of a class's CLASS ancestors (composed roles are not
// ancestors): the class, then the merge of its parents' linearizations and the
// parent list itself. `ok` turns false when no consistent order exists
// (`class confused is vh is hv` over `hv is h is v` / `vh is v is h`).
std::vector<ClassInfo*> c3Linearize(ClassInfo* c, bool& ok);
static inline bool hasMultipleInheritance(ClassInfo* c) {
    for (; c; c = c->parent.get()) {
        for (auto& p : c->extraParents) if (p && !p->isRole) return true;
    }
    return false;
}

// What should a `for` actually walk? An object with its OWN `.iterator` method
// says so itself — that is how a container class changes what iterating it means
// (the docs' SkippingArray skips undefined elements; DNA yields codon triples).
// The iterator it hands back may be a user object driven by `pull-one`, or a
// built-in one, whose remaining items are taken directly.
// Does iterationSourceOf walk this object's BOXED container (a class built on
// an Array or a Hash, with no `iterator` of its own)? Such an object is still
// one item through a `$` variable, as a real Array would be.
static inline bool boxedIteration(const Value& v) {
    return v.t == VT::Object && v.obj() && v.obj()->cls && v.obj()->hasBoxed &&
           !v.obj()->cls->findMethod("iterator") && !v.obj()->cls->findMethod("pull-one");
}

// The slot-proxy family: Proxies whose FETCH/STORE are native closures over a
// storage location, so anything that can deproxy/proxyStore — every read and
// assignment path — reads and writes the location itself. `:=` binds variables
// with the Env one; take-rw hands all four out depending on what its argument
// names. Copying such a proxy copies the closure pair, so every copy still
// reaches the same slot — which is exactly what lets one escape a gather.
static inline void slotProxyPair(Value& proxy, std::function<Value(Interpreter&, ValueList&)> f,
                          std::function<Value(Interpreter&, ValueList&)> s) {
    Value fetch; fetch.t = VT::Code; fetch.setCode(makePayload<Callable>());
    fetch.code()->ciM().builtin = std::move(f);
    Value store; store.t = VT::Code; store.setCode(makePayload<Callable>());
    store.code()->ciM().builtin = std::move(s);
    (*proxy.hash())["FETCH"] = fetch;
    (*proxy.hash())["STORE"] = store;
}

// An inline block's own pad (Block::padLayout) goes on the scope the block
// has just entered — a fresh one, or the same block's from the previous
// iteration, whose slots clearBindings already took dark. A scope carrying
// any other layout is someone else's frame: the block's `my`s go in its map
// there, and references to them find no frame with this layout and take the
// map path, which is where those declarations are.
static inline void attachBlockPad(Block* b, Env* env) {
    if (!b->padLayout || env->layout) return;
    env->layout = b->padLayout.get();
    env->pad.resize(b->padLayout->names.size());
}

bool attrConstrained(const ClassAttr& at);              // InterpreterCalls.cpp: does its declaration ask something of a value?
bool attrPlainOf(const ClassAttr& at, const Value& v);   // …and is this one plainly of its type?
[[noreturn]] void noSubstrRw();   // the refusal of a `substr-rw` of what is no container (InterpreterCalls.cpp)

// The source of a loop, while the loop finds the containers of its items
// (NamedContainers.cpp): when it is a view of something an expression answers
// (`f().list`, `@g[k()].grep(…)`), that expression is evaluated once, here.
struct LoopView {
    Interpreter& I;
    LoopView* outer;
    const bool asks;      // may `@g[0]` be read again to see what it holds?
    Expr* e = nullptr;    // …the expression,
    Value v;              // …what it answered,
    bool holds = false;   // …and is that an Array or a Hash?
    LoopView(Interpreter& in, bool a) : I(in), outer(in.tctx().loopView), asks(a) { I.tctx().loopView = this; }
    LoopView(const LoopView&) = delete;
    ~LoopView() { I.tctx().loopView = outer; }
    void take(Expr* list);
    Value source(Expr* list);
};
bool bodyReadsTopic(Interpreter* I, const Block* body, const Expr* source, Env* from);   // BindPlan.cpp
bool bodyReadsTopic(Interpreter* I, const std::vector<StmtPtr>& body, Env* from);
bool wholeProxy(const Value& v);   // stands for an Array or a Hash itself (NamedContainers.cpp)
bool sameArgValue(const Value& a, const Value& b);   // did the binder hand the parameter exactly this? (InterpreterBinding.cpp)
[[noreturn]] void refuseRwValue(const std::string& param, const Value& v);   // X::Parameter::RW (InterpreterCalls.cpp)
// Does a pointy block's first parameter want the container of what it is given
// (`if $s <-> $x`, `given $s -> $x is rw`)? One that has the value will do otherwise.
inline bool wantsPlace(const std::vector<Param>& ps) { return !ps.empty() && ps[0].isRw && !ps[0].named; }

// `$a := $b` binds $a to the CONTAINER $b holds, not to the slot named $b —
// which is the whole difference between the two operators. Assignment writes
// through a shared container, so `$b = 5` is visible as `$a`; REBINDING does
// not, because `$b := 5` gives the name $b a different container and leaves $a
// holding the one it was bound to.
//
// A slot-name alias cannot express that: it follows the NAME, so a rebound
// source dragged every alias along with it. `my $prev := $pulled` inside a loop
// that rebinds `$pulled` each turn therefore saw the CURRENT item as its
// "previous" one, which is Hash::int's push (and the PDF family behind it)
// reporting `expected int but got Str`.
//
// So the source's slot is PROMOTED on first alias: its value moves into a cell
// both names then proxy. A later `$b := …` overwrites $b's slot outright,
// dropping its proxy and leaving the cell — and $a — exactly as they were.
extern const char* kCellKey;
const Value& cellProxyFetch();   // InterpreterCalls.cpp: the FETCH and STORE every
const Value& cellProxyStore();   // cell proxy shares, finding its cell through the proxy

// The "Proxy" kind, interned once: assigning the literal interns it again on
// every proxy built, under the intern table's lock (5% of an element bind).
inline const IStr& proxyKind() { static const IStr k("Proxy"); return k; }
// A Proxy is a container, and a `$` parameter that is not `is raw` or `is rw` takes
// the VALUE out of it: FETCH runs once, where the parameter is bound. EVERY binder
// asks this, the general one and each fast lane, for a sub's parameter, a block's,
// a named one and a loop's variable alike (t/siblings/families/proxy-fetch.txt).
// (The Proxy handed to its OWN FETCH or STORE, `sub ($self) { … }`, is the container
// those were asked about: taking its value there would call FETCH from inside FETCH.)
extern thread_local const void* t_proxyOwnCall;   // InterpreterCalls.cpp: the Proxy whose FETCH/STORE is running
struct ProxyOwnCall {
    const void* was;
    explicit ProxyOwnCall(const Value& p) : was(t_proxyOwnCall) { t_proxyOwnCall = &*p.hash(); }
    ~ProxyOwnCall() { t_proxyOwnCall = was; }
};
inline void paramTakesValue(Interpreter& I, Value& v) {
    if (v.t == VT::Hash && v.hashKind == proxyKind() && v.hash() && &*v.hash() != t_proxyOwnCall) v = I.deproxy(v);
}
// A pointy block's lone variable (`if X -> $t`, `with`, `given`, `while`, `repeat`)
// is a PARAMETER, bound as the binder binds one: a `$` takes the value out of a
// Proxy, is readonly and holds a list as one item; an `@` or `%` is the container
// itself. (`for` binds its own the same way: asTopic. Whatever says more than a
// name, a type, a trait, a `where`, went to bindParams: Parser, lonePointyNeedsBinding.)
// (pointyVarValue is the value it binds, which compiled code binds too: rtPointyBind)
inline void pointyVarValue(Interpreter& I, char sigil, Value& v) {
    if (sigil == '$') { paramTakesValue(I, v); v.readonly = true; itemizeScalar(v); }
    else if ((sigil == '@' || sigil == '%') && (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range)) v.itemized = false;
}
inline void bindPointyVar(Interpreter& I, Env& scope, const std::string& name, Value v) {
    pointyVarValue(I, name[0], v);
    scope.define(name, std::move(v));
}
// A Proxy's constant keys, each hashed once: the engine's own proxies are
// looked up on every read and write through a binding.
struct ProxyKey {
    std::string s;
    uint64_t h;
    explicit ProxyKey(const char* k) : s(k), h(ValueHash::keyHash(s)) {}
};
inline const ProxyKey& proxyKeyFetch() { static const ProxyKey k("FETCH"); return k; }
inline const ProxyKey& proxyKeyStore() { static const ProxyKey k("STORE"); return k; }
inline const ProxyKey& proxyKeyCell() { static const ProxyKey k(kCellKey); return k; }

static inline Value makeSharedCellProxy(PRef<Value> cell) {
    Value proxy = Value::makeHash(); proxy.hashKind = proxyKind();
    ValueHash& h = *proxy.hash();
    // the cell rides as a cell HOLDER, the form an Env slot keeps one in: no
    // boxing, and the cycle collector sees the edge (an `ext` handle hid it)
    h.addFresh(proxyKeyCell().s, proxyKeyCell().h, Value::cellHolder(cell));
    h.addFresh(proxyKeyFetch().s, proxyKeyFetch().h, cellProxyFetch());
    h.addFresh(proxyKeyStore().s, proxyKeyStore().h, cellProxyStore());
    return proxy;
}

// A read through one of the engine's own proxies — an array-slot alias or a
// shared cell — with no FETCH call; false for any other Proxy, which the caller
// FETCHes (InterpreterCalls.cpp).
bool engineProxyRead(Interpreter& I, const Value& proxy, Value& out);
// …and through a variable's SLOT holding one: the proxy is copied out under the
// slot's stripe (the torn-copy contract every variable read keeps), then read.
static inline bool engineProxySlotRead(Interpreter& I, const Value* slot, Value& out) {
    Value pv;
    { Interpreter::SlotStripe rs(I, slot, RaceAcc::Read); pv = *slot; }
    return engineProxyRead(I, pv, out);
}

// The cell a slot ALREADY shares, or nothing when it holds an ordinary value.
// `my $a := $b; my $c := $b` must reach one container, not two, so the cell is
// parked on the proxy itself under a hidden key.
static inline PRef<Value> cellOfProxy(const Value* slot) {
    if (!slot || slot->t != VT::Hash || slot->hashKind != proxyKind() || !slot->hash()) return nullptr;
    const Value* c = slot->hash()->findPre(proxyKeyCell().s, proxyKeyCell().h);
    return c ? c->cellS() : nullptr;
}
bool forTailVarsExpr(const Expr* e, std::vector<const void*>& out);

// The name an `our` declaration PUBLISHES. A name written QUALIFIED is
// absolute: `our $Bar::v` inside `class Foo` declares $Bar::v, and
// `our $Foo::v` there declares $Foo::v — not $Foo::Bar::v or $Foo::Foo::v
// (Rakudo). Prefixing an already-qualified name again published the DOUBLED
// name and left the one every reader asks for empty, so a package could set a
// variable that nothing outside it — including its own test suite — could see.
// `$::x` names no package and still takes the prefix, so the `::` has to have
// a real package name in front of it.
static inline std::string ourPublishedName(const std::string& name, const std::string& pkgPrefix) {
    size_t q = name.find("::");
    if (q != std::string::npos && q > 1) return name;
    return name.substr(0, 1) + pkgPrefix + name.substr(1);
}

static bool endlessLow(const Value& v);   // defined with the range reducers below
static bool endlessHigh(const Value& v);

void spCallsE(const Expr* e, std::set<std::string>& out);

bool isSetOpStr(const std::string& o);
// Set ops that return a Bool (membership/subset/equality). Over a junction
// operand these COLLAPSE per the junction kind (like `==`/`eq`); the Set-valued
// producers ((|)/(&)/(-)/…) instead build a junction of Sets.
bool isSetPredicateStr(const std::string& o);

// how "heavy" a set-op operand is: 0 = Setty (or coercible), 1 = Baggy, 2 = Mixy
static inline int settyTier(const Value& v) {
    if (v.t == VT::Hash) {
        if (v.hashKind.find("Mix") == 0) return 2;
        if (v.hashKind.find("Bag") == 0) return 1;
    }
    return 0;
}
static inline bool lazySetOperand(const Value& v) {
    if (v.t == VT::Range && v.rTo() >= 9000000000000000000LL) return true;
    // …endless, or lazy by declaration and not yet read out (`lazy 1, 2`):
    // Rakudo refuses both, as it refuses `eqv` between two of them
    if (v.t == VT::Array && v.ext()) {
        auto* st = static_cast<LazySeqState*>(v.ext().get());
        return st->infinite || (st->declaredLazy && !st->exhausted);
    }
    return false;
}
// Coerce one operand to key => weight at the JOINT tier. A plain Hash coerces
// per tier: truthy-filtered membership at Set tier, numeric counts at Bag/Mix
// tier ({a => 42, b => 0} is set <a>, but bag (a => 42)). Mix tier keeps
// negative and fractional weights; Set/Bag drop non-positive ones.
// `reps` receives the ELEMENT behind each key. A quanthash key is an identity
// string (`Int|42`), not a rendering, so the element travels beside the weights
// from the operands to the result, where setWrap puts it back. The table is the
// caller's, one per operator evaluation and for all its operands. (It was one
// per thread once, emptied when it passed 4,096 entries — in the middle of the
// operation filling it, whose earlier elements then came back as Strs.)
// Kept as a list in arrival order and sorted at the first lookup: every operand
// is weighed before the result is built, and a few-element operation, which is
// the common one, then costs one allocation and no hashing.
struct SetReps {
    std::vector<std::pair<std::string, std::shared_ptr<Value>>> cells;
    bool sorted = false;
    void add(const std::string& k, std::shared_ptr<Value> cell) {
        if (cells.empty()) cells.reserve(16);
        cells.emplace_back(k, std::move(cell)); sorted = false;
    }
    // a cell noted for `k`, or null
    const std::shared_ptr<Value>* find(const std::string& k);
};
// (Values, not doubles: the weights of a Mix are Rats as often as not, and those
// of a Bag do not stop at 2**53)
using SetWeights = std::map<std::string, Value>;
SetWeights setWeights(const Value& v, int tier, SetReps& reps);
static inline bool isMutableQuantHash(const Value& v) {
    return v.t == VT::Hash && (v.hashKind == "SetHash" || v.hashKind == "BagHash" ||
                               v.hashKind == "MixHash");
}
// wrap a weight map as the tier's type (Set / Bag / Mix, or their Hash twins)
Value setWrap(const SetWeights& res, int tier, bool mut, SetReps& reps);
// the empty Set / Bag / Mix of a tier: what an operator answers for no operands
Value setEmpty(int tier);
static inline int setOpMinTier(const std::string& op) {
    return (op == "(+)" || op == "\xE2\x8A\x8E" || op == "(.)" || op == "\xE2\x8A\x8D") ? 1 : 0;
}

Value setOp(const std::string& op, const Value& l, const Value& r);

// Multi-arg symmetric difference. Rakudo's (^)/⊖ is a genuine list operator, not
// a left fold: for each key the result weight is (largest − second-largest) over
// the operands' weights, where an operand lacking the key contributes 0. This
// reduces to |a−b| for two operands but diverges from a pairwise fold for three
// or more (e.g. Bag(a×42) ⊖ Bag(a×7) ⊖ Bag(a×43) is a×1, not a×8).
Value setSymDiffN(const ValueList& operands);

// A set operator is N-ARY, and the tier of its answer is the JOINT tier of
// EVERY operand — not of each adjacent pair a left fold happens to see. `(-)`
// over (Set, Set, Mix) is Mixy from the start, so the first step must keep the
// keys whose weight has gone to zero or below: `[(-)] <a b c>, <c d e>, <e f>.Mix`
// ends with d at -1 and e at -2, and a Setty first step had already dropped both.
// Lifting every operand to the joint tier before folding is exactly that rule.
// Only for a MIXED-tier fold of three or more operands; std::nullopt means the
// caller's own left fold is already right. Two operands see their joint tier
// anyway — the pairwise operator computes exactly this — and so does a fold whose
// operands all share a tier; lifting there would only lose what the pairwise
// rules carry (the mutable flavour, the lazy-operand refusal).
std::optional<Value> setOpFoldN(const std::string& op, const ValueList& items);

// The numeric operand of a bitwise / repeat / approx-equal operator. `"a" +& "b"`
// is X::Str::Numeric in Rakudo, not a silent 0 — but these operators reached for
// toInt()/toNum() directly, which answer 0 for any non-numeric string. Ordinary
// arithmetic already goes through numifyStrOrThrow; this is the same rule for the
// operators that kept their own copy of it.
//
// A Blob/Buf is excluded: its "string" is bytes, and it numifies to its element
// count elsewhere. An allomorph already carries a real number.
static inline Value strictNum(const Value& v) {
    if (v.t == VT::Str && !v.isAllomorph() && v.hashKind.empty())
        return numifyStrOrThrow(v.s);
    if (v.t == VT::Hash) failureDetonate(v);   // (`^$f` and `+^$f` counted the slots a Failure is kept in)
    return v;
}
static inline long long strictInt(const Value& v) { return strictNum(v).toInt(); }

// Past this many elements a `xx` repeat is generated on demand rather than
// built: the list would be gigabytes, and the counts the spec asks about
// (`2**62`, `2**99999`) could never be built at all.
static constexpr long long kXxEagerMax = 10000000;

// How a `xx` repeat generated on demand answers for its laziness. Rakudo's
// OneValueTimes is lazy only when the count does not fit in 32 bits
// (`nqp::isbig_I`); below that it is a finite Seq that list assignment reads
// whole, however it is generated here. Sinking either kind reads nothing
// (`xxRepeat`), as Rakudo's `sink-all` just zeroes the count.
static inline void xxCountLaziness(LazySeqState& st, bool big, long long n) {
    st.xxRepeat = true;
    if (big || n > 2147483647LL) st.infinite = true;
    else st.finiteSource = true;
}

// Is `op` the reverse metaop over a WORD base — `Rcmp`, `Rdiv`, `Rmin`? The
// symbolic forms are recognised by the non-alphanumeric character after the R,
// but a word base is alphanumeric and would make every identifier starting with
// R (Range, Rat…) look like one, so the bases are listed rather than guessed.
bool reverseWordOp(const std::string& op);

bool valueSmartmatchHook(const std::string& op, const Value& l, const Value& r, Value& out); // defined below, beside applyBinOp

bool objMethodStrHook(const Value& v, const char* method, std::string& out);

// `f o g` / `f ∘ g`: a callable computing f(g(…)). When f takes several
// arguments, g's result list is SLIPPED into it (`(* + *) o { $_ + 7, $_ * 6 }`
// — Rakudo's `f |g |args`); the composition takes what g takes (a 2-ary g maps
// two at a time) and returns what f returns.
Value composeCode(const Value& fV, const Value& gV);

// `rx/$base$tail/` where $base and $tail hold REGEXES composes them. In Rakudo
// the regex closes over those variables; here a Regex value is its source text,
// so the composition is baked in when the `rx//` term is evaluated — with the
// variables that are in scope at that moment. Deferring it to match time
// re-reads the names against whatever they mean *then*, which is wrong as soon
// as the result is fed back into the same variable, as IO::Glob does when it
// folds a glob's terms into one matcher. Str-valued variables are left for the
// match-time path, where they still interpolate literally.
// The `$var` atoms of a regex SOURCE, resolved against the current scope: a
// Regex value splices as a sub-pattern, anything else interpolates as literal
// text. Repeated until stable, because a spliced regex may name more of them.
// Shared by `~~` and by every builtin that compiles a raw pattern (`.split`).
// A `:P5`/`:Perl5` adverb among the leading `:adv ` tokens the lexer bakes into
// a regex literal — the whole pattern is Perl 5 syntax.
bool isP5Pattern(std::string_view pat);
// Whether interpRegexPattern has anything to do in a pattern: a `$` (a variable,
// `$( … )`), or a `{` after a `"` (a qq `{ … }` inside a double-quoted atom).
// Every caller that skips the pass for a cheap reason asks this one question.
bool rxNeedsScalarPass(const std::string& pat);

// What `:temp $x = …;` inside a pattern overwrote, to be put back when the
// outermost match that reached it is done (see RxTempGuard in regexMatch).
// A `:let` one is put back only when that match FAILED.
struct RxTempSave { std::shared_ptr<Env> env; std::string var; Value old; bool let = false; };
extern thread_local std::vector<RxTempSave> g_rxTemps;

// COMPILED-PATTERN CACHE. A regex literal in a loop reaches the match/subst
// paths once per iteration with the same final (post-interpolation) text, and
// compiling — parse, tree build, first-use bytesets — dominated the whole match
// for small patterns. The key is the text the Regex constructor actually sees,
// so an interpolated pattern caches per distinct expansion, and a redefined
// `my regex` body is a different key by construction. Per-thread, so no locking
// and no cross-thread sharing of the nodes' lazy caches; entries are shared_ptr
// so a nested match (a {…} block matching the same pattern) or a wholesale
// eviction can never free an object still matching. The object is CONST: since
// compile-time state is only (pattern, flags), per-call hooks must go through
// the search/matchAt hooks parameter, never the runHooks member.
std::shared_ptr<const Regex> compileRegexCached(const std::string& pat, const std::string& flags);
// Where `adv` (`:g `, `:nth(`) stands among the adverbs in front of a pattern,
// or npos. The same text further on is the pattern's own: `/':g '/` (RegexPlan.cpp).
size_t rxLeadingAdverb(std::string_view pat, std::string_view adv);

// tr/from/to/ is Str.trans(from => to) with its adverbs (:d/:c/:s) passed
// along — Rakudo builds it the same way, so the replacement cycles and
// :delete/:complement/:squash all come from the one implementation. The
// pattern arrives as "\x01" + ":adv " … + raw.
std::string trApply(Interpreter& I, const std::string& subj, const std::string& pat,
                           const std::string& repl);
// tr-tagged SubstLit: pattern begins with '\x01'. Returns true and fills `result` (count) + `newStr`.
static inline bool isTrSubst(const std::string& pat) { return !pat.empty() && pat[0] == '\x01'; }

// Instant/Duration algebra: Instant−Instant→Duration, Instant±Duration→Instant,
// Duration±x→Duration; everything else drops to plain numbers (like Rakudo's *).
void tagTemporal(const std::string& op, const Value& l, const Value& r, Value& res);

// Shared hyper-operator core for every spelling (`>>op<<`, `»op«`, and the
// bracketed `>>[&op]<<` form). A `>>` on the left / `<<` on the right marks
// that side STRICT — it dictates the shape; a dwimmy side is CYCLED to the
// strict length (truncating when longer), but a strict SCALAR facing a list
// dies, as does a dwimmy side that is known-infinite in a position where no
// finite side dictates the length. Hash keysets follow Rakudo: both strict →
// union, one strict → that side's keys, both dwimmy → intersection.
// the infix a hyper is applying, for X::HyperOp::NonDWIM's `operator`
RAKUPP_CONSTINIT extern thread_local const std::string* g_hyperOpName;

// Smartmatch on two VALUES — what the native backend emits for `~~`/`!~~` and
// for every `when`, so that a compiled match runs the interpreter's rules.
//
// A CALLABLE matcher is invoked with the topic. That arm lives in evalBinary,
// which emitted code never reaches, so compiled `$x ~~ $matcher` fell through to
// applyArith and compared a Code object with a number: `200 ~~ (* > 100)`
// answered False. Everything else goes to smartmatchValue, the value-level entry
// the junction and `where` paths already use — it knows Regex values, Str/object
// ACCEPTS, Pair patterns, junctions, and that a Whatever which ARRIVED as a
// value is a value rather than a curry.
//
// That last point is what issue #96 was: `when * < 1` evaluates to a
// WhateverCode, and handing one to applyArith curried it a SECOND time. The
// result was a Code object — truthy whatever the topic — so the first `when` arm
// always won, and a compiled `given @a[$i] - @a[$i-1] { when * < 1 … }` printed
// the opposite of what the interpreter printed.
// Callable.ACCEPTS calls a ZERO-arity routine with no arguments: `$x ~~ &always`
// where `sub always { True }` asks only the sub (S03-smartmatch/any-callable.t)
ValueList smartmatchCallArgs(const Value& r, const Value& topic);

Value bridgeReal(Interpreter& I, const Value& v);
// The value-level smartmatch hooks, out of line on purpose: applyArith's Int/Int
// fast path and the junction collapse above it are hot enough that carrying
// these ~50 lines in the same body cost 3% per eigenstate on the width
// benchmark — the checks never even run there (Int ~~ Int returns earlier),
// so it was pure code layout. Gated by a cheap type test at the call site.
bool valueSmartmatchHook(const std::string& op, const Value& l, const Value& r, Value& out);

// Real-role bridge: a user object that defines .Bridge (or .Numeric) numifies
// through it, so numeric operators work on `class F does Real` instances.
Value bridgeReal(Interpreter& I, const Value& v);

// The value a mixed-in role's attribute starts at when nothing sets it: its
// DECLARED TYPE object, exactly as a class's own attribute does. Bare Any left
// `$att.cos .= new` with nothing to call `new` on — PDF::COS::Tie mixes the role
// carrying `has COSAttr $.cos` into an Attribute and then builds it in place.
// The map key a role's PRIVATE attribute takes when the role is mixed into an
// Attribute/Parameter meta-object (a Hash). Prefixed with a control byte so it
// can never be reached as a method name — see the seeding loop in mixinValue.
static inline std::string privMixinKey(const std::string& name) { return "\x01" "p" + name; }

// Is an index WRITTEN as a slice, whatever it evaluates to? `^3` and `^(*-1)`
// are ranges and `@i` a list, as much as `0..2` and `0, 1` are: the places that
// store back through a slice each had their own list of these, without `^`.
static inline bool writtenSlice(const Expr* i) {
    switch (i->kind) {
        case NK::Range: case NK::ListExpr: case NK::ArrayLit: case NK::Whatever: return true;
        case NK::Unary: return static_cast<const Unary*>(i)->op == "^";
        case NK::VarExpr: { const auto& n = static_cast<const VarExpr*>(i)->name; return !n.empty() && n[0] == '@'; }
        default: return false;
    }
}
// lvalue() answers a value with no container behind it: the assignment that asked refuses it, as it does an immutable element
inline void noPlaceFor(ExecContext& t, const Value& v) { t.lvalueImmutable = v.typeName(); t.lvalueImmutableGist = v.gist(); t.lvalueImmutableVal = v; }
bool listNamed(Env* e, const Expr* k);   // …or a name that holds a list as itself, `$_` of `given 1..2` (InterpreterCore.cpp)
// `@a[0;*]`, `@a[*;1]`: some dimension of it is a slice
static inline bool dimSlice(const Index* ix) {
    if (ix->index->kind != NK::ListExpr) return false;
    for (auto& d : static_cast<const ListExpr*>(ix->index.get())->items) if (writtenSlice(d.get())) return true;
    return false;
}
// Code has no numeric value: `+&f` and `&f + 1` find no Numeric candidate
[[noreturn]] static inline void throwCodeNumeric(const Value& v) {
    const Callable* c = v.code();
    std::string t = v.t == VT::Whatever ? "Whatever" : c && c->ci().isWhateverCode ? "WhateverCode" : c && c->ci().isMethod ? "Method"
                  : c && c->ci().isBlock ? "Block" : "Sub";
    throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                    "Cannot resolve caller Numeric(" + t + ":D: ); none of these signatures matches:\n"
                    "    (Mu:U \\v: *%_)"};
}
void spDeclaredInRaw(const std::vector<StmtPtr>& body, std::vector<const VarExpr*>& out);
// The routine names a phaser body CALLS (`my-uc 'Ab'`), and whether it EVALs:
// a static run cannot see a routine declared around it, nor into a string.
void spCallsE(const Expr* e, std::set<std::string>& out);
static inline void spCallsS(const Stmt* s, std::set<std::string>& out) {
    if (!s) return;
    if (s->kind == NK::ExprStmt) spCallsE(static_cast<const ExprStmt*>(s)->e.get(), out);
    else if (s->kind == NK::Block) for (auto& st : static_cast<const Block*>(s)->stmts) spCallsS(st.get(), out);
    else if (s->kind == NK::ReturnStmt) spCallsE(static_cast<const ReturnStmt*>(s)->value.get(), out);
    else out.insert("\x01other");   // a statement kind not looked into: be careful
}
void spCallsE(const Expr* e, std::set<std::string>& out);
void spDeclaredInRaw(const std::vector<StmtPtr>& body, std::vector<const VarExpr*>& out);

// Only a syntactic pair (k=>v / :k(v), i.e. a NK::Pair expression) whose key is a
// bare identifier is a NAMED argument; a Pair value from a variable/call/list — or
// with a non-identifier key (`3 => 4`), a quoted key, or parens around it — is
// positional. A CAPTURE makes exactly the same split, which is why the test lives
// here rather than inside evalArgs.
static inline bool syntacticNamedArg(const Expr* a, const Value& v) {
    return v.t == VT::Pair && syntacticNamedPair(a);
}

// An UNHANDLED Failure detonates the moment its value is actually used —
// `say +"a"` throws, while `(+"a").defined` stays quiet. (`.handled`, set by
// `try`/CATCH/`.so`, makes it inert.)
void failureDetonate(const Value& v);

static inline bool endlessLow(const Value& v)  { return v.rNum() ? std::isinf(v.n) : v.rFrom() <= -9000000000000000000LL; }
static inline bool endlessHigh(const Value& v) { return v.rNum() ? std::isinf(v.im()) : v.rTo() >= 9000000000000000000LL; }

// A subscript base whose evaluation has no side effects: a variable, a literal,
// a Range or `^N` of those, a list of them — evaluating it twice is harmless.
bool pureSubscriptBase(const Expr* b);

// CATCH registrations' serials and the contexts' ids, drawn from one counter
// for the whole process, so two contexts (threads, gather coroutines) never
// share one and a mark made in one context reads as fresh in another.
extern std::atomic<uint64_t> g_catchSerial;
inline uint64_t ctxIdOf(ExecContext& t) {
    if (!t.ctxId) t.ctxId = g_catchSerial.fetch_add(1, std::memory_order_relaxed) + 1;
    return t.ctxId;
}

// A block's (or routine's) CATCH, registered for the run of its body — or a
// `try`, which takes whatever reaches it (catchBlk null).
struct Interpreter::CatchReg {
    ExecContext& t;
    bool on;
    uint64_t serial = 0;
    CatchReg(ExecContext& tc, Block* catchBlk, const std::vector<StmtPtr>* stmts,
             const std::shared_ptr<Env>& env, bool isTry = false)
        : t(tc), on(catchBlk != nullptr || isTry) {
        if (!on) return;
        ExecContext::CatchFrame f;
        f.catchBlk = catchBlk; f.stmts = stmts; f.env = env;
        f.serial = serial = g_catchSerial.fetch_add(1, std::memory_order_relaxed) + 1;
        f.frameTop = t.frameTop; f.transp = t.transpFrames;
        f.routineFrame = t.curRoutineFrame; f.routineEnv = t.curRoutineEnv; f.loopFrame = t.curLoopFrame;
        t.catchFrames.push_back(std::move(f));
    }
    ~CatchReg() { if (on) t.catchFrames.pop_back(); }
};

// A plain Raku call of a routine the program wrote (`f(…)`, `$f(…)`, a method
// call): the frame it makes hands an error straight back to the caller, so a
// handler beyond it may run ahead of the unwinding (ExecContext::transpFrames).
// A builtin's routine is not counted — it may call back into Raku and keep
// what dies there (`dies-ok`).
struct TranspCall {
    ExecContext* t = nullptr;
    TranspCall(ExecContext& tc, const Value& f) {
        // with no handler registered there is none a count could matter to
        if (!tc.catchFrames.empty() && f.t == VT::Code && f.code() && !f.code()->ci().builtin && !f.code()->cold().isNative) {
            t = &tc; ++t->transpFrames;
        }
    }
    ~TranspCall() { if (t) --t->transpFrames; }
};

// While a handler runs: an error raised inside it is not its own handler's to
// take, nor any handler's between it and where the error it handles was
// raised (all of those have had that error already).
struct Interpreter::CatchFence {
    ExecContext& t;
    bool on;
    CatchFence(ExecContext& tc, uint64_t serial) : t(tc), on(false) {
        for (size_t i = t.catchFrames.size(); i-- > 0; )
            if (!t.catchFrames[i].fence && t.catchFrames[i].serial == serial) {
                ExecContext::CatchFrame f; f.fence = true; f.fenceTo = i;
                t.catchFrames.push_back(std::move(f));
                on = true;
                break;
            }
    }
    ~CatchFence() { if (on) t.catchFrames.pop_back(); }
};

// What a value is to C (NativeCallArrays.cpp): its representation, and its type's name
std::pair<std::string, std::string> nativeReprOf(Interpreter& I, const Value& v);
// The native arrays among the arguments of one NativeCall (NativeCallArrays.cpp)
class NcArrayArgs {
public:
    NcArrayArgs(Interpreter& interp, ValueList& a) : I(interp), args(a) {}
    bool take(size_t i, const std::string& base, bool sigil, void*& at);
    void back();
private:
    struct Given {
        const void* body;             // whose elements: an array given twice is one address
        size_t arg;
        std::string et;               // the element type, as ncReadElem knows it
        int width;
        bool words;                   // C has the array's own words, and there is no copy
        std::vector<int64_t> buf;     // the copy
        std::vector<int64_t> sent;    // …as C got it, so that only a change is stored
    };
    void* address(size_t i, std::string et);
    [[noreturn]] void refuse(size_t i, const std::string& base);
    Interpreter& I;
    ValueList& args;
    std::deque<Given> given;
};

} // namespace rakupp
