#include "CNumeric.h"
#include "AsciiCtype.h"
#include "Codegen.h"
#include "DeclCheck.h"
#include "AstSerial.h"
#include "Pod.h"
#include <functional>
#include <memory>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>   // std::exchange

namespace rakupp {
bool isCoreEnumMemberName(const std::string& n);   // Interpreter.cpp: a core enum member, by name (`multi f(Less)`)
bool reverseWordOp(const std::string& op); // InterpreterCalls.cpp: `Rcmp`, `RR-` — a reverse metaop?
bool isP5Pattern(std::string_view pat); // InterpreterRegex.cpp

std::vector<std::string> computePlaceholders(const std::vector<StmtPtr>& body); // InterpreterCalls.cpp
unsigned bodyImplicitArgs(const std::vector<StmtPtr>& body);                    // …1 = `@_` read, 2 = `%_`
bool isKnownTypeName(std::string_view n); // InterpreterModules.cpp
bool isNativeTypeName(const std::string& n); // the native type names (int, num32, str, …)
std::shared_ptr<Param> signatureParamCopy(const Param& p); // Builtins.cpp
const std::set<std::string>& testExports(); // CallCheck.cpp: the names `use Test` puts in scope
bool arithOpKnown(const std::string& op);    // InterpreterOperators.cpp: applyArith knows `op`
bool operatorRoutineName(const std::string& n, std::string& cat, std::string& op);   // codegen/Operators.cpp
std::string classRefusal(const ClassDecl*, const std::set<std::string>&); std::string coreDeferRefusal(const ClassDecl*, const std::map<std::string, ClassDecl*>&); bool ancestorDeclares(const ClassDecl*, const std::string& m, const std::map<std::string, ClassDecl*>&, bool& unknown); const char* bufParamRefusal(const Program&, const std::string& src); bool accessorMayBeOverridden(const std::map<std::string, ClassDecl*>&, const std::string&); bool nativeMemoryField(const std::map<std::string, ClassDecl*>&, const std::string&);   // src/codegen/ClassRefusal.cpp
bool multiDefers(const std::vector<SubDecl*>& cands); bool multiOptionalOverlap(const std::vector<SubDecl*>&); bool protoNotCandidate(const SubDecl*); std::string multiOrderRefusal(const std::vector<SubDecl*>&, const std::vector<const Program*>&,
                              int (*)(const SubDecl*));   // codegen/MultiOrder.cpp
std::string introspectionRefusal(const Program&, bool evalCut); bool introspectiveCallName(const std::string&); // codegen/Introspection.cpp
const char* routineIntrospectionRefusal(const Program&);
bool exprMayUseTopic(const Expr* e);   // Interpreter.cpp: may `e` read or write `$_`?
std::string shadowRefusal(Program& prog); std::string importClashRefusal(const Program&, const std::set<std::string>&);
bool scopedRoutineRequire(const UseStmt&);
const char* builtinRefusal(const std::string& name, bool inTopic); const char* curriedSubscriptRefusal(const Expr* e); const char* zipAssignRefusal(const Assign* a);   // codegen/Refusals.cpp, as are:
const char* methodRefusal(const MethodCall* m, bool& routineWide); bool fatalCallSite(Expr* e); bool isLeaveBlock(const Stmt* s); const char* routineRefusal(const std::vector<SubTraitSpec>& traits, const std::vector<Param>& ps, const std::string& srcText);
bool leaveReadsEarlier(const std::vector<StmtPtr>& body, size_t j,
                       const std::set<const VarExpr*>& earlyLocals);
bool pairHoldsVariable(const std::vector<ExprPtr>& args);
bool nestedSubUnsafe(const std::vector<StmtPtr>&, const SubDecl*, const std::set<std::string>&, const SubDecl*);
std::string autothreadMask(const std::vector<Param>& ps, bool block);   // codegen/Autothread.cpp

std::string nkName(NK k);   // a node kind as a fallback note names it (codegen/Refusals.cpp)
const char* sigillessSlurpyRefusal(const Program& prog); const char* pairCellRefusal(const Program&); bool exprNamesContainer(const Expr*); const char* valueBindRefusal(const std::vector<StmtPtr>&); const char* shapedStoreRefusal(const std::vector<StmtPtr>&); const char* givenRefusal(const GivenStmt*, const std::function<bool(Stmt*)>&); const Param* givenCollectionParam(const std::vector<Param>&); const char* xxRefusal(const Binary*, const std::map<std::string, const Expr*>&); const char* reduceRefusal(const Unary*);   // codegen/Refusals.cpp
bool exprHandsContainer(const Expr* e);   // InterpreterCore.cpp: does a statement's value arrive in a container
bool codegenHasWhatever(Expr* e);   // codegen/Whatever.cpp: does `e` curry over a `*` it holds
void resolveTypeConsts(Program& prog, std::map<std::string, std::string>& consts, std::set<std::string>& unresolved);   // codegen/TypeConsts.cpp: `constant N = SomeType`
bool codegenHasStarLit(Expr* e);               // …is a `*` WRITTEN in here
bool codegenCtlOnPath(const Expr* e, int depth = 0);   // …a `next`/`last`/`return` an operand can lift
bool codegenCtlWord(const Expr* e);
std::string containerNameOf(const Expr* e, char sigil);   // (InterpreterBinding.cpp: a typed store's container name)
bool codegenIsSliceSubscript(const Expr* i);   // …a subscript that names several places
std::vector<Stmt*> withLiftedClasses(Program& prog); std::string nestedClassRefusal(const Node* cd);   // codegen/NestedClass.cpp
std::string mainSigBlob(Program& prog, const std::vector<std::pair<const Param*, std::string>>& nativeWheres); const char* aotIneligible(SubDecl* d); std::set<std::string> declaredIdents(const std::string& t);   // codegen/RoutineScan.cpp
namespace {

[[noreturn]] void unsupported(const std::string& what) { throw CodegenError{what}; }
// A double as C++ source. `%.17g` alone wrote -0e0 as the Int `-0` (its sign
// lost) and Inf and NaN as `inf` and `nan`, which are not C++.
std::string cDouble(double d) {
    if (std::isnan(d)) return "std::numeric_limits<double>::quiet_NaN()";
    if (std::isinf(d)) return d < 0 ? "(-std::numeric_limits<double>::infinity())" : "std::numeric_limits<double>::infinity()";
    char nb[40]; cnum::snprintf(nb, sizeof nb, "%.17g", d);
    std::string s = nb;
    return s.find_first_of(".e") == std::string::npos ? s + ".0" : s;
}

// A pattern the embedded engine can run correctly WITHOUT the surrounding
// compiled frame. In a native binary the engine resolves variables and code
// blocks against the interpreter-side environment, while the enclosing
// program's lexicals are C++ locals it cannot see — so `/a $x c/` silently
// fails to match, and `/ a { $n = 42 } b /` silently skips the assignment
// (both measured, both the wrong kind of wrong). Until codegen can bridge
// its frame into the engine, any expression-position regex that mentions a
// program variable, an interpolated subregex, or a code block falls back to
// bundling, where the interpreter owns every scope and all of it works.
//
// Grammar rules and named-regex declarations are NOT checked: their blocks
// run in match context ($/, `make`), which lives interpreter-side and works
// natively (verified; the slim differential suite re-verifies).
//
// The scan is char-class aware (`<[…]>` contents are literal, `<[a]+[b]>`
// set arithmetic included) and escape-aware (`\$` is a literal). `$`/`^` as
// anchors, `$0` backrefs and `$<name>` capture refs are match-state, not
// program variables, and stay allowed.
void requireEngineOnlyRegex(const std::string& pat, const char* what,
                            std::set<std::string>* scalarReads = nullptr) {
    // (routine-wide: a statement handed to the interpreter on its own does not
    // carry the routine's locals the pattern names, so `sub mk { my $v = 'b';
    // regex { a $v } }` matched nothing; the whole routine stays interpreted)
    auto unsupported = [](const std::string& m) { throw CodegenError{m, /*routineWide=*/true}; };
    int cls = 0; bool esc = false;
    auto identStart = [](char c) { return ascii::isalpha((unsigned char)c) || c == '_'; };
    for (size_t i = 0; i < pat.size(); i++) {
        char c = pat[i];
        if (esc) { esc = false; continue; }
        if (c == '\\') { esc = true; continue; }
        if (cls > 0) {
            if (c == ']') {
                size_t j = i + 1;                  // `<[a]+[b]>` continues the class
                while (j < pat.size() && (pat[j] == '+' || pat[j] == '-')) j++;
                if (j < pat.size() && pat[j] == '[') { i = j; continue; }
                cls = 0;
            }
            continue;
        }
        if (c == '<' && i + 1 < pat.size()) {
            size_t j = i + 1;
            while (j < pat.size() && (pat[j] == '+' || pat[j] == '-' || pat[j] == '!' || pat[j] == '?')) j++;
            if (j < pat.size() && pat[j] == '[') { cls = 1; i = j; continue; }
            if (j < pat.size() && (pat[j] == '$' || pat[j] == '{'))
                unsupported(std::string(what) + " with an interpolated subregex (<$…>/<{…}>)");
            continue;
        }
        if (c == '{')
            unsupported(std::string(what) + " with an embedded code block ({…})");
        if ((c == '$' || c == '@' || c == '%') && i + 1 < pat.size()) {
            char n = pat[i + 1];
            if (scalarReads && c == '$' && identStart(n) && n != '_') {
                size_t end = i + 2;
                while (end < pat.size() && (ascii::isalnum((unsigned char)pat[end]) || pat[end] == '_' ||
                       ((pat[end] == '-' || pat[end] == '\'') && end + 1 < pat.size() && identStart(pat[end + 1]))))
                    end++;
                if ((end < pat.size() && (unsigned char)pat[end] >= 128) || (i && pat[i - 1] == '='))
                    unsupported(std::string(what) + " with an unsupported scalar interpolation: " + pat);
                scalarReads->insert(pat.substr(i, end - i));
                i = end - 1;
            } else if (identStart(n) || n == '*' || n == '!' || n == '.' || n == '?' ||
                       (scalarReads && (n == '^' || (unsigned char)n >= 128)))
                unsupported(std::string(what) + " that interpolates a variable (" +
                            std::string(1, c) + " — native locals live outside the engine's scope): " + pat);
        }
    }
}


// C++ string-literal escape.
std::string cesc(const std::string& s) {
    bool hasNul = s.find('\0') != std::string::npos;
    std::string o = "\"";
    bool afterHex = false; // a hex escape must not swallow a following hex-digit char
    for (unsigned char c : s) {
        bool hex = false;
        if (afterHex && ascii::isxdigit(c)) o += "\" \""; // break the literal: "\x0d" "e"
        if (c == '\\' || c == '"') { o += '\\'; o += (char)c; }
        else if (c == '\n') o += "\\n";
        else if (c == '\t') o += "\\t";
        else if (c == '\r') o += "\\r";
        else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\x%02x", c); o += b; hex = true; }
        else o += (char)c;
        afterHex = hex;
    }
    o += "\"";
    // an embedded NUL truncates char*-based construction — use the length-aware form
    if (hasNul) return "std::string(" + o + ", " + std::to_string(s.size()) + ")";
    return o;
}

// parsePod builds a tree of strings, collections and configuration values.
// Emit that tree as data, so a native executable needs no source file.
std::string podValueExpr(const Value& value) {
    auto big = [](const BigInt& n) { return "BigInt::fromString(" + cesc(n.toString()) + ")"; };
    auto decorate = [&](std::string expr) {
        std::string fields;
        if (!value.hashKind.empty()) fields += "v.hashKind = " + cesc(value.hashKind.str()) + "; ";
        if (!value.s.empty() && value.t != VT::Str && value.t != VT::Type)
            fields += "v.s = " + cesc(value.s.copyText()) + "; ";
        if (value.isList) fields += "v.isList = true; ";
        if (value.fatRat()) fields += "v.setFatRat(true); ";
        return fields.empty() ? expr : "([](Value v) { " + fields + "return v; })(" + expr + ")";
    };
    switch (value.t) {
        case VT::Bool: return value.b ? "Value::boolean(true)" : "Value::boolean(false)";
        case VT::Str: return "Value::str(" + cesc(value.s.copyText()) + ")";
        case VT::Int: return decorate("Value::bigint(" + big(value.toBig()) + ")");
        case VT::Rat: return decorate("Value::ratZ(" + big(*value.ratN()) + ", " + big(*value.ratD()) + ")");
        case VT::Num: return decorate("Value::number(" + cDouble(value.n) + ")");
        case VT::Complex: return decorate("Value::complex(" + cDouble(value.n) + ", " + cDouble(value.im()) + ")");
        case VT::Array: {
            std::string out = "Value::array({";
            for (const auto& item : *value.arr()) out += podValueExpr(item) + ", ";
            return decorate(out + "})");
        }
        case VT::Hash: {
            std::string out = "([] { Value v = Value::makeHash(); ";
            for (const auto& entry : *value.hash())
                out += "(*v.hash())[" + cesc(entry.first) + "] = " + podValueExpr(entry.second) + "; ";
            return decorate(out + "return v; }())");
        }
        case VT::Nil: return "Value::nil()";
        case VT::Any: return "Value::any()";
        case VT::Type: return "Value::typeObj(" + cesc(value.s.copyText()) + ")";
        default: unsupported("an unsupported value in native Pod data");
    }
}

// $foo / @foo -> v_foo (sigil dropped); non-identifier chars -> '_'.
// Injective byte encoding: alnum passes through, every other byte (incl. '_')
// becomes "_HH" (2 hex). So distinct Raku names never collide onto one C++
// identifier — `$a-b` (a_2db) and `$a_b` (a_5fb) stay separate, and `_` can't
// masquerade as an escaped byte.
static std::string mangleBody(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (ascii::isalnum(c)) o += (char)c;
        else { char b[4]; std::snprintf(b, sizeof b, "_%02x", c); o += b; }
    }
    return o;
}
// The initial value of a DECLARED variable. An untyped one is the bare empty
// container; a typed one has to go through the interpreter's own typedDefault, or
// `my Int @a` compiles to an Array of Mu and `my %h{Int}` loses its key type
// entirely — the declared type was simply dropped here before.
// `my @a[3;2]` — the dimension list, as a runtime ValueList. The dimensions are
// EXPRESSIONS (`my @a[$n;2]` is legal), so they are emitted, not folded here.
// Declared out of line because the emitter needs `ex()`; see shapedInit below.

static std::string declInit(const std::string& type, char sigil) {
    if (type.empty())
        return sigil == '@' ? "Value::array()" : sigil == '%' ? "Value::makeHash()" : sigil == '&' ? "Value::typeObj(\"Callable\")" : "Value::any()";
    return "rtTypedDefault(" + cesc(type) + ", '" + std::string(1, sigil) + "')";
}

// The name a placeholder declares: `$^c` (and the named `$:c`) is the block's
// `$c`, which the body may also write without the twigil once the placeholder
// is in it — the interpreter's binder defines only the bare name. "" for any
// other name (`$::x` is a package lookup, not a placeholder).
static std::string placeholderBare(const std::string& n) {
    if (n.size() > 2 && (n[1] == '^' || (n[1] == ':' && n[2] != ':'))) return n.substr(0, 1) + n.substr(2);
    return "";
}
// …so the name sets the closure analysis keys on carry both spellings
static void insertName(std::set<std::string>& s, const std::string& n) {
    s.insert(n);
    if (std::string b = placeholderBare(n); !b.empty()) s.insert(b);
}
// Whether a body's own top level declares NAME (`my $c` after `$^c`, which
// Rakudo only warns about). The placeholder and its bare name are one C++
// local, so a second declaration of it would not compile: such a routine is
// refused instead, and the program falls back to bundling.
static bool declaresAtTop(const std::vector<StmtPtr>& body, const std::string& name) {
    auto isDecl = [&](Expr* x) {
        if (x && x->kind == NK::Assign) x = static_cast<Assign*>(x)->target.get();
        return x && x->kind == NK::VarExpr && static_cast<VarExpr*>(x)->declare &&
               static_cast<VarExpr*>(x)->name == name;
    };
    for (auto& st : body) {
        if (st->kind == NK::VarDecl) {
            for (auto& n : static_cast<VarDecl*>(st.get())->names) if (n == name) return true;
        } else if (st->kind == NK::ExprStmt) {
            Expr* e = static_cast<ExprStmt*>(st.get())->e.get();
            if (isDecl(e)) return true;
            if (e && e->kind == NK::ListExpr)
                for (auto& it : static_cast<ListExpr*>(e)->items) if (isDecl(it.get())) return true;
        }
    }
    return false;
}
static void refuseRedeclaredPlaceholders(const std::vector<std::string>& phs, const std::vector<StmtPtr>& body) {
    for (auto& ph : phs)
        if (std::string b = placeholderBare(ph); !b.empty() && declaresAtTop(body, b))
            unsupported("a block that declares " + b + " beside its placeholder " + ph);
}

std::string mangleVar(const std::string& name) {
    // keep the sigil (tagged) so `$x` / `@x` / `%x` / `&x` are distinct C++ names
    char sigil = (!name.empty() && (name[0] == '$' || name[0] == '@' || name[0] == '%' || name[0] == '&')) ? name[0] : 0;
    // a placeholder is its bare name, so `$^c` and a later `$c` are one local
    // (they were two, and `$c` compiled to an outer `$c`, or to nothing)
    if (std::string b = placeholderBare(name); sigil && !b.empty()) return mangleVar(b);
    std::string body = sigil ? name.substr(1) : name;
    char tag = sigil == '@' ? 'a' : sigil == '%' ? 'h' : sigil == '&' ? 'c' : 's'; // sigilless → 's'
    return std::string("v_") + tag + mangleBody(body);
}
std::string mangleSub(const std::string& name) {
    return "u_" + mangleBody(name);
}

struct Codegen {
    std::ostringstream out;
    std::map<std::string, int> userSubs; // sub name -> arity (positional params)
    std::map<std::string, SubDecl*> subDecls_; // …and its declaration, for `&name.signature`
    std::map<const SubDecl*, std::vector<Param>> phParams_; // see sigOf

    // The parameters a sub BINDS. A sub with no written signature takes the
    // one its placeholders imply — `sub f { $^b ~ $^a }` is `($a, $b)`, bound
    // in sorted order, and `$:name` is a named parameter. The body still reads
    // them under their placeholder names, so that is what they bind as. Kept
    // beside the AST rather than written into it: a program that later falls
    // back to bundling hands the interpreter the AST as parsed.
    const std::vector<Param>& sigOf(const SubDecl* d) {
        if (!d->params.empty() || d->hadSig) return d->params;
        auto it = phParams_.find(d);
        if (it != phParams_.end()) return it->second;
        std::vector<Param> ps;
        const std::vector<std::string> phs = computePlaceholders(d->body);
        refuseRedeclaredPlaceholders(phs, d->body);
        for (auto& ph : phs) {
            if (ph.size() < 3) continue;
            Param p; p.name = ph; p.sigil = ph[0];
            if (ph[1] == ':') { p.named = true; p.namedKey = ph.substr(2); }
            ps.push_back(std::move(p));
        }
        // …and `@_` / `%_` read in the body are its `*@_` / `*%_`: without them the
        // C++ named a variable nothing declared, and `sub f { @_ }` did not build
        const unsigned implicit = bodyImplicitArgs(d->body);
        if (implicit & 1) { Param p; p.name = "@_"; p.sigil = '@'; p.slurpy = true; p.slurpyKind = 'f'; ps.push_back(std::move(p)); }
        if (implicit & 2) { Param p; p.name = "%_"; p.sigil = '%'; p.slurpy = true; ps.push_back(std::move(p)); }
        // positionals first (still sorted among themselves), then the nameds
        std::stable_partition(ps.begin(), ps.end(), [](const Param& p) { return !p.named; });
        return phParams_.emplace(d, std::move(ps)).first->second;
    }
    std::map<std::string, std::vector<int>> rwSubs; // sub name -> positional indices that are `is rw`
    // What may run while an `is rw` call holds its argument (scanRwReach). A
    // compiled call copies a variable into the argument list and back out
    // after, so the callee's `$x ~= …` found the string shared and copied all
    // of it on every call (issue #130). Moved in instead, the variable is empty
    // until the call returns — which only code that names it could notice: a
    // routine or closure reaching it from outside itself, a regex interpolating
    // it, a string spelling its name (`MY::<$s>`). Those names stay copied, and
    // so does everything when the program can look names up (EVAL, `::(…)`) or
    // holds a node this walk does not know.
    // The walk resolves each use to the declaration it names, so a closure that
    // captures one `$s` does not keep every other `$s` in the program copied.
    std::set<std::string> rwReach_;                  // by NAME: no declaration found, or spelled in a string
    std::set<const void*> rwReachDecl_;              // declarations a routine or closure reaches into
    std::map<const VarExpr*, const void*> rwUseDecl_; // each use → its declaration
    std::set<std::string> rwAmbiguous_;              // declared twice in one scope: decided by name
    std::vector<std::string> rwReachText_;   // regex and subst source: interpolated by name at run time
    struct RegexBinding {
        bool readonly = false;
        const VarExpr* cell = nullptr;
    };
    std::map<const RegexLit*, std::map<std::string, RegexBinding>> regexBindings_;
    std::set<const VarExpr*> regexCellDecls_;
    std::set<std::string> regexCellNames_;
    bool rwReachUnknown_ = false;
    void scanRwReach(const std::vector<StmtPtr>& prog) {
        // the mainline, then one per block, routine or closure entered; only a
        // routine or closure between a use and its declaration can run later
        struct Scope {
            std::map<std::string, const void*> names;
            bool routine;
            std::map<std::string, RegexBinding> regexBindings;
        };
        std::vector<Scope> scopes{{{}, false, {}}};
        std::function<void(Expr*)> ex;
        std::function<void(Stmt*)> st;
        auto body = [&](const std::vector<StmtPtr>& b) { for (auto& s : b) st(s.get()); };
        auto scoped = [&](bool routine, const std::function<void()>& fn) {
            scopes.push_back({{}, routine, {}}); fn(); scopes.pop_back();
        };
        auto block = [&](Block* b) { if (b) scoped(false, [&] { body(b->stmts); }); };
        auto declare = [&](const std::string& n, const void* id, RegexBinding binding = {}) {
            if (!scopes.back().names.emplace(n, id).second) rwAmbiguous_.insert(n);
            scopes.back().regexBindings[n] = binding;
        };
        std::function<void(const std::vector<Param>&, bool)> scanParams = [&](const std::vector<Param>& ps, bool snapshot) {
            for (auto& p : ps) {
                if (!p.name.empty())
                    declare(p.name, &p, {snapshot && p.sigil == '$' &&
                                         !p.isRw && !p.isRaw && !p.isCopy && !p.slurpy, nullptr});
                ex(p.whereExpr.get()); ex(p.litVal.get()); ex(p.defaultVal.get());
                for (auto& d : p.shapeDimExprs) ex(d.get());
                for (auto& tr : p.userTraits) ex(tr.second.get());
                if (p.subSig) scanParams(*p.subSig, snapshot && !p.isRw && !p.isRaw && !p.isCopy);
                if (p.codeSig) scanParams(*p.codeSig, false);
            }
        };
        auto params = [&](const std::vector<Param>& ps) { scanParams(ps, false); };
        auto inner = [&](const std::function<void()>& fn) { scoped(true, fn); };
        auto use = [&](const VarExpr* v) {
            const std::string& n = v->name;
            bool viaRoutine = false;   // a routine or closure lies between the use and the declaration
            for (size_t i = scopes.size(); i-- > 0;) {
                auto it = scopes[i].names.find(n);
                if (it == scopes[i].names.end()) { viaRoutine |= scopes[i].routine; continue; }
                rwUseDecl_[v] = it->second;
                if (viaRoutine) rwReachDecl_.insert(it->second);
                return;
            }
            rwReach_.insert(n);   // declared nowhere this walk saw: decided by name
        };
        // `* ~ $s` is a closure with no block written: a node with a `*`
        // operand is walked as a scope of its own, like a BlockExpr
        auto curried = [](Expr* e) {
            auto star = [](const ExprPtr& x) { return x && x->kind == NK::Whatever; };
            switch (e->kind) {
                case NK::Binary: return star(static_cast<Binary*>(e)->lhs) || star(static_cast<Binary*>(e)->rhs);
                case NK::Unary: return star(static_cast<Unary*>(e)->operand);
                case NK::MethodCall: return star(static_cast<MethodCall*>(e)->inv);
                case NK::Index: return star(static_cast<Index*>(e)->base) || star(static_cast<Index*>(e)->index);
                case NK::ChainExpr:
                    for (auto& x : static_cast<ChainExpr*>(e)->operands) if (star(x)) return true;
                    return false;
                default: return false;
            }
        };
        std::function<void(Expr*)> ex0;
        ex = [&](Expr* e) {
            if (e && curried(e)) inner([&] { ex0(e); });
            else ex0(e);
        };
        ex0 = [&](Expr* e) {
            if (!e) return;
            switch (e->kind) {
                case NK::IntLit: case NK::NumLit: case NK::BoolLit: case NK::Whatever:
                case NK::SelfTerm: case NK::NameTerm: case NK::AllomorphLit: return;
                case NK::StrLit: {
                    const std::string& v = static_cast<StrLit*>(e)->v;
                    if (v.size() > 1 && std::strchr("$@%&", v[0])) rwReach_.insert(v);
                    return; }
                case NK::InterpStr: for (auto& x : static_cast<InterpStr*>(e)->parts) ex(x.get()); return;
                case NK::VarExpr: {
                    auto* v = static_cast<VarExpr*>(e);
                    if (v->declare) {
                        const bool boxedLocal = scopes.size() > 1 && v->name.size() > 1 && v->name[0] == '$' &&
                            v->d().declScope == "my" && v->d().declType.empty() && !v->d().declDynamic;
                        declare(v->name, v, {false, boxedLocal ? v : nullptr});
                        if (v->d().declDynamic) rwAmbiguous_.insert(v->name);   // a callee reaches it as CALLER::
                    }
                    else use(v);
                    ex(v->d().declDefault.get()); ex(v->d().declShape.get()); ex(v->d().declTypeExpr.get());
                    return; }
                case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) ex(x.get()); return;
                case NK::ArrayLit: for (auto& x : static_cast<ArrayLit*>(e)->items) ex(x.get()); return;
                case NK::HashLit: for (auto& x : static_cast<HashLit*>(e)->items) ex(x.get()); return;
                case NK::Assign: ex(static_cast<Assign*>(e)->target.get()); ex(static_cast<Assign*>(e)->value.get()); return;
                case NK::Binary: ex(static_cast<Binary*>(e)->lhs.get()); ex(static_cast<Binary*>(e)->rhs.get()); return;
                case NK::Unary: ex(static_cast<Unary*>(e)->operand.get()); return;
                case NK::Call: {
                    auto* c = static_cast<Call*>(e);
                    if (c->name == "EVAL" || c->name == "EVALFILE") rwReachUnknown_ = true;
                    ex(c->callee.get());
                    for (auto& x : c->args) ex(x.get());
                    return; }
                case NK::MethodCall: {
                    auto* m = static_cast<MethodCall*>(e);
                    if (m->method == "EVAL" || m->method == "EVALFILE") rwReachUnknown_ = true;
                    ex(m->inv.get()); ex(m->methodExpr.get());
                    for (auto& x : m->args) ex(x.get());
                    return; }
                case NK::Index: ex(static_cast<Index*>(e)->base.get()); ex(static_cast<Index*>(e)->index.get()); return;
                case NK::Ternary: { auto* t = static_cast<Ternary*>(e); ex(t->cond.get()); ex(t->then.get()); ex(t->els.get()); return; }
                case NK::Range: ex(static_cast<RangeExpr*>(e)->from.get()); ex(static_cast<RangeExpr*>(e)->to.get()); return;
                case NK::Pair: ex(static_cast<PairExpr*>(e)->keyExpr.get()); ex(static_cast<PairExpr*>(e)->value.get()); return;
                case NK::BlockExpr: {
                    auto* b = static_cast<BlockExpr*>(e);
                    inner([&] { params(b->params); body(b->body); });
                    return; }
                case NK::RegexLit: {
                    auto* rx = static_cast<RegexLit*>(e);
                    rwReachText_.push_back(rx->pattern);
                    if (!rx->declKind.empty() || rx->pattern.find('$') == std::string::npos ||
                        isP5Pattern(rx->pattern) || rx->pattern.find(';') != std::string::npos) return;
                    std::set<std::string> reads;
                    try { requireEngineOnlyRegex(rx->pattern, "a regex", &reads); }
                    catch (const CodegenError&) { return; }
                    if (reads.empty()) return;
                    std::map<std::string, RegexBinding> bindings;
                    for (const auto& name : reads) {
                        for (auto frame = scopes.rbegin(); frame != scopes.rend(); ++frame) {
                            auto binding = frame->regexBindings.find(name);
                            if (binding == frame->regexBindings.end()) continue;
                            if (binding->second.readonly || binding->second.cell)
                                bindings.emplace(name, binding->second);
                            break;
                        }
                    }
                    if (bindings.size() != reads.size()) return;
                    for (const auto& [name, binding] : bindings) {
                        if (!binding.cell) continue;
                        regexCellDecls_.insert(binding.cell);
                        regexCellNames_.insert(name);
                    }
                    regexBindings_.emplace(rx, std::move(bindings));
                    return;
                }
                case NK::SubstLit:
                    rwReachText_.push_back(static_cast<SubstLit*>(e)->pattern);
                    rwReachText_.push_back(static_cast<SubstLit*>(e)->repl);
                    return;
                case NK::ChainExpr: for (auto& x : static_cast<ChainExpr*>(e)->operands) ex(x.get()); return;
                case NK::NqpOp: for (auto& x : static_cast<NqpOp*>(e)->args) ex(x.get()); return;
                default: rwReachUnknown_ = true; return;   // SymbolicRef, and whatever comes later
            }
        };
        st = [&](Stmt* s) {
            if (!s) return;
            switch (s->kind) {
                case NK::ExprStmt: ex(static_cast<ExprStmt*>(s)->e.get()); return;
                case NK::VarDecl: {
                    auto* d = static_cast<VarDecl*>(s);
                    for (auto& n : d->names) declare(n, d);
                    ex(d->init.get());
                    return; }
                case NK::SubDecl: {
                    auto* d = static_cast<SubDecl*>(s);
                    ex(d->nameExpr.get());
                    for (auto& x : d->immediateArgs) ex(x.get());
                    inner([&] {
                        scanParams(d->params, true);
                        for (auto& alt : d->altParams) params(alt);
                        body(d->body);
                        ex(d->retLiteral.get()); ex(d->deprecatedWith.get());
                        ex(d->nativeLibExpr.get()); ex(d->nativeSymExpr.get());
                    });
                    return; }
                case NK::IfStmt: {
                    auto* f = static_cast<IfStmt*>(s);
                    for (size_t k = 0; k < f->branches.size(); k++) {
                        ex(f->branches[k].first.get());
                        scoped(false, [&] {
                            if (k < f->branchVars.size()) scopes.back().regexBindings[f->branchVars[k]] = {};
                            if (!k && !f->thenVar.empty()) scopes.back().regexBindings[f->thenVar] = {};
                            if (k < f->branchParams.size()) params(f->branchParams[k]);
                            block(f->branches[k].second.get());
                        });
                    }
                    scoped(false, [&] {
                        if (!f->elseVar.empty()) scopes.back().regexBindings[f->elseVar] = {};
                        params(f->elseParams); block(f->elseBlock.get());
                    });
                    return; }
                case NK::WhileStmt: {
                    auto* w = static_cast<WhileStmt*>(s);
                    ex(w->cond.get());
                    scoped(false, [&] {
                        if (!w->var.empty()) scopes.back().regexBindings[w->var] = {};
                        params(w->params); block(w->body.get());
                    });
                    return; }
                case NK::ForStmt: {
                    auto* f = static_cast<ForStmt*>(s);
                    ex(f->list.get());
                    scoped(false, [&] {
                        scanParams(f->params, !f->rwVars);
                        for (size_t i = 0; i < f->vars.size(); ++i) {
                            const auto& name = f->vars[i];
                            const bool readonly = !f->rwVars && (i >= f->varTraits.size() || f->varTraits[i] == 0);
                            scopes.back().regexBindings[name] = {readonly, nullptr};
                        }
                        block(f->body.get());
                    });
                    return; }
                case NK::LoopStmt: {
                    auto* l = static_cast<LoopStmt*>(s);
                    ex(l->init.get()); ex(l->cond.get()); ex(l->incr.get()); block(l->body.get());
                    return; }
                case NK::RepeatStmt: { auto* r = static_cast<RepeatStmt*>(s); ex(r->cond.get()); block(r->body.get()); return; }
                case NK::Block: block(static_cast<Block*>(s)); return;
                case NK::ReturnStmt: ex(static_cast<ReturnStmt*>(s)->value.get()); return;
                case NK::LastStmt: case NK::NextStmt: case NK::RedoStmt: case NK::EmptyStmt: return;
                case NK::UseStmt: {
                    auto* u = static_cast<UseStmt*>(s);
                    ex(u->ifCond.get()); ex(u->fileExpr.get()); ex(u->argExpr.get());
                    return; }
                case NK::GivenStmt: {
                    auto* g = static_cast<GivenStmt*>(s);
                    ex(g->topic.get());
                    scoped(false, [&] {
                        if (!g->var.empty()) scopes.back().regexBindings[g->var] = {};
                        params(g->params); block(g->body.get());
                    });
                    scoped(false, [&] {
                        if (!g->elseVar.empty()) scopes.back().regexBindings[g->elseVar] = {};
                        params(g->elseParams); block(g->elseBody.get());
                    });
                    return; }
                case NK::WhenStmt: { auto* w = static_cast<WhenStmt*>(s); ex(w->cond.get()); block(w->body.get()); return; }
                case NK::ClassDecl: {
                    auto* c = static_cast<ClassDecl*>(s);
                    ex(c->nameExpr.get()); ex(c->verExpr.get()); ex(c->authExpr.get()); ex(c->apiExpr.get());
                    inner([&] {
                        params(c->roleParams);
                        for (auto& ra : c->roleArgs) for (auto& x : ra.second) ex(x.get());
                        for (auto& tr : c->userTraits) ex(tr.second.get());
                        body(c->body);
                    });
                    return; }
                case NK::EnumDecl: ex(static_cast<EnumDecl*>(s)->values.get()); return;
                case NK::NamedRegexDecl: rwReachText_.push_back(static_cast<NamedRegexDecl*>(s)->pattern); return;
                case NK::SubsetDecl: inner([&] { ex(static_cast<SubsetDecl*>(s)->where.get()); }); return;
                default: rwReachUnknown_ = true; return;
            }
        };
        body(prog);
    }
    // Can this variable be moved into an `is rw` call's argument list?
    bool rwMovable(const VarExpr* v) const {
        if (rwReachUnknown_ || v->declare || v->nativeIntRead || v->nativeNumRead || v->nativeStrRead) return false;
        const std::string& n = v->name;
        if (n.size() < 2 || n[0] != '$' || !(nameLetterAt(n, 1) || n[1] == '_')) return false;
        if (rwReach_.count(n) || rwAmbiguous_.count(n)) return false;
        auto it = rwUseDecl_.find(v);
        if (it == rwUseDecl_.end() || rwReachDecl_.count(it->second)) return false;
        for (auto& t : rwReachText_) if (t.find(n) != std::string::npos) return false;
        return true;
    }
    std::map<std::string, int> fastSubs; // -O: fixed-arity subs with direct Value params (name -> arity)
    bool optimize_ = false;              // -O codegen pass enabled
    bool evalCut_ = false;               // --slim cut eval: an EVAL only throws, so sees no topic
    std::string stepOp_;                 // set by stepLvalueExpr for the lvalueExpr it calls
    // A List KEPT from a literal holds its variables' containers — `my $m =
    // ($c, 2); $m[0] = 5` writes $c — as the interpreter's keepListContainers
    // builds it. A native variable is no such container, so a program that both
    // keeps one (keptListVar_) and writes through a subscript of something that
    // could hold it (listWriteVia_) is refused once emitted, and bundled.
    // Two ways a kept List shows its containers, so two things refuse:
    //   * a write through the List (`$m[0] = 5`) — keptListVar_ with
    //     listWriteVia_, a subscript write through anything that could hold it;
    //   * a write to what it holds, read back through it (`$c = 7; say $m`) —
    //     a name in keptNames_ that is also in writtenNames_: `$c`, or `@a`
    //     for an element `@a[0]` (written as `@a[…] = …`).
    // By NAME, across the whole program: a shadowing `$c` elsewhere refuses
    // too, which costs native speed and never correctness.
    bool keptListVar_ = false;
    bool listWriteVia_ = false;
    int keptListLine_ = 0, listWriteLine_ = 0;   // where each was first seen, for the note
    int curStmtLine_ = 0;   // the statement being emitted (an expression often carries no line)
    // curStmtLine_ set for one statement, and put back however it is left
    struct StmtLine {
        int& l; const int saved;
        StmtLine(int& line, const Stmt* s) : l(line), saved(line) { if (s && s->line) l = s->line; }
        ~StmtLine() { l = saved; }
    };
    std::set<std::string> keptNames_, writtenNames_;
    const std::vector<Param>* curParams_ = nullptr;   // the routine bodyDef is emitting
    const Stmt* unsunkStmt_ = nullptr;   // the last statement of a routine's trailing `for` body: its value is not sunk (rakudo#1360)
    // A kept list literal's `$name` (or `my $name = …`) and `@a[k]` / `%h{k}` items: what keeping it shares. Records them; true when there was one.
    bool noteKeptItems(const Expr* e) {
        if (!e || e->kind != NK::ListExpr) return false;
        bool any = false;
        for (auto& it : static_cast<const ListExpr*>(e)->items) {
            const Expr* x = it.get();
            if (x && x->kind == NK::Assign && static_cast<const Assign*>(x)->target &&
                static_cast<const Assign*>(x)->target->kind == NK::VarExpr &&
                static_cast<const VarExpr*>(static_cast<const Assign*>(x)->target.get())->declare)
                x = static_cast<const Assign*>(x)->target.get();
            if (x && x->kind == NK::Index && static_cast<const Index*>(x)->base &&
                static_cast<const Index*>(x)->base->kind == NK::VarExpr)
                x = static_cast<const Index*>(x)->base.get();     // the element's container: by its base
            if (!x || x->kind != NK::VarExpr) continue;
            const std::string& n = static_cast<const VarExpr*>(x)->name;
            if (n.size() > 1 && std::strchr("$@%", n[0]) && n != "$_" &&
                (nameLetterAt(n, 1) || n[1] == '_')) {
                keptNames_.insert(n);
                any = true;
            }
        }
        if (any) { keptListVar_ = true; if (!keptListLine_) keptListLine_ = e->line ? e->line : curStmtLine_; }
        // A module routine is not the whole program: the List it keeps may be
        // written through anywhere — another module's routine, the program —
        // and none of those writes is in view here, while its native List
        // holds values, not the containers. So it stays interpreted (it died
        // "Cannot modify an immutable List" where the interpreter wrote $c).
        if (any && moduleMode_)
            throw CodegenError{"a List that holds a variable's container, in a module routine", /*routineWide=*/true};
        return any;
    }
    // A kept List handed to a routine the program does not compile — a
    // module's, or one reached through a Code value — may be written through
    // there, where noteIndexWrite cannot look: the program's native Lists hold
    // values, so the call counts as such a write (and the program is bundled,
    // where the interpreter builds the List with its containers).
    int keptForeignLine_ = 0;
    void noteKeptToForeign(const std::vector<ExprPtr>& args) {
        for (auto& a : args) {
            const Expr* x = a.get();
            if (x && x->kind == NK::Pair) x = static_cast<const PairExpr*>(x)->value.get();   // `:l(($a, $b))` too
            if (x && x->kind == NK::ListExpr && static_cast<const ListExpr*>(x)->parenned && noteKeptItems(x))
                if (!keptForeignLine_) keptForeignLine_ = x->line ? x->line : curStmtLine_ ? curStmtLine_ : 1;
        }
    }
    // `my $m = (…)` / `$m := (…)` / `my \m = (…)` / `@o[0] = (…)`: the
    // assignment keeps the List (as the interpreter's evalAssign marks it)
    void noteKeptList(const Assign* a) {
        if (!a->target || (a->op != "=" && a->op != ":=")) return;
        if (a->target->kind == NK::Index) { noteKeptItems(a->value.get()) || noteKeptEnds(a->value.get()); return; }
        if (a->target->kind != NK::VarExpr) return;
        const std::string& tn = static_cast<const VarExpr*>(a->target.get())->name;
        if (!tn.empty() && (tn[0] == '$' || ascii::isalpha((unsigned char)tn[0]) || tn[0] == '_'))
            noteKeptItems(a->value.get()) || noteKeptEnds(a->value.get()) || noteBoundElems(a, tn);
    }
    // …and `my \x = @a[1]` / `$s := @a[0, 2]` binds @a's elements' containers
    // (the interpreter's slot aliases and sliceAlias), which a write to @a
    // shows; the native name holds values
    bool noteBoundElems(const Assign* a, const std::string& tn) {
        if (!a->value || a->value->kind != NK::Index || (a->op != ":=" && tn[0] == '$')) return false;
        auto* ix = static_cast<const Index*>(a->value.get());
        if (!ix->base || ix->base->kind != NK::VarExpr || !ix->adverb.empty()) return false;
        const std::string& n = static_cast<const VarExpr*>(ix->base.get())->name;
        if (n.size() < 2 || (n[0] != '@' && n[0] != '%')) return false;
        keptNames_.insert(n);
        keptListVar_ = true;
        if (!keptListLine_) keptListLine_ = a->line ? a->line : curStmtLine_;
        if (moduleMode_)
            throw CodegenError{"a name bound to an element's container, in a module routine", /*routineWide=*/true};
        return true;
    }
    // …and `my $h = @a.head(2)` / `.tail(2)` keeps a Seq of @a's elements (the
    // interpreter's keepEndsContainers), which a write to @a, or one through a
    // subscript of what holds the Seq, shows; the native Seq holds values
    bool noteKeptEnds(const Expr* e) {
        if (!e || e->kind != NK::MethodCall) return false;
        auto* m = static_cast<const MethodCall*>(e);
        if ((m->method != "head" && m->method != "tail") || m->args.size() != 1 || !m->inv) return false;
        if (m->inv->kind == NK::VarExpr && static_cast<const VarExpr*>(m->inv.get())->name.rfind('@', 0) == 0)
            keptNames_.insert(static_cast<const VarExpr*>(m->inv.get())->name);
        keptListVar_ = true;
        if (!keptListLine_) keptListLine_ = e->line ? e->line : curStmtLine_;
        if (moduleMode_)
            throw CodegenError{"a Seq that holds an array's elements, in a module routine", /*routineWide=*/true};
        return true;
    }
    // a write to a variable (not its declaration): what a kept List would show
    void noteVarWrite(const Expr* t) {
        if (t && t->kind == NK::VarExpr && !static_cast<const VarExpr*>(t)->declare)
            writtenNames_.insert(static_cast<const VarExpr*>(t)->name);
    }
    // A subscript write whose base is `base`: through a scalar, a sigilless name
    // or an `@` parameter it may reach a kept List. Into a SLURPY parameter's
    // element it is refused outright: `*@a` holds the caller's containers (the
    // interpreter's bindSlurpyContainers) — `f($x)` writes $x, `f(1)` refuses —
    // and the native Array holds copies that took any write.
    void noteIndexWrite(const Expr* base) {
        auto via = [&] {
            listWriteVia_ = true;
            if (!listWriteLine_) listWriteLine_ = base && base->line ? base->line : curStmtLine_;
        };
        if (!base || base->kind != NK::VarExpr) { via(); return; }
        const std::string& n = static_cast<const VarExpr*>(base)->name;
        if (n.empty()) return;
        writtenNames_.insert(n);   // `@a[0] = 10` writes the container `(@a[0], 3)` shares
        if (n[0] == '@' && curParams_)
            for (const Param& p : *curParams_)
                if (p.name == n) {
                    if (p.slurpy) throw CodegenError{"a write into an element of a slurpy parameter", /*routineWide=*/true};
                    via();
                    return;
                }
        if (n[0] == '$' || ascii::isalpha((unsigned char)n[0]) || n[0] == '_') via();
    }
    std::set<std::string> enumKeys;      // enum value names (bound as globals)
    std::set<std::string> enumTypes;     // the program's enum type names: `E(1)` is the enum's CALL-ME
    std::set<std::string> classNames;    // user class/role names (resolve as type objects)
    std::set<std::string> labelNames;    // statement labels (Program::labelNames): a bare `L` is the Label
    std::map<std::string, ClassDecl*> classDecls_; // name → declaration, for ancestry questions
    std::set<std::string> multiNames;    // names that are multi subs (dispatched at runtime)
    std::map<std::string, const SubDecl*> multiProtos_;  // …and each group's proto, whose pod is the group's .WHY

    // A user-declared operator routine's emitted dispatcher, or "" when the
    // program declares none by that name AT THE TOP LEVEL. `name` is the Raku
    // spelling of the routine — `infix:<+>`, `prefix:<->`.
    //
    // The whole cost of operator overloading in compiled code is gated on
    // opDeclared below: a program that overloads nothing emits exactly what it
    // emitted before, byte for byte.
    std::string userOpFn(const std::string& name) const {
        if (!multiNames.count(name) && !userSubs.count(name)) return "";
        return mangleSub(name);
    }
    // The operator names the program binds OTHER than as a top-level routine: a
    // nested `sub infix:<+>`, a `my &infix:<+>`, an `&infix:<+>` parameter, a
    // `use`d module's export (scanUserOps). For a module routine, every one its
    // module graph declares (AotNames::ops), none of them resolved here.
    std::set<std::string> lexOps_;
    void scanUserOps(Program& prog, const std::map<std::string, std::vector<SubDecl*>>& multiCands);
    // Whether something in reach of SOME site replaces the built-in `name` over
    // core operands too: one of the above, or a plain top-level sub. Every lane
    // that computes an operator itself asks this. A top-level MULTI is not such
    // a thing: scanUserOps refuses one with a candidate over core types, so what
    // is left is over the program's own classes, and an Int-guarded lane never
    // meets one of those.
    bool opShadows(const std::string& name) const {
        return lexOps_.count(name) || (userSubs.count(name) && !multiNames.count(name));
    }
    // …and whether the built-in can be emitted at all without asking
    bool opDeclared(const std::string& name) const { return opShadows(name) || multiNames.count(name); }
    // Whether `op` is a metaoperator over an infix the program declares: `R-`,
    // `Z+`, `X~`, `!==`, `>>+<<`, `«*»`, and stacks of them. The metaops are the
    // runtime's (applyArith, rtReduce), which know nothing of compiled routines,
    // so one over a routine in scope is refused rather than answered with the
    // built-in — a multi's included: the interpreter's metaops take its
    // candidates for an object operand, which no compile-time test can rule
    // out. A false positive (a word op that merely starts with R, Z or X) costs
    // a refusal, never an answer.
    bool metaOverDeclared(const std::string& op) {
        static const char* const kHyper[] = {">>", "<<", "\xC2\xBB", "\xC2\xAB"};
        std::string s = op;
        for (int guard = 0; guard < 8 && s.size() > 1; guard++) {
            size_t n = 0;
            for (const char* h : kHyper)
                if (s.size() > 2 && s.compare(0, 2, h) == 0) { n = 2; break; }
            if (!n && (s[0] == 'R' || s[0] == 'Z' || s[0] == 'X' || s[0] == '!')) n = 1;
            if (!n) return false;
            s.erase(0, n);
            for (const char* h : kHyper)
                if (s.size() > 2 && s.compare(s.size() - 2, 2, h) == 0) { s.erase(s.size() - 2); break; }
            if (opHere("infix:<" + s + ">")) return true;
        }
        return false;
    }
    // Whether a routine or binding of `name` answers for the operator at THIS
    // site: one in scope (lexOpValue), a top-level routine, or — in a module
    // routine, which cannot tell — any its module graph declares
    bool opHere(const std::string& name) {
        return (moduleMode_ && lexOps_.count(name)) || !lexOpValue(name).empty() || !userOpFn(name).empty();
    }
    // The Value of the innermost operator binding this site can see, or "" for
    // none: an `&infix:<op>` variable or parameter in scope, a lexical sub, a
    // top-level `my &infix:<op>`, a module's export (in the runtime env, where
    // the import put it). A top-level ROUTINE is not one of these — it is a C++
    // function, and userOpFn names it.
    std::string lexOpValue(const std::string& name) {
        if (!lexOps_.count(name)) return "";
        if (codeVars.count(name) || topVars_.count("&" + name)) return mangleVar("&" + name);
        if (envSubs.count(name) || moduleExports_.count(name)) return "RT.dynVar(" + cesc("&" + name) + ")";
        return "";
    }
    // `target op= rhs` through the user's routine where this site can reach
    // one, with evalAssign's decisions (which are not evalBinary's: an object
    // operand takes whatever binding has the name and swallows what it raises)
    // — or "" for the built-in lanes. Both operands are bound once: the built-in
    // lanes name the target twice already, and a third use would have turned a
    // side-effecting target into two evaluations.
    // (`written` names the routine: `×=` is `infix:<×>`'s, whose built-in is `*`)
    std::string userOpAssign(Expr* tgt, const std::string& written, const std::string& binop, const std::string& rhs) {
        const std::string nm = "infix:<" + written + ">";
        if (!opDeclared(nm)) return "";
        refuseModuleOp(nm);
        const bool multiDim = tgt->kind == NK::Index && static_cast<Index*>(tgt)->multiDim;
        const bool native = tgt->kind == NK::VarExpr &&
                            (static_cast<VarExpr*>(tgt)->nativeIntRead || static_cast<VarExpr*>(tgt)->nativeNumRead);
        std::string upd;
        if (std::string f = lexOpValue(nm); !f.empty())
            upd = "rtValueInfixInto(RT, " + f + ", " + cesc(binop) + ", __ua, __ub)";
        else if (multiNames.count(nm)) {
            // over the program's own classes only (scanUserOps), which a native
            // never holds; the AT-POS/ASSIGN-POS form asks rtUserInfix itself
            if (multiDim || native) return "";
            upd = "if (!rtUserInfixInto(" + userOpPtr(userOpFn(nm)) + ", __ua, __ub)) applyArithInto(" +
                  cesc(binop) + ", __ua, __ub)";
        }
        else if (!userOpFn(nm).empty())
            upd = "rtUserInfixPlainInto(" + userOpPtr(userOpFn(nm)) + ", " + cesc(binop) + ", __ua, __ub)";
        else return "";
        if (multiDim || native)
            unsupported("`" + binop + "=` into a " + std::string(multiDim ? "multi-dimensional element" : "native scalar") +
                        " through the program's own " + nm);
        return "([&]()->Value&{ Value& __ua = " + lvalueExpr(tgt) + "; Value __ub = " + rhs + "; " + upd +
               "; return __ua; }())";
    }
    // A module routine meets every declared spelling without knowing which
    // binding is in reach, so the statement goes to the interpreter instead
    void refuseModuleOp(const std::string& name) {
        if (moduleMode_) unsupported("the operator " + name + ", which this program or a module it uses declares");
    }
    // Binary `op` over the emitted operands, through the user's routine where
    // this site can reach one and with evalBinary's decisions about when it
    // answers — or "" when none is in reach and the built-in stands.
    // (`written` names the routine, as above; `op` is the built-in's spelling)
    std::string userInfixCall(const std::string& written, const std::string& op, const std::string& L,
                              const std::string& R) {
        const std::string nm = "infix:<" + written + ">";
        if (!opDeclared(nm)) return "";
        refuseModuleOp(nm);
        if (std::string f = lexOpValue(nm); !f.empty())
            return "rtValueInfix(RT, " + f + ", " + cesc(op) + ", " + L + ", " + R + ")";
        if (!userOpFn(nm).empty())
            return std::string(multiNames.count(nm) ? "rtUserInfix(" : "rtUserInfixPlain(") +
                   userOpPtr(userOpFn(nm)) + ", " + cesc(op) + ", " + L + ", " + R + ")";
        return "";
    }
    // The call expression for it, as a plain function pointer. A lambda rather
    // than `&u_…` because the emitted routine may take `ValueList` or
    // `ValueList&` (an `is rw` parameter) and may carry an -O fast-signature
    // overload beside it; one adapter resolves all three at the call site.
    std::string userOpPtr(const std::string& fn) const {
        return "+[](ValueList __a)->Value{ return " + fn + "(__a); }";
    }

    // The built-in prefix operators, emitted against whatever expression `x`
    // names. Split out from the Unary case so that the user-overload path can
    // emit the SAME built-in against a temporary — the fallback has to be the
    // expression that was there before, not a re-derivation of it.
    std::string prefixBuiltin(Unary* u, const std::string& x) {
        if (u->op == "!" || u->op == "not") return "Value::boolean(!RT.boolify(" + x + "))";
        if (u->op == "?")  return "Value::boolean(RT.boolify(" + x + "))";
        if (u->op == "-")  return nativeNumericStatic(u) ? "rtNativeNeg(" + x + ")"
                                                         : "rtNeg(RT, " + x + ")";
        if (u->op == "+")  return "rtPlus(RT, " + x + ")";
        if (u->op == "~")  return "Value::str(rtInterpStr(" + x + "))";   // `~$obj` asks its .Str
        if (u->op == "+^") return "rtPrefixBitNot(" + x + ")";                     // bitwise NOT
        if (u->op == "?^") return "Value::boolean(!RT.boolify(" + x + "))";        // boolean NOT (xor form)
        if (u->op == "^")  return "rtPrefixUpto(" + x + ")";                       // ^N = 0..^N
        // %(...) hash composer; a Match is its named captures (`%<x>`), as the
        // interpreter's ctx% arm has it — a hash built from it died "Odd number"
        if (u->op == "ctx%")
            return "RT.hashContext(RT.deproxy(" + x + "))";   // (the interpreter's routine)
        if (u->op == "ctx%{}") return "rtObjHash(" + x + ")";  // :{ ... } object hash
        if (u->op == "decont") // `$x<>` — the value, out of its item container
            return "([&]()->Value{ Value _v = " + x +
                   "; if (_v.t==VT::Array||_v.t==VT::Hash||_v.t==VT::Range) _v.itemized=false; return _v; }())";
        if (u->op == "ctx$") // $(...) — an array or a hash becomes one non-flattening item
            return "itemizedScalar(" + x + ")";
        if (u->op == "ctx@") // @(...) — one-level list context, of an item too (`@($x)`); a Match's positionals (`@<x>`)
            return "RT.listContext(RT.deproxy(" + x + "))";   // (the interpreter's routine: an undefined item is `(Any,)`)
        if (u->op == "|") return "rtSlipShallow(" + x + ")"; // |x in value position: one-level marker
        unsupported("prefix operator '" + u->op + "'");
    }
    std::string self_;                   // C++ expr for `self` inside a method ("" outside)
    std::string curClass_;   // the class whose method is being emitted: its `self!p` is `!Class::p` (rakudo#2663)
    std::vector<std::string> topics;  // stack of C++ var names bound to $_
    int tmp = 0;
    std::string gensym(const char* p) { return std::string(p) + std::to_string(tmp++); }
    void line(int ind, const std::string& s) { out << std::string(ind * 4, ' ') << s << "\n"; }

    std::string arityCheck_;   // the rtArityCheck subDef hands bodyDef for the routine it emits
    bool tailResets_ = false;   // some block's value arrives in a container: a routine's tail clears the flag (tailValue)
    std::set<std::string> sigilless_;   // `my \x`, `-> \x`, `sub f(\x)` declared as C++ locals: the bare term `x` reads one
    std::set<std::string> codeVars; // `my &name = …` seen so far — calls go through the Value

    // The read-only parameters in scope: a plain `$p` of a routine or a pointy
    // loop (`for @a -> $x`), which a native local would otherwise let the body
    // overwrite where Rakudo and the interpreter die. A write to one is
    // refused (checkWritable) at every site that stores into a variable.
    std::set<std::string> readonlyVars_;
    std::set<std::string> bareParams_;   // typed read-only `$` parameters: a `for` over one walks its .list
    bool rwDirect_ = false;   // the next bindParams is a top-level sub's, whose rw slots its calls copy back
    void markParams(const std::vector<Param>& ps) {
        for (const Param& p : ps) {
            if (p.name.size() < 2) continue;
            const std::string bare = placeholderBare(p.name);   // `$x` writes `$^x` too
            // (a typed one is bound with no Scalar around it, as the binder binds it)
            if (p.name[0] == '$' && !p.type.empty() && p.type != "Any" && p.type != "Mu" && !p.isRw && !p.isCopy && !p.isRaw)
                bareParams_.insert(p.name);
            else bareParams_.erase(p.name);
            if (p.name[0] == '$' && !p.isRw && !p.isCopy && !p.isRaw && !p.slurpy && !p.invocant &&
                p.name[1] != '!' && p.name[1] != '.') {
                readonlyVars_.insert(p.name);
                if (!bare.empty()) readonlyVars_.insert(bare);
            } else {
                readonlyVars_.erase(p.name);
                if (!bare.empty()) readonlyVars_.erase(bare);
            }
        }
    }
    // A pointy block's lone variable, `if X -> $t`, `with X -> $t`, `given X ->
    // $t`: bound as the interpreter binds it (rtPointyBind), and a `$` one is a
    // read-only parameter for the block, a write to which is refused. The
    // caller keeps readonlyVars_ (ReadonlyScope) across the block.
    std::string pointyVar(const std::string& name, const std::string& v) {
        if (name.size() > 1 && name[0] == '$' && name[1] != '!' && name[1] != '.') readonlyVars_.insert(name);
        if (name[0] != '$' && name[0] != '@' && name[0] != '%') return declVar(name, v);
        return declVar(name, v) + "; rtPointyBind(RT, " + mangleVar(name) + ", '" + name[0] + "')";
    }
    struct ReadonlyScope {
        Codegen* g; std::set<std::string> saved;
        explicit ReadonlyScope(Codegen* c) : g(c), saved(c->readonlyVars_) {}
        ~ReadonlyScope() { g->readonlyVars_ = std::move(saved); }
    };
    void checkWritable(Expr* e) {
        if (!e || e->kind != NK::VarExpr) return;
        auto* v = static_cast<VarExpr*>(e);
        if (!v->declare && readonlyVars_.count(v->name))
            throw CodegenError{"a write to the read-only parameter " + v->name, /*routineWide=*/true};
    }

    // `&?ROUTINE`: the Code value of the routine being emitted, innermost
    // last, or "" where the emitter has no such value to name (a method, a
    // multi candidate, a lexical or anonymous sub). A plain block pushes
    // nothing: inside it, `&?ROUTINE` is still the routine around it.
    std::vector<std::string> routineRef_;
    const SubDecl* outerRoutine_ = nullptr;   // the routine whose body is being emitted (nestedSubUnsafe)
    struct RoutineScope {
        Codegen* g; std::set<std::string> sigillessOut;   // (a routine's own sigilless names end with it)
        RoutineScope(Codegen* c, const std::string& ref) : g(c), sigillessOut(c->sigilless_) { g->routineRef_.push_back(ref); }
        ~RoutineScope() { g->routineRef_.pop_back(); g->sigilless_ = std::move(sigillessOut); }
    };
    // One entry per routine body being emitted: set when a `return` inside one
    // of its BLOCKS is (rtReturnFrom aims it at the routine's frame), so the
    // routine opens that frame (RtRoutineFrame) — routines without such a
    // block pay nothing.
    std::vector<char> frameUse_;
    // `do { }` / `try { }` blocks open in the routine being emitted: each is a
    // C++ lambda called in place, so a `return` in one leaves the routine the
    // same way as one in a block closure
    int iife_ = 0;
    // compiled `try` blocks around here in this routine: use fatal (fatalCallSite, failCall)
    int tryHere_ = 0;
    const Expr* fatalSkip_ = nullptr;   // the call being wrapped (ex)
    struct FrameScope {
        Codegen* g; int savedIife, savedTry;
        explicit FrameScope(Codegen* c) : g(c), savedIife(c->iife_), savedTry(c->tryHere_) { g->frameUse_.push_back(0); g->iife_ = g->tryHere_ = 0; }
        ~FrameScope() { g->frameUse_.pop_back(); g->iife_ = savedIife; g->tryHere_ = savedTry; }
        bool used() const { return g->frameUse_.back() != 0; }
    };
    // `fail` in a ROUTINE returns its Failure from that routine (rtFailRoutine;
    // the builtin, seeing no routine frame of the interpreter's, threw it as
    // `die`); in a BLOCK closure of one it is aimed at the routine's frame, as
    // a `return` there is (rtFailFrom). "" where the builtin stands: outside
    // any routine, and in a module routine, which runs in the interpreter's.
    std::string failCall(const std::string& vl) {
        // a module routine's own `fail` is the builtin's, which sees its frame;
        // one in a BLOCK of it is aimed at that frame, as a `return` there is
        const std::string fatal = tryHere_ ? ", true)" : ")";
        if (moduleMode_)
            return !nestKinds_.empty() && nestKinds_.back() == 'b' ? "rtFailAt(RT, " + vl + ", __fid, __env" + fatal : "";
        if (routineRef_.empty() || frameUse_.empty()) return "";
        if (nestKinds_.empty() || nestKinds_.back() != 'b') return "rtFailRoutine(RT, " + vl + fatal;
        frameUse_.back() = 1;
        return "rtFailFrom(RT, " + vl + ", __fid, __flive" + fatal;
    }
    // A routine's `$/` and `$!` are its own, begin as Nil, and are what the
    // blocks written in it set and read, wherever those are called from. While
    // a body is emitted, `magicEnv_` is the C++ name of the scope that holds
    // them ("nullptr": the mainline's), and `pro` is what the body opens with:
    // nothing where it cannot touch either.
    std::string magicEnv_ = "nullptr";
    MagicFacts magicFacts_;
    struct MagicScope {
        Codegen* g; std::string saved, pro;
        MagicScope(Codegen* c, const std::vector<StmtPtr>& body, const std::vector<Param>* ps) : g(c), saved(c->magicEnv_) {   // a routine's
            if (g->touchesMagic(body, ps, false)) open("RtMagicScope __ms(RT);", "__ms");
        }
        MagicScope(Codegen* c, BlockExpr* be) : g(c), saved(c->magicEnv_) {   // …an anonymous one's, or a block's
            if (be->isSub || startBody(be)) { if (g->touchesMagic(be->body, &be->params, false)) open("RtMagicScope __ms(RT);", "__ms"); }
            else if (g->touchesMagic(be->body, &be->params, true)) open("RtMagicIn __ms(RT, " + saved + ");", "__ms");
        }
        MagicScope(Codegen* c, Node* e) : g(c), saved(c->magicEnv_) {   // …or an expression's that runs as a block
            if (codegenTouchesMagic(e, g->magicFacts_, g->boundSpecials.count("$/") > 0, g->boundSpecials.count("$!") > 0))
                open("RtMagicIn __ms(RT, " + saved + ");", "__ms");
        }
        ~MagicScope() { g->magicEnv_ = std::move(saved); }
        void open(const std::string& decl, const char* var) {
            pro = "    " + decl + " const std::shared_ptr<Env>& __menv = " + var + ".env; (void)__menv;\n";
            g->magicEnv_ = "__menv";
        }
        // a `start`'s body declares its own two (the parser's), whatever scope it is written in
        static bool startBody(const BlockExpr* be) {
            auto own = [&](size_t i, const char* nm) {
                if (i >= be->body.size() || be->body[i]->kind != NK::ExprStmt) return false;
                const Expr* e = static_cast<const ExprStmt*>(be->body[i].get())->e.get();
                return e && e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->declare && static_cast<const VarExpr*>(e)->name == nm;
            };
            return own(0, "$!") && own(1, "$/");
        }
    };
    bool touchesMagic(const std::vector<StmtPtr>& body, const std::vector<Param>* ps, bool inherit) const {
        bool m = inherit && boundSpecials.count("$/"), e = inherit && boundSpecials.count("$!");
        if (ps) for (auto& p : *ps) { if (p.name == "$/") m = true; if (p.name == "$!") e = true; }
        for (auto& s : body) if (codegenTouchesMagic(s.get(), magicFacts_, m, e)) return true;
        if (ps) for (auto& p : *ps)
            for (Expr* x : {p.defaultVal.get(), p.whereExpr.get()}) if (x && codegenTouchesMagic(x, magicFacts_, m, e)) return true;
        return false;
    }
    static std::string framePrologue() {
        return "RtRoutineFrame __rf(RT); const uint64_t __fid = __rf.id; "
               "const std::shared_ptr<bool> __flive = __rf.live;\n";
    }
    // A return aimed at a frame (a `return` or `fail` in a block, rtReturnFrom)
    // goes past every routine that is not that frame: an unframed one is never
    // it, and caught it all the same — `sub q { ap({ fail "z" }); … }` returned
    // the Failure from ap, and q sank it and died.
    // The `--> T` a compiled routine applies on every way out (retWrap), or ""
    // for none to apply: none written, a native (the interpreter checks none:
    // a boxed value has no native tag), Mu or Any, or a name codegen cannot
    // tell is a type — a constant naming one, a type capture, a parameterized
    // type — which the interpreter resolves in the routine's scope. A module
    // routine's call is the interpreter's, which applies it (checkRetType).
    std::string retCheckOf(const std::string& rt) const {
        if (rt.empty() || moduleMode_) return "";
        auto known = [&](std::string t) {
            if (t.size() > 2 && t[t.size() - 2] == ':') t.resize(t.size() - 2);   // `Numeric:D`
            static const std::set<std::string> kContainer = {"Positional", "Array", "List", "Associative", "Hash", "Map"};
            if (size_t br = t.find('['); br != std::string::npos && t.back() == ']' && kContainer.count(t.substr(0, br)))
                t.resize(br);   // (`Positional[Int]`: the interpreter's check reads the parameter)
            return !t.empty() && t.find_first_of("[(:\x01") == std::string::npos &&
                   (isKnownTypeName(t) || isNativeTypeName(t) || classNames.count(t));
        };
        // (Mu bare takes everything; `Mu:U`, `Any` and `Any:D` are checked)
        // (a top-level `constant Num-ish = Numeric` names the type it holds)
        if (auto tc = typeConsts_.find(retTypeName(rt)); tc != typeConsts_.end() && known(tc->second))
            return retCheckOf(tc->second + rt.substr(tc->first.size()));
        if (retTypeName(rt) == "Mu" && !retTypeSmiley(rt) && !retTypeCoerces(rt)) return "";   // (`--> Any` refuses a Junction)
        if (!known(retTypeName(rt))) return "";
        if (retTypeCoerces(rt) && !retTypeCoerceFrom(rt).empty() && !known(retTypeCoerceFrom(rt))) return "";
        return rt;
    }
    // …and `bodyText` — a routine body's statements, its ReturnEx catch
    // included — so wrapped: what it returns, by any `return`, is checked
    std::string retWrap(const std::string& rt, const std::string& bodyText) {
        const std::string ck = retCheckOf(rt);
        if (ck.empty()) return bodyText;
        Param tp; tp.type = retTypeSmiley(ck) == 'U' ? std::string() : retTypeName(ck);
        const std::string rv = gensym("__rv"), rc = gensym("__rc");
        // (into a local the return elides, and the Callable built on the slow
        // path alone: a value moved through a parameter, and the static's
        // guard, cost a `--> Num` sub 40%)
        return "    Value " + rv + " = [&]() -> Value {\n" + bodyText + "    }();\n"
               "    if (!rtTypedFast(" + rv + ", " + std::string(typedFastCode(tp)) + ")) {\n"
               "        static const Callable& " + rc + " = rtRetCallable(" + cesc(ck) + ");\n"
               "        " + rv + " = RT.checkRetType(" + rc + ", std::move(" + rv + "));\n"
               "    }\n"
               "    return " + rv + ";\n";
    }
    static std::string routineCatch(bool framed) {
        return framed ? "catch (ReturnEx& __r) { if (__r.target && __r.target != __fid) throw; return __r.v; }"
                      : "catch (ReturnEx& __r) { if (__r.target) throw; return __r.v; }";
    }

    // The top-level class and enum declarations the pre-pass registered. One
    // anywhere else (inside a sub or a block) is emitted by nothing at all.
    std::set<const Stmt*> topDecls_;

    // A declaration whose container the native backend does not model: the
    // element type of `my Int @a` (`.^name`, the store checks), and the traits
    // that change what a store means. Compiled as a plain variable, each of
    // these answered differently from the interpreter and Rakudo.
    static bool isSliceSubscript(const Expr* i) { return codegenIsSliceSubscript(i); }   // (codegen/Whatever.cpp)
    static bool nativeArrayType(const std::string& t) { return t == "int" || t == "int64" || t == "num" || t == "num64"; }
    // Every `@` name the program declares a full-width native array, in any
    // scope: an element read or a statement store of one takes the
    // packed-aware helpers (rtIndexGetP, rtIndexStore). A name native in one
    // scope and plain in another takes them in both, which costs the plain one
    // a test: the helpers answer for any array. The kind: 'i' (int), 'n'
    // (num), '?' when the name is declared both ways.
    std::map<std::string, char> nativeArrays_;
    // …and those of any native element type (`int8`, `uint`, `str`): what a
    // routine compiled in module mode judges its element stores by
    // (nativeElemTarget), as the program's declarations reach it through
    // AotNames
    std::set<std::string> nativeElemNames_;
    // …and the `@` names declared otherwise (`my @a`, `my Int @a`): an array
    // of such a name is never native (a declaration cannot be bound to one)
    std::set<std::string> plainArrays_;
    void collectNativeArrays(const std::vector<StmtPtr>& ss) { for (auto& s : ss) collectNativeArrays(s.get()); }
    void collectNativeArrays(const Stmt* s) {
        if (!s) return;
        auto decl = [&](const Expr* x) {
            if (!x || x->kind != NK::VarExpr) return;
            auto* v = static_cast<const VarExpr*>(x);
            if (!v->declare || v->name.size() < 2 || v->name[0] != '@') return;
            const std::string& t = v->d().declType;
            if (isNativeScalarDecl(t) || t == "str") nativeElemNames_.insert(v->name);
            else plainArrays_.insert(v->name);
            if (nativeArrayType(t)) {
                const char k = t[0] == 'i' ? 'i' : 'n';
                auto it = nativeArrays_.emplace(v->name, k).first;
                if (it->second != k) it->second = '?';
            }
        };
        switch (s->kind) {
            case NK::ExprStmt: {
                const Expr* e = static_cast<const ExprStmt*>(s)->e.get();
                decl(e && e->kind == NK::Assign ? static_cast<const Assign*>(e)->target.get() : e);
                return;
            }
            case NK::Block: collectNativeArrays(static_cast<const Block*>(s)->stmts); return;
            case NK::IfStmt: {
                auto* f = static_cast<const IfStmt*>(s);
                for (auto& br : f->branches) if (br.second) collectNativeArrays(br.second->stmts);
                if (f->elseBlock) collectNativeArrays(f->elseBlock->stmts);
                return;
            }
            case NK::WhileStmt: if (auto* b = static_cast<const WhileStmt*>(s)->body.get()) collectNativeArrays(b->stmts); return;
            case NK::LoopStmt: if (auto* b = static_cast<const LoopStmt*>(s)->body.get()) collectNativeArrays(b->stmts); return;
            case NK::ForStmt: if (auto* b = static_cast<const ForStmt*>(s)->body.get()) collectNativeArrays(b->stmts); return;
            case NK::SubDecl: collectNativeArrays(static_cast<const SubDecl*>(s)->body); return;
            case NK::ClassDecl: collectNativeArrays(static_cast<const ClassDecl*>(s)->body); return;
            default: return;
        }
    }
    bool nativeArrayBase(const Expr* e) const {
        if (!e || e->kind != NK::VarExpr) return false;
        auto* v = static_cast<const VarExpr*>(e);
        return !v->declare && nativeArrays_.count(v->name);
    }
    // An element of an array that may be native as the target of a store (one
    // subscript, not `*`): the Index, else null. Every store into one goes
    // through rtElemStoreN, which converts, wraps or refuses as the
    // interpreter's does; the element's place (rtIndexRef) takes anything.
    // `ask` is set where the array may as well not be native: there the store
    // asks it first (rtNatArr), and one that is not takes the store as it was
    // (in module mode, the kept List's item checked among the rest). That is
    // every store in module mode, whose names are the whole module's; a
    // parameter's array, or one under a name no plain declaration has (a
    // block's parameter); an attribute's; and one a `$` variable holds. An
    // array declared native is known to be one; one declared plain never is.
    Index* nativeElemTarget(Expr* e, bool& ask, bool step = false) {   // (a step: `$b[*-1]--`, `@a[0][0]++` too)
        ask = false;
        if (!e || e->kind != NK::Index) return nullptr;
        auto* ix = static_cast<Index*>(e);
        if (ix->isHash || ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() || !ix->index ||
            isSliceSubscript(ix->index.get()))   // (a `*-1` one is resolved where it is used, starKey)
            return nullptr;
        if (step && ix->base && ix->base->kind == NK::Index) return ask = true, ix;
        auto* bv = ix->base && ix->base->kind == NK::VarExpr ? static_cast<VarExpr*>(ix->base.get()) : nullptr;
        if (!bv || bv->declare || bv->name.size() < 2) return nullptr;
        const std::string& n = bv->name;
        if (n[0] == '$') return ask = true, ix;
        if (n[0] != '@') return nullptr;
        if (!moduleMode_ && nativeArrayBase(bv)) return ask = hasStarLit(ix->index.get()), ix;   // (a `*-1` one: its own place)
        bool param = false;
        if (curParams_) for (const Param& p : *curParams_) param = param || p.name == n;
        if (moduleMode_ || param || n[1] == '!' || n[1] == '.' || !plainArrays_.count(n)) return ask = true, ix;
        return nullptr;
    }
    std::string starKey(Index* ix, const std::string& k = "__k") { return hasStarLit(ix->index.get()) ? k + " = rtStarKey(__b, " + k + "); " : ""; }   // (`$b[*-1] = 3`)
    // …and whether a `for` over `e` may hand out a native array's elements,
    // by the same knowledge: an array declared plain here never does, nor does
    // a literal list or Range (the loop then pays no per-element tag check)
    bool mayBeNativeArray(Expr* e) {
        if (!e || e->kind == NK::ListExpr || e->kind == NK::Range || e->kind == NK::IntLit) return false;
        if (e->kind != NK::VarExpr) return true;
        auto* v = static_cast<VarExpr*>(e);
        const std::string& n = v->name;
        if (n.size() < 2 || n[0] == '%' || n[0] == '&') return false;
        if (n[0] != '@' || moduleMode_ || nativeArrayBase(v)) return true;   // (a `$` may hold one)
        bool param = false;
        if (curParams_) for (const Param& p : *curParams_) param = param || p.name == n;
        return param || n[1] == '!' || n[1] == '.' || !plainArrays_.count(n);
    }
    // …its element stepped: the value the step answers (the old one for a postfix)
    std::string nativeElemStep(Index* ix, bool ask, bool up, bool postfix) {
        noteIndexWrite(ix->base.get());
        const std::string base = lvalueExpr(ix->base.get());
        const std::string step = std::string("rtStep(_o, ") + (up ? "true" : "false") + ", [&]() -> Interpreter& { return RT; })";
        const std::string star = starKey(ix);   // (a Buf's resolves its own)
        const std::string native = "if (rtIsBuf(__b)) return bufElemStep(RT, __b, __k, " + cesc(up ? "++" : "--") + ", " +
            (postfix ? "true" : "false") + "); " + star + "Value _o = rtIndexGetP(__b, __k); Value _n = rtElemStoreN(RT, __b, __k, " +   // (a Buf's
            step + ", '+'); " + (postfix ? "return rtStepOld(std::move(_o));" : "return _n;");   //  byte steps as the interpreter's)
        const std::string other = !ask ? "" : " " + star + "Value& _r = rtIndexRef(__b, __k, false, " +   // (not native after all)
            cesc(std::string(postfix ? "postfix" : "prefix") + ":<" + (up ? "++" : "--") + ">") +
            "); Value _o = _r; _r = " + step + "; " + (postfix ? "return rtStepOld(std::move(_o));" : "return _r;");
        return "([&]()->Value{ Value& __b = " + base + "; Value __k = " + ex(ix->index.get()) + "; " +
               (ask ? "if (rtNatArr(RT, __b)) { " + native + " }" + other : native) + " }())";
    }
    static void refuseDeclTraits(const VarExpr* v, bool stateTail = false) {
        // (a `start`'s own two are never emitted: its scope is made with them)
        if (v->name == "$/" || v->name == "$!") unsupported("a `my " + v->name + "`");
        const std::string& n = v->name;
        // `state $n` (and the anonymous `$++`) keeps its value across runs of
        // its block; a C++ local is made afresh each time — `for ^2 { state $n;
        // say $n++ }` printed 0 0 — and `(state $n)++` / `@a[$++]` named a
        // local nothing declared, failing the whole C++ build
        if (v->d().declScope == "state" && !stateTail) unsupported("a `state` variable");
        if (n == "$_") unsupported("a declared `$_` (the topic reads ignored it)");
        // (a full-width native array compiles: rtNativeArrayNew, its words kept)
        if (!n.empty() && (n[0] == '@' || n[0] == '%') && !v->d().declType.empty() &&
            !(n[0] == '@' && nativeArrayType(v->d().declType)))
            unsupported("a typed " + std::string(1, n[0]) + " variable (my " + v->d().declType + " " + n + ")");
        if (v->d().declDefault) unsupported("an `is default` variable");
        if (!v->d().declCoerce.empty()) unsupported("a coercion-typed variable");
        if (!v->d().containerIs.empty() || !v->d().containerOf.empty()) unsupported("a container-type trait on a variable");
        // a `$` variable's `:D`/`:U` and `where` are asked by each store into it
        // (scalarStore); a native's, a dynamic's, an `@`'s or a `%`'s are not,
        // nor a `where` that reads another variable (whereInlinable)
        const bool boxed = plainScalarName(n) && (v->d().declType.empty() || nominalDeclType(v->d().declType));
        if ((v->d().declSmiley == 'D' || v->d().declSmiley == 'U') && !boxed) unsupported("a `:D`/`:U` variable");
        if ((v->d().declWhereExpr || v->d().declHasWhere) && (!boxed || !whereInlinable(v->d().declWhereExpr)))
            unsupported("a `where`-constrained variable");
    }
    // A `$` variable's checks besides its type, by its declaration: its own, or
    // the one the parser resolved a use to (VarDeclInfo::readSmiley, readWhereOwn)
    static char varSmiley(const VarExpr* v) {
        const char s = v->declare ? v->d().declSmiley : v->lexResolved ? v->d().readSmiley : 0;
        return s == 'D' || s == 'U' ? s : 0;
    }
    static const Expr* varWhere(const VarExpr* v) {
        return v->declare ? v->d().declWhereExpr : v->lexResolved ? v->d().readWhereOwn.get() : nullptr;
    }
    static bool constrainedVar(const Expr* e) {
        auto* v = e && e->kind == NK::VarExpr ? static_cast<const VarExpr*>(e) : nullptr;
        return v && (varSmiley(v) || varWhere(v));
    }
    // …a write that would skip them, refused: the routine runs interpreted
    static void refuseConstrainedWrite(const Expr* e, const char* what) {
        if (constrainedVar(e)) unsupported(std::string(what) + " into a `:D`/`:U` or `where` variable");
    }
    // A `where` a store can ask inline (whereTest): one that reads nothing but
    // the value — `*` or `$_`, literals and type names, operators, calls and
    // method calls of those, and a block of one such expression. One that reads
    // another variable is asked in the scope that declared it.
    static bool whereInlinable(const Expr* e) {
        if (!e) return false;
        auto all = [](const std::vector<ExprPtr>& xs) {
            for (auto& x : xs) if (!whereInlinable(x.get())) return false;
            return true;
        };
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: case NK::Whatever:
            case NK::NameTerm: case NK::RegexLit: return true;
            case NK::VarExpr: return static_cast<const VarExpr*>(e)->name == "$_" && !static_cast<const VarExpr*>(e)->declare;
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                return whereInlinable(b->lhs.get()) && whereInlinable(b->rhs.get());
            }
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                return u->op != "++" && u->op != "--" && u->op != "do" && whereInlinable(u->operand.get());
            }
            case NK::ChainExpr: return all(static_cast<const ChainExpr*>(e)->operands);
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                return whereInlinable(t->cond.get()) && whereInlinable(t->then.get()) && whereInlinable(t->els.get());
            }
            case NK::Range: {
                auto* r = static_cast<const RangeExpr*>(e);
                return whereInlinable(r->from.get()) && whereInlinable(r->to.get());
            }
            case NK::Call: return !static_cast<const Call*>(e)->callee && all(static_cast<const Call*>(e)->args);
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                return !m->methodExpr && !m->mutate && whereInlinable(m->inv.get()) && all(m->args);
            }
            case NK::ListExpr: return all(static_cast<const ListExpr*>(e)->items);
            case NK::BlockExpr: {   // `{ $_ %% 2 }`
                auto* b = static_cast<const BlockExpr*>(e);
                if (!b->params.empty() || b->isSub || b->isPointy || b->body.size() != 1 || !b->body[0] ||
                    b->body[0]->kind != NK::ExprStmt)
                    return false;
                const Expr* x = static_cast<const ExprStmt*>(b->body[0].get())->e.get();
                return x && !hasWhatever(const_cast<Expr*>(x)) && whereInlinable(x);
            }
            default: return false;
        }
    }

    // `$Foo::greeting` — a package-qualified name lives in a package's stash,
    // which a program's C++ locals and globals are not: reaching varRef, it
    // became a reference to a local nothing declares, and the C++ compiler
    // failed the whole build instead of bundling. A module routine resolves
    // it through its frame (rtAotOuter), so only the program refuses it.
    void refusePackageVar(const std::string& name) {
        if (!moduleMode_ && name.find("::") != std::string::npos && !topVars_.count(name))
            unsupported("a package-qualified variable '" + name + "'");
    }

    int wcDepth = 0;               // nesting level of WhateverCode closures (0 = not in one)
    std::vector<int> wcArity;      // per-level count of `*` slots consumed

    // Builtin calls go through a per-name pointer resolved ONCE at startup
    // (skipping callBuiltin's per-call name hash + map lookup). Names are
    // collected here as call sites are emitted; transpileToCpp emits the
    // `__bfN` declarations and the one-time resolution after all code has
    // been generated. rtCallB falls back to the by-name path on null.
    std::map<std::string, int> usedBuiltins_; // name -> __bfN id

    // Names a `no strict` region auto-vivifies (DeclCheck::findLaxVars). Each is
    // declared NOWHERE in the unit, so there is no C++ local to name: every
    // reference compiles to a slot in the live environment instead. `laxKnown_`
    // is false when the check could not finish (EVAL and friends), which makes
    // a `no strict` unit fall back to bundling rather than emit a local for a
    // name the pass may not have seen.
    std::set<std::string> laxVars_;
    bool laxKnown_ = true;
    // A variable reference: a C++ local, unless the unit auto-vivifies the name.
    std::string varRef(const std::string& name) {
        // a native routine's native local, read by a statement emitted boxed:
        // the value the boxed code would hold (planNative)
        if (nrMode_) if (const NrVar* nv = nrLocal(name)) return nrBox(NrT{nv->c, nv->k, true});
        if (laxVars_.count(name)) return "RT.laxVarRef(" + cesc(name) + ")";
        if (moduleMode_) {
            aotRefs_.insert(name);
            // the slot, dereferenced at each use: the interpreter can promote
            // it to a shared cell during the call (an `is rw` argument binding
            // it), and then the Value it held lives behind the cell
            if (aotFree_.count(name)) return "(*__f" + mangleVar(name) + "->deref())";
        }
        return mangleVar(name);
    }

    // ---- module routines (transpileModuleRoutine, AotModules.h) ----
    //
    // A module routine's body compiled on its own: the interpreter has already
    // bound its signature into a frame, so its parameters are read out of that
    // frame and every name it does not declare itself is an OUTER name — a
    // module-level variable, a sub, a class-body `my` — reached through the
    // frame's scope chain at entry. Those names are emitted as `(*__fv_…)`, a
    // pointer bound once per call; the first of the two passes collects them.
    bool moduleMode_ = false;
    std::set<std::string> aotRefs_;   // every name varRef was asked for (pass one)
    std::set<std::string> aotFree_;   // the outer names (pass two)
    // A bareword, `&name` or sub call the routine resolves BY NAME: the slot
    // its lexical scope holds, bound at entry (rtAotOuterOpt). A closure the
    // routine hands to another module's routine runs under THAT routine's
    // frame, where a by-name lookup found that module's names or none — a
    // `my constant` read wrongly, a private sub undefined (#240 #242). A null
    // slot (frame-local, or not in scope) keeps the by-name lookup.
    std::set<std::string> aotOpt_;
    std::string aotSlot(const std::string& n) { aotOpt_.insert(n); return "__o" + mangleVar(n); }
    std::set<std::string> whereScalars_;   // AotNames::whereScalars
    std::map<std::string, const SubsetDecl*> inlineSubsets_;   // AotNames::subsets (inlineSubsets)
    std::set<std::string> callEnvNames_;   // sub names a call resolves through the env
    std::set<std::string> rwSubNames_, rwMethodNames_;   // see AotNames
    std::set<std::string> aotTypeNames_;   // types the module graph declares (AotNames::types)

    // ---- bare core type names (NameTerm) ----
    // What the parser saw this unit declare (Program::declaredTypeNames /
    // declaredTermNames, typeNamesOpaque) and its source text: set by
    // transpileToCpp only, so a module routine never takes the shortcut below.
    const Program* prog_ = nullptr;
    std::string srcText_;
    bool readsPod_ = false;
    // Does the source bind `n` as a routine or a sigilless term anywhere —
    // `sub n`, `&n`, `\n`, `constant n`, `term:<n>`? A text scan, so it says yes
    // to a mention in a comment or a string too, which only costs the shortcut.
    bool srcBindsName(const std::string& n) const {
        auto identCh = [](char c) { return ascii::isalnum((unsigned char)c) || c == '_'; };
        static const char* const kDecl[] = {"sub", "method", "submethod", "multi", "proto", "only",
                                            "constant", "regex", "token", "rule"};
        for (size_t at = srcText_.find(n); at != std::string::npos; at = srcText_.find(n, at + 1)) {
            const size_t end = at + n.size();
            // the whole identifier: `Int-ish` and `Intx` are other names
            if (end < srcText_.size() && (identCh(srcText_[end]) ||
                ((srcText_[end] == '-' || srcText_[end] == '\'') && end + 1 < srcText_.size() &&
                 (ascii::isalpha((unsigned char)srcText_[end + 1]) || srcText_[end + 1] == '_'))))
                continue;
            if (at == 0) continue;
            const char before = srcText_[at - 1];
            if (before == '&' || before == '\\' || before == '<') return true;   // &n, \n, term:<n>
            if (identCh(before) || before == '-' || before == '\'') continue;
            // a declarator, then whitespace, then the name
            size_t k = at;
            while (k > 0 && ascii::isspace((unsigned char)srcText_[k - 1])) k--;
            if (k == at) continue;
            for (const char* d : kDecl) {
                const size_t dl = std::strlen(d);
                if (k >= dl && srcText_.compare(k - dl, dl, d) == 0 && (k == dl || !identCh(srcText_[k - dl - 1])))
                    return true;
            }
        }
        return false;
    }
    // A core type name (`Int`, `Any`, `Str`) this program binds nowhere — no
    // type, sub, constant or sigilless term of that name here, and none that a
    // module it uses exports — resolves the same way on every evaluation. Its
    // site then asks rtNameTerm once, where every evaluation walked the scope
    // chain twice and a page of string tests (~200 ns a mention).
    bool stableNameTerm(const std::string& n) const {
        if (!prog_ || srcText_.empty() || prog_->typeNamesOpaque || n == "Empty" || !isKnownTypeName(n))
            return false;
        if (prog_->declaredTypeNames.count(n) || prog_->declaredTermNames.count(n)) return false;
        if (moduleExports_.count(n) || callEnvNames_.count(n) || envSubs.count(n)) return false;
        return !srcBindsName(n);
    }
    // A call argument a callee's `is rw` parameter could write back into.
    static bool writableArg(Expr* a) {
        if (a && a->kind == NK::Unary && static_cast<Unary*>(a)->op == "|") a = static_cast<Unary*>(a)->operand.get();
        return a && (a->kind == NK::VarExpr || a->kind == NK::Index);
    }
    void refuseRwCall(const std::set<std::string>& names, const std::string& name, const std::vector<ExprPtr>& args) {
        if (!moduleMode_ || !names.count(name)) return;
        for (auto& a : args) if (writableArg(a.get())) { checkWritable(a.get()); unsupported("a call that may write back through an `is rw` parameter"); }
    }
    std::set<std::string> aotLocals_; // the C++ locals the routine declares (pass two; see delegateStmt)
    std::string aotPreamble_;         // file-scope data the routine's code refers to
    std::string aotTag_;              // unique per routine, for those symbols
    int aotBlobN_ = 0;
    std::vector<int> aotDelegated_;   // the source line of each statement handed to the interpreter
    // The closures being emitted, innermost last: 'b' a block (`return` inside
    // belongs to the routine around it), 's' a sub (its own `return` boundary).
    std::vector<char> nestKinds_;
    struct Nest {
        Codegen* g;
        Nest(Codegen* g_, char k) : g(g_) { g->nestKinds_.push_back(k); }
        ~Nest() { g->nestKinds_.pop_back(); }
    };
    // inside a native closure, which may run after the routine's frame is gone
    bool inClosure() const { return !nestKinds_.empty() || wcDepth > 0; }

    // A subtree the native body cannot evaluate faithfully on its own — an
    // attribute, whose rules (private-slot shadowing, `$.x` as a method call,
    // native-memory objects) live in the interpreter. Serialized here, read
    // back once at run time, and evaluated by the interpreter in the frame.
    std::string delegateNode(Expr* e) {
        Program p;
        auto es = std::make_unique<ExprStmt>();
        es->e.reset(e);
        p.stmts.push_back(std::move(es));
        std::string blob;
        try { blob = serializeAst(p); } catch (...) { blob.clear(); }
        static_cast<ExprStmt*>(p.stmts[0].get())->e.release();   // the AST still owns it
        if (blob.empty()) unsupported("a subtree the serializer declines");
        std::string sym = "__aotb_" + aotTag_ + "_" + std::to_string(aotBlobN_++);
        std::ostringstream d;
        d << "static const unsigned char " << sym << "[] = {";
        for (size_t i = 0; i < blob.size(); i++)
            d << (i % 24 == 0 ? "\n    " : "") << (unsigned)(unsigned char)blob[i] << ",";
        d << "\n};\n";
        aotPreamble_ += d.str();
        return "([]() -> Expr* { static Expr* const __n = rtAotNode(" + sym + ", sizeof " + sym +
               "); return __n; }())";
    }

    // Names a `use`d module exports (`is export`). Resolving a call by name at
    // compile time is exactly what a module export defeats: the interpreter's
    // evalCall checks the environment BEFORE the builtin table, so an exported
    // `sub val` wins over the built-in `val` — while compiled code called the
    // built-in, because the cached pointer meant the env lookup never happened.
    // Calls to these names go through callEnvFirst instead (and skip -O's direct
    // named-builtin calls, which bypass even the pointer).
    std::set<std::string> moduleExports_; bool dynImports_ = false;   // (AotNames::dynImports)
    // Every routine name the program declares anywhere — a sub in a block or a
    // class body, a `my rule`, a `&f` parameter. A call this backend resolves
    // to none of its own (userSubs, envSubs, codeVars…) goes to the built-in
    // table, which does not have it: `do { sub f {…}; f() }` or a method's
    // call to its class's `sub helper` died "Undefined routine" at run time.
    // Such a call refuses instead, and the program bundles.
    std::set<std::string> hiddenRoutines_;
    bool litBound_ = false;   // emitting a multi candidate: its dispatcher checks a literal parameter (and threads no junction)

    std::string builtinCall(const std::string& name, const std::string& vl) {
        // `callframe`, `samewith`, `react`, an EVAL under a native topic (Refusals.cpp)
        if (const char* why = builtinRefusal(name, !topics.empty() && !evalCut_)) throw CodegenError{why, /*routineWide=*/true};
        // (no built-in: "Undefined routine"; nor delegable, its undo is the routine's exit)
        if (name == "temp" || name == "let") throw CodegenError{"`" + name + "`", /*routineWide=*/true};
        // `@a >>[&op]<< @b`, `@a.grep(…)»++`: evalCall's own arms (shapes, the containers it steps; as `++«`)
        if (name.rfind("hyper-", 0) == 0) unsupported(name[6] == 'w' ? "a hyper over a bracketed operator" : "a hyper postfix");
        if (!moduleMode_ && hiddenRoutines_.count(name) && !moduleExports_.count(name))
            unsupported("a call to `" + name + "`, declared where this site cannot reach it");
        // (the `&name` key is built once per call site, not on every call)
        if (moduleExports_.count(name) || callEnvNames_.count(name))
            return (moduleMode_ ? "RT.callAmpAt(" + aotSlot("&" + name) + ", " : std::string("RT.callEnvFirstAmp(")) +
                   "([]() -> const std::string& { static const std::string __k = " +
                   cesc("&" + name) + "; return __k; }()), " + vl + ")";
        // A Test call reports its line ("# Failed test at FILE line N") from the
        // interpreter's current line, which native code never writes otherwise:
        // every compiled failure said line 0. So a Test call sets it first.
        auto atLine = [&](std::string call) {
            if (curStmtLine_ <= 0 || !testExports().count(name)) return call;
            return "(RT.restoreTestLine(" + std::to_string(curStmtLine_) + "), " + call + ")";
        };
        // resolved in place, once; a closure (run where its routine's imports are out of sight) takes its lexical `&name` first (#307)
        if (moduleMode_)
            return atLine((inClosure() || dynImports_ ? "RT.callAmpOrB(" + aotSlot("&" + name) + ", " : std::string("rtCallB(RT, ")) + "([&]() -> const BuiltinFn* { static const BuiltinFn* const __p = RT.builtinPtr(" +
                          cesc(name) + "); return __p; }()), " + cesc(name) + ", " + vl + ")");
        auto it = usedBuiltins_.emplace(name, (int)usedBuiltins_.size()).first;
        return atLine("rtCallB(RT, __bfp" + std::to_string(it->second) + ", " + cesc(name) + ", " + vl + ")");
    }

    // Emit statements produced by `emit` into a fresh buffer and return them.
    std::string capture(const std::function<void()>& emit) {
        std::ostringstream tmp;
        std::swap(out, tmp);   // out is now empty; tmp holds prior content
        struct Restore {
            std::ostringstream& out;
            std::ostringstream& previous;
            ~Restore() { std::swap(out, previous); }
        } restore{out, tmp};
        emit();
        return out.str();
    }

    static bool hasWhatever(Expr* e) { return codegenHasWhatever(e); }   // (codegen/Whatever.cpp)

    static bool hasStarLit(Expr* e) { return codegenHasStarLit(e); }   // (codegen/Whatever.cpp)
    // Which dispatch a written binary operator gets: the plain one where a `*` is
    // present to compose, the value-site one where none is and a whateverish
    // operand can only have arrived as a value.
    // An operator emitted as applyArith(op, …), which the run-time dispatch
    // must know: `[R//]=`, `==>` or `^fff^` reached it and the binary died
    // "Unsupported operator" where the interpreter, lowering it itself, did not.
    static const std::string& knownOp(const std::string& op) {
        if (op != "||" && op != "&&" && op != "//" && op != "," && !arithOpKnown(op))
            unsupported("the operator `" + op + "` here");
        return op;
    }
    static const char* starFn(Binary* b) {
        return (hasStarLit(b->lhs.get()) || hasStarLit(b->rhs.get())) ? "applyArith" : "applyArithValue";
    }

    // A regex literal is the Regex OBJECT wherever its value is taken, as the
    // interpreter's eval has it (evalValueOf, the RegexLit case): `/…/` and
    // `rx/…/`, but never `m//`, which matches `$_` wherever it is written. ex()
    // gives the match, which is what a condition (exBool) and a statement
    // (exSunk) want; each value position asks for this instead.
    static bool rxValueLit(Expr* e) {
        return e && e->kind == NK::RegexLit && !static_cast<RegexLit*>(e)->isM;
    }
    std::string boundRegex(const RegexLit* rl) {
        auto captured = regexBindings_.find(rl);
        if (captured == regexBindings_.end()) return {};
        std::string bindings;
        for (const auto& [name, binding] : captured->second) {
            std::string value;
            if (binding.cell) {
                if (std::find(cellsLive_.begin(), cellsLive_.end(), name) == cellsLive_.end()) return {};
                value = "Value::cellHolder(__c" + mangleVar(name) + ")";
            } else {
                VarExpr v(name);
                value = ex(&v);
            }
            bindings += (bindings.empty() ? "" : ", ") + std::string("{") + cesc(name) + ", " + value + "}";
        }
        return "RT.regexWithBindings(" + cesc(rl->pattern) + ", {" + bindings + "})";
    }
    std::string rxValue(Expr* e) {
        auto* rl = static_cast<RegexLit*>(e);
        if (std::string bound = boundRegex(rl); !bound.empty()) return bound;
        requireEngineOnlyRegex(rl->pattern, "a regex");
        return rl->declKind.empty() ? "Value::regex(" + cesc(rl->pattern) + ")"   // (an anonymous `rule {…}` keeps its kind)
             : "([]{ Value r = Value::regex(" + cesc(rl->pattern) + "); r.hashKind = " + cesc(rl->declKind) + "; return r; }())";
    }
    std::string exVal(Expr* e) { return rxValueLit(e) ? rxValue(e) : ex(e); }
    // …and a ternary that can answer one, which a condition and a statement
    // take apart so that the regex still matches the topic there
    static bool rxTernary(Expr* e) {
        if (!e || e->kind != NK::Ternary) return false;
        auto* t = static_cast<Ternary*>(e);
        return rxValueLit(t->then.get()) || rxValueLit(t->els.get()) ||
               rxTernary(t->then.get()) || rxTernary(t->els.get());
    }
    // A statement's expression, whose value nobody reads. Sink context reaches
    // a ternary's branches, so a regex branch matches `$_`, as in Rakudo:
    // `$_ = 'abc'; False ?? /q/ !! /c/;` sets `$/`.
    std::string exSunk(Expr* e, bool branch = false) {   // (a parenthesized branch is a value, not sunk)
        if (branch && e && e->inParens) return exVal(e);
        if (!rxTernary(e) || e->inParens) return ex(e);
        auto* t = static_cast<Ternary*>(e);
        return "(" + exBool(t->cond.get()) + " ? (" + exSunk(t->then.get(), true) + ") : (" + exSunk(t->els.get(), true) + "))";
    }
    // Whether a Regex VALUE holds is a match against the topic, and the
    // runtime's boolify reads the interpreter's `$_`, which is not the topic
    // a compiled loop holds natively. So where one is asked for its truth on
    // the spot, the truth is the match exBool emits: `for <xa yb> { say $_ if
    // /a/ && /b/ }` printed both, judged against the program's `$_`.
    static bool rxTruthy(Expr* e) { return rxValueLit(e) || rxTernary(e); }
    // …and as `&&`/`||`'s left side it is the VALUE handed on, with that
    // truth set in `t`: `(True ?? /b/ !! /a/) && 'y'` is the Regex for "xa"
    std::string exValTruth(Expr* e, const std::string& t) {
        if (rxTernary(e)) {
            auto* tn = static_cast<Ternary*>(e);
            return "(" + exBool(tn->cond.get()) + " ? (" + exValTruth(tn->then.get(), t) + ") : (" +
                   exValTruth(tn->els.get(), t) + "))";
        }
        if (rxValueLit(e)) return "((" + t + " = " + exBool(e) + "), " + rxValue(e) + ")";
        return "([&]()->Value{ Value _v = " + ex(e) + "; " + t + " = RT.boolify(_v); return _v; }())";
    }

    // Expression in value position: a `*`-bearing expression becomes a WhateverCode closure.
    std::string exArg(Expr* e) {
        // A regex literal in argument position is the Regex object (not a $_
        // match) — but `m//` is the match: `my $m = m/b/` stored the Regex
        if (rxValueLit(e)) return rxValue(e);
        // A LONE `*` is the Whatever VALUE, not a curry: `my $w = *`, `f(*)` and
        // `@a[*]` all hand over the star itself, and Rakudo composes only when an
        // OPERATOR is written around it. Curried, it became a one-argument
        // identity closure, so `$w.WHAT` said `(Sub)` and every `$x ~~ Whatever`
        // test a library makes answered False.
        if (e->kind == NK::Whatever) return ex(e);
        // (the sequence op consumes `*` itself — hasWhatever already answers
        // false for all four `...` forms, so no special case is needed here)
        if (!hasWhatever(e)) return ex(e);
        if (const char* why = curriedSubscriptRefusal(e)) throw CodegenError{why, /*routineWide=*/false};
        wcDepth++; wcArity.push_back(0);
        std::string an = "__w" + std::to_string(wcDepth);
        MagicScope __ms{this, static_cast<Node*>(e)};
        std::string body = ex(e);
        int arity = wcArity.back();
        wcDepth--; wcArity.pop_back();
        std::string mk = "Value::closure([=](ValueList& " + an + ")->Value{ " + __ms.pro + "return " + body + "; })";
        // It is a WhateverCode, and saying so is not cosmetic: the flag is how a
        // subscript knows `*-1` counts from the end, how `.map`/`.sort` read the
        // arity, and what `~~ WhateverCode` and `.WHAT` answer. Only the
        // multi-`*` form used to carry it, so `my $i = *-1; @a[$i]` read element
        // ONE and `(* < 1).WHAT` said `(Sub)`.
        return "([&]()->Value{ Value _c = " + mk + "; _c.code()->ciM().isWhateverCode = true; "
               "_c.code()->ciM().whateverArity = " + std::to_string(arity < 1 ? 1 : arity) + "; return _c; }())";
    }

    static bool isSlip(Expr* e) { return e->kind == NK::Unary && static_cast<Unary*>(e)->op == "|" && !static_cast<Unary*>(e)->postfix; }
    std::string argList(const std::vector<ExprPtr>& args, bool natElems = false) {
        std::string s;
        for (size_t i = 0; i < args.size(); i++) {
            if (i) s += ", ";
            // A |slip in a list literal splices ONE level via listToArray — nested
            // arrays stay single elements (rtSlipShallow marks, doesn't flatten).
            // Deep flattening is call-arg semantics (argsVL/rtSpreadArg), not this.
            // (natElems: a List literal keeps a native element native, natElemArg)
            s += isSlip(args[i].get()) ? "rtSlipShallow(" + ex(static_cast<Unary*>(args[i].get())->operand.get()) + ")"
                 : natElems ? natElemArg(args[i].get(), exArg(args[i].get())) : exArg(args[i].get());
        }
        return s;
    }
    // An element of a native array goes out as the native it holds, as the
    // interpreter's evalArgs hands it on (rtNatElem; nativeIndexTag)
    std::string natElemArg(Expr* e, std::string code) {
        if (e->kind != NK::Index) return code;
        auto* ix = static_cast<Index*>(e);
        if (ix->isHash || !ix->adverb.empty() || !ix->base || ix->base->kind != NK::VarExpr) return code;
        const std::string& n = static_cast<VarExpr*>(ix->base.get())->name;
        if (n.size() < 2 || n[0] != '@') return code;
        return "rtNatElem(RT, " + ex(ix->base.get()) + ", " + code + ")";
    }
    // A NATIVE parameter's family, as a multi dispatches on it (rtNatArg): 'i' a
    // signed int, 'u' an unsigned one, 'n' a num; 0 for anything else, `str` too
    static char natParamKind(const std::string& t) {
        if (t == "num" || t == "num32" || t == "num64") return 'n';
        if (t == "int" || t == "int8" || t == "int16" || t == "int32" || t == "int64" || t == "atomicint") return 'i';
        if (t == "uint" || t == "uint8" || t == "uint16" || t == "uint32" || t == "uint64" || t == "byte") return 'u';
        return 0;
    }
    static int natParamCount(const SubDecl* s) {
        int n = 0;
        for (auto& p : s->params) if (!p.invocant && !p.named && !p.slurpy && natParamKind(p.type)) n++;
        return n;
    }
    // Two candidates with natives of ONE family but different widths at one
    // position (`int8` beside `int`) are equally narrow, and the interpreter
    // calls a native argument's call ambiguous: it decides such a group
    static bool nativeWidthTie(const std::vector<SubDecl*>& cands) {
        auto natAt = [](const SubDecl* s) {
            std::vector<const Param*> v;
            for (auto& p : s->params) if (!p.invocant && !p.named && !p.slurpy) v.push_back(&p);
            return v;
        };
        for (size_t x = 0; x < cands.size(); x++)
            for (size_t y = x + 1; y < cands.size(); y++) {
                auto a = natAt(cands[x]), b = natAt(cands[y]);
                for (size_t i = 0; i < a.size() && i < b.size(); i++)
                    if (natParamKind(a[i]->type) && natParamKind(a[i]->type) == natParamKind(b[i]->type) &&
                        a[i]->type != b[i]->type) return true;
            }
        return false;
    }
    // An argument expression: a syntactic `k => v` / `:k(v)` with an identifier key
    // is a NAMED argument (mirrors evalArgs, through the shared syntacticNamedPair:
    // a quoted key or parens around the pair make it positional); everything
    // else is exArg.
    std::string emitArg(Expr* a) {
        if (a->kind == NK::ListExpr && static_cast<ListExpr*>(a)->parenned) noteKeptItems(a);
        if (a->kind == NK::Pair) {
            auto* pr = static_cast<PairExpr*>(a);
            if (!pr->keyExpr && syntacticNamedPair(pr)) { // f('a' => 1), f((a => 1)) stay positional
                std::string val = pr->value ? exArg(pr->value.get()) : "Value::boolean(true)";
                return "rtNamedPair(" + cesc(pr->key) + ", " + val + ")";
            }
        }
        return natElemArg(a, exArg(a));
    }
    // Full ValueList expression for call arguments; |slips spread positionally
    // (arrays/ranges) or as named args (hashes), like the interpreter's evalArgs.
    std::string argsVL(const std::vector<ExprPtr>& args) {
        // `|*.list` is not a slip of an argument: the `*` curries the whole
        // `|…`, so the argument is the WhateverCode `{ |.list }` (exArg makes
        // it). Spread, it handed `.map` the Whatever itself (#243).
        auto isSlipArg = [](Expr* a) { return isSlip(a) && !hasWhatever(static_cast<Unary*>(a)->operand.get()); };
        bool anySlip = false;
        for (auto& a : args) if (isSlipArg(a.get())) anySlip = true;
        if (!anySlip) {
            std::string s;
            for (size_t i = 0; i < args.size(); i++) { if (i) s += ", "; s += emitArg(args[i].get()); }
            return rereadItems(args, "ValueList{" + s + "}", true, [&](Expr* t) { return natElemArg(t, ex(t)); });
        }
        std::string o = "([&]()->ValueList{ ValueList __as;";
        for (auto& a : args) {
            if (isSlipArg(a.get())) o += " rtSpreadArg(__as, " + ex(static_cast<Unary*>(a.get())->operand.get()) + ", true);";
            else o += " __as.push_back(" + emitArg(a.get()) + ");";
        }
        return o + " return __as; }())";
    }

    // Expression in boolean context (if/while/ternary conditions). A plain
    // comparison emits a native-bool helper directly, skipping the Bool Value +
    // RT.boolify round-trip; anything else falls back to RT.boolify.
    std::string exBool(Expr* e) {
        // -O int lane: an all-int comparison (or `%%`) evaluates guard-checked in
        // raw int64; on any guard/domain failure the boxed form below re-evaluates.
        if (optimize_) {
            Lane L;
            std::string c = laneBool(e, L);
            if (!c.empty()) {
                std::string out = "([&]() -> bool { do { ";
                if (!L.guards.empty()) out += "if (!(" + joinAnd(L.guards) + ")) break; ";
                for (auto& s : L.steps) out += s + " ";
                out += "return " + c + "; } while (0); return " + exBoolBoxed(e) + "; }())";
                return out;
            }
        }
        return exBoolBoxed(e);
    }
    std::string exBoolBoxed(Expr* e) {
        if (e->kind == NK::Binary && !hasWhatever(e)) {
            auto* b = static_cast<Binary*>(e);
            static const std::map<std::string, std::string> cmp = {
                {"<", "rtLtB"}, {"<=", "rtLeB"}, {">", "rtGtB"}, {">=", "rtGeB"}, {"==", "rtEqB"}, {"!=", "rtNeB"},
                {"eq", "rtEqSB"}, {"ne", "rtNeSB"}, {"lt", "rtLtSB"}, {"gt", "rtGtSB"}, {"le", "rtLeSB"}, {"ge", "rtGeSB"}};
            auto it = cmp.find(b->op);
            // An overloaded comparison has to go through the VALUE emission and
            // be boolified, because the rt*B family is the built-in operator
            // with an Int fast path in front of it and knows nothing about a
            // user candidate. Missing this was worse than missing the value
            // position: `while $obj < 10` kept its built-in comparison while the
            // body's `+` had become the user's, so the loop stopped terminating.
            if (it != cmp.end() && !opDeclared("infix:<" + b->written() + ">"))
                return it->second + "(" + ex(b->lhs.get()) + ", " + ex(b->rhs.get()) + ")";
        }
        // a ternary's regex branch, as a condition, matches the topic (rxTernary)
        if (rxTernary(e)) {
            auto* t = static_cast<Ternary*>(e);
            return "(" + exBool(t->cond.get()) + " ? " + exBool(t->then.get()) + " : " + exBool(t->els.get()) + ")";
        }
        // …and so does a regex on either side of `&&`/`||` (rxTruthy)
        if (e->kind == NK::Binary) {
            auto* b = static_cast<Binary*>(e);
            const bool conj = b->op == "&&" || b->op == "and", disj = b->op == "||" || b->op == "or";
            if ((conj || disj) && (rxTruthy(b->lhs.get()) || rxTruthy(b->rhs.get())) &&
                !hasWhatever(e) && !opDeclared("infix:<" + b->written() + ">"))
                return "(" + exBool(b->lhs.get()) + (conj ? " && " : " || ") + exBool(b->rhs.get()) + ")";
        }
        return "RT.boolify(" + ex(e) + ")";
    }

    // A lexical `sub f (…) { … }` inside a block becomes a native closure stored
    // in the runtime env, so calls (including self-recursive ones) resolve by name.
    // …and, -O, one with a plain signature is also called DIRECTLY where the
    // C++ scope that holds it is in reach: its name -> the weak handle on its
    // body, and its arity (hoistLexicalSubs, the Call case). Scoped like
    // envSubs, by BodyScope and DeclScope, which put it back on the way out.
    struct LexDirect { std::string weak; int arity; };
    std::map<std::string, LexDirect> lexDirect_;
    std::set<const UseStmt*> scopedRequires_;
    // a labelled native loop being emitted (loopLabels_, below)
    struct LoopLabel { std::string label, nextAt, lastAt; bool usedNext = false, usedLast = false; };
    struct BodyScope {
        Codegen* g;
        std::set<std::string> savedHoisted, savedSpecials, savedEnvSubs, savedCells, savedCodeVars, savedReads, savedReadonly;
        std::vector<std::string> savedCellsLive;
        int savedDepth;
        std::vector<LoopLabel> savedLabels;
        std::map<std::string, LexDirect> savedLexDirect;
        BodyScope(Codegen* g_, bool closure) : g(g_),
            savedHoisted(g_->hoisted), savedSpecials(g_->boundSpecials),
            savedEnvSubs(g_->envSubs), savedCells(g_->cellVars_),
            savedCodeVars(g_->codeVars), savedReads(g_->readCaptures_), savedReadonly(g_->readonlyVars_),
            savedCellsLive(g_->cellsLive_), savedDepth(g_->loopDepth_), savedLabels(std::move(g_->loopLabels_)) {
            g->loopDepth_ = 0;               // break/continue never cross a C++ function boundary
            g->loopLabels_.clear();          // …nor does a goto
            savedLexDirect = g->lexDirect_;
            if (!closure) { g->hoisted.clear(); g->boundSpecials.clear(); g->cellVars_.clear(); g->cellsLive_.clear(); }
            // a closure inherits the lexical sets (copy-in); additions are discarded on exit
        }
        ~BodyScope() {
            g->lexDirect_ = std::move(savedLexDirect);
            g->hoisted = std::move(savedHoisted);
            g->boundSpecials = std::move(savedSpecials);
            g->envSubs = std::move(savedEnvSubs);
            g->cellVars_ = std::move(savedCells);
            g->codeVars = std::move(savedCodeVars);
            g->cellsLive_ = std::move(savedCellsLive);
            g->readCaptures_ = std::move(savedReads);
            g->readonlyVars_ = std::move(savedReadonly);
            g->loopDepth_ = savedDepth;
            g->loopLabels_ = std::move(savedLabels);
        }
    };

    // Register a statement list's lexical subs at block entry, before any other
    // statement runs — mirroring the interpreter's hoistSubs (forward calls and
    // recursion resolve through the runtime env). Names enter envSubs before any
    // body is emitted so mutually-recursive subs call each other via the env.
    void hoistLexicalSubs(const std::vector<StmtPtr>& stmts, int ind, bool programTop = false) {
        std::set<std::string> imports;
        if (!programTop && !moduleMode_) {
            for (auto& st : stmts) {
                if (st->kind != NK::UseStmt) continue;
                auto* require = static_cast<UseStmt*>(st.get());
                if (!scopedRoutineRequire(*require)) continue;
                for (const auto& name : require->importArgs) {
                    if (!imports.insert(name).second)
                        unsupported("repeated require bindings in the same scope");
                    if (codeVars.count(name.substr(1)) || envSubs.count(name.substr(1)))
                        unsupported("a require binding shadowing a lexical routine");
                    // A closure declared before the require must observe the
                    // eventual binding, so it captures the slot as a cell.
                    const bool added = cellVars_.insert(name).second;
                    line(ind, declVar(name, "Value::typeObj(\"Callable\")") + ";");
                    if (added) cellVars_.erase(name);
                }
                scopedRequires_.insert(require);
            }
        }
        auto lexical = [&](Stmt* st) -> SubDecl* {
            if (st->kind != NK::SubDecl) return nullptr;
            auto* d = static_cast<SubDecl*>(st);
            if (d->name.empty() || d->isMethod) return nullptr;
            topDecls_.insert(st);   // (installed: the SubDecl case of stmt())
            if (programTop && (userSubs.count(d->name) || multiNames.count(d->name))) return nullptr; // pre-pass hoisted
            return d;
        };
        bool anyLexical = false;
        for (auto& st : stmts)
            if (SubDecl* d = lexical(st.get())) {
                if (imports.count("&" + d->name)) unsupported("a require binding colliding with a declared routine");
                if (d->isMulti) unsupported("a nested multi sub");
                // (its Code object is ONE env slot by name: a closure handed out reached the latest instance's)
                if (moduleMode_ || (!routineRef_.empty() && nestedSubUnsafe(stmts, d, topVars_, outerRoutine_)))
                    unsupported("a sub declared inside a routine, closing over its variables");
                // …a sigilless name of the code around it included (`my \q = 1; sub g { q }`): read as a bare term,
                // which nestedSubUnsafe does not see, and set up here, before `my \q` has run
                if (!routineRef_.empty() || !sigilless_.empty()) {
                    std::set<std::string> outer(sigilless_), reads;
                    std::function<void(Node*, std::set<std::string>&, bool)> w = [&](Node* n, std::set<std::string>& into, bool decl) {
                        if (!n) return;
                        if (decl && n->kind == NK::VarExpr && static_cast<VarExpr*>(n)->declare) into.insert(static_cast<VarExpr*>(n)->name);
                        if (!decl && n->kind == NK::NameTerm) into.insert(static_cast<NameTerm*>(n)->name);
                        forEachAstChild(n, [&](Node* c) { w(c, into, decl); });
                    };
                    for (auto& o : stmts) if (o.get() != d) w(o.get(), outer, true);
                    w(d, reads, false);
                    for (auto& r : reads) if (outer.count(r)) unsupported("a sub declared inside a routine, closing over its sigilless `" + r + "`");
                }
                envSubs.insert(d->name); codeVars.erase(d->name);   // (it hides an outer `my &f`)
                anyLexical = true;
            }
        // The closures below capture BY VALUE, where they are created — so a `my`
        // of this block that one of them mentions must EXIST by then, even though
        // its initialiser runs further down. Raku scopes a `my` to its block from
        // entry, so declaring the slot here is what the language already says;
        // the later `my $x = …` assigns into this same slot. Without it the
        // generated C++ named a variable it had not declared yet, and a nested
        // sub closing over an enclosing `my` would not compile at all.
        if (anyLexical) predeclareBlockLocals(stmts, ind);

        // -O: a lexical sub lexDirectOk takes is ALSO called directly, by every
        // call site in this scope its own recursive ones included (lexDirect_).
        // Its body is a std::function held by this scope and by the Code object
        // the env gets; the call sites reach it through a WEAK handle, so a body
        // that calls itself does not keep itself alive, and a handle that has
        // gone takes the env, as every call did: through RT.dynVar and
        // callCallable, a recursion of 2**10 leaves ran 5x a top-level sub's.
        std::map<const SubDecl*, std::string> strong;
        // (a sub declared here hides an outer one of its name from this scope,
        // whether or not it is called directly itself)
        for (auto& st : stmts)
            if (SubDecl* d = lexical(st.get())) lexDirect_.erase(d->name);
        for (auto& st : stmts)
            if (SubDecl* d = lexical(st.get()); d && lexDirectOk(d)) {
                const std::string f = gensym("__lsf"), w = gensym("__lsw");
                line(ind, "auto " + f + " = std::make_shared<std::function<Value(ValueList&)>>(); "
                          "std::weak_ptr<std::function<Value(ValueList&)>> " + w + " = " + f + ";");
                lexDirect_[d->name] = {w, (int)d->params.size()};
                strong[d] = f;
            }
        for (auto& st : stmts)
            if (SubDecl* d = lexical(st.get())) {
                auto it = strong.find(d);
                if (it == strong.end()) {
                    line(ind, "RT.dynVarRef(" + cesc("&" + d->name) + ") = " + subClosure(d) + ";");
                    continue;
                }
                line(ind, "*" + it->second + " = " + subClosureLambda(d) + ";");
                line(ind, "RT.dynVarRef(" + cesc("&" + d->name) + ") = " +
                          subSig("Value::closure([" + it->second + "](ValueList& __a)->Value{ return (*" +
                                 it->second + ")(__a); })", d) + ";");
            }
    }

    // Declare this block's own `my` slots — the ones a nested closure READS
    // (readCaptures_, from the cell analysis) — with the initialiser each
    // declaration asked for, as shared cells so the closure sees what is written
    // later. Only THIS level: an inner block's `my` is its own scope, and a
    // dynamic (`my $*x`) lives in the runtime env rather than a C++ local.
    void predeclareBlockLocals(const std::vector<StmtPtr>& stmts, int ind) {
        auto want = [&](const std::string& nm) {
            return nm.size() > 1 && nm[1] != '*' && nm[0] != '&' && !hoisted.count(nm) &&
                   readCaptures_.count(nm) &&            // only what a nested closure reads
                   !(atTopLevel_ && topVars_.count(nm));
        };
        auto declare = [&](const std::string& nm, const std::string& type) {
            if (!want(nm) || !hoisted.insert(nm).second) return;
            // shared, not copied: the closure is installed above the initialiser,
            // so it has to see the value written afterwards
            cellVars_.insert(nm);
            line(ind, declVar(nm, declInit(type, nm[0])) + "; // slot for a lexical sub installed above");
        };
        for (auto& st : stmts) {
            Stmt* s = st.get();
            if (s->kind == NK::VarDecl) {
                auto* d = static_cast<VarDecl*>(s);
                if (d->scope != "my") continue;
                for (auto& n : d->names) declare(n, "");
            } else if (s->kind == NK::ExprStmt) {
                Expr* e = static_cast<ExprStmt*>(s)->e.get();
                if (e && e->kind == NK::Assign) e = static_cast<Assign*>(e)->target.get();
                if (!e) continue;
                if (e->kind == NK::VarExpr) {
                    auto* v = static_cast<VarExpr*>(e);
                    // a SHAPED declaration builds its dimensions where it is written,
                    // so leave that one where it is
                    if (v->declare && !v->d().declShape) declare(v->name, v->d().declType);
                } else if (e->kind == NK::ListExpr) {
                    // `my $lo = -1.35, my $hi = 1.35;` — a comma list of
                    // declarations, so each item may be an assignment of its own
                    for (auto& it : static_cast<ListExpr*>(e)->items) {
                        Expr* x = it.get();
                        if (x && x->kind == NK::Assign) x = static_cast<Assign*>(x)->target.get();
                        if (x && x->kind == NK::VarExpr) {
                            auto* v = static_cast<VarExpr*>(x);
                            if (v->declare && !v->d().declShape) declare(v->name, v->d().declType);
                        }
                    }
                }
            }
        }
    }

    void collectClosureLocals(const std::vector<StmtPtr>& body, std::set<std::string>& out) {
        std::function<void(Expr*)> ex = [&](Expr* e) {
            if (!e) return;
            if (e->kind == NK::VarExpr) { auto* v = static_cast<VarExpr*>(e); if (v->declare && v->name.size() > 1) out.insert(v->name); return; }
            if (e->kind == NK::Assign) { auto* a = static_cast<Assign*>(e); ex(a->target.get()); ex(a->value.get()); return; }
            if (e->kind == NK::ListExpr) { for (auto& it : static_cast<ListExpr*>(e)->items) ex(it.get()); return; }
            if (e->kind == NK::Binary) { auto* b = static_cast<Binary*>(e); ex(b->lhs.get()); ex(b->rhs.get()); return; }
            if (e->kind == NK::Unary) { ex(static_cast<Unary*>(e)->operand.get()); return; }
            // do NOT descend into a nested BlockExpr — it has its own scope
        };
        std::function<void(Stmt*)> st = [&](Stmt* s) {
            if (!s) return;
            switch (s->kind) {
                case NK::ExprStmt: ex(static_cast<ExprStmt*>(s)->e.get()); break;
                case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s); for (auto& br : f->branches) { ex(br.first.get()); collectClosureLocals(br.second->stmts, out); } if (f->elseBlock) collectClosureLocals(f->elseBlock->stmts, out); break; }
                case NK::WhileStmt: case NK::LoopStmt: case NK::RepeatStmt: case NK::ForStmt: case NK::Block: case NK::GivenStmt: case NK::WhenStmt: {
                    // loop/block scopes: their inner `my` doesn't leak, but a `my` here
                    // is still local to the closure body — collect conservatively.
                    if (s->kind == NK::Block) collectClosureLocals(static_cast<Block*>(s)->stmts, out);
                    break;
                }
                default: break;
            }
        };
        for (auto& s : body) st(s.get());
    }
    bool exprAssignsCaptured(Expr* e, const std::set<std::string>& local) {
        if (!e) return false;
        auto isCapturedTarget = [&](Expr* t) -> bool {
            if (t->kind != NK::VarExpr) return false;
            auto* v = static_cast<VarExpr*>(t);
            if (v->declare) return false;
            const std::string& n = v->name;
            if (n.size() < 2 || !(n[0] == '$' || n[0] == '@' || n[0] == '%')) return false;
            if (!(nameLetterAt(n, 1) || n[1] == '_')) return false; // skip $*/$!//etc.
            return !local.count(n) && !topVars_.count(n); // captured enclosing local
        };
        switch (e->kind) {
            case NK::Assign: { auto* a = static_cast<Assign*>(e); if (a->op.size() && a->op.back() == '=' && a->op != "==" && a->op != "!=" && a->op != ">=" && a->op != "<=" && isCapturedTarget(a->target.get())) return true; return exprAssignsCaptured(a->value.get(), local); }
            case NK::Unary: { auto* u = static_cast<Unary*>(e); if ((u->op == "++" || u->op == "--") && isCapturedTarget(u->operand.get())) return true; return exprAssignsCaptured(u->operand.get(), local); }
            case NK::Binary: { auto* b = static_cast<Binary*>(e); return exprAssignsCaptured(b->lhs.get(), local) || exprAssignsCaptured(b->rhs.get(), local); }
            case NK::Ternary: { auto* t = static_cast<Ternary*>(e); return exprAssignsCaptured(t->cond.get(), local) || exprAssignsCaptured(t->then.get(), local) || exprAssignsCaptured(t->els.get(), local); }
            case NK::Call: { auto* c = static_cast<Call*>(e); for (auto& x : c->args) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::NqpOp: { for (auto& x : static_cast<NqpOp*>(e)->args) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); if (m->mutate && isCapturedTarget(m->inv.get())) return true; if (exprAssignsCaptured(m->inv.get(), local)) return true; for (auto& x : m->args) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::ListExpr: { for (auto& x : static_cast<ListExpr*>(e)->items) if (exprAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::Index: { auto* ix = static_cast<Index*>(e); return exprAssignsCaptured(ix->base.get(), local) || (ix->index && exprAssignsCaptured(ix->index.get(), local)); }
            default: return false;
        }
    }
    bool stmtAssignsCaptured(Stmt* s, const std::set<std::string>& local) {
        if (!s) return false;
        switch (s->kind) {
            case NK::ExprStmt: return exprAssignsCaptured(static_cast<ExprStmt*>(s)->e.get(), local);
            case NK::ReturnStmt: { auto* r = static_cast<ReturnStmt*>(s); return r->value && exprAssignsCaptured(r->value.get(), local); }
            case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s); for (auto& br : f->branches) { if (exprAssignsCaptured(br.first.get(), local)) return true; for (auto& x : br.second->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; } if (f->elseBlock) for (auto& x : f->elseBlock->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::WhileStmt: case NK::LoopStmt: case NK::RepeatStmt: case NK::ForStmt: { auto* b = loopBodyOf(s); if (b) for (auto& x : b->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::Block: { for (auto& x : static_cast<Block*>(s)->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            case NK::GivenStmt: { auto* g = static_cast<GivenStmt*>(s); if (g->body) for (auto& x : g->body->stmts) if (stmtAssignsCaptured(x.get(), local)) return true; return false; }
            default: return false;
        }
    }
    Block* loopBodyOf(Stmt* s) {
        switch (s->kind) {
            case NK::WhileStmt: return static_cast<WhileStmt*>(s)->body.get();
            case NK::LoopStmt: return static_cast<LoopStmt*>(s)->body.get();
            case NK::RepeatStmt: return static_cast<RepeatStmt*>(s)->body.get();
            case NK::ForStmt: return static_cast<ForStmt*>(s)->body.get();
            default: return nullptr;
        }
    }
    // The value a block-final `if`/`with` without an `else` gives when nothing
    // fires: Empty, as the interpreter's (`.map({ $_ if $_ > 2 })` skips the
    // rest; Nil put a Nil per element in). Anything else seeds Nil.
    static std::string tailSeed(Stmt* s) {
        if (s->kind == NK::IfStmt && !static_cast<IfStmt*>(s)->elseBlock) return "emptySlipSingleton()";
        if (s->kind == NK::GivenStmt && static_cast<GivenStmt*>(s)->defGuard != 0 &&
            !static_cast<GivenStmt*>(s)->hasElse) return "emptySlipSingleton()";
        return "Value::nil()";
    }
    // What a body falls off the end into: Nil, both for an EMPTY body (execBlock's
    // seed) and for one whose last statement is a LOOP — the same two rules the
    // interpreter applies, so `sub f { }` and `sub f { while 0 {} }` answer Nil
    // whether they were interpreted or compiled. An asExpr loop never reaches
    // here: it is a value already. Everything else keeps Any.
    const char* tailFallback(const std::vector<StmtPtr>& body) {
        if (body.empty()) return "Value::nil()";
        Stmt* s = body.back().get();
        switch (s->kind) {
            case NK::ForStmt:   return static_cast<ForStmt*>(s)->asExpr   ? "Value::any()" : "Value::nil()";
            case NK::WhileStmt: return static_cast<WhileStmt*>(s)->asExpr ? "Value::any()" : "Value::nil()";
            case NK::LoopStmt:  return static_cast<LoopStmt*>(s)->asExpr  ? "Value::any()" : "Value::nil()";
            case NK::RepeatStmt: return "Value::nil()";
            default: return "Value::any()";
        }
    }
    // bail if this closure body assigns to a captured (enclosing-local) variable
    // that was NOT promoted to a shared cell — [=] const-captures plain locals,
    // so the emitted C++ would not compile / would be wrong. Cell-promoted names
    // (cellVars_) are shared boxes and mutate correctly.
    void checkClosureCapture(const std::vector<StmtPtr>& body, const std::set<std::string>& seedLocal) {
        std::set<std::string> local = seedLocal;
        for (auto& n : cellVars_) local.insert(n); // promoted: mutation is fine
        collectClosureLocals(body, local);
        for (auto& s : body)
            if (stmtAssignsCaptured(s.get(), local))
                unsupported("a closure that mutates a captured local variable");
    }

    // ---- shared-cell promotion for mutated closure captures ----
    // A local that some closure in the scope assigns must outlive and be shared
    // with every closure that captured it (Raku closure semantics). Such names
    // are declared as heap cells — `auto __c_X = std::make_shared<Value>(init);
    // Value& v_X = *__c_X;` — and every closure body re-aliases `Value& v_X =
    // *__c_X;`, so [=] captures the shared_ptr and all code (including the -O
    // int lanes) keeps using the plain name through the reference.
    std::set<std::string> cellVars_;   // names needing cells in the current function scope
    std::set<std::string> readCaptures_; // names a nested closure merely READS from this scope
    // Names the function body itself writes, outside every closure. One a
    // closure reads must be a cell too: by value, the closure would keep the
    // value the variable had when it was made, and never see a later write.
    std::set<std::string> outerWrites_;
    std::vector<std::string> cellsLive_; // cells declared so far (emission order), Raku names
    // Collect names assigned inside any (transitively) nested closure, that are
    // not local to that closure — i.e. mutated captures.
    void collectMutatedCaptures(const std::vector<StmtPtr>& body, std::set<std::string> local,
                                bool inClosure, std::set<std::string>& out) {
        auto record = [&](Expr* t) {
            if (!t) return;
            if (!inClosure) {   // a write outside every closure: see outerWrites_
                while (t && t->kind == NK::Index) t = static_cast<Index*>(t)->base.get();
                if (t && t->kind == NK::VarExpr && !static_cast<VarExpr*>(t)->declare)
                    outerWrites_.insert(static_cast<VarExpr*>(t)->name);
                return;
            }
            // Mutating THROUGH a subscript mutates the variable: `%bag{$k}++`,
            // `@result[$i] += 1`, `@ready[$p].push(…)` all write to the container.
            // Only a bare VarExpr counted before, so a hash or array a closure
            // updated by key was not made a cell — it was captured by value, came
            // out `const` inside the lambda, and the generated C++ would not
            // compile ("binding reference of type Value& to const Value").
            while (t->kind == NK::Index) t = static_cast<Index*>(t)->base.get();
            if (!t || t->kind != NK::VarExpr) return;
            auto* v = static_cast<VarExpr*>(t);
            if (v->declare) return;
            const std::string& n = v->name;
            if (n == "$_") return; // topics rebind per closure; keep the old error path
            if (n.size() < 2 || !(n[0] == '$' || n[0] == '@' || n[0] == '%')) return;
            if (!(nameLetterAt(n, 1) || n[1] == '_')) return;
            if (!local.count(n) && !topVars_.count(n)) out.insert(n);
        };
        std::function<void(Expr*)> we = [&](Expr* e) {
            if (!e) return;
            switch (e->kind) {
                case NK::VarExpr: {
                    auto* v = static_cast<VarExpr*>(e);
                    if (v->declare) { local.insert(v->name); break; }
                    // A closure that only READS an enclosing local still needs it
                    // to be a shared cell when the closure is installed ABOVE the
                    // declaration (a lexical sub is installed at block entry): a
                    // by-value capture would freeze the slot as it was — undefined.
                    if (inClosure && !local.count(v->name) && !topVars_.count(v->name) &&
                        v->name.size() > 1 && (v->name[0] == '$' || v->name[0] == '@' || v->name[0] == '%'))
                        readCaptures_.insert(v->name);
                    break; }
                case NK::Assign: { auto* a = static_cast<Assign*>(e);
                    if (a->op.size() && a->op.back() == '=' && a->op != "==" && a->op != "!=" && a->op != ">=" && a->op != "<=") record(a->target.get());
                    we(a->target.get()); we(a->value.get()); break; }
                case NK::Unary: { auto* u = static_cast<Unary*>(e);
                    if (u->op == "++" || u->op == "--") record(u->operand.get());
                    we(u->operand.get()); break; }
                case NK::Binary: { auto* b = static_cast<Binary*>(e); we(b->lhs.get()); we(b->rhs.get()); break; }
                case NK::Ternary: { auto* t = static_cast<Ternary*>(e); we(t->cond.get()); we(t->then.get()); we(t->els.get()); break; }
                case NK::Call: { auto* c = static_cast<Call*>(e); if (c->callee) we(c->callee.get()); for (auto& x : c->args) we(x.get()); break; }
                case NK::NqpOp: { for (auto& x : static_cast<NqpOp*>(e)->args) we(x.get()); break; }
                case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e);
                    if (m->mutate) record(m->inv.get());
                    we(m->inv.get()); for (auto& x : m->args) we(x.get()); break; }
                case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) we(x.get()); break;
                case NK::ArrayLit: for (auto& x : static_cast<ArrayLit*>(e)->items) we(x.get()); break;
                // `"$i:$t"` mentions two variables: a closure captures them as
                // surely as `$i ~ ":" ~ $t` would
                case NK::InterpStr: for (auto& x : static_cast<InterpStr*>(e)->parts) we(x.get()); break;
                case NK::Index: { auto* ix = static_cast<Index*>(e); we(ix->base.get()); if (ix->index) we(ix->index.get()); break; }
                case NK::Pair: { auto* p = static_cast<PairExpr*>(e); if (p->value) we(p->value.get()); break; }
                case NK::Range: { auto* r = static_cast<RangeExpr*>(e); we(r->from.get()); we(r->to.get()); break; }
                case NK::BlockExpr: { // a nested closure: ONLY its own params/placeholders
                    // (and its own `my`s, inserted during the recursive walk) are local
                    // to it — everything else it assigns is a mutated capture.
                    auto* be = static_cast<BlockExpr*>(e);
                    std::set<std::string> inner;
                    for (auto& p : be->params) if (!p.name.empty()) inner.insert(p.name);
                    for (auto& ph : computePlaceholders(be->body)) insertName(inner, ph);
                    collectMutatedCaptures(be->body, inner, /*inClosure=*/true, out);
                    break; }
                default: break;
            }
        };
        std::function<void(Stmt*)> ws = [&](Stmt* s) {
            if (!s) return;
            switch (s->kind) {
                case NK::ExprStmt: we(static_cast<ExprStmt*>(s)->e.get()); break;
                case NK::ReturnStmt: { auto* r = static_cast<ReturnStmt*>(s); if (r->value) we(r->value.get()); break; }
                case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s);
                    for (auto& br : f->branches) { we(br.first.get()); for (auto& x : br.second->stmts) ws(x.get()); }
                    if (f->elseBlock) for (auto& x : f->elseBlock->stmts) ws(x.get()); break; }
                case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s); we(w->cond.get()); for (auto& x : w->body->stmts) ws(x.get()); break; }
                case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s); we(f->list.get());
                    for (auto& n : f->vars) local.insert(n);
                    for (auto& x : f->body->stmts) ws(x.get()); break; }
                case NK::GivenStmt: { auto* g = static_cast<GivenStmt*>(s); we(g->topic.get()); if (g->body) for (auto& x : g->body->stmts) ws(x.get()); break; }
                case NK::WhenStmt: { auto* w = static_cast<WhenStmt*>(s); if (w->cond) we(w->cond.get()); if (w->body) for (auto& x : w->body->stmts) ws(x.get()); break; }
                case NK::Block: for (auto& x : static_cast<Block*>(s)->stmts) ws(x.get()); break;
                case NK::SubDecl: { // a lexical sub is a closure over the enclosing scope
                    auto* d = static_cast<SubDecl*>(s);
                    if (d->isMethod) break;
                    std::set<std::string> inner; // its own params only — see BlockExpr note
                    for (auto& p : sigOf(d)) if (!p.name.empty()) insertName(inner, p.name);
                    collectMutatedCaptures(d->body, inner, /*inClosure=*/true, out);
                    break; }
                default: {
                    if (Block* b = loopBodyOf(s)) for (auto& x : b->stmts) ws(x.get());
                    break; }
            }
        };
        for (auto& s : body) ws(s.get());
    }
    // Run the analysis at a function-body boundary and install the result.
    void analyzeCells(const std::vector<StmtPtr>& body, const std::set<std::string>& params) {
        std::set<std::string> out;
        readCaptures_.clear();
        outerWrites_.clear();
        collectMutatedCaptures(body, params, /*inClosure=*/false, out);
        for (auto& n : out) cellVars_.insert(n);
        for (auto& n : readCaptures_) if (outerWrites_.count(n)) cellVars_.insert(n);
        if (!regexCellDecls_.empty()) {
            std::function<void(Node*)> visit = [&](Node* n) {
                if (!n) return;
                if (n->kind == NK::VarExpr) {
                    auto* v = static_cast<VarExpr*>(n);
                    if (regexCellDecls_.count(v)) cellVars_.insert(v->name);
                }
                forEachAstChild(n, visit);
            };
            for (const auto& s : body) visit(s.get());
        }
    }
    // Declaration text for a possibly-cell local; used by every decl site.
    // `my @a[3;2]` — the initialiser for a SHAPED declaration, or "" when the
    // declaration has no shape. The dimensions are expressions (`my @a[$n;2]` is
    // legal), so they are emitted rather than folded. With a right-hand side,
    // the store goes through rtShapedStore — the interpreter's own routine, so
    // the shape checks and the element defaults are not a second implementation.
    // The dimensions of `@a[$i; $j]`, as C++ initialisers. Refuses the forms the
    // native path does not answer — a Whatever slices a dimension (`@a[1; *]`),
    // which is a view, not an element — so they fall back to the bundled
    // interpreter instead of being answered wrongly.
    std::string multiDimArgs(Index* ix) {
        if (!ix->index || ix->index->kind != NK::ListExpr)
            unsupported("this multi-dimensional subscript");
        if (ix->isHash) unsupported("a multi-dimensional hash subscript");   // (AT-POS knows no keys)
        auto* dims = static_cast<ListExpr*>(ix->index.get());
        for (auto& d : dims->items) {
            if (hasWhatever(d.get())) unsupported("a Whatever in a multi-dimensional index");
            // `@a[0..*; 0]` is a slice too (one in a variable: dimsGet, dimsSet)
            if (d->kind == NK::Range) unsupported("a Range in a multi-dimensional index");
        }
        return argList(dims->items);
    }

    std::string shapedInit(VarExpr* v, const std::string& rhs = "") {
        if (!v->d().declShape || v->name.empty() || v->name[0] != '@') return "";
        std::vector<Expr*> dims;
        if (v->d().declShape->kind == NK::ListExpr)
            for (auto& d : static_cast<ListExpr*>(v->d().declShape.get())->items) dims.push_back(d.get());
        else dims.push_back(v->d().declShape.get());
        std::string mk = "rtShapedArray(ValueList{";
        for (size_t i = 0; i < dims.size(); i++) { if (i) mk += ", "; mk += ex(dims[i]); }
        mk += "}, " + cesc(v->d().declType) + ")";
        if (rhs.empty()) return mk;
        // (a native one takes no lazy list, as the interpreter refuses it before the store)
        if (!v->d().declType.empty())
            return "([&]()->Value{ Value __sh = " + mk + "; Value __sv = " + rhs + "; RT.refuseLazyNative(__sh, __sv);"
                   " rtShapedStore(__sh, __sv, " + cesc(v->d().declType) + "); return __sh; }())";
        return "([&]()->Value{ Value __sh = " + mk + "; rtShapedStore(__sh, " + rhs
             + ", " + cesc(v->d().declType) + "); return __sh; }())";
    }

    // The slot a `my $*X` declares. At the top level that is the program's own
    // scope. A native closure or a compiled sub has no frame of its own, and
    // finding the caller's `$*X` instead OVERWROTE it — so those are refused.
    // So is a module routine's (or a bundled program's) native body, for the
    // whole routine: the slot rtAotDeclDyn declares in its frame is not where
    // a dynamic lookup finds it — `my $*OUT = FakeIO.new; code(); $*OUT.Str`
    // read the real STDOUT, from the body and from `code` alike (roast
    // S16-io/say.t; the same on fda1712a for a module's sub). Delegating just
    // the declaration would declare it in a scope of the statement's own.
    std::string dynDecl(const std::string& nm) {
        if (atTopLevel_) return "RT.dynVarRef(" + cesc(nm) + ")";
        if (moduleMode_ && !inClosure())
            throw CodegenError{"a dynamic variable declared inside a routine", /*routineWide=*/true};
        unsupported("a dynamic variable declared inside a routine");
    }

    // A declaration whose slot may already exist (hoistLexicalSubs pre-declares
    // what a lexical sub captures; hoistExprDecls does the same for a `my` in
    // expression position). Assign into it, or declare it here.
    std::string declOrAssign(const std::string& rakuName, const std::string& init) {
        if (hoisted.count(rakuName)) return mangleVar(rakuName) + " = " + init;
        return declVar(rakuName, init);
    }

    // What binding a parameter or a loop variable of `sigil` does to the value,
    // as the interpreter's bindParams does (Value.h): a `$` one holds an Array
    // or a Hash as ONE item (`sub f($d) { my @y = $d }` is one element), an `@`
    // or `%` one holds the container itself, never an item of it.
    // The ONE parameter of a `for` signature the single-variable loop path binds
    // itself, keeping its counted Range loop (`for ^N -> int $i`): a plain or
    // typed `$` parameter with nothing else on it. Every other signature
    // (several parameters, a default, `?`, a slurpy, `is copy`) binds through
    // bindParams in the general signature arm, which also scopes an `is copy`
    // parameter a closure captures and refuses a `redo` that would rebind it.
    static const Param* singleLoopParam(const ForStmt* f) {
        if (f->destructure || f->params.size() != 1 || !f->vars.empty()) return nullptr;
        const Param& p = f->params[0];
        if (p.name.size() < 2 || p.sigil != '$' || p.named || p.slurpy || p.invocant || p.optional ||
            p.defaultVal || p.whereExpr || p.defConstraint || p.subSig || p.codeSig || p.isRw || p.isRaw ||
            p.isCopy || p.typeCapture || !p.captureName.empty() || !p.userTraits.empty() || !p.shapeDims.empty())
            return nullptr;
        return &p;
    }
    // (a `$` one boxes a native, as the interpreter's binder does — a parameter,
    // a placeholder, a loop variable — and a native one, `nat` its natParamKind,
    // holds the native: rtNatItem tags what rtTypedFast passed; an `is copy` `@`
    // or `%` one is a fresh container of what came, as `my @b = …` makes one)
    static std::string bindAs(char sigil, const std::string& init, char nat = 0, bool copy = false) {
        if (sigil == '$')
            return nat == 'i' || nat == 'n' ? "rtNatItem(" + init + ", '" + nat + "')"
                 : nat ? "itemizedScalar(" + init + ")" : "rtBoxedItem(" + init + ")";
        if (sigil == '@' || sigil == '%') return !copy ? "unitemized(" + init + ")" : sigil == '@' ? "rtSelfPack(rtArrayVal(unitemized(" + init + ")))" : "rtCoerceHash(unitemized(" + init + "))";
        return init;
    }
    std::string declVar(const std::string& rakuName, const std::string& init, bool byRef = false) {
        if (declRecord_) declRecord_->insert(rakuName);   // (emitSeq: what a LEAVE may not read early)
        if (rakuName.size() > 1 && rakuName[0] == '&') codeVars.insert(rakuName.substr(1));   // `f()` and `&f` are it, initialised or not
        if (mainline_ && !atTopLevel_ && topVars_.count(rakuName)) shadowedTop_.insert(rakuName);   // (topNameHere)
        if (rakuName.size() > 1 && rakuName[1] == '*') return dynDecl(rakuName) + " = " + init;
        // A sigilless name (`my \x`, `sub f(\x)`, a loop's `-> \k`) is read back
        // as a bare term: the NameTerm case reads the C++ local first, as the
        // interpreter's term lookup finds the lexical before `e`, `i` or a sub
        // (a top level's are globals, topVars_). Were the two scopes ever to
        // disagree the C++ would not compile, and the program bundles.
        if (!rakuName.empty() && !std::strchr("$@%&", rakuName[0]) && (!atTopLevel_ || !topVars_.count(rakuName))) {
            // (a module routine hands a statement it cannot compile to the interpreter with its locals
            // copied in, and a sigilless one is not among them: that routine stays interpreted)
            if (moduleMode_) throw CodegenError{"a sigilless variable inside a routine", /*routineWide=*/true};
            sigilless_.insert(rakuName);
        }
        std::string v = mangleVar(rakuName);
        if (cellVars_.count(rakuName)) {
            if (std::find(cellsLive_.begin(), cellsLive_.end(), rakuName) == cellsLive_.end())
                cellsLive_.push_back(rakuName);
            // Env::find reads the live contents of a captured regex cell.
            const char* allocate = regexCellNames_.count(rakuName) ? "makePayload<Value>" : "std::make_shared<Value>";
            return "auto __c" + v + " = " + allocate + "(" + init + "); Value& " + v + " = *__c" + v;
        }
        return byRef ? "Value __s" + v + " = " + init + "; Value& " + v + " = __s" + v : "Value " + v + " = " + init;
    }
    // Re-alias every live cell at the top of a closure body, so [=] captures the
    // shared_ptr (not the outer alias) and mutation is shared. Shadowing makes
    // all later uses of the name bind to the local reference.
    void emitCellAliases(int ind, const std::set<std::string>& skip = {}) {
        for (auto& n : cellsLive_) {
            if (skip.count(n)) continue; // a same-named param/placeholder shadows the cell
            std::string v = mangleVar(n);
            line(ind, "Value& " + v + " = *__c" + v + "; (void)" + v + ";");
        }
    }

    // `is native` sub → a closure that calls the C symbol through the runtime's
    // own marshaller (RT.callNative — the same code the interpreter uses, with
    // its per-Callable dlopen/dlsym cache). Compiled here: a literal or absent
    // library name and no write-back marshalling. Everything else — `is
    // native(&sub)` / expression libs (the env they need doesn't exist in
    // compiled code), `is rw` out-params and buffer params (their copy-back
    // writes through caller LVALUES, which native locals don't have) — raises
    // CodegenError, so --exe falls back to bundling and stays CORRECT. Before
    // this, the stub body compiled silently and every native call returned Any.
    std::string nativeBridgeStmts(SubDecl* d) {
        if (!d->nativeLibSub.empty()) unsupported("a NativeCall sub with `is native(&sub)`");
        // `is native(Str)` / any bare type object = the default dlsym namespace;
        // every other expression needs the module env, which compiled code lacks
        if (d->nativeLibExpr &&
            !(d->nativeLibExpr->kind == NK::NameTerm &&
              isKnownTypeName(static_cast<NameTerm*>(d->nativeLibExpr.get())->name)))
            unsupported("a NativeCall sub whose library name is an expression");
        if (d->isMulti)               unsupported("a multi NativeCall sub");
        // a CArray it returns is a handle onto native memory: only the
        // interpreter's subscript reads and writes there (a compiled `$v[1] = 7`
        // made `$v` an Array, and `$v[2] += 4` then counted in that)
        if (d->retType.rfind("CArray", 0) == 0) unsupported("a NativeCall sub that returns a CArray");
        for (auto& p : d->params) {
            if (p.isRw) unsupported("a NativeCall sub with an `is rw` out-parameter");
            const std::string& t = p.type;
            if (t == "Buf" || t == "Blob" || t.rfind("Buf[", 0) == 0 || t.rfind("Blob[", 0) == 0 ||
                t.rfind("blob", 0) == 0 || t.rfind("buf", 0) == 0 || t.rfind("CArray", 0) == 0)
                unsupported("a NativeCall sub with a buffer/CArray parameter (needs copy-back)");
        }
        std::string sym = d->nativeSym.empty() ? d->name : d->nativeSym;
        std::ostringstream b;
        b << "    static const std::vector<Param> __np = []{ std::vector<Param> v;\n";
        for (auto& p : d->params)
            // `slurpy` has to travel too: it is what marks where C's `...`
            // begins, and without it the compiled bridge prepares a variadic
            // call as a fixed one — which the interpreter gets right and the
            // binary gets wrong, on exactly the ABIs that pass `...` on the
            // stack.
            b << "        { Param p; p.name = " << cesc(p.name) << "; p.sigil = '"
              << (p.sigil ? p.sigil : '$') << "'; p.type = " << cesc(p.type)
              << (p.slurpy ? "; p.slurpy = true" : "")
              << "; v.push_back(std::move(p)); }\n";
        b << "        return v; }();\n";
        b << "    static Callable __nc; static const bool __nci = []{ __nc.coldM().isNative = true;\n";
        b << "        __nc.ciM().name = " << cesc(d->name) << "; __nc.coldM().nativeLib = " << cesc(d->nativeLib) << ";\n";
        b << "        __nc.coldM().nativeSym = " << cesc(sym) << "; __nc.coldM().retType = " << cesc(d->retType) << ";\n";
        b << "        __nc.ciM().params = &__np; return true; }(); (void)__nci;\n";
        b << "    return RT.callNative(__nc, __a, nullptr);\n";
        return b.str();
    }
    std::string nativeSubClosure(SubDecl* d) {
        return "Value::closure([=](ValueList& __a)->Value{\n" + nativeBridgeStmts(d) + "})";
    }
    // Top-level `is native` sub → the same bridge as a named function (matches
    // the `static Value f(ValueList);` prototype every call site expects).
    void nativeSubDef(SubDecl* d) {
        out << "static Value " << mangleSub(d->name) << "(ValueList __a) {\n"
            << nativeBridgeStmts(d) << "}\n";
    }

    std::string subClosure(SubDecl* d) {
        if (d->isNative) return nativeSubClosure(d);
        return subSig("Value::closure(" + subClosureLambda(d) + ")", d);
    }
    // …its body, as the C++ lambda the Code object runs
    std::string subClosureLambda(SubDecl* d) {
        Nest __nest{this, 's'};
        RoutineScope __rs{this, ""};
        std::set<std::string> params;
        for (auto& p : sigOf(d)) if (!p.name.empty()) insertName(params, p.name);
        checkClosureCapture(d->body, params); // against the OUTER scope's cells
        std::vector<std::string> outerCells = cellsLive_;
        BodyScope __bs{this, /*closure=*/false};
        cellsLive_ = outerCells;   // outer cells stay reachable (aliased below)
        analyzeCells(d->body, params);
        FrameScope __fs{this}; MagicScope __ms{this, d->body, &d->params};
        std::string body = capture([&]() {
            emitCellAliases(0, params);
            bindParams(sigOf(d), 0, false);
            topics.push_back(routineTopic(&sigOf(d), 0));   // (a sub's own `$_`, not its block's:)
            struct PopTopic { Codegen* g; ~PopTopic() { g->topics.pop_back(); } } __pt{this};
            struct OuterR { const SubDecl*& r; const SubDecl* s; ~OuterR() { r = s; } } __or{outerRoutine_, std::exchange(outerRoutine_, d)};
            hoistLexicalSubs(d->body, 0);
            for (size_t i = 0; i < d->body.size(); i++) {
                Stmt* st = d->body[i].get();
                if (bodyLeave(d->body, i)) continue;
                if (i + 1 == d->body.size() && st->kind == NK::ExprStmt)
                    line(0, "return " + retBoxed(static_cast<ExprStmt*>(st)->e.get(),
                                                 tailValue(static_cast<ExprStmt*>(st)->e.get())) + ";");
                else if (i + 1 == d->body.size() && tailStatement(st, 0)) ;
                else stmt(st, 0);
            }
            line(0, std::string("return ") + tailFallback(d->body) + ";");
        });
        // a SUB body is a ReturnEx boundary (same rule as bodyDef): without the
        // catch, a `return`/`fail` in a lexical sub unwound into the CALLER's
        // frame — or clean out of main() as an uncaught-exception abort
        const bool framed = __fs.used();
        const std::string lam = "[=](ValueList& __a)->Value{\n" +
               retWrap(d->retType, __ms.pro + (framed ? framePrologue() : std::string()) +
                                   "try {\n" + body + "} " + routineCatch(framed) + "\n") + "}";
        const std::string m = autothreadMask(sigOf(d), false);   // (a Junction argument threads the call)
        return m.empty() ? lam : "rtThreaded(" + m + ", " + lam + ")";
    }
    // May calls of this lexical sub go straight to its body (lexDirect_)? As a
    // top-level sub's do: a plain signature the call site can match by count
    // (simpleSig, and the site's own simpleArgs), and nothing the Code object
    // does around a call that the body does not — no return type or `is rw`
    // to apply, no trait, no `wrap` in the program to see every call.
    bool lexDirectOk(const SubDecl* d) const {
        return optimize_ && !d->isNative && !d->isMulti && !d->isProto && d->retType.empty() && !d->retRw &&
               d->traits.empty() && d->altParams.empty() && d->handles.empty() && !d->deprecated &&
               !d->testAssertion && !d->isOur && !d->immediateCall && simpleSig(d->params) &&
               srcText_.find("wrap") == std::string::npos;
    }

    // The runtime Code object of a compiled routine carries the signature the
    // source wrote — `&f.signature.params».name`, `.arity`, `.count` — built by
    // rtSig from a static descriptor table (defaults pre-rendered, as a
    // `.assuming` residual has them). Without it every closure answered the
    // positional bridge's `($a, $b)` and a named sub `()`, and Math::NIntegrate,
    // which matches an integrand's parameter names against its ranges, refused
    // every compiled call.
    // one parameter's RtSigParam initializer
    static std::string sigRow(const Param& src) {
        auto p = signatureParamCopy(src);
        std::string ak;
        for (auto& k : p->aliasKeys) ak += (ak.empty() ? "" : " ") + k;
        unsigned f = (p->named ? RSP_NAMED : 0) | (p->slurpy ? RSP_SLURPY : 0) |
                     (p->optional || src.defaultVal ? RSP_OPTIONAL : 0) | (p->required ? RSP_REQUIRED : 0) |   // (a default: `.arity` skips it)
                     (p->invocant ? RSP_INVOCANT : 0) | (p->pastDoubleSemi ? RSP_PASTSEMI : 0) |
                     (p->coerce ? RSP_COERCE : 0) | (p->isRw ? RSP_RW : 0) | (p->isCopy ? RSP_COPY : 0) |
                     (p->hadWhere ? RSP_WHERE : 0) | (p->aliasBoth ? RSP_ALIASBOTH : 0) |
                     (src.isRaw ? RSP_RAW : 0);
        return "{" + cesc(p->name) + ", " + cesc(p->type) + ", " +
               cesc(p->namedKey) + ", " + cesc(p->coerceFrom) + ", " + cesc(p->defaultRaku) + ", " +
               cesc(ak) + ", " + std::to_string(f) + "u, " + std::to_string((int)(unsigned char)p->sigil) +
               ", " + std::to_string((int)p->slurpyKind) + ", " + std::to_string(p->defConstraint) + "}";
    }
    std::string sigWrap(const std::string& mk, const std::vector<Param>& ps, const std::string& name,
                        const std::string& retType, unsigned cflags) {
        std::string tbl = "nullptr";
        if (!ps.empty()) {
            std::string rows;
            for (auto& src : ps) rows += sigRow(src) + ", ";
            tbl = "([]()->const RtSigParam*{ static const RtSigParam __s[] = {" + rows + "}; return __s; }())";
        }
        return "rtSig(" + mk + ", " + tbl + ", " + std::to_string(ps.size()) + ", " + cesc(name) + ", " +
               cesc(retType) + ", " + std::to_string(cflags) + "u)";
    }
    // …and a routine with no written signature has the one its placeholders
    // imply (`sub c { $^a }` is `($a)`), read off the Code's placeholder list.
    static std::string placeholderList(const std::vector<std::string>& phs) {
        std::string names;
        for (size_t k = 0; k < phs.size(); k++) names += std::string(k ? ", " : "") + cesc(phs[k]);
        return names;
    }
    // `{ $^a <=> $^b }`, `-> $x, $y { $y cmp $x }`: a block whose body is ONE
    // `<=>`/`cmp`/`leg` between its two plain parameters. The runtime sort asks
    // that operator instead of calling the block per comparison
    // (Callable::cmpShape); the interpreter recognises the same shape from the
    // tree. 0 = not that shape, else 1/2/3, negative when swapped.
    static int cmpShapeOf(const BlockExpr* be, const std::vector<std::string>& phs) {
        if (be->isSub || be->body.size() != 1) return 0;
        std::string pa, pb;
        if (!phs.empty()) {
            if (phs.size() != 2 || phs[0].size() < 3 || phs[0][1] != '^' || phs[1].size() < 3 || phs[1][1] != '^')
                return 0;
            pa = phs[0]; pb = phs[1];
        }
        else if (be->params.size() == 2) {
            for (const Param& p : be->params)
                if (p.sigil != '$' || p.name.size() < 2 || !p.type.empty() || p.typeCapture || p.whereExpr ||
                    p.litVal || p.defaultVal || p.subSig || p.codeSig || p.named || p.slurpy || p.optional ||
                    p.isRw || p.isRaw || p.isCopy || p.coerce || p.defConstraint || !p.userTraits.empty() ||
                    p.invocant) return 0;
            pa = be->params[0].name; pb = be->params[1].name;
        }
        else return 0;
        const Stmt* st = be->body[0].get();
        if (!st || st->kind != NK::ExprStmt) return 0;
        const Expr* e = static_cast<const ExprStmt*>(st)->e.get();
        if (!e || e->kind != NK::Binary) return 0;
        auto* bx = static_cast<const Binary*>(e);
        const int op = bx->op == "<=>" ? 1 : bx->op == "cmp" ? 2 : bx->op == "leg" ? 3 : 0;
        auto nameOf = [](const Expr* x) -> std::string {
            if (!x || x->kind != NK::VarExpr) return {};
            auto* v = static_cast<const VarExpr*>(x);
            return v->declare ? std::string() : v->name;
        };
        const std::string l = nameOf(bx->lhs.get()), r = nameOf(bx->rhs.get());
        if (!op) return 0;
        if (l == pa && r == pb) return op;
        if (l == pb && r == pa) return -op;
        return 0;
    }
    // (the shape asks the BUILT-IN operator, so not when the program has its own)
    std::string cmpShapeSet(int shape) const {
        static const char* const kOp[] = {"", "<=>", "cmp", "leg"};
        if (shape && opDeclared(std::string("infix:<") + kOp[shape < 0 ? -shape : shape] + ">")) shape = 0;
        return shape ? " _c.code()->ciM().cmpShape = " + std::to_string(shape) + ";" : std::string();
    }
    // A named sub's closure, carrying the declared signature
    std::string subSig(const std::string& mk, const SubDecl* d) {
        if (d->params.empty() && !d->hadSig) {
            auto phs = computePlaceholders(d->body);
            const unsigned implicit = bodyImplicitArgs(d->body);   // `.signature` is `(*@_, *%_)` from these
            if (!phs.empty() || implicit)
                return withPod("([&]()->Value{ Value _c = " + mk + "; _c.code()->ciM().name = " + cesc(d->name) +
                               "; _c.code()->ciM().placeholders = {" + placeholderList(phs) + "};" +
                               (implicit ? " _c.code()->ciM().implicitArgs = " + std::to_string(implicit) + ";" : "") +
                               " return _c; }())", d);
        }
        return withPod(sigWrap(mk, d->params, d->name, d->retType, d->hadSig ? RSC_HADSIG : 0u), d);
    }
    // A routine's declarator pod (`#|` above it, `#=` beside it), set on its
    // Callable as the interpreter's declaration sets it, so `.WHY` answers in a
    // binary too. Only when there is some: most routines have none, and the
    // wrapper is a lambda per reference.
    std::string withPod(const std::string& mk, const SubDecl* d) {
        const std::string nodal = d && d->isNodal ? " _c.code()->ciM().isNodal = true;" : "";   // (`is nodal`: a hyper applies it per node)
        if (!d || d->pod.empty()) return nodal.empty() ? mk : "([&]()->Value{ Value _c = " + mk + ";" + nodal + " return _c; }())";
        return "([&]()->Value{ Value _c = " + mk + ";" + nodal + " _c.code()->coldM().pod = " + cesc(d->pod) +
               "; _c.code()->coldM().podTrail = " + cesc(d->podTrail) +
               "; _c.code()->ciM().declLine = " + std::to_string(d->line) + "; return _c; }())";
    }
    // A `submethod` is registered as one: a BUILD then takes the attributes
    // over from the default constructor, which no longer binds them from the
    // named arguments (runAttrDefaults), and a subclass does not inherit it
    std::string asSubmethod(const std::string& mk, const SubDecl* d) {
        if (!d || !d->isSubmethod) return mk;
        return "([&]()->Value{ Value _c = " + mk + "; _c.code()->ciM().isSubmethod = true; return _c; }())";
    }
    // `&name` of a top-level sub
    std::string subRefSig(const std::string& mk, const std::string& nm) {
        auto it = subDecls_.find(nm);
        return it == subDecls_.end() ? mk : subSig(mk, it->second);
    }

    // A block `{ ... }` / pointy `-> $x { ... }` becomes a native closure.
    std::string emitBlockClosure(BlockExpr* be) { SigillessScope __ss{this};
        Nest __nest{this, be->isSub ? 's' : 'b'};
        if (const char* why = be->isSub ? routineRefusal(be->userTraits, be->params, srcText_) : nullptr) throw CodegenError{why, true};
        BodyScope __bs{this, /*closure=*/true};
        // an anonymous `sub` is a routine of its own; a plain block is not
        std::unique_ptr<RoutineScope> __rs;
        std::unique_ptr<FrameScope> __fs;
        if (be->isSub) { __rs = std::make_unique<RoutineScope>(this, ""); __fs = std::make_unique<FrameScope>(this); }
        bool pushed = false; std::string topic;
        std::vector<std::string> phs = be->params.empty() ? computePlaceholders(be->body)
                                                          : std::vector<std::string>{};
        refuseRedeclaredPlaceholders(phs, be->body);
        std::set<std::string> own;
        for (auto& ph : phs) insertName(own, ph);
        for (auto& p : be->params) if (!p.name.empty()) own.insert(p.name);
        // `@_` / `%_` without a signature: an anonymous `sub` binds its own, as
        // sigOf gives a named one; a plain block's are the interpreter's to decide
        // (blockTakesAtArgs, 6.d's fall-through), so that one is bundled
        const unsigned implicit = be->params.empty() ? bodyImplicitArgs(be->body) : 0;
        if (implicit && !be->isSub) unsupported("`@_` or `%_` in a block without a signature");
        if (implicit & 1) own.insert("@_");
        if (implicit & 2) own.insert("%_");
        checkClosureCapture(be->body, own);
        analyzeCells(be->body, own);
        MagicScope __ms{this, be};
        std::string body = capture([&]() {
            emitCellAliases(0, own);
            if (!phs.empty()) { // $^a/$^b placeholders bind positionally, in sorted order
                // (a `$:name` one takes the named argument instead, and when one
                // is there the positional ones skip the named pairs)
                bool anyNamed = false;
                for (auto& ph : phs) if (ph.size() > 2 && ph[1] == ':') anyNamed = true;
                size_t k = 0;
                for (auto& ph : phs) {
                    if (ph[0] == '$') { readonlyVars_.insert(ph); readonlyVars_.insert(placeholderBare(ph)); }   // (read-only, as `$a` is)
                    const std::string v = "Value " + mangleVar(ph) + " = ";
                    if (ph.size() > 2 && ph[1] == ':')
                        line(0, v + bindAs(ph[0], "rtNamed(__a, " + cesc(ph.substr(2)) + ")") + ";");
                    else if (anyNamed)
                        line(0, v + bindAs(ph[0], "rtPos(__a, " + std::to_string(k++) + ")") + ";");
                    else {
                        line(0, v + bindAs(ph[0], "(__a.size() > " + std::to_string(k) +
                                " ? __a[" + std::to_string(k) + "] : Value::any())") + ";");
                        k++;
                    }
                }
            }
            else if (be->params.empty()) {
                // (a bare block called with nothing has the OUTER `$_`: `$lock.protect: { .path }`)
                const std::string outer = be->isSub ? "Value::any()" : curTopicExpr();
                topic = gensym("v__t");
                line(0, "Value " + topic + " = (__a.size() > 0 ? __a[0] : " + outer + ");");
                topics.push_back(topic); pushed = true;
            } else {
                bindParams(be->params, 0, false); // full signature forms, same as sub bodies
                // `-> $_ { … }` / `-> Rat $_ { … }`: that parameter IS the topic (as forStmt has it); read
                // through the outer topic, `$_ * 2` was 0
                if (std::any_of(be->params.begin(), be->params.end(), [](const Param& p) { return p.name == "$_"; })) {
                    topics.push_back(mangleVar("$_")); pushed = true;
                }
            }
            const auto npos = std::count_if(phs.begin(), phs.end(), [](const std::string& ph) { return ph.size() > 2 && ph[1] == '^'; });
            if (implicit & 1) line(0, "Value " + mangleVar("@_") + " = rtSlurpyPos(RT, __a, " + std::to_string(npos) + ", true, 'f');");
            if (implicit & 2) line(0, "Value " + mangleVar("%_") + " = rtSlurpyNamed(__a);");
            hoistLexicalSubs(be->body, 0);
            for (size_t i = MagicScope::startBody(be) ? 2 : 0; i < be->body.size(); i++) {
                Stmt* s = be->body[i].get();
                if (bodyLeave(be->body, i)) continue;   // (a block's LEAVE as a routine's: armed first)
                if (i + 1 == be->body.size() && s->kind == NK::ExprStmt)
                    line(0, "return " + tailValue(static_cast<ExprStmt*>(s)->e.get()) + ";");
                // a block-final if/elsif/else, given or bare block is the block's
                // value, exactly as in sub bodies
                else if (i + 1 == be->body.size() && tailStatement(s, 0)) ;
                else stmt(s, 0);
            }
            line(0, "return " + (MagicScope::startBody(be) && be->body.size() == 2 ? std::string("Value::nil()") : tailFallback(be->body)) + ";");
        });
        if (pushed) topics.pop_back();
        // an anonymous `sub {…}` term is a ReturnEx boundary like any routine;
        // a plain block stays TRANSPARENT so `return` reaches the enclosing sub
        const bool framed = __fs && __fs->used();
        std::string mk = be->isSub
            ? "Value::closure([=](ValueList& __a)->Value{\n" +
              retWrap(be->retType, __ms.pro + (framed ? framePrologue() : std::string()) +
                                   "try {\n" + body + "} " + routineCatch(framed) + "\n") + "})"
            : "Value::closure([=](ValueList& __a)->Value{\n" + retWrap(be->retType, __ms.pro + body) + "})";   // (`-> $x --> Int`)
        if (const std::string m = autothreadMask(be->params, !be->isSub); !m.empty())   // (a Junction argument threads)
            mk = "Value::closure(rtThreaded(" + m + ", " + mk.substr(15, mk.size() - 16) + "))";
        // A written signature (pointy params, `sub (…)`) rides in as the Code's
        // params — which is also what tells sort/map/for how many elements to
        // feed it per call. A placeholder block ($^a/$^b) lists its placeholders
        // under their real names, in the sorted order they bind.
        // (and an anonymous `sub { @_ }` says `(*@_)`, from its implicitArgs)
        // (a bare `{ … }` is a Block, as a pointy one says through rtSig: it
        // answered Sub, and `&{ 42 }.^name`, a hash-or-block test, said so)
        const std::string implicitSet = (implicit ? " _c.code()->ciM().implicitArgs = " + std::to_string(implicit) + ";" : "") +
                                        std::string(be->isSub ? "" : " _c.code()->ciM().isBlock = true;");
        if (!phs.empty() || implicit)
            return "([&]()->Value{ Value _c = " + mk + "; _c.code()->ciM().placeholders = {" + placeholderList(phs) +
                   "};" + implicitSet + cmpShapeSet(cmpShapeOf(be, phs)) + " return _c; }())";
        if (be->params.empty() && !be->isPointy && !(be->isSub && be->sigParens))
            return be->isSub ? mk : "([&]()->Value{ Value _c = " + mk + ";" + implicitSet + " return _c; }())";
        std::string sc = sigWrap(mk, be->params, "", be->retType,
                                 (be->isSub ? 0u : (unsigned)RSC_BLOCK) |
                                 (be->isPointy || !be->params.empty() ? (unsigned)RSC_HADSIG : 0u));
        // (a 2+-ary one still lists that many placeholders too, for the runtime
        // paths that count a block's arity by its placeholders alone)
        std::vector<std::string> arityPhs;
        for (auto& p : be->params) if (!p.named && !p.slurpy) arityPhs.push_back("$^" + p.name.substr(p.name.empty() ? 0 : 1));
        if (arityPhs.size() <= 1) return sc;
        return "([&]()->Value{ Value _c = " + sc + "; _c.code()->ciM().placeholders = {" + placeholderList(arityPhs) +
               "};" + cmpShapeSet(cmpShapeOf(be, {})) + " return _c; }())";
    }

    bool stmtHasRedo(Stmt* s) {
        if (!s) return false;
        switch (s->kind) {
            case NK::WhileStmt: case NK::ForStmt: case NK::LoopStmt: case NK::RepeatStmt:
                return false; // a nested loop owns its own redo
            case NK::ExprStmt: return exprHasRedo(static_cast<ExprStmt*>(s)->e.get());
            case NK::IfStmt: {
                auto* f = static_cast<IfStmt*>(s);
                for (auto& br : f->branches)
                    if (exprHasRedo(br.first.get()) || stmtsHaveRedo(br.second->stmts)) return true;
                return f->elseBlock && stmtsHaveRedo(f->elseBlock->stmts);
            }
            case NK::Block: return stmtsHaveRedo(static_cast<Block*>(s)->stmts);
            case NK::GivenStmt: {
                auto* g = static_cast<GivenStmt*>(s);
                if (exprHasRedo(g->topic.get())) return true;
                if (g->body && stmtsHaveRedo(g->body->stmts)) return true;
                return g->elseBody && stmtsHaveRedo(g->elseBody->stmts);
            }
            case NK::WhenStmt: {
                auto* w = static_cast<WhenStmt*>(s);
                if (w->cond && exprHasRedo(w->cond.get())) return true;
                return w->body && stmtsHaveRedo(w->body->stmts);
            }
            case NK::ReturnStmt: { auto* r = static_cast<ReturnStmt*>(s); return r->value && exprHasRedo(r->value.get()); }
            default: return false;
        }
    }
    bool stmtsHaveRedo(const std::vector<StmtPtr>& v) {
        for (auto& st : v) if (stmtHasRedo(st.get())) return true;
        return false;
    }

    std::map<const Expr*, std::string> initValues_;

    static Unary* initDeclaration(Stmt* stmt) {
        if (!stmt || stmt->kind != NK::ExprStmt) return nullptr;
        const auto* expr = static_cast<const ExprStmt*>(stmt)->e.get();
        if (!expr || expr->kind != NK::Assign) return nullptr;
        const auto* assignment = static_cast<const Assign*>(expr);
        if (assignment->op != "=" || !assignment->target || assignment->target->kind != NK::VarExpr ||
            !assignment->value || assignment->value->kind != NK::Unary) return nullptr;
        const auto* target = static_cast<const VarExpr*>(assignment->target.get());
        if (!target->declare || target->name.empty() || target->name[0] != '$') return nullptr;
        auto* init = static_cast<Unary*>(assignment->value.get());
        if (init->op != "do" || !init->operand || init->operand->kind != NK::BlockExpr ||
            static_cast<const BlockExpr*>(init->operand.get())->phaser != "INIT") return nullptr;
        return init;
    }

    void emitInitValue(Unary* init, int ind) {
        auto& phase = static_cast<BlockExpr*>(init->operand.get())->phaser;
        struct RestorePhase { std::string& phase; ~RestorePhase() { phase = "INIT"; } } restore{phase};
        phase.clear();
        const std::string slot = gensym("__initValue");
        line(ind, "Value " + slot + " = " + ex(init) + ";");
        initValues_.emplace(init, slot);
    }

    // ---- expressions: return a C++ expression string of type Value ----
    std::string ex(Expr* e) {
        if (auto init = initValues_.find(e); init != initValues_.end()) return init->second;
        if (e == preEvalNode_) return preEvalCode_;   // already evaluated (emitCtlPath)
        if (e == preKeyNode_) return preKeyCode_;     // (runtimeSlice)
        if (tryHere_ && e != fatalSkip_ && fatalCallSite(e)) {   // (under a `try`: see tryHere_)
            const Expr* saved = std::exchange(fatalSkip_, e); std::string r = "rtFatalCall(RT, " + ex(e) + ")";
            fatalSkip_ = saved; return r; }
        switch (e->kind) {
            case NK::IntLit: {
                auto* n = static_cast<IntLit*>(e);
                if (!n->big.empty()) return "Value::bigint(BigInt::fromString(" + cesc(n->big) + "))";
                return "Value::integer(" + std::to_string(n->v) + "LL)";
            }
            case NK::NumLit: {
                auto* n = static_cast<NumLit*>(e);
                if (n->imaginary) {
                    // the imaginary half of `<-0-0i>` has a real part of -0, as evalExpr gives it: re's sign survives the `+`
                    return std::string("Value::complex(") + (!n->raw.empty() && n->raw[0] == '<' ? "-0.0" : "0.0") + ", " + cDouble(n->v) + ")";
                }
                if (n->isRat) {
                    // function-local static: build the Rat once, share its immutable
                    // BigInt parts on every evaluation (hot-loop literals!)
                    std::ostringstream s;
                    s << "([]() -> const Value& { static const Value __r = ";
                    if (n->bigNum.empty()) s << "Value::rat(BigInt(" << n->ratNum << "LL), BigInt(" << n->ratDen << "LL))";
                    else s << "Value::rat(BigInt::fromString(\"" << n->bigNum << "\"), BigInt::fromString(\"" << n->bigDen << "\"))";
                    s << "; return __r; }())";
                    return s.str();
                }
                return "Value::number(" + cDouble(n->v) + ")";
            }
            case NK::StrLit:  return "Value::str(" + cesc(static_cast<StrLit*>(e)->v) + ")";
            case NK::BoolLit: return std::string("Value::boolean(") + (static_cast<BoolLit*>(e)->v ? "true" : "false") + ")";
            case NK::AllomorphLit: {   // `<42>`: the number, typed IntStr (…) and spelled as written, as evalExpr makes it
                auto* a = static_cast<AllomorphLit*>(e);
                return "([](Value v) { v.hashKind = v.t == VT::Int ? \"IntStr\" : v.t == VT::Rat ? \"RatStr\" : v.t == VT::Complex ? "
                       "\"ComplexStr\" : \"NumStr\"; v.s = std::string(" + cesc(a->str) + "); return v; })(" + ex(a->num.get()) + ")";
            }
            case NK::VarExpr: {
                auto* v = static_cast<VarExpr*>(e);
                if (v->name == "$_") {
                    if (!topics.empty()) return topics.back();
                    return "RT.dynVar(\"$_\")"; // the runtime topic (mainline $_)
                }
                if (v->name == "@*ARGS") return "RT.dynVarRef(\"@*ARGS\")";   // the Array itself, as interpreted (#255)
                // (`&!f` too: a Callable attribute, called as `&!f(…)`)
                if (v->name.size() > 2 && (v->name[0] == '$' || v->name[0] == '@' || v->name[0] == '%' ||
                                           v->name[0] == '&')
                    && (v->name[1] == '!' || v->name[1] == '.')) {
                    if (self_.empty()) unsupported("attribute access outside a method");
                    if (moduleMode_)
                        return "rtAotAttr(RT, " + self_ + ", " + delegateNode(v) + ", " +
                               (inClosure() ? "true" : "false") + ")";
                    if (v->name[0] == '$' && v->name[1] == '.' && accessorMayBeOverridden(classDecls_, v->name.substr(2))) return "RT.methodCall(" + self_ + ", " + cesc(v->name.substr(2)) + ", ValueList{})";   // (`$.x` is `self.x`)
                    return "rtAttrGet(" + self_ + ", " + cesc(v->name.substr(2)) + ")"; // $!x / @.y / %!z
                }
                if (v->name.size() && v->name[0] == '&') { // &sub : a reference to a routine
                    std::string nm = v->name.substr(1);
                    // `&?ROUTINE` names the routine being emitted; `&?BLOCK` and the
                    // rest have no compiled form (they used to be builtin calls by
                    // the name "?ROUTINE": an empty .name, "Undefined routine")
                    if (!nm.empty() && nm[0] == '?') {
                        if (nm == "?ROUTINE" && !routineRef_.empty() && !routineRef_.back().empty())
                            return routineRef_.back();
                        unsupported("'" + v->name + "' here");
                    }
                    // (`&CORE::uc` under a `sub uc`: compiled subs are builtins by name)
                    if (v->d().pseudoPkg == "CORE" && hiddenRoutines_.count(nm))
                        unsupported("`&CORE::" + nm + "` in a program that declares its own `" + nm + "`");
                    if (userSubs.count(nm) && !codeVars.count(nm))   // (a block's `my &f` hides it)
                        return subRefSig("Value::closure([](ValueList& __a)->Value{ return " + mangleSub(nm) + "(__a); })", nm);
                    if (multiNames.count(nm) && !codeVars.count(nm)) {   // a dispatch group is documented by its proto
                        auto pr = multiProtos_.find(nm);
                        return withPod("Value::closure([](ValueList& __a)->Value{ return " + mangleSub(nm) + "(ValueList(__a)); })",
                                       pr == multiProtos_.end() ? nullptr : pr->second);
                    }
                    if (codeVars.count(nm)) return mangleVar(v->name); // `my &f = …`
                    if (envSubs.count(nm)) return "RT.dynVar(" + cesc(v->name) + ")"; // lexical sub
                    if (moduleMode_ && callEnvNames_.count(nm)) return varRef(v->name);  // the module's own sub
                    if (lexOps_.count(nm)) {   // a module's export, or a binding in no scope compiled here
                        refuseModuleOp(nm);
                        if (std::string f = lexOpValue(nm); !f.empty()) return f;
                    }
                    if (nm.rfind("infix:", 0) == 0 || nm.rfind("prefix:", 0) == 0 || nm.rfind("postfix:", 0) == 0) {
                        // &infix:<op> — an operator as a callable
                        std::string op = nm.substr(nm.find('<') + 1);
                        if (!op.empty() && op.back() == '>') op.pop_back();
                        // (a prefix or postfix is no two-argument applyArith)
                        if (nm.rfind("infix:", 0) != 0) unsupported("`&" + nm + "` as a value");
                        // …the interpreter's own, named `infix:<op>` (`.reduce(&[+])` reads the name)
                        knownOp(op);
                        return "RT.infixCallable(" + cesc(nm) + ")";
                    }
                    // a qualified one (`&Foo::bar`, `&GLOBAL::nope`, `&CORE::say`) is no
                    // builtin: what the interpreter reads under that name, or Any
                    if (nm.find("::") != std::string::npos || v->pkgSymbol || v->viaPseudoPkg || v->processScoped) {
                        const unsigned marks = (v->pkgSymbol ? 1 : 0) | (v->viaPseudoPkg ? 2 : 0) | (v->processScoped ? 4 : 0);
                        const std::string q = "RT.varNamed(" + cesc(v->name) + ", " + std::to_string(marks) + "u, " +
                                              cesc(v->d().pseudoPkg) + ")";
                        return moduleMode_ ? "RT.envAmpOrAt(" + aotSlot(v->name) + ", " + cesc(v->name) + ", " + q + ")" : q;
                    }
                    // a builtin (say, is_even, …) — dispatch by name at runtime
                    // …through the interpreter's one Callable for it when it has one
                    // (its name: `&say.gist` is "&say", not "sub { ... }")
                    std::string fwd = "([&]()->Value{ if (const Value* __b = RT.builtinRef(" + cesc(nm) + ")) return *__b; "
                                      "return Value::closure([=](ValueList& __a)->Value{ return " + builtinCall(nm, "__a") + "; }); }())";
                    // …but the environment first, as the interpreter's `&name`
                    // looks: a routine a `use`d module put there is that
                    // Callable itself — its .WHY, .name and identity — not a
                    // closure forwarding to it by name. (Even a module this
                    // compile could not read, whose exports it never learned.)
                    if (moduleMode_) return "RT.envAmpOrAt(" + aotSlot(v->name) + ", " + cesc(v->name) + ", " + fwd + ")";
                    return "RT.envAmpOr(" + cesc(v->name) + ", " + fwd + ")";
                }
                if (v->name == "$?LINE") return "Value::integer(" + std::to_string(v->line) + ")";
                {
                    // deterministic magicals compile natively; state-dependent ones
                    // ($*EXECUTABLE/$*PROGRAM/$?FILE — need runtime paths the compiled
                    //  binary doesn't carry) fall back to the (correct) interpreter bundle.
                    static const std::set<std::string> dyn = {
                        "$*CWD","$*RAKU","$*PERL","$?RAKU","$?PERL","$*OUT","$*ERR","$*IN",
                        "$*DISTRO","$*KERNEL","$*VM","$*SPEC","$*TMPDIR"};
                    if (dyn.count(v->name)) return "RT.dynVar(" + cesc(v->name) + ")";
                }
                if ((v->name == "$!" || v->name == "$/") && boundSpecials.count(v->name))
                    return mangleVar(v->name); // bound as a parameter in this body
                if ((v->name.size() > 1 && v->name[1] == '*') || v->name == "$!" || v->name == "$/")
                    return "RT.dynVar(" + cesc(v->name) + ")"; // resolved from the live env at runtime
                if (v->name == "$?FILE") return "Value::str(RT.srcFile_)";       // compile-time constant ($?LINE answered above)
                if (!moduleMode_ && (v->name == "$=pod" || v->name == "@=pod")) {
                    readsPod_ = true;
                    return "Value::array(RT.podDomNow())";
                }
                // Refuse the remaining compiler variables without a native form.
                if (v->name.size() > 1 && (v->name[1] == '?' || v->name[1] == '!' ||
                                           v->name[1] == '=' || v->name[1] == '~'))
                    unsupported("special/dynamic variable '" + v->name + "'");
                if (v->name.size() > 1 && v->name[0] == '$' &&
                    std::all_of(v->name.begin() + 1, v->name.end(), [](unsigned char c) { return ascii::isdigit(c); })) {
                    // $0/$1/… are positional captures of the current match ($/) —
                    // read through the live env (RT.regexMatch stores it there),
                    // except when $/ is a bound parameter (action methods)
                    std::string slash = boundSpecials.count("$/") ? mangleVar("$/")
                                      : "RT.dynVar(" + cesc("$/") + ")";
                    return "rtIndexGet(" + slash + ", Value::integer(" + v->name.substr(1) + "LL), false)";
                }
                // a bare `@`/`%` TERM is a fresh empty container every mention —
                // the anonymous slot a `my @` declares carries the \x01 sentinel,
                // so no spelling of a name can reach it (the interpreter answers
                // these the same way)
                if (!v->declare && v->name.size() == 1 &&
                    (v->name[0] == '@' || v->name[0] == '%'))
                    return v->name[0] == '@' ? "Value::array()" : "Value::makeHash()";
                if (v->declare) refuseDeclTraits(v);
                refusePackageVar(v->name);
                return varRef(v->name); // scalars, @arrays and %hashes are all C++ Value locals
            }
            case NK::SelfTerm:
                if (self_.empty()) unsupported("`self` outside a method");
                return self_;
            case NK::Whatever:
                // `**` is a HyperWhatever, which curries and slices as no `*` does
                if (static_cast<WhateverExpr*>(e)->hyper) unsupported("a HyperWhatever (`**`)");
                if (wcDepth) {
                    int k = wcArity.back()++;
                    std::string an = "__w" + std::to_string(wcDepth);
                    return "(" + an + ".size()>" + std::to_string(k) + "?" + an + "[" + std::to_string(k) + "]:Value::any())";
                }
                return "Value::whatever()";
            case NK::BlockExpr: return emitBlockClosure(static_cast<BlockExpr*>(e));
            case NK::Range: {
                auto* r = static_cast<RangeExpr*>(e);
                // `0..*-2`: an endpoint that is a WhateverCode resolves against the
                // list it indexes (or curries the range), which the interpreter's
                // range does; rtRangeVal takes only a bare `*`, and numified the
                // code to 0 — `@l[0..*-2]` was the first element alone.
                auto codeEnd = [](Expr* x) { return x && x->kind != NK::Whatever && hasStarLit(x); };
                if (codeEnd(r->from.get()) || codeEnd(r->to.get()))
                    unsupported("a range with a WhateverCode endpoint");
                // integer literal endpoints keep the direct construction; anything else
                // goes through rtRangeVal so string ranges ('a'..'z') materialise via succ
                if (r->from->kind == NK::IntLit && r->to->kind == NK::IntLit &&
                    static_cast<IntLit*>(r->from.get())->big.empty() &&
                    static_cast<IntLit*>(r->to.get())->big.empty()) // a bigint endpoint must not truncate
                    return "Value::range((" + ex(r->from.get()) + ").toInt(), (" + ex(r->to.get()) + ").toInt(), "
                         + (r->exFrom ? "true" : "false") + ", " + (r->exTo ? "true" : "false") + ")";
                return "rtRangeVal(" + ex(r->from.get()) + ", " + ex(r->to.get()) + ", "
                     + (r->exFrom ? "true" : "false") + ", " + (r->exTo ? "true" : "false") + ")";
            }
            case NK::RegexLit: {
                auto* rl = static_cast<RegexLit*>(e);
                std::string topic = topics.empty() ? "RT.dynVar(\"$_\")" : topics.back();
                if (std::string bound = boundRegex(rl); !bound.empty())
                    return "([&]()->Value{ Value __rx = " + bound + "; return RT.regexMatch((" +
                           topic + ").toStr(), __rx.s, &__rx); }())";
                requireEngineOnlyRegex(rl->pattern, "a regex");
                return "RT.regexMatch((" + topic + ").toStr(), " + cesc(rl->pattern) + ")";
            }
            case NK::SubstLit: { // bare s/// (or tr///): mutates the topic, like `$_ ~~ s///`
                auto* sub = static_cast<SubstLit*>(e);
                requireEngineOnlyRegex(sub->pattern, "an `s///` pattern");
                requireEngineOnlyRegex(sub->repl, "an `s///` replacement");
                std::string tgt = topics.empty() ? "RT.dynVarRef(\"$_\")" : topics.back();
                return "RT.substApply(&(" + tgt + "), " + cesc(sub->pattern) + ", "
                     + cesc(sub->repl) + ", " + (sub->nonMut ? "true" : "false") + ")";
            }
            case NK::Index: {
                auto* ix = static_cast<Index*>(e);
                if (!ix->adverb.empty()) {
                    if (ix->adverb.find('$') != std::string::npos) unsupported("a conditional ($var) index adverb");
                    if (!ix->index || isSliceSubscript(ix->index.get()) || ix->multiDim) unsupported("an adverb on a slice subscript");
                    std::string keyE = exArg(ix->index.get());
                    if (ix->adverb.find("delete") != std::string::npos) // mutates: needs an lvalue base
                        return "rtIndexAdverb(" + lvalueExpr(ix->base.get()) + ", " + keyE + ", "
                             + (ix->isHash ? "true" : "false") + ", " + cesc(ix->adverb) + ")";
                    return "([&]()->Value{ Value __b = " + ex(ix->base.get()) + "; return rtIndexAdverb(__b, " + keyE + ", "
                         + (ix->isHash ? "true" : "false") + ", " + cesc(ix->adverb) + "); }())";
                }
                if (!ix->isHash && ix->index && ix->index->kind == NK::Range) {
                    auto* r = static_cast<RangeExpr*>(ix->index.get());
                    if (r->to && r->to->kind == NK::Whatever && r->from && !hasWhatever(r->from.get()))
                        return "rtSliceFrom(" + ex(ix->base.get()) + ", (" + ex(r->from.get()) + ").toInt(), "
                             + (r->exFrom ? "true" : "false") + ")"; // @a[$i .. *]
                }
                // `@a[$i; $j]` on a shaped array walks a level per index, which is
                // AT-POS's job — the same one the interpreter calls, so a compiled
                // multi-dim read cannot drift from an interpreted one. (Slicing a
                // dimension, `@a[1; *]`, is refused in shapedDims below rather than
                // answered wrongly.)
                if (ix->multiDim)
                    return "RT.dimsGet(" + ex(ix->base.get()) + ", ValueList{"
                         + multiDimArgs(ix) + "})";
                std::string fn = hasWhatever(ix->index.get()) ? "RT.idxW" : "rtIndexGet"; // @a[*-1] / @a[*]
                // (an array declared native: its word while it is packed)
                if (fn == "rtIndexGet" && !ix->isHash && nativeArrayBase(ix->base.get()))
                    return "rtIndexGetP(" + ex(ix->base.get()) + ", " + ex(ix->index.get()) + ")";
                if (fn == "rtIndexGet" && (ix->base->kind == NK::VarExpr || ix->base->kind == NK::Index ||   // (scalarAsListIndex's inContainer;
                                           ix->base->kind == NK::Whatever))                          // `*.[1]` reads as `{ $_[1] }`)
                    fn = ix->base->kind == NK::VarExpr && readonlyVars_.count(static_cast<VarExpr*>(ix->base.get())->name) ? "rtIndexGetB" : "rtIndexGetC";
                return fn + "(" + exVal(ix->base.get()) + ", " + ex(ix->index.get()) + ", "
                     + (ix->isHash ? "true" : "false") + ")";
            }
            case NK::NameTerm: {
                const std::string& n = static_cast<NameTerm*>(e)->name;
                if ((sigilless_.count(n) || topVars_.count(n)) && static_cast<NameTerm*>(e)->ofType.empty() && !static_cast<NameTerm*>(e)->defConstraint)
                    return mangleVar(n);   // a sigilless local (declVar), or a top level's global: before `tau` or `e`
                // A PARAMETERIZED type — Buf[int8], Array[Int], a role pun Q[Int].
                // The parameters live in `ofType` and nothing here read them, so
                // `Buf[int8].new(-5, 3)` compiled to plain `Buf.new(-5, 3)` and
                // answered Nil where the interpreter and Rakudo both answer -5 —
                // silently, which is the worst way to be wrong. Resolving them
                // here would mean a second copy of the interpreter's role-pun,
                // enum and colonpair handling (InterpreterCore.cpp's NameTerm eval),
                // and that is exactly the drift rtNameTerm exists to prevent —
                // so this hands the program to the bundling fallback instead.
                if (!static_cast<NameTerm*>(e)->ofType.empty())
                    unsupported("the parameterized type '" + n + "[" +
                                static_cast<NameTerm*>(e)->ofType + "]'");
                // `Foo:D` / `Foo:U` — the smiley RIDES on the type value, which is
                // what lets `.^name` report it, smartmatch test definedness
                // alongside the type and `.^base_type` strip it back off. Emitted
                // as a plain name the smiley was dropped, so `Any:D.^name` said
                // "Any" and `Any ~~ Any:D` was True. Placed where the
                // interpreter's NameTerm eval places it: ahead of every lookup.
                if (int dc = static_cast<NameTerm*>(e)->defConstraint)
                    return "([&]()->Value{ Value _t = Value::typeObj(" + cesc(n) + "); _t.i = " +
                           std::to_string(dc) + "; return _t; }())";
                if (n == "callframe") builtinCall(n, "");   // `callframe.line`: refused as the call is
                if (n == "True")  return "Value::boolean(true)";
                if (n == "False") return "Value::boolean(false)";
                if (n == "Nil")   return "Value::nil()";
                if (n == "Inf" || n == "\xe2\x88\x9e") return "Value::number(INFINITY)"; // Inf / ∞
                if (n == "NaN") return "Value::number(NAN)";
                if (n == "pi" || n == "\xcf\x80")  return "Value::number(3.14159265358979323846)";
                if (n == "e")     return "Value::number(2.71828182845904523536)";
                if (n == "tau")   return "Value::number(6.28318530717958647692)";
                if (n == "rand")  return "Value::number(randDouble())";
                if (enumKeys.count(n)) return mangleVar(n); // enum value (bound as a global)
                if (topVars_.count(n))  return mangleVar(n); // sigilless top-level var/constant (a global)
                // user-declared code wins over type names, matching the interpreter's
                // env-first NameTerm resolution (a `sub Date {…}` calls the sub).
                if (codeVars.count(n)) return "RT.callCallable(" + mangleVar("&" + n) + ", ValueList{}, nullptr, false, true)"; // `my &rs` (arity-checked, as written)
                if (userSubs.count(n))
                    return rwSubs.count(n) ? "([&]()->Value{ ValueList __rw{}; return " + mangleSub(n) + "(__rw); }())"
                                           : mangleSub(n) + "(ValueList{})";        // zero-arg sub call
                if (multiNames.count(n)) return mangleSub(n) + "(ValueList{})";     // zero-arg multi dispatch
                if (envSubs.count(n))    return "RT.callCallable(RT.dynVar(" + cesc("&" + n) + "), ValueList{}, nullptr, false, true)"; // lexical sub
                if (classNames.count(n)) return "Value::typeObj(" + cesc(n) + ")";  // a user class: a type object
                // a bare `fail` in a routine (the Call case's rtFailRoutine)
                if (n == "fail" && !moduleExports_.count(n) && !callEnvNames_.count(n))
                    if (std::string fc = failCall("ValueList{}"); !fc.empty()) return fc;
                // a statement label as a term (`next(L)`, `L.last`, `:label(L)`):
                // the interpreter builds the Label from the unit's label table,
                // which compiled code does not carry, and rtNameTerm would mint a
                // type object named L — so the program is bundled instead
                if (labelNames.count(n)) unsupported("the statement label '" + n + "' used as a term");
                if (const char* why = builtinRefusal(n, false)) throw CodegenError{why, true};   // a bare `proceed`
                // a core type name nothing can rebind: resolved once per site
                if (stableNameTerm(n))
                    return "([&]() -> Value { static Value __v; static const bool __ok = RT.rtStableNameTerm(" +
                           cesc(n) + ", __v); return __ok ? __v : RT.rtNameTerm(" + cesc(n) + "); }())";
                // anything else resolves at runtime like the interpreter's NameTerm:
                // env value, zero-arg &routine/builtin call, else a type object
                if (moduleMode_ && n != "Empty" && n.find("::") == std::string::npos)
                    return "RT.rtNameTermAt(" + aotSlot(n) + ", " + aotSlot("&" + n) + ", " + cesc(n) + ")";
                return "RT.rtNameTerm(" + cesc(n) + ")";
            }
            case NK::Ternary: {
                // a branch is a VALUE: `True ?? /y/ !! /z/` is the Regex (exVal)
                auto* t = static_cast<Ternary*>(e);
                return "(" + exBool(t->cond.get()) + " ? (" + exVal(t->then.get()) + ") : (" + exVal(t->els.get()) + "))";
            }
            case NK::NqpOp: {
                // `use nqp` subset. Control forms emit native C++ (their args must
                // not all evaluate eagerly); every leaf op evaluates its args and
                // calls the shared runtime entry rtNqpOp — so the compiled binary
                // uses the exact same op logic as the interpreter.
                auto* nq = static_cast<NqpOp*>(e);
                auto& a = nq->args;
                switch (nq->op) {
                    case NqpOpc::Stmts: {                 // eval each, value = last
                        std::string o = "([&]()->Value{ Value __r = Value::nil();";
                        for (auto& x : a) o += " __r = (" + ex(x.get()) + ");";
                        return o + " return __r; }())";
                    }
                    case NqpOpc::While:                   // loop while/until cond
                    case NqpOpc::Until: {
                        if (a.size() < 2) return "Value::nil()";
                        std::string body;
                        for (size_t i = 1; i < a.size(); i++) body += " (void)(" + ex(a[i].get()) + ");";
                        std::string neg = nq->op == NqpOpc::Until ? "!" : "";
                        return "([&]()->Value{ while (" + neg + exBool(a[0].get()) + ") {" + body +
                               " } return Value::nil(); }())";
                    }
                    case NqpOpc::IfNull: {                 // arg0 unless it's null
                        std::string alt = a.size() > 1 ? ex(a[1].get()) : "Value::nil()";
                        return "([&]()->Value{ Value __v = (" + ex(a[0].get()) +
                               "); return (__v.t==VT::Nil||__v.t==VT::Any) ? (" + alt + ") : __v; }())";
                    }
                    case NqpOpc::Handle: {                // try expr; a CATCH handler's value on throw
                        if (a.empty()) return "Value::nil()";
                        std::string o = "([&]()->Value{ try { return (" + ex(a[0].get()) +
                                        "); } catch (RakuError&) {";
                        for (size_t i = 1; i + 1 < a.size(); i += 2)
                            o += " if ((" + ex(a[i].get()) + ").toStr() == \"CATCH\") return (" +
                                 ex(a[i + 1].get()) + ");";
                        return o + " } return Value::nil(); }())";
                    }
                    default:                              // eager leaf op
                        // rtNqpOp takes ValueList& (push/bindpos mutate the array
                        // arg in place) — bind a named local to hand it an lvalue
                        return "([&]()->Value{ ValueList __na = " + argsVL(a) +
                               "; return rtNqpOp(NqpOpc(" + std::to_string((int)nq->op) +
                               "), __na); }())";
                }
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                if (u->op.size() >= 3 && u->op.front() == '[' && u->op.back() == ']') { // reduce metaop [+] [*] …
                    // (the runtime's reduce applies the built-in: see metaOverDeclared)
                    std::string inner = u->op.substr(1, u->op.size() - 2);
                    if (inner.size() > 1 && inner[0] == '\\') inner.erase(0, 1);   // [\+], the triangle form
                    if (opHere("infix:<" + inner + ">") || metaOverDeclared(inner))
                        unsupported("a reduction over the program's own infix:<" + inner + ">");
                    if (const char* why = reduceRefusal(u)) unsupported(why);
                    return "rtReduce(RT, " + cesc(u->op.substr(1, u->op.size() - 2)) + ", " + exArg(u->operand.get()) +
                           // (each comma item ONE operand, as the interpreter takes them: see rtReduce)
                           (u->operand->kind == NK::ListExpr &&
                                    static_cast<ListExpr*>(u->operand.get())->items.size() != 1
                                ? ", true)" : ")");
                }
                if (u->op == "do" || u->op == "try") { // do { } / try { }  (value = last statement)
                    if (u->operand->kind == NK::BlockExpr && !static_cast<BlockExpr*>(u->operand.get())->phaser.empty()) throw CodegenError{"a phaser used as a value (" + static_cast<BlockExpr*>(u->operand.get())->phaser + ")", /*routineWide=*/true};   // `now - ENTER now`: at its phase
                    std::string body;
                    // a Failure the block returns is consumed (rtTryFailure),
                    // unless the block says `no fatal`: then it is the value
                    bool noFatal = false;
                    if (u->operand->kind == NK::BlockExpr)
                        for (auto& s : static_cast<BlockExpr*>(u->operand.get())->body)
                            if (s->kind == NK::UseStmt && static_cast<UseStmt*>(s.get())->isNo &&
                                static_cast<UseStmt*>(s.get())->module == "fatal")
                                noFatal = true;
                    // (a `try` BLOCK is under use fatal — not one that says `no fatal`; a
                    // blockless `try EXPR`'s call sites are not)
                    struct TryHere { int& n; bool on; TryHere(int& x, bool o) : n(x), on(o) { n += on; } ~TryHere() { n -= on; } }
                        __th{tryHere_, u->op == "try" && u->operand->kind == NK::BlockExpr && !noFatal};
                    struct Iife { int& n; explicit Iife(int& x) : n(x) { n++; } ~Iife() { n--; } } __iife{iife_};
                    LoopJumpBarrier __bar{this};   // the body is a lambda: no break/continue/goto out of it
                    if (u->operand->kind == NK::BlockExpr) { CellScope __cs{this}; DeclScope __ds{this};   // …and a block, whose `my`s are its own
                        auto* be = static_cast<BlockExpr*>(u->operand.get());
                        body = capture([&]() {
                            if (emitCatchSequence(be->body, 0)) return;
                            for (size_t i = 0; i < be->body.size(); i++) {
                                Stmt* s = be->body[i].get();
                                if (bodyLeave(be->body, i)) continue;
                                if (i + 1 == be->body.size() && s->kind == NK::ExprStmt)
                                    line(0, "return " + tailValue(static_cast<ExprStmt*>(s)->e.get()) + ";");
                                // A block-final if/given IS the block's value, the
                                // same way it is in a sub body and in a block
                                // closure. Run as a plain statement its branch
                                // value was dropped on the floor, so `my $x = do {
                                // if … { 'y' } else { 'n' } }` — and every `do
                                // given` — came back Any.
                                else if (i + 1 == be->body.size() && tailStatement(s, 0)) ;
                                else {
                                    // a value-context loop collects per-iteration values —
                                    // stmt() would discard them (`my @a = do for 1..3 {…}`)
                                    if ((s->kind == NK::ForStmt   && static_cast<ForStmt*>(s)->asExpr) ||
                                        (s->kind == NK::WhileStmt && static_cast<WhileStmt*>(s)->asExpr) ||
                                        (s->kind == NK::LoopStmt  && static_cast<LoopStmt*>(s)->asExpr))
                                        unsupported("a do-loop collecting values");
                                    stmt(s, 0);
                                }
                            }
                            line(0, std::string("return ") + tailFallback(be->body) + ";");
                        });
                    } else body = "return " + exArg(u->operand.get()) + ";\n";
                    if (u->op == "do") return "([&]()->Value{\n" + body + "}())";
                    return "([&]()->Value{ RtTryScope __ts(Interpreter::tctx()); try { Value __r = ([&]()->Value{\n" + body + "}()); " +
                           std::string(noFatal ? "" : "if (rtTryFailure(RT, __r)) return Value::nil(); ") +
                           "RT.dynVarRef(\"$!\") = Value::nil(); return __r; } "
                           "catch (const RakuError& __e) { RT.dynVarRef(\"$!\") = RT.exceptionFor(__e); return Value::nil(); } }())";
                }
                if (u->op == "gather") { // gather { … take … } — probe-and-double lazy, like the interp
                    std::string body;
                    Nest __nest{this, 'b'};   // lazy: the body may run after the routine has returned
                    LoopJumpBarrier __bar{this};   // …in a lambda of its own: no break/continue/goto out of it
                    gatherDepth_++;   // loops in here check the probe's budget per iteration
                    MagicScope __ms{this, static_cast<Node*>(u->operand.get())};
                    if (u->operand->kind == NK::BlockExpr) {
                        auto* be = static_cast<BlockExpr*>(u->operand.get());
                        body = capture([&]() { for (auto& s : be->body) stmt(s.get(), 0); });
                    } else body = exArg(u->operand.get()) + ";\n";
                    gatherDepth_--;
                    return "RT.rtGather(Value::closure([=](ValueList&)->Value{\n" + __ms.pro + body + "return Value::any(); }))";
                }
                if (u->op == "next" || u->op == "last" || u->op == "redo") {
                    if (u->operand) unsupported("labelled/valued loop control in expression position");
                    // `$x > 3 and last` — throw the interpreter's control signal; the
                    // enclosing native loop body catches it (loopBody)
                    return u->op == "next" ? "rtThrowNext()"
                         : u->op == "last" ? "rtThrowLast()" : "rtThrowRedo()";
                }
                if (u->postfix) { // $x++ / $x-- as an expression: yield the old value
                    if (u->op == "i") return "RT.postfixIPub(" + ex(u->operand.get()) + ")"; // (2+3)i
                    if (u->op != "++" && u->op != "--") unsupported("postfix " + u->op);
                    checkWritable(u->operand.get());
                    bool ask = false;
                    if (Index* nix = nativeElemTarget(u->operand.get(), ask, true))
                        return viewSyncWrap(u->operand.get(), nativeElemStep(nix, ask, u->op == "++", true));
                    std::string delta = u->op == "++" ? "1" : "-1";
                    std::string add = "rtStep(_o, " + std::string(u->op == "++" ? "true" : "false") +
                                      ", [&]() -> Interpreter& { return RT; })";
                    if (auto* nv = nativeScalarRef(u->operand.get()))   // a native wraps, and stays native
                        add = "rtNativeStoreLike(_o, rtNativeAdd(_o, Value::integer(" + delta + ")), " +
                              cesc(nv->name) + ", true)";
                    return viewSyncWrap(u->operand.get(), "([&]()->Value{ Value& _r=" + stepLvalueExpr(u) +
                           "; Value _o=_r; _r=" + checkedStore(u->operand.get(), add) + "; return rtStepOld(std::move(_o)); }())");
                }
                if (u->op == "++" || u->op == "--") { // prefix: yield the new value
                    checkWritable(u->operand.get());
                    bool ask = false;
                    if (Index* nix = nativeElemTarget(u->operand.get(), ask, true))
                        return viewSyncWrap(u->operand.get(), nativeElemStep(nix, ask, u->op == "++", false));
                    std::string delta = u->op == "++" ? "1" : "-1";
                    std::string add = "rtStep(_r, " + std::string(u->op == "++" ? "true" : "false") +
                                      ", [&]() -> Interpreter& { return RT; })";
                    if (auto* nv = nativeScalarRef(u->operand.get()))
                        add = "rtNativeStoreLike(_r, rtNativeAdd(_r, Value::integer(" + delta + ")), " +
                              cesc(nv->name) + ", true)";
                    return viewSyncWrap(u->operand.get(), "([&]()->Value{ Value& _r=" + stepLvalueExpr(u) +
                           "; _r=" + checkedStore(u->operand.get(), add) + "; return _r; }())");
                }
                if (u->op == "quietly") { // suppress warn() output in the operand
                    std::string body = u->operand->kind == NK::BlockExpr
                        ? "RT.callCallable(" + emitBlockClosure(static_cast<BlockExpr*>(u->operand.get())) + ", ValueList{})"
                        : exArg(u->operand.get());
                    return "([&]()->Value{ RT.quietDepth_++; try { Value __q = " + body +
                           "; RT.quietDepth_--; return __q; } catch (...) { RT.quietDepth_--; throw; } }())";
                }
                // `?`/`!` of a regex: its truth on the spot, the match (rxTruthy)
                if ((u->op == "!" || u->op == "not" || u->op == "?") && rxTruthy(u->operand.get()) &&
                    !opDeclared("prefix:<" + u->op + ">"))
                    return std::string("Value::boolean(") + (u->op == "?" ? "" : "!") + exBool(u->operand.get()) + ")";
                // `\(…)`: the argument list it stands for, a call's parts (emitArg: `k => v` named) as a
                // Capture (rtCapture). A Capture holds its parts' containers, which a native local has none of
                if (u->op == "capture") {
                    const bool many = u->operand->kind == NK::ListExpr && !static_cast<ListExpr*>(u->operand.get())->parenned;
                    std::vector<Expr*> parts;
                    if (many) for (auto& it : static_cast<ListExpr*>(u->operand.get())->items) parts.push_back(it.get());
                    else parts.push_back(u->operand.get());
                    std::string vl;
                    for (Expr* pt : parts) {
                        Expr* in = pt->kind == NK::Pair && static_cast<PairExpr*>(pt)->value ? static_cast<PairExpr*>(pt)->value.get() : pt;
                        if (in->kind == NK::VarExpr || in->kind == NK::Index || isSlip(in)) unsupported("a capture of a container (`\\($x)`)");
                        vl += (vl.empty() ? "" : ", ") + emitArg(pt);
                    }
                    return "rtCapture(ValueList{" + vl + "}, " + (many ? "true" : "false") + ")";
                }
                std::string x = ex(u->operand.get());
                // A user `prefix:<op>` that overloads this spelling: a multi wins
                // over the built-in for an object operand, which is evalUnary's
                // own gate, and a plain sub for every operand (its first arm), so
                // that one is a call and nothing else; a lexical binding decides
                // at run time which of the two it is (rtValuePrefix). The built-in
                // is untouched — it is emitted against the temp instead of against
                // the operand expression, so the operand is still evaluated once.
                if (const std::string pn = "prefix:<" + u->op + ">"; opDeclared(pn)) {
                    refuseModuleOp(pn);
                    std::string test;
                    if (std::string f = lexOpValue(pn); !f.empty()) test = "rtValuePrefix(RT, " + f + ", _uo, _ur)";
                    else if (multiNames.count(pn)) test = "rtUserPrefix(" + userOpPtr(userOpFn(pn)) + ", _uo, _ur)";
                    else if (!userOpFn(pn).empty()) return "(" + userOpPtr(userOpFn(pn)) + ")(ValueList{" + x + "})";
                    if (!test.empty())
                        return "([&]()->Value{ Value _uo = " + x + "; Value _ur; if (" + test + ") return _ur; return " +
                               prefixBuiltin(u, "_uo") + "; }())";
                }
                return prefixBuiltin(u, x);
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(e);
                if (rereadInfix(b->op, b->lhs.get()) && preKeyNode_ != b->lhs.get()) {   // `($n += 2) * …` (codegen/Reread.cpp)
                    std::string lc = ex(b->lhs.get()), rc = ex(b->rhs.get()), ap; auto k = std::exchange(preKeyNode_, b->lhs.get()); auto kc = std::exchange(preKeyCode_, std::string("__rl")); auto v = std::exchange(preEvalNode_, b->rhs.get()); auto vc = std::exchange(preEvalCode_, std::string("__rr"));
                    ap = ex(b); preKeyNode_ = k; preKeyCode_ = kc; preEvalNode_ = v; preEvalCode_ = vc; return rereadOperands(b->lhs.get(), lc, rc, [&](Expr* t) { return natElemArg(t, ex(t)); }, ap); }
                // `$obj does Role`, `$x but Role`: a mixin, which the interpreter's
                // own arm performs (the runtime operator table has no entry — compiled,
                // it died "Unsupported operator 'does'")
                if (b->op == "does" || b->op == "but") unsupported("a `" + b->op + "` mixin");
                if (metaOverDeclared(b->op))
                    unsupported("the metaoperator `" + b->op + "` over the program's own infix");
                // …and the topicalizing short-circuits, which bind `$_` to the left
                // side for the right (the operator table has none of the three)
                if (b->op == "andthen" || b->op == "orelse" || b->op == "notandthen")
                    unsupported("`" + b->op + "`");
                // `@a Z @b Z @c` is ONE list-infix chain producing 3-tuples (the
                // interpreter's armZX); folded in pairs it zipped tuples with a
                // list, `(("x", 1), "l")` — same for X.
                if ((b->op == "Z" || b->op == "X") && b->lhs->kind == NK::Binary &&
                    static_cast<Binary*>(b->lhs.get())->op == b->op) {
                    std::vector<Expr*> chain;
                    Expr* cur = b;
                    while (cur->kind == NK::Binary && static_cast<Binary*>(cur)->op == b->op) {
                        chain.push_back(static_cast<Binary*>(cur)->rhs.get());
                        cur = static_cast<Binary*>(cur)->lhs.get();
                    }
                    chain.push_back(cur);
                    std::reverse(chain.begin(), chain.end());
                    std::string items;
                    for (Expr* x : chain) items += (items.empty() ? "" : ", ") + ex(x);
                    return "([&]()->Value{ ValueList __zl{" + items + "}; return RT.applyReducePublic(" +
                           cesc(b->op) + ", __zl); }())";
                }
                // smartmatch against a regex literal: `$x ~~ /.../`
                if ((b->op == "~~" || b->op == "!~~") && b->rhs->kind == NK::RegexLit) {
                    // (the interpreter's own: a junction autothreads, a list matches by element)
                    auto* rl = static_cast<RegexLit*>(b->rhs.get());
                    if (std::string bound = boundRegex(rl); !bound.empty())
                        return "([&]()->Value{ Value __subject = " + ex(b->lhs.get()) +
                               "; return RT.regexLitMatch(" + cesc(b->op) +
                               ", __subject, RT.closedRegexSource(" + bound + "), " +
                               (rl->isM ? "true" : "false") + "); }())";
                    requireEngineOnlyRegex(rl->pattern, "a regex");
                    return "RT.regexLitMatch(" + cesc(b->op) + ", " + ex(b->lhs.get()) + ", " +
                           cesc(rl->pattern) + ", " + (rl->isM ? "true" : "false") + ")";
                }
                // substitution: `$x ~~ s/pat/repl/` (and tr///, S///) — one runtime call
                // that mutates the target through its lvalue like the interpreter does
                if (b->op == "~~" && b->rhs->kind == NK::SubstLit) {
                    auto* sub = static_cast<SubstLit*>(b->rhs.get());
                    requireEngineOnlyRegex(sub->pattern, "an `s///` pattern");
                    requireEngineOnlyRegex(sub->repl, "an `s///` replacement");
                    if (!sub->nonMut) checkWritable(b->lhs.get());
                    return "RT.substApply(&(" + lvalueExpr(b->lhs.get()) + "), "
                         + cesc(sub->pattern) + ", " + cesc(sub->repl) + ", "
                         + (sub->nonMut ? "true" : "false") + ")";
                }
                if (b->op == "xx") {
                    // an endless `xx`, or a thunk that a count past the build
                    // cap would have to run as it is read: bundled (xxRefusal).
                    // A plain value past the cap is generated on demand.
                    if (const char* why = xxRefusal(b, litConsts_)) unsupported(why);
                    // list repetition thunks its left side (re-evaluate per copy);
                    // rtXxAppend splices a Slip's elements (`|(1,2) xx 2` is 4 elems).
                    // A regex literal there is the Regex (`/x/ xx 2`, exVal)
                    std::string L = exVal(b->lhs.get()), R = exVal(b->rhs.get());
                    // …and a count that names no count at all (`NaN`, `-Inf`) is
                    // the same refusal the interpreter gives, so the two engines
                    // agree on S03-operators/repeat.t's throws-like block.
                    return "([&]()->Value{ Value _c=(" + R + "); rtXxCountCheck(_c); long long _n=rtXxCount(_c); "
                           "if (rtXxBuildsOnDemand(_c, _n)) return rtXxOnDemand(" + L + ", _c, false); Value _o=Value::array(); _o.isList=true; _o.s=\"Seq\"; "
                           "for(long long _i=0;_i<_n;_i++) rtXxAppend(*_o.arr(), " + L + "); return _o; }())";
                }
                if (b->op == "^..." || b->op == "^...^")
                    unsupported("a ^...-form sequence"); // no native arm: fall back rather than die in applyArith
                if (b->op == "..." || b->op == "...^") {
                    // sequence operator: seeds emit per-element (a `* + *` seed becomes a
                    // generator closure); a bare `*`/Inf endpoint marks the sequence infinite.
                    // `...` is a LIST infix, so a chain (`1 ... 5 ... 1`) or a comma group
                    // on the right (`'A'...'Z', 'a'...'z'`) is ONE operator over a list of
                    // lists — the same walk the interpreter does, into the shared
                    // RT.seqOpGroups.
                    auto isSeqOp = [](const std::string& o) { return o == "..." || o == "...^"; };
                    std::vector<Binary*> spine;
                    for (Expr* n = const_cast<Binary*>(b); n && n->kind == NK::Binary &&
                             isSeqOp(static_cast<Binary*>(n)->op); n = static_cast<Binary*>(n)->lhs.get())
                        spine.push_back(static_cast<Binary*>(n));
                    std::reverse(spine.begin(), spine.end());
                    bool grouped = spine.size() > 1;
                    for (auto* sn : spine)
                        if (sn->rhs->kind == NK::ListExpr &&
                            !static_cast<ListExpr*>(sn->rhs.get())->parenned) grouped = true;
                    auto seedOf = [&](Expr* e) {
                        if (e->kind == NK::ListExpr) {
                            auto* le = static_cast<ListExpr*>(e);
                            std::string items;
                            for (size_t i = 0; i < le->items.size(); i++) {
                                if (i) items += ", ";
                                items += exArg(le->items[i].get());
                            }
                            return "listToArray({" + items + "})";
                        }
                        return exArg(e);
                    };
                    if (grouped) {
                        std::string groups, excl;
                        for (size_t i = 0; i < spine.size(); i++) {
                            std::string items;
                            Expr* r = spine[i]->rhs.get();
                            if (r->kind == NK::ListExpr && !static_cast<ListExpr*>(r)->parenned) {
                                auto* le = static_cast<ListExpr*>(r);
                                for (size_t k = 0; k < le->items.size(); k++) {
                                    if (k) items += ", ";
                                    items += le->items[k]->kind == NK::Whatever ? "Value::whatever()"
                                                                                : exArg(le->items[k].get());
                                }
                            }
                            else items = r->kind == NK::Whatever ? "Value::whatever()" : exArg(r);
                            if (i) { groups += ", "; excl += ", "; }
                            groups += "ValueList{" + items + "}";
                            excl += spine[i]->op == "...^" ? "1" : "0";
                        }
                        return "RT.seqOpGroups(" + seedOf(spine.front()->lhs.get()) +
                               ", std::vector<ValueList>{" + groups + "}, std::vector<char>{" + excl + "}, false)";
                    }
                    std::string L = seedOf(b->lhs.get());
                    std::string R = b->rhs->kind == NK::Whatever ? "Value::whatever()" : exArg(b->rhs.get());
                    return "RT.seqOp(" + L + ", " + R + ", " + (b->op == "...^" ? "true" : "false") + ")";
                }
                if (b->op.size() > 1 && b->op[0] == 'R' &&
                    (!ascii::isalnum((unsigned char)b->op[1]) || reverseWordOp(b->op))) {
                    // reverse metaop `a R/ b` == `b / a` — over a word base too
                    // (`Rcmp`, `Rleg`, `Rcoll`, `Rdiv`), which the run-time
                    // dispatch does not take spelled with its R: the interpreter
                    // strips it in applyBinOp, and this lowering has to as well.
                    // Every R reverses again (`RRcmp` is `cmp`).
                    size_t nr = 0;
                    while (nr < b->op.size() && b->op[nr] == 'R') nr++;
                    std::string L = ex(b->lhs.get()), R = ex(b->rhs.get());
                    if (nr % 2 == 0) std::swap(L, R);
                    // (`R×`: the built-in `*` — uniOpWritten)
                    return std::string(starFn(b)) + "(" + cesc(uniOpFold(b->op.substr(nr))) + ", " + R + ", " + L + ")";
                }
                // Smartmatch on two values: the interpreter's rule, not
                // applyArith's. A Callable matcher has to be INVOKED with the
                // topic — that arm lives in evalBinary, which this code never
                // runs, so `200 ~~ (* > 100)` compared a Code object with a
                // number and answered False. The right side is a MATCHER, so a
                // `*` in it curries there rather than over the whole match.
                // Each SIDE composes on its own here (matcher()), which is also
                // what makes a regex LITERAL on the left the Regex OBJECT rather
                // than a match against `$_`: `/a/ ~~ Callable` asks what a Regex
                // is (True), where a term-position regex matched the topic and
                // then asked whether that Match was a Callable.
                if (b->op == "~~" || b->op == "!~~") {   // …and the right side sees the left as `$_`, as in evalBinary
                    // (a BARE `$_` on the right is the topic OUTSIDE the match, read before the left side becomes it: `2 ~~ $_`)
                    const bool tp = exprMayUseTopic(b->rhs.get()) && !(b->rhs->kind == NK::VarExpr && !b->rhs->inParens && static_cast<VarExpr*>(b->rhs.get())->name == "$_");
                    std::string t = gensym("__smt"), L = matcher(b->lhs.get()); if (tp) topics.push_back(t);
                    std::string R = matcher(b->rhs.get()); if (!tp) return "rtSmartmatch(RT, " + cesc(b->op) + ", " + L + ", " + R + ")"; topics.pop_back();
                    return "[&](Value " + t + ") { return rtSmartmatch(RT, " + cesc(b->op) + ", " + t + ", " + R + "); }(" + L + ")";
                }
                // The short-circuit infixes pick a SIDE, so each side composes on
                // its own: `* > 2 && *.abs > 10` is two closures and the `&&`
                // hands back the second. Emitted as plain terms the method-call
                // half ran against the Whatever itself, and the `&&` answered
                // something that was not callable at all.
                if (b->op == "&&" || b->op == "and" || b->op == "||" || b->op == "or" || b->op == "//") {
                    std::string L = exArg(b->lhs.get()), R = exArg(b->rhs.get());
                    // a regex on the left holds by matching the topic (exValTruth)
                    if (b->op != "//" && rxTruthy(b->lhs.get())) {
                        L = exValTruth(b->lhs.get(), "_t");
                        if (b->op == "&&" || b->op == "and")
                            return "([&]()->Value{ bool _t = false; Value _a=(" + L + "); return _t?(" + R + "):_a; }())";
                        return "([&]()->Value{ bool _t = false; Value _a=(" + L + "); return _t?_a:(" + R + "); }())";
                    }
                    if (b->op == "&&" || b->op == "and")
                        return "([&]()->Value{ Value _a=(" + L + "); return RT.boolify(_a)?(" + R + "):_a; }())";
                    if (b->op == "||" || b->op == "or")
                        return "([&]()->Value{ Value _a=(" + L + "); return RT.boolify(_a)?_a:(" + R + "); }())";
                    // defined-or — including a Failure, which rtIsDefined knows about
                    return "([&]()->Value{ Value _a=(" + L + "); return !rtIsDefined(_a)?(" + R + "):_a; }())";
                }
                // (an operand is a value: `<a b> X~~ /a/` crosses the Regex)
                std::string L = exVal(b->lhs.get()), R = exVal(b->rhs.get());
                // A user `infix:<op>` that overloads this spelling. It wins for the
                // operand shapes it has candidates for and only those, which is
                // what rtUserInfix decides — the same two decisions evalBinary
                // makes. Without this the emitted code called the built-in
                // straight through and a compiled program quietly answered
                // differently from an interpreted one. A plain sub, a lexical
                // binding and a module's export are reached the same way
                // (userInfixCall). A `*` left for the runtime to curry would build
                // the BUILT-IN's closure, so that one form is refused; exArg has
                // already turned every other written `*` into a parameter. The
                // routine is asked for by the name WRITTEN: `×` is `infix:<×>`,
                // whose built-in is `*`.
                if (std::string uc = userInfixCall(b->written(), b->op, L, R); !uc.empty()) {
                    if (wcDepth == 0 && (hasStarLit(b->lhs.get()) || hasStarLit(b->rhs.get())))
                        unsupported("a `*` curried over the program's own infix:<" + b->op + ">");
                    return uc;
                }
                // a NATIVE operation (Ast.h nativeNumericStatic): wraps at 64 bits,
                // and its value carries the native tags, as the interpreter's does
                if (nativeNumericStatic(b)) return nativeArithCall(b->op, L, R);
                if (std::string f = fastBin(b->op); !f.empty()) return f + "(" + L + ", " + R + ")"; // -O
                return std::string(starFn(b)) + "(" + cesc(knownOp(b->op)) + ", " + L + ", " + R + ")";
            }
            case NK::InterpStr: {
                auto* s = static_cast<InterpStr*>(e);
                if (s->parts.empty()) return "Value::str(\"\")";
                // A literal part contributes its C string directly — routing it
                // through Value::str(…).toStr() built and destroyed a whole
                // Value per part on every evaluation ("key$i" in a fill loop).
                // The parts join as `~` joins them, NFC across each seam
                // (nfcAppendPart, which the interpreter's interpolation uses):
                // appended as bytes, "$a$b" with $a = "e" and $b a combining
                // acute was two code points compiled and one interpreted. An
                // ASCII literal joins as it is, with no test at run time.
                bool asciiOnly = true;
                for (auto& p : s->parts) {
                    if (p->kind != NK::StrLit) { asciiOnly = false; break; }
                    for (unsigned char ch : static_cast<StrLit*>(p.get())->v) if (ch >= 0x80) asciiOnly = false;
                }
                if (asciiOnly) {
                    std::string lit;
                    for (auto& p : s->parts) lit += static_cast<StrLit*>(p.get())->v;
                    return "Value::str(" + cesc(lit) + ")";
                }
                // the parts join with `~`, and the program's own `infix:<~>` is asked
                // to join them (Interpreter::interpolateUser): this join is the built-in
                if (s->parts.size() > 1 && opHere("infix:<~>")) unsupported("an interpolation under the program's own infix:<~>");
                std::string o = "([&]()->Value{ std::string __is;";
                for (auto& p : s->parts) {
                    if (p->kind == NK::StrLit) {
                        const std::string& v = static_cast<StrLit*>(p.get())->v;
                        bool ascii = true;
                        for (unsigned char ch : v) if (ch >= 0x80) ascii = false;
                        o += ascii ? " __is += " + cesc(v) + ";" : " nfcAppendPart(__is, std::string(" + cesc(v) + "));";
                    }
                    else o += " nfcAppendPart(__is, rtInterpStr(" + ex(p.get()) + "));";
                }
                return o + " return Value::str(std::move(__is)); }())";
            }
            case NK::Call: {
                auto* c = static_cast<Call*>(e);
                // `take-rw` takes the CONTAINER its argument names, so the
                // gathered element writes back to it. The interpreter resolves
                // that storage from the argument EXPRESSION (Interpreter::
                // evalTakeRw); compiled code has native locals with no such
                // slots, and routing it through the builtin would silently take
                // a detached copy — `[1 2 3]` where every other backend says
                // `[2 3 4]`. Refuse, exactly as an `is rw` NativeCall param
                // does, and let --exe fall back to bundling and stay CORRECT.
                if (c->name == "take-rw" && !c->callee) unsupported("take-rw");
                // `so`/`not` of a regex: its truth on the spot, the match (rxTruthy)
                if (!c->callee && (c->name == "so" || c->name == "not") && c->args.size() == 1 &&
                    rxTruthy(c->args[0].get()) && !userSubs.count(c->name) && !multiNames.count(c->name) &&
                    !codeVars.count(c->name) && !envSubs.count(c->name) && !callEnvNames_.count(c->name))
                    return std::string("Value::boolean(") + (c->name == "not" ? "!" : "") + exBool(c->args[0].get()) + ")";
                // A `*` written under a USER operator — `*!`, `* quack 5`,
                // `(* + 1)!` — is a Whatever-curry, which evalCall builds and
                // the emitter below does not: it handed the operator the Whatever
                // itself, so `.map(*!)` died on `[*] 1..*`. Refused, so --exe
                // bundles and answers what the interpreter does.
                if (!c->callee && (c->name.rfind("infix:<", 0) == 0 || c->name.rfind("postfix:<", 0) == 0))
                    for (auto& a : c->args)
                        if (hasStarLit(a.get())) unsupported("a Whatever-curry over " + c->name);
                if (!c->callee) refuseRwCall(rwSubNames_, c->name, c->args);
                // `$n⚛++` lowers to a call named `atomic-fetch-inc`, and `cas`,
                // which the interpreter takes as special forms on the CONTAINER:
                // emitted as routine calls they died at run time ("Undefined
                // routine 'atomic-fetch-inc'"), and inside a DESTROY silently
                // counted nothing. The container's reference goes to the same
                // striped-lock helper the interpreter uses (Interpreter::atomicOn).
                if (!c->callee && !c->args.empty() && !userSubs.count(c->name) && !multiNames.count(c->name) &&
                    !codeVars.count(c->name) && !envSubs.count(c->name) && !callEnvNames_.count(c->name) &&
                    (c->name == "cas" ? c->args.size() >= 2
                                      : c->name.rfind("atomic-", 0) == 0 && c->args.size() <= 2)) {
                    checkWritable(c->args[0].get());
                    refuseConstrainedWrite(c->args[0].get(), "a `cas` or atomic store");
                    std::string more = "ValueList{";
                    for (size_t k = 1; k < c->args.size(); k++) more += (k > 1 ? ", " : "") + exArg(c->args[k].get());
                    more += "}";
                    const std::string vn = c->args[0]->kind == NK::VarExpr ? static_cast<VarExpr*>(c->args[0].get())->name : "";
                    return viewSyncWrap(c->args[0].get(), "([&]()->Value{ ValueList _m = " + more + "; Value& _r = " +
                           lvalueExpr(c->args[0].get()) + "; Value _o; if (!RT.atomicOn(" + cesc(c->name) +
                           ", _r, _m, " + cesc(vn) + ", _o)) throw RakuError{Value::typeObj(\"X::AdHoc\"), " +
                           cesc("Undefined routine '" + c->name + "'") + "}; return _o; }())");
                }
                // `E(1)` on the program's own enum: the member with that value, by
                // the interpreter's own routine for a call on an enum's type object
                if (!c->callee && enumTypes.count(c->name) && !userSubs.count(c->name) && !multiNames.count(c->name) &&
                    !codeVars.count(c->name) && !envSubs.count(c->name) && !callEnvNames_.count(c->name))
                    return "RT.enumCall(RT.rtNameTerm(" + cesc(c->name) + "), " + argsVL(c->args) + ")";
                // `Int($x)`, `Str($x)`, `MyClass($x)` — a TYPE called as a routine is
                // the coercion protocol (the argument's own method, COERCE, CALL-ME,
                // .new), which the interpreter's call evaluation carries and the
                // builtin table does not: compiled, it was "Undefined routine 'Int'"
                // at run time.
                if (!c->callee && !userSubs.count(c->name) && !multiNames.count(c->name) &&
                    !codeVars.count(c->name) && !envSubs.count(c->name) && !callEnvNames_.count(c->name) &&
                    (isKnownTypeName(c->name) || classNames.count(c->name) || aotTypeNames_.count(c->name))) {
                    // the core scalar coercers answer in Interpreter::typeCallCore,
                    // which is the interpreter's own arm for them — a class or a
                    // module type of the same name keeps the refusal
                    static const std::set<std::string> kCore = {"Str", "Int", "Num", "Bool", "Numeric", "Real", "Rat"};
                    if (kCore.count(c->name) && !classNames.count(c->name) && !aotTypeNames_.count(c->name) &&
                        !moduleExports_.count(c->name))
                        return "RT.rtTypeCall(" + cesc(c->name) + ", " + argsVL(c->args) + ", " +
                               (c->parenned ? "true" : "false") + ")";
                    unsupported("a type-coercion call " + c->name + "(…)");
                }
                bool slip = false;
                for (auto& a : c->args) if (isSlip(a.get())) slip = true;
                if ((moduleExports_.count(c->name) || callEnvNames_.count(c->name)) && pairHoldsVariable(c->args))
                    unsupported("a Pair holding a variable, passed to a module's routine");
                std::string vl = argsVL(c->args);
                // `next(L)`, `last $v`, `redo OUTER`: the argument picks the
                // candidate (Interpreter::loopControlWith); the bare callee
                // would throw first and drop it
                if (c->callee && c->callee->kind == NK::Unary) {
                    auto* cu = static_cast<Unary*>(c->callee.get());
                    if (!cu->operand && (cu->op == "next" || cu->op == "last" || cu->op == "redo"))
                        return "RT.loopControlWith(" + std::string(cu->op == "next" ? "1" : cu->op == "last" ? "2" : "3") +
                               ", " + vl + ")";
                }
                // The CALLEE composes on its own — `(1 < * < 5)(3)` and
                // `(* < 1)(0)` are calls OF that WhateverCode, not a bigger
                // curry. Emitted as a plain term the chain ran eagerly and the
                // call had a Bool in front of it.
                // a routine the program may not have compiled, given a kept List
                if (c->callee || codeVars.count(c->name) || envSubs.count(c->name) ||
                    ((moduleExports_.count(c->name) || callEnvNames_.count(c->name)) &&
                     !userSubs.count(c->name) && !multiNames.count(c->name)))
                    noteKeptToForeign(c->args);
                // (a call the program writes: its arguments are checked against the
                // callee's signature, as the interpreter's evalCall checks them)
                if (c->callee) return "RT.callCallable(" + exArg(c->callee.get()) + ", " + vl + ", nullptr, false, true)";
                if (codeVars.count(c->name)) // a `my &name = …` variable called by bare name
                    return "RT.callCallable(" + mangleVar("&" + c->name) + ", " + vl + ", nullptr, false, true)";
                if (envSubs.count(c->name)) {  // a lexical sub registered in the runtime env
                    // …called straight, where its handle is in reach (lexDirect_)
                    if (auto ld = lexDirect_.find(c->name);
                        ld != lexDirect_.end() && !slip && simpleArgs(c->args) && (int)c->args.size() == ld->second.arity)
                        return "rtLexCall(RT, " + ld->second.weak + ", " + vl + ", " + cesc("&" + c->name) + ")";
                    return "RT.callCallable(RT.dynVar(" + cesc("&" + c->name) + "), " + vl + ", nullptr, false, true)";
                }
                if (multiNames.count(c->name)) return mangleSub(c->name) + "(" + vl + ")"; // multi dispatcher
                if (userSubs.count(c->name)) {
                    // a slip into an `@`/`%` parameter: the interpreter binds a flattened capture whole (`f(|$c)`, sub f(@a))
                    if (auto dit = subDecls_.find(c->name); slip && dit != subDecls_.end())
                        for (auto& p : sigOf(dit->second))
                            if (!p.slurpy && !p.named && (p.sigil == '@' || p.sigil == '%')) unsupported("a slip into a routine's `@` or `%` parameter");
                    // a positional count the routine can never bind, seen here: the interpreter's error (rtMiscall)
                    if (auto dit = subDecls_.find(c->name); dit != subDecls_.end() && !slip &&
                        std::none_of(c->args.begin(), c->args.end(), [](const ExprPtr& a) { return a->kind == NK::Pair; })) {
                        int req = 0, max = 0; bool unb = false, words = false;
                        if (arityOf(dit->second, req, max, unb, words) && ((int)c->args.size() < req || (!unb && (int)c->args.size() > max))) {
                            std::string sigt;
                            for (auto& p : sigOf(dit->second))
                                if (!p.invocant) sigt += (sigt.empty() ? "" : ", ") + std::string(p.slurpy ? "*" : "") + (p.named ? ":" : "") + p.name + (p.optional && !p.named ? "?" : "");
                            return "rtMiscall(RT, " + cesc(c->name) + ", " + cesc(sigt) + ", " + argsVL(c->args) + ")";
                        }
                    }
                    // `is rw` params: pass a named ValueList (the callee binds references
                    // into it) and copy mutated slots back into lvalue arguments after.
                    if (auto rit = rwSubs.find(c->name); rit != rwSubs.end()) {
                        bool anyPair = false;
                        for (auto& a : c->args) if (a->kind == NK::Pair) anyPair = true;
                        // A variable nothing else can reach during the call (rwMovable)
                        // is MOVED into the list and back, so the callee holds its
                        // string alone and appends in place; the rest are copied in
                        // and out. A move comes back even when the call throws: the
                        // parameter IS the variable, so what the callee did to it
                        // before the throw stays done, as in Rakudo.
                        std::vector<std::pair<int, std::string>> moved, copied;
                        if (!slip && !anyPair) {
                            std::map<std::string, int> seen;
                            for (int i : rit->second)
                                if (i < (int)c->args.size() && c->args[i]->kind == NK::VarExpr)
                                    seen[static_cast<VarExpr*>(c->args[i].get())->name]++;
                            for (int i : rit->second)
                                if (i < (int)c->args.size()) {
                                    Expr* a = c->args[i].get();
                                    bool lv = (a->kind == NK::VarExpr && !static_cast<VarExpr*>(a)->declare)
                                           || a->kind == NK::Index;
                                    // (an assignment's target is the container the callee writes: refused)
                                    if (a->kind == NK::Assign || (a->kind == NK::Unary && (static_cast<Unary*>(a)->op == "++" || static_cast<Unary*>(a)->op == "--"))) unsupported("an assignment or `++` as an `is rw` argument");
                                    if (a->kind == NK::MethodCall) unsupported("a method's answer as an `is rw` argument");   // (its container: the write-back is the interpreter's)
                                    if (!lv) continue;
                                    checkWritable(a);   // Rakudo: "expected a writable container"
                                    refuseConstrainedWrite(a, "an `is rw` argument's write-back");
                                    const bool mv = a->kind == NK::VarExpr && rwMovable(static_cast<VarExpr*>(a)) &&
                                                    seen[static_cast<VarExpr*>(a)->name] == 1;
                                    (mv ? moved : copied).push_back({i, lvalueExpr(a)});
                                }
                        }
                        std::string o = "([&]()->Value{ ValueList __rw = " + vl + ";";
                        for (auto& [i, lv] : moved) o += " __rw[" + std::to_string(i) + "] = std::move(" + lv + ");";
                        if (moved.empty()) o += " Value __r = " + mangleSub(c->name) + "(__rw);";
                        else {
                            std::string back;
                            for (auto& [i, lv] : moved) back += " " + lv + " = std::move(__rw[" + std::to_string(i) + "]);";
                            o += " Value __r; try { __r = " + mangleSub(c->name) + "(__rw); } catch (...) {" + back +
                                 " throw; }" + back;
                        }
                        for (auto& [i, lv] : copied) o += " " + lv + " = __rw[" + std::to_string(i) + "];";
                        return o + " return __r; }())";
                    }
                    // -O: call the direct-Value overload when the arity/args line up
                    auto fit = fastSubs.find(c->name);
                    if (!slip && fit != fastSubs.end() && (int)c->args.size() == fit->second && simpleArgs(c->args))
                        return mangleSub(c->name) + "(" + argList(c->args) + ")";
                    return mangleSub(c->name) + "(" + vl + ")"; // boxed adapter
                }
                // -O: true named builtins — a direct C++ call (no ValueList, no
                // lambda; the hot path of rtBAbs inlines at the call site).
                // Only for a plain single positional arg; anything else takes
                // the generic cached-pointer path below.
                if (optimize_ && c->args.size() == 1 && simpleArgs(c->args) && !dynImports_ &&
                    !moduleExports_.count(c->name) && !hiddenRoutines_.count(c->name) &&   // a module export, or a sub out of reach, owns this name
                    !callEnvNames_.count(c->name)) {    // …and so does a module routine's own sub
                    static const std::map<std::string, const char*> fastB = {
                        {"abs", "rtBAbs"}, {"chr", "rtBChr"}, {"ord", "rtBOrd"},
                        {"say", "rtBSay"}, {"print", "rtBPrint"}, {"put", "rtBPut"}, {"note", "rtBNote"},
                        {"sign", "rtBSign"}, {"floor", "rtBFloor"}, {"ceiling", "rtBCeiling"},
                        {"round", "rtBRound"}, {"truncate", "rtBTruncate"}, {"sqrt", "rtBSqrt"},
                        {"exp", "rtBExp"}, {"log", "rtBLog"}, {"log10", "rtBLog10"}, {"log2", "rtBLog2"},
                        {"is-prime", "rtBIsPrime"},
                        {"uc", "rtBUc"}, {"lc", "rtBLc"}, {"chars", "rtBChars"}, {"flip", "rtBFlip"},
                        {"trim", "rtBTrim"}, {"chomp", "rtBChomp"}, {"chop", "rtBChop"},
                        {"sin", "rtBSin"}, {"cos", "rtBCos"}, {"tan", "rtBTan"},
                        {"asin", "rtBAsin"}, {"acos", "rtBAcos"}, {"atan", "rtBAtan"},
                        {"sinh", "rtBSinh"}, {"cosh", "rtBCosh"}, {"tanh", "rtBTanh"},
                        {"asinh", "rtBAsinh"}, {"acosh", "rtBAcosh"}, {"atanh", "rtBAtanh"}};
                    auto fb = fastB.find(c->name);
                    if (fb != fastB.end())   // (the argument as any call's: a curry of its own, a regex value)
                        return std::string(fb->second) + "(RT, " + exArg(c->args[0].get()) + ")";
                }
                // `fail` in a ROUTINE returns its Failure from that routine: the
                // builtin sees no routine frame of the interpreter's in compiled
                // code, and threw the exception as `die` does outside one
                if (c->name == "fail" && !moduleExports_.count(c->name) && !callEnvNames_.count(c->name))
                    if (std::string fc = failCall(vl); !fc.empty()) return fc;
                return builtinCall(c->name, vl);
            }
            case NK::MethodCall: {
                auto* m = static_cast<MethodCall*>(e);
                // a multi's `&name` is ONE native dispatcher: what it says of its candidates would not be theirs
                if (m->inv->kind == NK::VarExpr && static_cast<VarExpr*>(m->inv.get())->name.size() > 1 &&
                    multiNames.count(static_cast<VarExpr*>(m->inv.get())->name.substr(1)) && static_cast<VarExpr*>(m->inv.get())->name[0] == '&' &&
                    (m->method == "candidates" || m->method == "cando" || m->method == "signature"))
                    unsupported("`." + m->method + "` of a multi sub (native code dispatches it as one routine)");
                if (m->maybe) unsupported("method-call form (.?)");
                if (m->method == "dynamic" || (m->method == "VAR" && !m->meta)) throw CodegenError{"`." + m->method + "`, which asks the variable, not its value", /*routineWide=*/true};
                // Two call forms the dispatch below would silently get wrong:
                // `self.Parent::meth` dispatches to Parent's method past any
                // override (emitted plainly it re-entered the override — a
                // method calling its parent's version recursed forever), and
                // `.+`/`.*` collect every candidate's result.
                if (!m->methodQual.empty()) unsupported("a qualified method call (.Class::method)");
                if (m->allMode) unsupported("a .+/.* method call");
                { bool wide = false; if (const char* why = methodRefusal(m, wide)) throw CodegenError{why, wide}; }   // (Refusals.cpp)
                refuseRwCall(rwMethodNames_, m->method, m->args);
                // The dispatch-key prefix of the call form: the class method
                // tables key a private method `!name` and the metamodel `^name`
                // (classRegister emits the same keys).
                const char* pfx = m->bang ? "!" : m->meta ? "^" : "";
                if (m->methodExpr) {
                    // The name is a RUN-TIME value — `."$name"()`, `.$callable`,
                    // `.&sub`, `self!"$name"()`. Sequenced through locals rather
                    // than passed as sibling arguments, so the invocant is
                    // evaluated before the name expression (C++ leaves argument
                    // order unspecified; the interpreter evaluates left to right).
                    if (m->hyper && m->mutate) unsupported(">>.= hyper-mutate");
                    if (m->mutate && m->inv->kind != NK::VarExpr && m->inv->kind != NK::Index)
                        unsupported(".= on this invocant");
                    std::string mv = exArg(m->methodExpr.get());   // (`».&(*.[0])`: the `*` curries, as an argument's does)
                    if (m->methodExpr->kind == NK::VarExpr) mv = "methodVarInvocable(RT, " + mv + ")";   // (`.$m()`: a Str is no name)
                    if (m->mutate) { // $x .= &f — rebind the invocant to the result
                        checkWritable(m->inv.get());
                        return "([&]()->Value{ Value& __r = " + lvalueExpr(m->inv.get()) + "; Value __m = " + mv +
                               "; __r = " + coerceFor(m->inv.get(), "rtIndirectMethod(RT, __r, __m, " + argsVL(m->args) +
                               ", " + cesc(pfx) + ", false)") + "; return __r; }())";
                    }
                    // (a mutator named at run time writes the holder's own slot, as a written one does: rtMutMethod)
                    if (const std::string h = !*pfx && !m->hyper && m->inv->kind != NK::Index ? mutHolder(m->inv.get()) : std::string(); !h.empty())
                        return "([&]()->Value{ Value& __i = " + h + "; Value __m = " + mv + "; if (__m.t == VT::Str && rtMutName(__m.toStr())) "
                               "return rtMutMethod(RT, __i, __m.toStr().c_str(), " + argsVL(m->args) + "); return rtIndirectMethod(RT, __i, __m, " +
                               argsVL(m->args) + ", \"\", false); }())";
                    return "([&]()->Value{ Value __i = " + ex(m->inv.get()) + "; Value __m = " + mv +
                           "; return rtIndirectMethod(RT, __i, __m, " + argsVL(m->args) + ", " + cesc(pfx) + ", " +
                           (m->hyper ? "true" : "false") + "); }())";
                }
                if (m->hyper) {
                    if (m->mutate) unsupported(">>.= hyper-mutate");
                    return "rtHyperMethod(RT, " + ex(m->inv.get()) + ", " + cesc(m->method) + ", " + argsVL(m->args) + ")";
                }
                std::string name = pfx + (m->bang && !curClass_.empty() && m->method.find("::") == std::string::npos ? curClass_ + "::" : std::string()) + m->method;   // (`self!p` names its class)
                if (m->mutate) { // $x .= meth : rebind the invocant to the result
                    if (m->inv->kind != NK::VarExpr && m->inv->kind != NK::Index) unsupported(".= on this invocant");
                    checkWritable(m->inv.get());
                    // …through the container's assignment: `%h .= map(…)` stores
                    // a Hash built from the Seq, as `%h = %h.map(…)` would
                    return "([&]()->Value{ Value& __r = " + lvalueExpr(m->inv.get()) + "; __r = " +
                           coerceFor(m->inv.get(), "RT.methodCall(__r, " + cesc(name) + ", " + argsVL(m->args) + ")") +
                           "; return __r; }())";
                }
                // AUTOVIVIFY through a subscript for the methods that grow a
                // container. `@ready[2].push(10)` must create the inner Array in the
                // ARRAY, not in a temporary: ex() on an Index yields rtIndexGet,
                // which returns a fresh Any for a missing element, so the push
                // landed in a copy and vanished — @ready stayed empty and the
                // element read back as Nil. (A plain `@a.push` works either way,
                // because the Value copy shares the same arr shared_ptr; only the
                // not-there-yet case needs the lvalue.) Mirrors the interpreter,
                // which takes an lvalue invocant for exactly this method set.
                if (m->inv->kind == NK::Index &&
                    (name == "push" || name == "append" || name == "unshift" ||
                     name == "prepend" || name == "ASSIGN-KEY" || name == "BIND-KEY")) {
                    bool hashy = (name == "ASSIGN-KEY" || name == "BIND-KEY");
                    return "([&]()->Value{ Value& __s = " + lvalueExpr(m->inv.get()) + "; "
                           "if (__s.t == VT::Any || __s.t == VT::Nil || __s.t == VT::Type) __s = " +
                           std::string(hashy ? "itemizedScalar(Value::makeHash())" : "itemizedScalar(Value::array())") + "; "   // (in an element: its item)
                           "return RT.methodCall(__s, " + cesc(name) + ", " + argsVL(m->args) + "); }())";
                }
                // A Buf/Blob mutator changes the invocant's VARIABLE (rtMutMethod):
                // the bytes are the value, there is no shared payload to write into.
                // (a `$` variable or attribute holds one; `@a.push` needs none of this)
                // (the place it writes: mutHolder)
                if (name == "subst-mutate" && !m->meta && !m->bang && !m->args.empty() && !mutHolder(m->inv.get()).empty())
                    return "RT.substMutate(&(" + mutHolder(m->inv.get()) + "), " + argsVL(m->args) + ")";
                if (!m->meta && !m->bang && !m->maybe && !hasWhatever(e) &&
                    (name == "push" || name == "append" || name == "prepend" || name == "unshift" ||
                     name == "pop" || name == "shift" || name == "splice" || name == "reallocate" ||
                     name.rfind("write-", 0) == 0) && !mutHolder(m->inv.get()).empty())   // (the name first: lvalueExpr notes a write)
                    return "rtMutMethod(RT, " + mutHolder(m->inv.get()) + ", " + cesc(name) + ", " +
                           argsVL(m->args) + ")";
                // The INVOCANT composes on its own where the call itself does not
                // — a metamodel macro asks about the star: `(* < 1).WHAT` is
                // `(WhateverCode)`, and `(* < 1).^name` is the WhateverCode that
                // answers "WhateverCode" per argument. (exArg is `ex` for every
                // invocant without a `*` in it, so nothing else changes.)
                // Where the call DOES compose, it is part of the curry an outer
                // exArg already opened, and the invocant continues that one:
                // `*.value.defined` is one closure calling .value then .defined —
                // curried again, .defined was asked of the inner WhateverCode,
                // which is always defined, so `.grep(*.value.defined)` kept all.
                // -O: `.key` / `.value` / `.Int` with no arguments (rtMKey, …)
                if (optimize_ && m->args.empty() && !m->meta && !m->bang && !hasWhatever(e) &&
                    (name == "key" || name == "value" || name == "Int"))
                    return std::string(name == "key" ? "rtMKey" : name == "value" ? "rtMValue" : "rtMInt") +
                           "(RT, " + ex(m->inv.get()) + ")";
                // -O: `.elems`, `.defined` and a one-argument `.push`, which
                // methodCall answers first thing for a plain invocant: the same
                // tests at the call site (rtMElems, rtMDefined, rtMPush)
                if (optimize_ && !m->meta && !m->bang && !hasWhatever(e)) {
                    if (m->args.empty() && (name == "elems" || name == "defined"))
                        return std::string(name == "elems" ? "rtMElems" : "rtMDefined") + "(RT, " + ex(m->inv.get()) + ")";
                    if (name == "push" && m->args.size() == 1 && simpleArgs(m->args) && !isSlip(m->args[0].get()))
                        return "rtMPush(RT, " + ex(m->inv.get()) + ", " + emitArg(m->args[0].get()) + ")";
                }
                return "RT.methodCall(" + (wcDepth > 0 && hasWhatever(e) ? ex(m->inv.get()) : exArg(m->inv.get())) +
                       ", " + cesc(name) + ", " + argsVL(m->args) + ")";
            }
            case NK::Assign: {
                auto* a = static_cast<Assign*>(e);
                if (a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->declare) {
                    auto* v = static_cast<VarExpr*>(a->target.get());
                    if (v->name.size() <= 1) // `my $ = expr` — anonymous: the value passes through
                        return "(" + coerceFor(a->target.get(), exArg(a->value.get())) + ")";
                    if (hoisted.count(v->name)) { // pre-declared by hoistExprDecls
                        // …but a hoisted declaration was declared WITHOUT its shape
                        if (v->d().declShape) unsupported("a shaped declaration in expression position");
                        return "(" + mangleVar(v->name) + " = " + (a->op == ":=" && v->name[0] == '$' && v->d().declType.empty()
                                   ? exArg(a->value.get()) : coerceFor(a->target.get(), exArg(a->value.get()))) + ")";   // (`:=` binds the value itself)
                    }
                    unsupported("declaration used as a sub-expression");
                }
                return "(" + assign(a) + ")"; // assignment yields the assigned value
            }
            case NK::ChainExpr: {
                auto* ch = static_cast<ChainExpr*>(e);
                // each link below is the built-in, which is not what a chain over
                // the program's own `infix:«<»` is (the interpreter's chain does not
                // call a user one either yet; Rakudo's does)
                for (auto& o : ch->ops)
                    if (opHere("infix:<" + o + ">") || metaOverDeclared(o))
                        unsupported("a chained comparison over the program's own infix:<" + o + ">");
                std::string binds, cond;
                for (size_t k = 0; k < ch->operands.size(); k++)
                    binds += "Value _c" + std::to_string(k) + "=(" + ex(ch->operands[k].get()) + "); ";
                // each link's truth: the numeric six through their inline Int/Num
                // lanes (rtLtB…, which ARE `applyArith(op, …).truthy()` past them)
                static const std::map<std::string, std::string> kB = {
                    {"<", "rtLtB"}, {"<=", "rtLeB"}, {">", "rtGtB"}, {">=", "rtGeB"}, {"==", "rtEqB"}, {"!=", "rtNeB"}};
                for (size_t k = 0; k < ch->ops.size(); k++) {
                    if (k) cond += " && ";
                    const std::string a = "_c" + std::to_string(k), b = "_c" + std::to_string(k + 1);
                    auto bf = kB.find(ch->ops[k]);
                    cond += bf != kB.end() ? bf->second + "(" + a + ", " + b + ")"
                                           : "applyArith(" + cesc(knownOp(ch->ops[k])) + ", " + a + ", " + b + ").truthy()";
                }
                return "([&]()->Value{ " + binds + "return Value::boolean(" + cond + "); }())";
            }
            case NK::Pair: {
                auto* p = static_cast<PairExpr*>(e);
                std::string val = p->value ? exArg(p->value.get()) : "Value::boolean(true)"; // :g  ==  g => True
                // a computed key keeps its type (`$node => 1`, `1 => 2`); toStr() made every one a Str
                // …and a `*` written on either side curries the whole `=>` (rtPairCurry)
                if (p->keyExpr) {
                    auto isVar = [](Expr* x) { return x && x->kind == NK::VarExpr ? "true" : "false"; };
                    // (a regex key is the Regex: `.trans(/\s/ => '_')`, exVal)
                    return std::string(exprNamesContainer(p->value.get()) ? "(" : "rtPairRO(") + "rtPairOf(" + exVal(p->keyExpr.get()) + ", " + val + ", " + isVar(p->keyExpr.get()) +
                           ", " + isVar(p->value.get()) + "))";
                }
                return std::string(exprNamesContainer(p->value.get()) ? "(" : "rtPairRO(") + "Value::pair(" + cesc(p->key) + ", " + val + "))";   // (a value, not a container, refuses `.value = …`)
            }
            case NK::ListExpr: {
                auto* le = static_cast<ListExpr*>(e);
                std::string built = rereadItems(le->items, "listToArray({" + argList(le->items, true) + "})", false, [&](Expr* t) { return natElemArg(t, ex(t)); });
                // a comma list — parenned or bare — is a List, as the interpreter's
                // eval has it: `method rgbd { $a, $b, $c }` answers (…), not […]
                return "([&]()->Value{ Value _l = " + built + "; _l.isList = true; return _l; }())";
            }
            case NK::HashLit:  return "rtHashLit({" + argList(static_cast<HashLit*>(e)->items) + "})";
            case NK::ArrayLit: {
                // THE INTERPRETER'S RULE, item by item (Interpreter::composeArrayItem):
                // each item's value, and what the rule asks of the way it is written.
                // This case used to mirror that rule from the item's syntax, and
                // had fallen behind it: `[f()]`, `[do @g]` and `[%h.clone]` were one
                // element where interpreted they are the elements, `[Nil]` kept Nil.
                auto* l = static_cast<ArrayLit*>(e);
                const bool lone = l->items.size() == 1; std::string pre;   // (pre: the items held, rereadHold)
                std::string s = "([&]()->Value{ Value _a = Value::array();";
                if (l->isList) s += " _a.isList = true;";
                for (size_t i = 0; i < l->items.size(); i++) {
                    Expr* it = l->items[i].get();
                    char sigil = 0, unary = 0;
                    bool hyper = false;
                    if (it->kind == NK::VarExpr) { const auto& n = static_cast<VarExpr*>(it)->name; sigil = n.empty() ? 0 : n[0]; }
                    else if (it->kind == NK::MethodCall) hyper = static_cast<MethodCall*>(it)->hyper;
                    else if (it->kind == NK::Unary) {
                        const auto& op = static_cast<Unary*>(it)->op;
                        unary = op == "ctx@" ? '@' : op == "ctx%" ? '%' : op == "decont" ? 'd' : op == "|" ? '|' : 0;
                    }
                    // (a `|` written last of several hands over its operand, which may never end)
                    const bool slipTail = i + 1 == l->items.size() && !lone && !l->isList && unary == '|';
                    const std::string val = rereadHold(l->items, i, slipTail ? exArg(static_cast<Unary*>(it)->operand.get())
                                          : isSlip(it) ? "rtSlipShallow(" + ex(static_cast<Unary*>(it)->operand.get()) + ")"
                                          : exArg(it), pre, [&](Expr* t) { return natElemArg(t, ex(t)); });
                    s += " if (RT.composeArrayItem(_a, " + val + ", ComposerItem{static_cast<NK>(" +
                         std::to_string(static_cast<int>(it->kind)) + "), " + (sigil ? "'" + std::string(1, sigil) + "'" : std::string("0")) +
                         ", " + (hyper ? "true" : "false") + ", " + (unary ? "'" + std::string(1, unary) + "'" : std::string("0")) + "}, " +
                         (lone ? "true" : "false") + ", " + (l->fromCommaList ? "true" : "false") + ", " +
                         (slipTail ? "true" : "false") + ")) return _a;";
                }
                return s.insert(std::string("([&]()->Value{").size(), pre) + " return _a; }())";
            }
            default: unsupported(nkName(e->kind));
        }
    }

    // ---- statements ----
    std::vector<Block*> topLevelEnds; // top-level END phasers, run at program end
    int leaveCtr_ = 0;                // unique names for LEAVE scope guards
    // While emitSeq emits a block's statements: every name declVar declares,
    // which a LEAVE guard armed at the block's start must not read
    std::set<std::string>* declRecord_ = nullptr;
    std::set<std::string> topVars_;   // top-level `my` vars hoisted to C++ globals

    // A grammar rule or a named regex runs in the regex ENGINE, which resolves
    // a variable it names — `$x` as an atom, anything in a `{ … }` block — by
    // evaluating it in the interpreter's scope. A compiled program's top-level
    // (or class-body) `my` is a C++ global that scope does not hold, so the
    // binary died "Variable '$x' is not declared" where the interpreter
    // matched. Refused into the bundling fallback instead, where the variable
    // is the interpreter's own. Textual and conservative: a `$x` the rule
    // declares itself, or one quoted as literal text, also refuses, which
    // costs only the native compile.
    // The same holds for the program's own SUBS, which compile to C++
    // functions: `<?{ check() }>` and `<&check>` died "Undefined routine".
    void requireRuleSeesNoNativeVar(const std::string& pat, const std::string& what) {
        auto start = [](char c) { return ascii::isalpha((unsigned char)c) || c == '_'; };
        auto part  = [](char c) { return ascii::isalnum((unsigned char)c) || c == '_'; };
        auto isSub = [&](const std::string& n) { return userSubs.count(n) || multiNames.count(n); };
        int depth = 0;   // inside a `{ … }` code block (also `<?{…}>`, `**{…}`)
        for (size_t i = 0; i < pat.size(); i++) {
            const char c = pat[i];
            if (c == '\\') { i++; continue; }
            if (c == '{') { depth++; continue; }
            if (c == '}') { if (depth) depth--; continue; }
            if (!start(c) && !((c == '$' || c == '@' || c == '%' || c == '&') && i + 1 < pat.size() && start(pat[i + 1])))
                continue;
            const bool sigil = !start(c);
            size_t k = i + 1;
            while (k < pat.size() && (part(pat[k]) ||
                   ((pat[k] == '-' || pat[k] == '\'') && k + 1 < pat.size() && start(pat[k + 1])))) k++;
            const std::string word = pat.substr(sigil ? i + 1 : i, k - (sigil ? i + 1 : i));
            const char before = i > 0 ? pat[i - 1] : ' ';
            if (sigil && c != '&' && topVars_.count(std::string(1, c) + word))
                unsupported(what + " that uses the program's `my " + std::string(1, c) + word +
                            "` (the regex engine cannot see a compiled program's variables)");
            // a bare word in code, not a method (`.word`) or part of a longer name
            if (((sigil && c == '&') || (!sigil && depth > 0 && before != '.' && !part(before) &&
                                         before != '$' && before != '@' && before != '%')) && isSub(word))
                unsupported(what + " that calls the program's sub `" + word +
                            "` (the regex engine cannot see a compiled program's routines)");
            i = k - 1;
        }
    }
    std::map<std::string, std::string> topVarTypes_; // …and their declared types, if any
    // Top-level `my $x = 0.5e0` (every top-level declaration of the name has a
    // Num literal for its initializer): a loop lane there, or in a block nested
    // in it (topNameHere), types the slot F64 from the start. The type pass only sees the loop, so a Num that
    // reaches it only from outside was an I64 slot whose guard always failed.
    // The guard still decides at run time.
    std::set<std::string> topNumInit_;
    // Top-level `constant NAME = <machine Int literal>`, untyped: a kernel
    // reads NAME as that literal (kExpr). A kernel is a top-level sub, which
    // sees no declaration of NAME but this one (a sigilless one in a routine
    // is refused, and a nested block's is not in its scope), and a constant
    // is never assigned. Through the global it read, `($m % BIG)` kept the
    // whole sub off its kernel: 8.4 ns a call against 1.5 for the literal.
    std::map<std::string, const Expr*> litConsts_;
    std::map<std::string, std::string> typeConsts_;   // `constant N = SomeType`: N names that type (retCheckOf, and the AST pass after it)
    std::set<std::string> unresolvedTypeConsts_;      // …one declared twice, or as no plain type name
    bool atTopLevel_ = false;         // emitting the mainline (not a sub body)
    // …and the mainline or a block nested in it (a bare block, a `do`/`try`
    // block), outside every routine and closure: a name there is the top-level
    // variable unless a block between declared its own (shadowedTop_, which
    // DeclScope keeps), so a loop lane types it from its top-level declaration
    // (uSeed, floatDeclared). A wrong answer costs only the lane: the slot's
    // guard sends anything else to the boxed loop.
    bool mainline_ = false;
    std::set<std::string> shadowedTop_;
    bool topNameHere(const std::string& nm) const {
        return atTopLevel_ || (mainline_ && !curParams_ && !inClosure() && !shadowedTop_.count(nm));
    }

    void emitPhaserBody(Block* b, int ind) {
        line(ind, "{");
        for (auto& s : b->stmts) stmt(s.get(), ind + 1);
        line(ind, "}");
    }

    // A LEAVE as a C++ scope guard: its body (`inner`, already emitted) runs
    // when the scope is left, however it is left. On an ordinary exit a
    // death in it propagates, as Rakudo's does (`LEAVE { die "x" }` dies);
    // while an exception is already on its way out it is dropped, because a
    // second one would end the process.
    std::string leaveGuard(const std::string& inner, int ind) {
        const std::string g = "__leave" + std::to_string(leaveCtr_++), pad(ind * 4, ' ');
        return pad + "struct " + g + "_t { std::function<void()> f; int n; ~" + g +
               "_t() noexcept(false) { if (rtExitUnwinding()) return; "   // (`exit` runs no LEAVE, as Rakudo's)
               "if (std::uncaught_exceptions() > n) { try { f(); } catch (...) {} } else f(); } } " +
               g + "{[&]{\n" + inner + pad + "}, std::uncaught_exceptions()};\n";
    }
    // A routine body's LEAVE (true when body[i] is one) runs however it is left, also by an error
    // BEFORE it, which a guard armed after other statements would miss: then it stays interpreted
    std::set<const Stmt*> armedLeaves_;   // LEAVEs armed at their routine's start (leaveReadsEarlier)
    bool bodyLeave(const std::vector<StmtPtr>& body, size_t i,
                   const std::set<const VarExpr*>& earlyLocals = {}) {
        if (i == 0)   // (in order, so they run in reverse as written; up to the first that cannot move)
            for (size_t j = 0; j < body.size(); j++)
                if (isLeaveBlock(body[j].get())) {
                    if (leaveReadsEarlier(body, j, earlyLocals)) break;
                    armedLeaves_.insert(body[j].get());
                    out << leaveGuard(leaveInner(static_cast<Block*>(body[j].get()), 1), 1);
                }
        if (!isLeaveBlock(body[i].get())) return false;
        if (armedLeaves_.count(body[i].get())) return true;
        for (size_t k = 0; k < i; k++)
            if (!isLeaveBlock(body[k].get())) throw CodegenError{"a LEAVE after the statements of its routine", true};
        out << leaveGuard(leaveInner(static_cast<Block*>(body[i].get()), 1), 1);
        return true;
    }
    // …and its body: a lambda the guard calls in place, so, as in a `do {…}`,
    // a loop control in it takes the exception form (no `continue` reaches
    // out of a lambda) and a `return` is one from a block (emitReturn)
    std::string leaveInner(Block* b, int ind) {
        struct Iife { int& n; explicit Iife(int& x) : n(x) { n++; } ~Iife() { n--; } } __iife{iife_};
        LoopJumpBarrier __bar{this};
        return capture([&] { block(b, ind + 1); });
    }
    // Does C++ `text` name the identifier `id` (not merely contain it)?
    static bool mentionsIdent(const std::string& text, const std::string& id) {
        auto word = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
        for (size_t p = text.find(id); p != std::string::npos; p = text.find(id, p + 1))
            if ((p == 0 || !word(text[p - 1])) && (p + id.size() >= text.size() || !word(text[p + id.size()])))
                return true;
        return false;
    }
    // A block's LEAVE phasers as scope guards (`leaves`, `leaveAt[i]` the
    // statement each is written before). Armed at the block's start when none
    // reads a variable the block declares: then every exit runs them, as in
    // Rakudo — one taken before the LEAVE is reached, and after a CATCH has
    // handled the exception, since the guards sit outside its `try`.
    // Otherwise it would have to be armed after what it reads, and miss an
    // error before that: such a block is refused, its routine interpreted.
    // The statements and phaser bodies are emitted first and placed after,
    // which is what lets the names declVar declared decide.
    void emitLeaveGuards(const std::vector<Stmt*>& regular, const std::vector<Block*>& leaves,
                         const std::vector<size_t>& leaveAt, Block* catchBlk, int ind, const std::string* dst = nullptr) {
        std::set<std::string> declared;
        std::vector<std::string> body(regular.size()), inner(leaves.size());
        {
            struct Rec { Codegen* g; std::set<std::string>* s; ~Rec() { g->declRecord_ = s; } } rec{this, declRecord_};
            declRecord_ = &declared;
            const int bi = catchBlk ? ind + 1 : ind;
            for (size_t k = 0; k < regular.size(); k++)
                body[k] = capture([&] { if (dst && k + 1 == regular.size()) stmtValue(regular[k], bi, *dst); else stmt(regular[k], bi); });
        }
        for (size_t i = 0; i < leaves.size(); i++) inner[i] = leaveInner(leaves[i], ind);
        bool early = true;
        for (auto& t : inner)
            for (auto& n : declared)
                if (mentionsIdent(t, mangleVar(n))) { early = false; break; }
        auto emitBody = [&] {
            if (catchBlk) line(ind, "try {");
            for (auto& b : body) out << b;
            if (catchBlk) { line(ind, "} catch (const RakuError& __e) {"); emitCatchHandler(catchBlk, ind + 1); line(ind, "}"); }
        };
        if (early) {
            for (auto& t : inner) out << leaveGuard(t, ind);
            emitBody();
        } else {
            throw CodegenError{"a LEAVE reading its block's variables", true};   // (as bodyLeave)
        }
    }

    bool emitCatchSequence(const std::vector<StmtPtr>& body, int ind) {
        if (std::none_of(body.begin(), body.end(), [](const StmtPtr& s) {
            return s && s->kind == NK::Block && static_cast<const Block*>(s.get())->isCatch;
        })) return false;
        const std::string result = gensym("__catchResult");
        line(ind, "Value " + result + " = Value::nil();");
        emitSeq(body, ind, false, &result);
        line(ind, "return " + result + ";");
        return true;
    }

    // Emit a statement sequence, honouring phasers: entry phasers first, the
    // body, then exit phasers (reverse); top-level END phasers are deferred.
    // The MATCHER side of a smartmatch — the right of `~~`, the condition of a
    // `when`. A `*` in it curries into a closure, exactly as it does in argument
    // position, so `*.chars == 3` and `!(* < 1)` are asked ABOUT the topic. (The
    // value-level curry applyArith does covers infix operators only; a method
    // call or a prefix op on a `*` curries in the interpreter's evaluator, which
    // emitted code never runs.) A BARE `*` is exempt: it is the always-matching
    // value — `when *` is a `default` spelled with a star — and currying it would
    // build a one-argument identity closure answering the topic's own truth.
    std::string matcher(Expr* c) { return c->kind == NK::Whatever ? ex(c) : exArg(c); }

    // `when X` == `if $_ ~~ X`. rtWhenMatch is the interpreter's own rule, so the
    // compiled chain and the interpreted one cannot drift: a Regex or Callable
    // condition is INVOKED with the topic, everything else is a value
    // smartmatch. It replaced a plain `applyArith("~~", topic, cond)`, which
    // curried a WhateverCode condition (`when * < 1`) a second time instead of
    // asking it about the topic — a truthy Code object, so the first arm always
    // won (issue #96). A regex LITERAL has already matched the topic by the time
    // its Match is built, so that one is asked for its truth, as in the
    // interpreter.
    std::string whenCond(const std::string& topic, Expr* c) {
        if (c->kind == NK::RegexLit) return "RT.boolify(" + ex(c) + ")";
        return "rtWhenMatch(RT, " + topic + ", " + matcher(c) + ")";
    }

    void emitWhenBranch(WhenStmt* w, const std::string& topic, const std::string& done, int ind) {
        if (w->isDefault) line(ind, "{");
        else line(ind, "if (" + whenCond(topic, w->cond.get()) + ") {");
        block(w->body.get(), ind + 1);
        line(ind + 1, "goto " + done + ";");
        line(ind, "}");
    }

    // A CATCH handler: bind $_ to the exception and run its when/default chain
    // (first match wins); unmatched exceptions are swallowed, matching rakupp.
    void emitCatchHandler(Block* cb, int ind) {
        std::string exv = gensym("v__ex"), done = gensym("__cdone");
        // exceptionFor builds a real exception object (message attr and all) from a
        // builtin RakuError; a bare __e.payload is just the TYPE OBJECT, so
        // `.message` inside CATCH would die and mask the original error
        line(ind, "Value " + exv + " = RT.exceptionFor(__e);");
        line(ind, "RT.dynVarRef(\"$!\") = " + exv + ";");
        topics.push_back(exv);
        for (auto& s : cb->stmts) {
            if (s->kind == NK::WhenStmt) emitWhenBranch(static_cast<WhenStmt*>(s.get()), exv, done, ind);
            else stmt(s.get(), ind);
        }
        topics.pop_back();
        line(ind, "throw;");  // No when/default branch handled this exception.
        line(ind, done + ": ;");
    }

    // Emit a statement sequence, honouring phasers (entry first, exit reverse,
    // top-level END deferred) and an embedded CATCH block (wraps the body).
    // (`dst`: the sequence is a block whose value is wanted, which is its last
    // statement's that is no phaser: blockValue)
    void emitSeq(const std::vector<StmtPtr>& stmts, int ind, bool topLevel = false, const std::string* dst = nullptr) {
        std::vector<Stmt*> pre;
        std::vector<Block*> post;
        std::vector<size_t> postAt;   // where each exit phaser is written: before regular[postAt[i]]
        std::vector<Stmt*> regular;
        Block* catchBlk = nullptr;
        for (auto& s : stmts) {
            if (s->kind == NK::Block) {
                auto* b = static_cast<Block*>(s.get());
                // A CONTROL block is an isCatch block too, but it handles the
                // CONTROL exceptions — `last A`, `next`, `warn` — which are no
                // RakuError, and which compiled code raises as a C++ exception
                // or a goto. Wrapped as a CATCH it never saw one: `A: for 1 {
                // for 1 { last A }; CONTROL { default { die $_ } } }` went on
                // silently where the interpreter (and Rakudo) die with CX::Last.
                if (b->isCatch && b->phaser == "CONTROL") unsupported("a CONTROL block");
                if (b->isCatch) { catchBlk = b; continue; }
                const std::string& ph = b->phaser;
                // An INIT runs once before the MAINLINE, wherever it is written —
                // not at the entry of whatever block encloses it. Emitted at this
                // sequence's start it would become part of that block, so
                // `gather for … { INIT take … }` would take INTO the gather
                // instead of throwing (roast S04-statements/gather.t). Only a
                // top-level one is the mainline's own start; refuse the rest, as
                // a nested END is refused, and let --exe bundle and stay CORRECT.
                if (ph == "INIT" && !topLevel) unsupported("a nested INIT phaser");
                if (ph == "BEGIN" || ph == "CHECK" || ph == "INIT" || ph == "ENTER" || ph == "FIRST") { pre.push_back(b); continue; }
                // (KEEP / UNDO choose by how the block is left — a `return`, an error: no native form)
                if (ph == "KEEP" || ph == "UNDO") throw CodegenError{"a " + ph + " phaser", /*routineWide=*/true};
                if (ph == "LEAVE") { post.push_back(b); postAt.push_back(regular.size()); continue; }
                if (ph == "END") { if (!topLevel) unsupported("a nested END phaser"); topLevelEnds.push_back(b); continue; }
                if (!ph.empty()) unsupported("a " + ph + " phaser");
            }
            if (topLevel && initDeclaration(s.get())) pre.push_back(s.get());
            regular.push_back(s.get());
        }
        for (Stmt* s : pre) {
            if (auto* init = initDeclaration(s)) emitInitValue(init, ind);
            else emitPhaserBody(static_cast<Block*>(s), ind);
        }
        hoistLexicalSubs(stmts, ind, topLevel);
        // Exit phasers that are all LEAVEs are scope guards, so a block left by
        // `next`, `last`, `redo`, `return` or an exception runs them too
        // (emitLeaveGuards). With a KEEP or UNDO among them — which run in one
        // reverse order with them — and in the mainline, whose LEAVE is the
        // unit's, they still run after the last statement, and only then.
        bool onlyLeave = !post.empty() && !topLevel;
        for (Block* b : post) if (b->phaser != "LEAVE") onlyLeave = false;
        // (a block that ENDS in a phaser or a CATCH answers Nil: `{ 5; CATCH { … } }`)
        Stmt* const valued = dst && !regular.empty() && stmts.back().get() == regular.back() ? regular.back() : nullptr;
        if (dst && !valued) { line(ind, *dst + " = Value::nil();"); dst = nullptr; }
        if (onlyLeave) { emitLeaveGuards(regular, post, postAt, catchBlk, ind, dst); return; }
        // A CATCH guards its enclosing block (the mainline is the UNIT block).
        if (catchBlk) {
            line(ind, "try {");
            for (Stmt* s : regular) if (s == valued) stmtValue(s, ind + 1, *dst); else stmt(s, ind + 1);
            line(ind, "} catch (const RakuError& __e) {");
            emitCatchHandler(catchBlk, ind + 1);
            line(ind, "}");
        } else {
            const bool nr = topLevel && post.empty() && topLevelEnds.empty();
            for (Stmt* s : regular)
                if (s == valued) stmtValue(s, ind, *dst);
                else if (!nr || !nrMainline(s, ind)) stmt(s, ind);
        }
        for (auto it = post.rbegin(); it != post.rend(); ++it) emitPhaserBody(*it, ind);
    }

    // Cells declared inside a nested block leave scope with it: the emitted C++
    // closes the brace, so a later closure must not re-alias them.
    struct CellScope {
        Codegen* g; size_t mark;
        explicit CellScope(Codegen* c) : g(c), mark(c->cellsLive_.size()) {}
        ~CellScope() { if (g->cellsLive_.size() > mark) g->cellsLive_.resize(mark); }
    };

    // A `my` in EXPRESSION position — `loop (my $i = 0; …)`, `while (my $l = …)`,
    // `if my $m = …` — is pre-declared as a C++ variable where the statement is
    // emitted, and `hoisted` records which names already have one so that a
    // later mention assigns into it instead of declaring a second.
    //
    // That question is per C++ SCOPE, not per function body, and treating it as
    // body-wide was a silent wrong answer. Raku scopes a loop-header `my` to the
    // ENCLOSING BLOCK, so
    //
    //     loop (my $i = 0; $i < 3; $i++) { loop (my $i = 0; $i < 3; $i++) { … } }
    //
    // is two variables in two blocks. Keyed by name across the whole body, the
    // inner `my $i` found `$i` already hoisted, emitted no declaration of its
    // own, and reused the OUTER loop's C++ variable — so the inner init reset the
    // outer counter, the outer loop ran exactly once, and the answer came out a
    // third of the right one. With no diagnostic, in the DEFAULT compile.
    //
    // A nested block now starts with an empty set, so an inner declaration emits
    // its own C++ variable inside that block's braces and shadows the outer one
    // exactly as Raku says it should — while a plain REFERENCE, which never
    // consults this set, still resolves outward to whatever C++ has in scope.
    // `topVars_` is the same question about the OTHER set. A top-level `my`
    // becomes a C++ global, and `atTopLevel_` stayed true through every nested
    // block of the mainline — so a `my` inside a block that happened to share a
    // name with a top-level one emitted an assignment to the GLOBAL instead of
    // declaring a local:
    //
    //     my $j = 7;
    //     { my $j = 100; say "inner $j" }   # inner 100, correctly
    //     say "outer $j";                   # 7 interpreted, 100 compiled
    //
    // Clearing it at a block boundary is the same rule: `topVars_` answers
    // "declare or assign" only where the top-level scope actually is.
    // …and what the block BINDS ends with it: a `my &f` or a lexical sub named
    // after it outlived the braces, which mattered nowhere until an operator
    // could be one — `{ my &infix:<*> = …; … }; 2 * 3` is the built-in again
    // after the block, and named a C++ local that was out of scope.
    struct DeclScope {
        Codegen* g;
        std::set<std::string> savedHoist, savedCodeVars, savedEnvSubs, savedShadow;
        std::map<std::string, LexDirect> savedLexDirect;
        bool savedTop;
        explicit DeclScope(Codegen* c)
            : g(c), savedHoist(c->hoisted), savedCodeVars(c->codeVars), savedEnvSubs(c->envSubs),
              savedShadow(c->shadowedTop_), savedLexDirect(c->lexDirect_), savedTop(c->atTopLevel_) {
            c->hoisted.clear();
            c->atTopLevel_ = false;
        }
        ~DeclScope() {
            g->hoisted = std::move(savedHoist); g->atTopLevel_ = savedTop;
            g->codeVars = std::move(savedCodeVars); g->envSubs = std::move(savedEnvSubs);
            g->lexDirect_ = std::move(savedLexDirect); g->shadowedTop_ = std::move(savedShadow);
        }
        DeclScope(const DeclScope&) = delete;
        DeclScope& operator=(const DeclScope&) = delete;
    };

    // the sigilless names a block, loop or closure declares end with it (sigilless_: declVar, NameTerm)
    struct SigillessScope {
        Codegen* g; std::set<std::string> saved;
        explicit SigillessScope(Codegen* c) : g(c), saved(c->sigilless_) {}
        ~SigillessScope() { g->sigilless_ = std::move(saved); }
    };
    void block(Block* b, int ind, const std::string* dst = nullptr) { CellScope __cs{this}; DeclScope __ds{this}; SigillessScope __ss{this}; emitSeq(b->stmts, ind, false, dst); }

    std::set<std::string> hoisted; // expression-position `my` names pre-declared in this body
    std::set<std::string> boundSpecials; // $/ or $! bound as a parameter in the current body (locals win over RT.dynVar)
    std::set<std::string> envSubs;  // lexical subs registered in the runtime env (`sub f {…}` inside a block)
    int loopDepth_ = 0;             // native loops enclosing the emission point IN THIS function body
    // A node the statement being emitted has already evaluated into a C++
    // local, and that local's name: ex() answers it for the node, so the
    // assignment `my $x = f($i) // next` stores what emitCtlPath computed
    // instead of evaluating its right side a second time. Null otherwise.
    const Expr* preEvalNode_ = nullptr;
    const Expr* preKeyNode_ = nullptr;   // a subscript's key, evaluated already (runtimeSlice)
    std::string preKeyCode_;
    // `@b[f()] = …`, `%h{$o.keys} = …`: what a call answers decides, as the
    // interpreter's assignment has it (its sliceSubscript) — a list is a slice,
    // which sliceStore stores, and anything else is the one key of the store
    // emitted as before, with the key evaluated once
    std::string runtimeSlice(Assign* a) {
        auto* ix = static_cast<Index*>(a->target.get());
        const std::string k = gensym("__sk"), key = ex(ix->index.get());
        const Expr* pn = std::exchange(preKeyNode_, ix->index.get());
        std::string pc = std::exchange(preKeyCode_, k), one;
        try { one = assignImpl(a); } catch (...) { preKeyNode_ = pn; preKeyCode_ = std::move(pc); throw; }
        preKeyNode_ = pn; preKeyCode_ = std::move(pc);
        const std::string base = ix->base->kind == NK::Call ? "__sb" : lvalueExpr(ix->base.get());
        return "([&]()->Value{ Value " + k + " = " + key + "; if (rtManyKey(" + k + ")) { ValueList __ks = rtSliceKeys(" +
               k + "); Value __sv = " + exArg(a->value.get()) + "; " +
               (ix->base->kind == NK::Call ? "Value __sb = " + ex(ix->base.get()) + "; " : "") + "return RT.sliceStore(" +
               base + ", " + k + ", std::move(__ks), __sv, " + (ix->isHash ? "true" : "false") + ", false, " +
               cesc(containerNameOf(ix->base.get(), ix->isHash ? '%' : '@')) + "); } return (" + one + "); }())";
    }
    std::string preEvalCode_;
    // The LABELLED native loops among them, innermost last: `next L` / `last L`
    // inside one is a goto to its continue or break point (loopBody), where the
    // exception form cost microseconds a jump — the unwinder walking every
    // frame's tables. Saved and emptied wherever loopDepth_ is reset.
    std::vector<LoopLabel> loopLabels_;
    // A statement lambda (`do {…}`, `try {…}`, `gather {…}`, a redo retry) is
    // a C++ function of its own: no break, continue or goto reaches out of it,
    // so inside it a loop control takes the exception form.
    struct LoopJumpBarrier {
        Codegen* g; int depth; std::vector<LoopLabel> labels;
        explicit LoopJumpBarrier(Codegen* c) : g(c), depth(c->loopDepth_), labels(std::move(c->loopLabels_)) {
            g->loopDepth_ = 0; g->loopLabels_.clear();
        }
        ~LoopJumpBarrier() { g->loopDepth_ = depth; g->loopLabels_ = std::move(labels); }
    };
    // gather blocks enclosing the emission point. A loop inside one gets a
    // per-iteration gather-probe check (loopBody); every other loop — the hot
    // benchmark kernels — emits exactly what it emitted before.
    int gatherDepth_ = 0;
    void collectExprDecls(Expr* e, std::vector<std::string>& out, bool root = true) {
        if (!e) return;
        if (e->kind == NK::Assign) {
            auto* a = static_cast<Assign*>(e);
            if (!root && a->target->kind == NK::VarExpr) {
                auto* v = static_cast<VarExpr*>(a->target.get());
                if (v->declare && v->name.size() > 1) out.push_back(v->name);
            }
            collectExprDecls(a->value.get(), out, false);
            return;
        }
        switch (e->kind) {
            case NK::Binary: { auto* b = static_cast<Binary*>(e); collectExprDecls(b->lhs.get(), out, false); collectExprDecls(b->rhs.get(), out, false); break; }
            case NK::Unary: collectExprDecls(static_cast<Unary*>(e)->operand.get(), out, false); break;
            case NK::Ternary: { auto* t = static_cast<Ternary*>(e); collectExprDecls(t->cond.get(), out, false); collectExprDecls(t->then.get(), out, false); collectExprDecls(t->els.get(), out, false); break; }
            case NK::Call: { auto* c = static_cast<Call*>(e); for (auto& x : c->args) collectExprDecls(x.get(), out, false); if (c->callee) collectExprDecls(c->callee.get(), out, false); break; }
            case NK::NqpOp: { for (auto& x : static_cast<NqpOp*>(e)->args) collectExprDecls(x.get(), out, false); break; }
            case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); collectExprDecls(m->inv.get(), out, false); for (auto& x : m->args) collectExprDecls(x.get(), out, false); break; }
            case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) collectExprDecls(x.get(), out, false); break;
            case NK::ArrayLit: for (auto& x : static_cast<ArrayLit*>(e)->items) collectExprDecls(x.get(), out, false); break;
            case NK::Index: { auto* ix = static_cast<Index*>(e); collectExprDecls(ix->base.get(), out, false); if (ix->index) collectExprDecls(ix->index.get(), out, false); break; }
            case NK::Pair: { auto* pr = static_cast<PairExpr*>(e); if (pr->value) collectExprDecls(pr->value.get(), out, false); break; }
            default: break; // no descent into BlockExpr — its body has its own scope
        }
    }
    void hoistExprDecls(Expr* e, int ind, bool includeRoot = false) {
        std::vector<std::string> names;
        collectExprDecls(e, names, /*root=*/!includeRoot);
        for (auto& n : names)
            if (hoisted.insert(n).second)
                line(ind, declVar(n, declInit("", n.empty() ? '$' : n[0])) + "; // hoisted `my` from expression position");
    }

    // A statement of a module routine that the emitter cannot compile is handed
    // to the interpreter instead of costing the whole routine its native body
    // (module mode only). The statement is serialized into the binary; at run
    // time the interpreter executes it in a scope of its own, whose parent is
    // the routine's frame, with the native locals it names copied in and back
    // out afterwards. So it must not DECLARE anything (the declaration would
    // vanish with that scope), make a closure (which would capture the copies,
    // not the locals), or leave the statement through control flow the native
    // code around it cannot see (`return`, `next`, a `when`'s succeed). Within a
    // native closure the frame may already be gone, so nothing is delegated
    // there. Anything else the interpreter runs exactly as it would have.
    void stmt(Stmt* s, int ind) {
        if (!moduleMode_ || inClosure()) {
            // a refusal names the innermost statement it came from: the note
            // that the whole program is being bundled has to say where to look
            const int savedLine = curStmtLine_;
            if (s && s->line) curStmtLine_ = s->line;
            try { stmtNative(s, ind); }
            catch (CodegenError& e) { if (!e.line && s) e.line = s->line; curStmtLine_ = savedLine; throw; }
            curStmtLine_ = savedLine;
            return;
        }
        StmtLine lineScope{curStmtLine_, s}; // for a Test call's line (builtinCall)
        auto savedHoisted = hoisted; auto savedRefs = aotRefs_; auto savedCells = cellsLive_;
        auto savedCodeVars = codeVars; auto savedEnvSubs = envSubs; auto savedSpecials = boundSpecials;
        const size_t savedPre = aotPreamble_.size();
        std::string why;
        std::string text = capture([&]() {
            try { stmtNative(s, ind); } catch (const CodegenError& e) { if (e.routineWide) throw; why = e.msg.empty() ? "?" : e.msg; }
        });
        if (why.empty()) { out << text; return; }
        hoisted = std::move(savedHoisted); aotRefs_ = std::move(savedRefs); cellsLive_ = std::move(savedCells);
        codeVars = std::move(savedCodeVars); envSubs = std::move(savedEnvSubs); boundSpecials = std::move(savedSpecials);
        aotPreamble_.resize(savedPre);
        std::string call = delegateStmt(s, /*sink=*/true);
        if (call.empty()) unsupported(why);
        aotDelegated_.push_back(s->line);
        line(ind, call + ";");
    }
    // …and the same for a routine's final statement, whose value is the result.
    std::string tailExpr(ExprStmt* es) {
        StmtLine lineScope{curStmtLine_, es}; // for a Test call's line (builtinCall)
        if (!moduleMode_ || inClosure()) return tailValue(es->e.get());
        auto savedHoisted = hoisted; auto savedRefs = aotRefs_; auto savedCells = cellsLive_;
        auto savedCodeVars = codeVars; auto savedEnvSubs = envSubs; auto savedSpecials = boundSpecials;
        const size_t savedPre = aotPreamble_.size();
        std::string r, why;
        std::string text = capture([&]() {
            try { r = tailValue(es->e.get()); } catch (const CodegenError& e) { if (e.routineWide) throw; why = e.msg.empty() ? "?" : e.msg; }
        });
        if (why.empty()) { out << text; return r; }
        hoisted = std::move(savedHoisted); aotRefs_ = std::move(savedRefs); cellsLive_ = std::move(savedCells);
        codeVars = std::move(savedCodeVars); envSubs = std::move(savedEnvSubs); boundSpecials = std::move(savedSpecials);
        aotPreamble_.resize(savedPre);
        std::string call = delegateStmt(es, /*sink=*/false);
        if (call.empty()) unsupported(why);
        aotDelegated_.push_back(es->line);
        return call;
    }

    // The interpreter-side half of the above: "" when `s` may not be delegated.
    std::string delegateStmt(Stmt* s, bool sink) {
        Program p;
        p.stmts.emplace_back(s);
        std::ostringstream dump;
        dumpAst(p, dump);
        std::string blob;
        try { blob = serializeAst(p); } catch (...) { blob.clear(); }
        p.stmts[0].release();   // the routine's AST still owns it
        if (blob.empty()) return "";
        const std::string d = dump.str();
        bool given = false, when = false;
        std::vector<std::string> names;
        std::istringstream in(d);
        for (std::string ln; std::getline(in, ln);) {
            size_t a = ln.find_first_not_of(' ');
            if (a == std::string::npos) continue;
            std::string row = ln.substr(a);
            // the node name, and its detail after the "│ " column
            std::string node = row.substr(0, row.find(' '));
            size_t bar = row.find("\xE2\x94\x82 ");
            std::string detail = bar == std::string::npos ? "" : row.substr(bar + 4);
            detail.erase(0, detail.find_first_not_of(' '));
            static const std::set<std::string> refuse = {
                "BlockExpr", "Sub", "MultiSub", "Method", "Return", "last", "next", "redo",
                "Expr?", "Stmt?", "Whatever", "Phaser", "CATCH", "VarDecl", "Use", "Class",
                "Role", "Grammar", "Package", "Enum", "param"};
            if (refuse.count(node)) return "";
            // control flow written as an expression operand: `$s // return $s`
            if (node == "Unary") {
                static const std::set<std::string> ctlOps = {"return", "return-rw", "last", "next", "redo",
                    "succeed", "proceed", "leave", "take", "take-rw", "emit", "done"};
                if (ctlOps.count(detail.substr(0, detail.find(' ')))) return "";
            }
            if (node == "Given" || node == "With" || node == "Without") given = true;
            if (node == "When" || node == "Default") when = true;
            if (node == "Call") {
                static const std::set<std::string> ctl = {"take", "take-rw", "emit", "done", "succeed",
                    "proceed", "leave", "return", "return-rw", "callsame", "callwith", "nextsame",
                    "nextwith", "samewith", "EVAL", "EVALFILE"};
                if (ctl.count(detail.substr(0, detail.find(' ')))) return "";
            }
            if (node == "VarExpr") {
                std::string nm = detail.substr(0, detail.find(' '));
                if (detail.find("[decl") != std::string::npos) return "";
                names.push_back(nm);
            }   // (a bare `rs` / `rs()` calls a local `my &rs`, which is copied in too)
            if (node == "NameTerm" || node == "Call") names.push_back("&" + detail.substr(0, detail.find(' ')));
        }
        if (when && !given) return "";
        // a local's `:D`/`:U` or `where` is the compiled code's: the interpreter's
        // copy of the local would take anything, so a statement naming one stays
        std::set<std::string> checked;
        std::function<void(Node*)> walk = [&](Node* n) {
            if (!n) return;
            if (n->kind == NK::VarExpr && constrainedVar(static_cast<Expr*>(n))) checked.insert(static_cast<VarExpr*>(n)->name);
            forEachAstChild(n, walk);
        };
        walk(s);
        // The names to copy in: the routine's own locals among them. An outer
        // name the interpreter finds itself, through the frame; a special the
        // frame holds already — except a topic or match a native construct
        // holds in a local.
        std::vector<std::pair<std::string, std::string>> bind;   // Raku name, C++ lvalue
        std::set<std::string> seen;
        for (auto& nm : names) {
            if (!seen.insert(nm).second) continue;
            if (nm == "$_") { if (!topics.empty()) bind.push_back({nm, topics.back()}); continue; }
            if ((nm == "$/" || nm == "$!") && boundSpecials.count(nm)) { bind.push_back({nm, mangleVar(nm)}); continue; }
            if (nm.size() < 2 || nm[1] == '*' || nm[1] == '!' || nm[1] == '.' || nm[1] == '?') continue;
            if (aotLocals_.count(mangleVar(nm))) {
                if (checked.count(nm)) return "";
                bind.push_back({nm, mangleVar(nm)});
            }
        }
        std::string sym = "__aotb_" + aotTag_ + "_" + std::to_string(aotBlobN_++);
        std::ostringstream o;
        o << "static const unsigned char " << sym << "[] = {";
        for (size_t i = 0; i < blob.size(); i++)
            o << (i % 24 == 0 ? "\n    " : "") << (unsigned)(unsigned char)blob[i] << ",";
        o << "\n};\n";
        aotPreamble_ += o.str();
        // an expression (the statement's value), so a routine's LAST statement
        // can be delegated as its result too
        std::string c = "([&]() -> Value { static Stmt* const __ds = rtAotStmt(" + sym + ", sizeof " + sym + "); ";
        std::string nmList, slList;
        for (auto& b : bind) {
            nmList += cesc(b.first) + ", ";
            slList += "&" + b.second + ", ";
        }
        if (bind.empty()) c += "return rtAotExec(RT, __ds, nullptr, nullptr, 0, ";
        else c += "const char* const __dn[] = {" + nmList + "}; Value* __dv[] = {" + slList +
                  "}; return rtAotExec(RT, __ds, __dn, __dv, " + std::to_string(bind.size()) + ", ";
        c += (self_.empty() ? std::string("nullptr") : "&" + self_) + (sink ? ", true" : ", false") + "); }())";
        return c;
    }

    // A `return`: the statement, or one written as an operand that
    // emitCtlPath lifted out. A bare one answers Nil, as the interpreter's and
    // Rakudo's do.
    void emitReturn(Expr* value, int ind) {
        std::string v = value ? retBoxed(value, exArg(value)) : std::string("Value::nil()");
        // (an explicit `return $p` hands the container on; any other return value is sunk: tailValue)
        if (value && tailResets_) v = exprHandsContainer(value) ? containedTail(value, v) : "rtTailBare(" + v + ")";
        // In a module routine, a `return` inside a BLOCK leaves the routine,
        // through whatever called the block — interpreted frames included —
        // so it is thrown at the routine's own frame, as the interpreter's is.
        const bool inBlock = (!nestKinds_.empty() && nestKinds_.back() == 'b') || iife_ > 0;
        if (moduleMode_ && inBlock)
            line(ind, "rtReturnAt(RT, " + v + ", __fid, __env);");
        // …and so in a program's: a C++ `return` would leave only the
        // block, and `(1, 2).map({ return 5 if $_ == 2; $_ })` went on
        // with the routine. Outside any routine there is nothing to
        // return from.
        else if (inBlock) {
            if (frameUse_.empty()) unsupported("a `return` inside a block outside any routine");
            frameUse_.back() = 1;
            line(ind, "rtReturnFrom(" + v + ", __fid, __flive);");
        }
        else line(ind, "return " + v + ";");
    }

    static bool ctlOnPath(const Expr* e) { return codegenCtlOnPath(e); }   // (codegen/Whatever.cpp)
    static bool ctlWord(const Expr* e) { return codegenCtlWord(e); }
    // …that may be lifted: a `*` in it makes the whole a WhateverCode, which
    // runs later, where no jump of this statement's can reach
    bool ctlLiftable(Expr* e) { return ctlOnPath(e) && !hasWhatever(e); }
    // …and an assignment whose right side holds one: a plain `=` into a `$`,
    // `@` or `%` variable, a `my` or none, which emitCtlPath evaluates first
    // and assign() then stores (preEvalNode_). A subscript target is left
    // out: its subscript would run after the right side instead of before.
    bool ctlStoreShape(Assign* a) {
        if (a->op != "=" || a->containerSigil || a->userOp || !a->target || !a->value ||
            a->target->kind != NK::VarExpr)
            return false;
        auto* v = static_cast<VarExpr*>(a->target.get());
        if (v->name.size() < 2 || !std::strchr("$@%", v->name[0]) ||
            !(nameLetterAt(v->name, 1) || v->name[1] == '_'))
            return false;
        if (v->declare && (v->d().declScope != "my" || v->d().declExport)) return false;
        return ctlLiftable(a->value.get());
    }
    // Statements that leave `e`'s value in the Value local `tmp`, each
    // control word on its path the native jump: `f($i) // next` is `tmp =
    // f($i); if (!rtIsDefined(tmp)) { continue; }`. Every other part is
    // emitted as it was before: `sunk` is a statement's, whose ternary
    // branches match a regex against the topic (exSunk); a short-circuit's
    // right side is a value either way.
    void emitCtlPath(Expr* e, const std::string& tmp, int ind, bool sunk = false) {
        if (ctlWord(e)) {
            auto* u = static_cast<Unary*>(e);
            if (u->op == "return") emitReturn(u->operand.get(), ind);
            else if (u->op == "next") line(ind, loopDepth_ ? "continue;" : "rtThrowNext();");
            else line(ind, loopDepth_ ? "break;" : "rtThrowLast();");
            return;
        }
        if (e->kind == NK::Binary && ctlOnPath(e)) {
            auto* b = static_cast<Binary*>(e);
            if (ctlWord(b->lhs.get())) { emitCtlPath(b->lhs.get(), tmp, ind, sunk); return; }
            const bool andOp = b->op == "&&" || b->op == "and";
            std::string cond;
            // a regex on the left holds by matching the topic (exValTruth),
            // as in the short-circuit infixes' own emission
            if (b->op != "//" && rxTruthy(b->lhs.get())) {
                std::string t = gensym("__ct");
                line(ind, "bool " + t + " = false;");
                line(ind, tmp + " = " + exValTruth(b->lhs.get(), t) + ";");
                cond = andOp ? t : "!" + t;
            } else {
                line(ind, tmp + " = " + exArg(b->lhs.get()) + ";");
                cond = b->op == "//" ? "!rtIsDefined(" + tmp + ")"
                     : andOp ? "RT.boolify(" + tmp + ")" : "!RT.boolify(" + tmp + ")";
            }
            line(ind, "if (" + cond + ") {");
            emitCtlPath(b->rhs.get(), tmp, ind + 1);
            line(ind, "}");
            return;
        }
        if (e->kind == NK::Ternary && ctlOnPath(e)) {
            auto* t = static_cast<Ternary*>(e);
            line(ind, "if (" + exBool(t->cond.get()) + ") {");
            emitCtlPath(t->then.get(), tmp, ind + 1, sunk);
            line(ind, "} else {");
            emitCtlPath(t->els.get(), tmp, ind + 1, sunk);
            line(ind, "}");
            return;
        }
        line(ind, tmp + " = " + (sunk ? exSunk(e) : exArg(e)) + ";");
    }
    // A body's last statement, whose value the body answers: lifted as the
    // statement would be, its value is the local emitCtlPath left
    // A routine answers a native's value as the boxed number (rtBoxedNum), as
    // the interpreter's routine return does: `sub r { my int $x = 5; $x }`
    // takes a multi's `Int` candidate, not its `int`
    std::string retBoxed(Expr* e, std::string code) {
        return e && nativeNumericStatic(e) ? "rtBoxedNum(" + code + ")" : code;
    }
    // The positional bounds a sub's own call checks (callCallableRaw's arity check, which a compiled Code skips):
    // false where the interpreter checks none (no signature, placeholders, `@_`). `words`: a real slurpy.
    bool arityOf(const SubDecl* d, int& req, int& max, bool& unb, bool& words) {
        if (!d->hadSig || d->isMethod || d->isMulti || d->isProto || !computePlaceholders(d->body).empty() || (bodyImplicitArgs(d->body) & 1)) return false;
        req = max = 0; unb = words = false;
        for (auto& p : sigOf(d)) {
            if (p.invocant || p.named || (p.slurpy && p.sigil == '%')) continue;
            if (p.slurpy && p.sigil == '$' && !p.subSig) { max++; continue; }
            if (p.slurpy || p.sigil == '|') { unb = words = true; continue; }
            if (p.sigil == '@') unb = true;
            max++;
            if (!p.optional && !p.defaultVal && !p.litVal) req++;
        }
        return true;
    }
    // a value read from a container, so not sunk (rtTailContained) — a subscript's only if it did not refuse
    std::string containedTail(Expr* e, const std::string& v) {
        if (e->kind != NK::Index) return "rtTailContained(" + v + ")";
        return "([&]()->Value{ const unsigned long long __rb = g_subscriptRefusals; Value __tv = " + v + "; return rtTailIndex(std::move(__tv), __rb); }())";
    }
    // The place a Buf/Blob mutator writes (rtMutMethod): the invocant's own slot — a `$` variable or an
    // attribute's (lvalueExpr), a subscript's, a sigilless local's. "" when there is none to write.
    std::string mutHolder(Expr* x) {
        if (x->kind == NK::NameTerm && (sigilless_.count(static_cast<NameTerm*>(x)->name) || topVars_.count(static_cast<NameTerm*>(x)->name)))
            return mangleVar(static_cast<NameTerm*>(x)->name);   // (a top level's is a global)
        if (x->kind == NK::Index) return lvalueExpr(x);
        if (x->kind != NK::VarExpr) return "";
        auto* v = static_cast<VarExpr*>(x);
        const bool ok = !v->declare && v->name.size() > 1 && v->name[0] == '$' && v->name != "$_" &&
                        v->name[1] != '*' && v->name[1] != '?' && v->name != "$/" && v->name != "$!";
        return ok ? lvalueExpr(x) : "";
    }
    // `my $x = …` with nothing a hoisted declaration would drop (it is declared
    // untyped: a type, shape or twigil keeps it refused, as in any expression),
    // where the expression IS the declaration: a block's value, a condition
    static bool plainDecl(Expr* e) {
        auto* v = e && e->kind == NK::Assign && static_cast<Assign*>(e)->target->kind == NK::VarExpr
                ? static_cast<VarExpr*>(static_cast<Assign*>(e)->target.get()) : nullptr;
        return v && v->declare && v->name.size() > 1 && v->name[1] != '*' && v->d().declType.empty() &&
               !v->d().declShape && static_cast<Assign*>(e)->op == "=";
    }
    std::string tailValue(Expr* e) {
        // a block's last statement a plain declaration (`lives-ok { my $x = f() }`): declared here, its value the block's
        if (plainDecl(e)) hoistExprDecls(e, 0, /*includeRoot=*/true);
        // A block's value read from a container (`{ $p }`, `{ $q = f() }`) is not sunk by the statement that
        // called it, as the interpreter's statement records it (valContained); a routine's value is, whatever
        // its tail, so a routine clears what a block it ran left set (only where some block can set it)
        // (an `is raw`/`is rw` routine hands its tail's container on as a block does)
        const bool blockTail = (!nestKinds_.empty() && nestKinds_.back() == 'b') || ((nestKinds_.empty() || nestKinds_.back() == 's') && outerRoutine_ && outerRoutine_->retRw);
        if (!ctlLiftable(e))
            return blockTail && exprHandsContainer(e) ? containedTail(e, exArg(e))
                 : !blockTail && tailResets_ ? "rtTailBare(" + exArg(e) + ")" : exArg(e);
        std::string t = gensym("__cv");
        line(0, "Value " + t + ";");
        emitCtlPath(e, t, 0);
        return t;
    }

    void stmtNative(Stmt* s, int ind) {
        // Pre-declare expression-position `my`s from every expression slot a
        // statement evaluates — `while (my $line = prompt).defined {…}`,
        // `if my $m = …`, `for my-producing-list`, `return my $x = …`. Raku
        // scopes such a `my` to the enclosing block, which is exactly what
        // hoisting to the current emission point produces.
        switch (s->kind) {
            case NK::ExprStmt:  hoistExprDecls(static_cast<ExprStmt*>(s)->e.get(), ind); break;
            case NK::WhileStmt: { Expr* c = static_cast<WhileStmt*>(s)->cond.get(); hoistExprDecls(c, ind, plainDecl(c)); break; }   // (`while my $l = get $fh`)
            case NK::GivenStmt: { Expr* t = static_cast<GivenStmt*>(s)->topic.get(); if (plainDecl(t)) hoistExprDecls(t, ind, true); break; }
            case NK::LoopStmt: { auto* l = static_cast<LoopStmt*>(s); // loop (my $i = 0; …; …)
                if (l->init) hoistExprDecls(l->init.get(), ind, /*includeRoot=*/true);
                if (l->cond) hoistExprDecls(l->cond.get(), ind, /*includeRoot=*/true);
                if (l->incr) hoistExprDecls(l->incr.get(), ind, /*includeRoot=*/true);
                break; }
            case NK::ForStmt:   hoistExprDecls(static_cast<ForStmt*>(s)->list.get(), ind); break;
            case NK::ReturnStmt: if (auto* r = static_cast<ReturnStmt*>(s); r->value) hoistExprDecls(r->value.get(), ind); break;
            case NK::IfStmt:
                for (auto& br : static_cast<IfStmt*>(s)->branches) hoistExprDecls(br.first.get(), ind, plainDecl(br.first.get()));
                break;
            default: break;
        }
        switch (s->kind) {
            case NK::UseStmt: { // `use Test` / `use lib '…'` / `use Module` — runtime effects
                auto* u = static_cast<UseStmt*>(s);
                std::string arg = u->argExpr ? "(" + ex(u->argExpr.get()) + ").toStr()" : cesc(u->arg);
                // Which names `no strict` auto-vivifies was answered statically;
                // if that answer is partial, no local emitted from here can be
                // trusted, so hand the whole unit to the interpreter instead.
                if (u->isNeed || u->emptyImport || u->ifCond || u->fileExpr || (u->module == "fatal" && !u->isNo))   // (rtUse loads and imports; only a `try` is fatal compiled)
                    unsupported(u->module == "fatal" ? "`use fatal` outside a `try` block" : "`need`, `use M ()`, `:if` or `:file` (rtUse always imports)");
                if (u->isNo && u->module == "strict" && !laxKnown_)
                    unsupported("`no strict` in a unit the declaration check could not finish");
                // …and the `:tag` arguments, for the pragmas whose meaning is in
                // them (`use experimental :rakuast`): dropping them made the
                // compiled program's runtime state disagree with the
                // interpreter's about which pragmas were in force.
                std::string tags;
                if (!u->importArgs.empty()) {
                    tags = ", {";
                    for (size_t i = 0; i < u->importArgs.size(); i++)
                        tags += (i ? ", " : "") + cesc(u->importArgs[i]);
                    tags += "}";
                }
                if (scopedRequires_.count(u)) {
                    const std::string routines = gensym("__required");
                    line(ind, "auto " + routines + " = RT.rtRequireRoutines(" + cesc(u->module) + tags + ");");
                    for (size_t i = 0; i < u->importArgs.size(); ++i)
                        line(ind, mangleVar(u->importArgs[i]) + " = " + routines + "[" + std::to_string(i) + "];");
                    return;
                }
                if (!atTopLevel_ && u->isRequire && !u->importArgs.empty())
                    throw CodegenError{"a scoped require with unsupported bindings", /*routineWide=*/true};
                line(ind, "RT.rtUse(" + cesc(u->module) + ", " + arg +
                          (u->isNo || !tags.empty() || u->isRequire ? (u->isNo ? ", true" : ", false") : "") +
                          (u->isRequire ? (tags.empty() ? ", {}" : tags) + ", true" : tags) + ");");
                return;
            }
            case NK::SubDecl:   // registered by hoistLexicalSubs at block entry; a `do`, `try` or `gather` block has no such entry, and dropped it
                if (!topDecls_.count(s) && !static_cast<SubDecl*>(s)->name.empty()) unsupported("a sub declared in a block used as a value");
                return;
            case NK::EmptyStmt: return;
            case NK::EnumDecl: case NK::ClassDecl: // emitted separately — the top-level ones
                // one inside a routine or block is in no table the pre-pass built:
                // an enum's keys read 0, a class had no methods
                if (!topDecls_.count(s))   // (a class: why NestedClass.cpp kept it here)
                    unsupported(s->kind == NK::EnumDecl ? "an enum declared inside a routine or block" : nestedClassRefusal(s));
                return;
            case NK::ExprStmt: {
                Expr* e = static_cast<ExprStmt*>(s)->e.get();
                // `my Foo $x .= new(…)` — declare + mutate: the invocant starts as the type object
                if (e->kind == NK::MethodCall) {
                    auto* mc = static_cast<MethodCall*>(e);
                    if (mc->mutate && !mc->hyper && mc->inv->kind == NK::VarExpr &&
                        static_cast<VarExpr*>(mc->inv.get())->declare) {
                        auto* v = static_cast<VarExpr*>(mc->inv.get());
                        refuseDeclTraits(v);   // (`my CArray[uint8] $b .= new`: a type named by its text is no parameterization, #306)
                        if (v->d().declType.find('[') != std::string::npos) unsupported("`.=` on a variable of a parameterized type");
                        std::string init = v->d().declType.empty() ? "Value::any()"
                                         : "Value::typeObj(" + cesc(v->d().declType) + ")";
                        std::string name = mc->meta ? "^" + mc->method : mc->method;
                        line(ind, declVar(v->name, "RT.methodCall(" + init + ", "
                                + cesc(name) + ", " + argsVL(mc->args) + ")") + ";");
                        return;
                    }
                }
                // my ($a, $b) = LIST — declaration-list assignment: declare each, bind from the flat RHS
                if (e->kind == NK::Assign && static_cast<Assign*>(e)->op == "=" &&
                    static_cast<Assign*>(e)->target->kind == NK::ListExpr) {
                    auto* a = static_cast<Assign*>(e);
                    auto* lst = static_cast<ListExpr*>(a->target.get());
                    // only all-scalar targets: `my ($a, $b, $c) = …` (a slurpy @rest tail
                    // has different semantics — leave that to the bundling fallback)
                    bool allDecl = !lst->items.empty();
                    for (auto& it : lst->items) refuseConstrainedWrite(it.get(), "a list assignment");
                    for (auto& it : lst->items) {
                        if (it->kind != NK::VarExpr) { allDecl = false; break; }
                        auto* v = static_cast<VarExpr*>(it.get());
                        if (!v->declare || v->name.empty() || v->name[0] != '$') { allDecl = false; break; }
                        refuseDeclTraits(v);   // (`my ($a, Int() $b)`: the slot's coercion, its default, …)
                    }
                    if (allDecl) {
                        // ONE item on the right is iterated, itemized or not —
                        // `my ($a, $b) = $pair-list` takes its two elements, as
                        // in Rakudo and interpreted (the single-argument rule);
                        // it bound the whole List to $a. A comma list on the
                        // right keeps its items as they are.
                        std::string tmp = gensym("__la");
                        const bool single = a->value && a->value->kind != NK::ListExpr;
                        std::string rhs = exArg(a->value.get());
                        if (single) rhs = "unitemized(" + rhs + ")";
                        line(ind, "Value " + tmp + " = rtArrayVal(" + rhs + ");");
                        for (size_t k = 0; k < lst->items.size(); k++) {
                            auto* v = static_cast<VarExpr*>(lst->items[k].get());
                            // (each as `=` stores it: past the end is Nil, which resets)
                            line(ind, declOrAssign(v->name, scalarStore(v, "rtIndexGet(" + tmp +
                                      ", Value::integer(" + std::to_string(k) + "), false)")) + ";");
                        }
                        return;
                    }
                }
                // `f($i) or next`, `$c ?? $v !! return 0`: the control word as
                // its statement form's own jump (emitCtlPath)
                if (ctlLiftable(e)) {
                    std::string t = gensym("__cv");
                    line(ind, "{ Value " + t + ";");
                    emitCtlPath(e, t, ind + 1, /*sunk=*/true);
                    line(ind, "(void)" + t + "; }");
                    return;
                }
                // `my $x = f($i) // next`: the right side first, so the jump
                // comes before the store, then the store of what it left —
                // released after, so the local holds no second reference
                if (e->kind == NK::Assign && ctlStoreShape(static_cast<Assign*>(e))) {
                    auto* a = static_cast<Assign*>(e);
                    std::string t = gensym("__cv");
                    line(ind, "Value " + t + ";");
                    emitCtlPath(a->value.get(), t, ind);
                    struct PreEval {
                        Codegen* g; const Expr* n; std::string c;
                        ~PreEval() { g->preEvalNode_ = n; g->preEvalCode_ = std::move(c); }
                    } pe{this, preEvalNode_, preEvalCode_};
                    preEvalNode_ = a->value.get(); preEvalCode_ = t;
                    line(ind, assign(a) + ";");
                    line(ind, t + " = Value();");
                    return;
                }
                // -O int lanes: statement-position int assignment / ++ / -- on plain scalars
                if (optimize_ && e->kind == NK::Assign && tryLaneAssign(static_cast<Assign*>(e), ind)) return;
                if (optimize_ && e->kind == NK::Unary && tryLaneIncDec(static_cast<Unary*>(e), ind)) return;
                // `$x++;` / `++$x;` as a statement: the value nobody reads — the
                // old one a postfix form copies out, the new one either form
                // returns — is not made at all
                if (e->kind == NK::Unary) {
                    auto* u = static_cast<Unary*>(e);
                    if ((u->op == "++" || u->op == "--") && u->operand) {
                        checkWritable(u->operand.get());
                        bool ask = false;
                        if (Index* nix = nativeElemTarget(u->operand.get(), ask, true)) {
                            line(ind, "(void)" + viewSyncWrap(u->operand.get(), nativeElemStep(nix, ask, u->op == "++", false)) + ";");
                            return;
                        }
                        std::string delta = u->op == "++" ? "1" : "-1";
                        std::string add = "rtStep(_r, " + std::string(u->op == "++" ? "true" : "false") +
                                          ", [&]() -> Interpreter& { return RT; })";
                        if (auto* nv = nativeScalarRef(u->operand.get()))
                            add = "rtNativeStoreLike(_r, rtNativeAdd(_r, Value::integer(" + delta + ")), " +
                                  cesc(nv->name) + ", true)";
                        line(ind, "{ Value& _r = " + stepLvalueExpr(u) + "; _r = " + checkedStore(u->operand.get(), add) + "; }");
                        if (std::string w = viewSyncWrap(u->operand.get(), "Value()"); w != "Value()")
                            line(ind, w + ";");
                        return;
                    }
                }
                // `@a[$i] = v;` into an array declared native: rtIndexStore,
                // which writes a packed array's word where the element's place
                // would unpack it — the value first, as the assignment's own
                // order has it
                if (e->kind == NK::Assign && !moduleMode_) {
                    auto* a = static_cast<Assign*>(e);
                    auto* ix = a->op == "=" && a->target->kind == NK::Index ? static_cast<Index*>(a->target.get()) : nullptr;
                    auto* bv = ix && ix->base && ix->base->kind == NK::VarExpr ? static_cast<VarExpr*>(ix->base.get()) : nullptr;
                    if (bv && !ix->isHash && !ix->multiDim && nativeArrayBase(bv) &&
                        !hasStarLit(ix->index.get()) && ix->index->kind != NK::Range && ix->index->kind != NK::ListExpr) {
                        noteKeptList(a);
                        const std::string sv = gensym("__sv");
                        line(ind, "{ Value " + sv + " = " + exArg(a->value.get()) + "; rtIndexStore(RT, " +
                                  lvalueExpr(bv) + ", " + ex(ix->index.get()) + ", std::move(" + sv + ")); }");
                        return;
                    }
                    // …and into an untyped one, when the general store is the
                    // element's place and nothing more: a self-packed array
                    // takes a Num as its word (rtSelfPackedStore), where that
                    // place would unpack it
                    if (bv && !ix->isHash && !ix->multiDim && !bv->declare && !bv->name.empty() && bv->name[0] == '@') {
                        const std::string g = assign(a), pf = "rtIndexRef(" + lvalueExpr(bv) + ", ";
                        const size_t m = g.find(", false) = ");   // (a key holding an assignment: as it was)
                        if (g.compare(0, pf.size(), pf) == 0 && m != std::string::npos &&
                            g.substr(pf.size(), m - pf.size()).find(" = ") == std::string::npos)
                            line(ind, "{ Value __sv = " + g.substr(m + 11) + "; Value __sk = " + g.substr(pf.size(), m - pf.size()) +
                                      "; if (!rtSelfPackedStore(RT, " + lvalueExpr(bv) + ", __sk, __sv)) rtIndexRef(" +
                                      lvalueExpr(bv) + ", __sk, false) = std::move(__sv); }");
                        else line(ind, g + ";");
                        return;
                    }
                }
                if (e->kind == NK::Assign) { line(ind, assign(static_cast<Assign*>(e)) + ";"); return; } // `my $x = ..` / `$x = ..`
                if (e->kind == NK::VarExpr && static_cast<VarExpr*>(e)->declare) { // bare `my $x;` / `my @a;` / `my %h;`
                    auto* dv = static_cast<VarExpr*>(e);
                    refuseDeclTraits(dv);
                    const std::string& nm = dv->name;
                    char sigil = nm.empty() ? '$' : nm[0];
                    std::string sh = shapedInit(dv);            // `my @a[3;2];`
                    if (atTopLevel_ && topVars_.count(nm)) {
                        // A global is declared at file scope with a plain default and
                        // initialised here, in program order. A SHAPED one has to be
                        // built here too: its dimensions may be expressions, and the
                        // file-scope initialiser has nowhere to evaluate them.
                        if (!sh.empty()) line(ind, mangleVar(nm) + " = " + sh + ";");
                        else             line(ind, "; // " + nm + " is a global");
                        return;
                    }
                    if (hoisted.count(nm)) { // declared at block entry — see hoistLexicalSubs
                        if (!sh.empty()) line(ind, mangleVar(nm) + " = " + sh + ";");
                        return;
                    }
                    line(ind, declVar(nm, sh.empty() ? declInit(dv->d().declType, sigil) : sh) + ";");
                    return;
                }
                // bare declaration list `my ($x, $y, $k);` — declare each, no value
                if (e->kind == NK::ListExpr) {
                    auto* le = static_cast<ListExpr*>(e);
                    bool allDecl = !le->items.empty();
                    for (auto& it : le->items)
                        if (it->kind != NK::VarExpr || !static_cast<VarExpr*>(it.get())->declare)
                            { allDecl = false; break; }
                    if (allDecl) {
                        for (auto& it : le->items) {
                            const std::string& nm = static_cast<VarExpr*>(it.get())->name;
                            refuseDeclTraits(static_cast<VarExpr*>(it.get()));
                            if (atTopLevel_ && topVars_.count(nm)) continue; // global
                            char sigil = nm.empty() ? '$' : nm[0];
                            line(ind, declVar(nm, declInit(static_cast<VarExpr*>(it.get())->d().declType, sigil)) + ";");
                        }
                        return;
                    }
                }
                if (s == unsunkStmt_) { line(ind, "(void)(" + ex(e) + ");"); return; }   // (see unsunkStmt_)
                if (e->kind == NK::MethodCall || e->kind == NK::Call ||
                    (e->kind == NK::Unary && static_cast<Unary*>(e)->op == "gather")) {
                    const bool m = e->kind == NK::MethodCall && !static_cast<MethodCall*>(e)->mutate;   // (rtSinkCallStmt)
                    line(ind, e->kind == NK::Unary ? "rtSinkStmt(RT, " + ex(e) + ");"
                                                   : "rtSinkCallStmt(RT, (rtUncontained(), " + ex(e) + ")" + (m ? ", true);" : ");"));
                    return;
                }
                line(ind, exSunk(e) + ";");
                return;
            }
            case NK::VarDecl: {
                auto* d = static_cast<VarDecl*>(s);
                if (d->names.size() != 1) { // my ($a, $b) = LIST
                    if (!d->init) unsupported("multi-variable declaration without initializer");
                    std::string tmp = gensym("__d");
                    line(ind, "Value " + tmp + " = rtArrayVal(" + exArg(d->init.get()) + ");");
                    for (size_t k = 0; k < d->names.size(); k++)
                        line(ind, declOrAssign(d->names[k], "rtIndexGet(" + tmp +
                                  ", Value::integer(" + std::to_string(k) + "), false)") + ";");
                    return;
                }
                char sigil = d->names[0].empty() ? '$' : d->names[0][0];
                std::string init;
                if (d->init) init = sigil == '@' ? "rtArrayVal(" + exArg(d->init.get()) + ")" : exArg(d->init.get());
                else init = declInit("", sigil); // VarDecl carries no declared type
                if (hoisted.count(d->names[0])) {                 // slot declared at block entry
                    if (d->init) line(ind, mangleVar(d->names[0]) + " = " + init + ";");
                    return;
                }
                line(ind, declVar(d->names[0], init) + ";");
                return;
            }
            case NK::ReturnStmt: {
                auto* r = static_cast<ReturnStmt*>(s);
                emitReturn(r->value.get(), ind);
                return;
            }
            case NK::LastStmt: {
                const std::string& lb = static_cast<LastStmt*>(s)->target;
                if (!lb.empty()) {
                    if (LoopLabel* ll = nativeLoopLabel(lb)) { ll->usedLast = true; line(ind, "goto " + ll->lastAt + ";"); }
                    else line(ind, "rtThrowLast(" + cesc(lb) + ");");
                }
                else line(ind, loopDepth_ ? "break;" : "rtThrowLast();");
                return;
            }
            case NK::NextStmt: {
                const std::string& lb = static_cast<NextStmt*>(s)->target;
                if (!lb.empty()) {
                    if (LoopLabel* ll = nativeLoopLabel(lb)) { ll->usedNext = true; line(ind, "goto " + ll->nextAt + ";"); }
                    else line(ind, "rtThrowNext(" + cesc(lb) + ");");
                }
                else line(ind, loopDepth_ ? "continue;" : "rtThrowNext();");
                return;
            }
            case NK::Block: {
                auto* b = static_cast<Block*>(s);
                // LEAVE {…} maps exactly to a C++ scope guard (runs on any exit,
                // exceptions included)
                if (b->phaser == "LEAVE") throw CodegenError{"a LEAVE among statements", true};   // (bodyLeave)
                if (b->isCatch || !b->phaser.empty()) throw CodegenError{"phaser / CATCH block", false, s->line};
                line(ind, "{"); block(b, ind + 1); line(ind, "}");
                return;
            }
            case NK::IfStmt:   ifStmt(static_cast<IfStmt*>(s), ind); return;
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(s);
                if (!w->var.empty() || !w->params.empty()) unsupported("while EXPR -> $x"); // incl. pointy signatures
                auto boxed = [&]() {
                    std::string c = exBool(w->cond.get());
                    line(ind + 1, "while (" + (w->isUntil ? "!" + c : c) + ") {");
                    loopBody(w->body.get(), ind + 2, w->label); line(ind + 1, "}");
                };
                if (tryUnboxedLoop(s, ind, boxed)) return;   // -O: UNBOX-PLAN.md
                std::string c = exBool(w->cond.get());
                line(ind, "while (" + (w->isUntil ? "!" + c : c) + ") {");
                loopBody(w->body.get(), ind + 1, w->label); line(ind, "}");
                return;
            }
            case NK::RepeatStmt: {
                auto* r = static_cast<RepeatStmt*>(s);
                std::string c = exBool(r->cond.get());
                line(ind, "do {"); loopBody(r->body.get(), ind + 1, r->label);
                line(ind, "} while (" + (r->isUntil ? "!" + c : c) + ");");
                return;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<LoopStmt*>(s);
                auto boxed = [&](int k) {
                    line(k, "{");
                    if (l->init) line(k + 1, ex(l->init.get()) + ";");
                    std::string c = l->cond ? exBool(l->cond.get()) : "true";
                    line(k + 1, "for (; " + c + "; " + (l->incr ? ex(l->incr.get()) : std::string()) + ") {");
                    loopBody(l->body.get(), k + 2, l->label);
                    line(k + 1, "}");
                    line(k, "}");
                };
                // The fallback re-runs the WHOLE loop, init included, because the
                // lane rewinds every slot to its entry value before handing over.
                if (tryUnboxedLoop(s, ind, [&]() { boxed(ind + 1); })) return;
                boxed(ind);
                return;
            }
            case NK::NamedRegexDecl: { // my regex NAME { … } — register with the embedded engine
                auto* nr = static_cast<NamedRegexDecl*>(s);
                requireRuleSeesNoNativeVar(nr->pattern, "a named regex (" + nr->name + ")");
                line(ind, "RT.registerNamedRegex(" + cesc(nr->name) + ", " + cesc(nr->pattern) + ", " + cesc(nr->kind) + ");");
                if (!moduleMode_ && !mainline_) {
                    // A callable with embedded code needs the interpreter's
                    // lexical frame. Keep the existing registration only.
                    try { requireEngineOnlyRegex(nr->pattern, "a named regex value"); }
                    catch (const CodegenError&) { return; }
                    // Give each activation its own callable in the native lexical scope.
                    const std::string callable = "rtNamedRegexValue(RT, " + cesc(nr->name) + ", " +
                                                 cesc(nr->pattern) + ", " + cesc(nr->kind) + ")";
                    line(ind, declVar("&" + nr->name, callable) + ";");
                }
                return;
            }
            case NK::ForStmt:
                // -O: UNBOX-PLAN.md. `for A..B` over integer endpoints becomes a
                // raw counter with the whole body unboxed; anything else keeps
                // the emission below, which already counts natively but boxes
                // the topic and every value the body touches.
                if (tryUnboxedLoop(s, ind, [&]() { forStmt(static_cast<ForStmt*>(s), ind + 1); })) return;
                forStmt(static_cast<ForStmt*>(s), ind); return;
            case NK::GivenStmt: givenStmt(static_cast<GivenStmt*>(s), ind); return;
            default: unsupported(nkName(s->kind));
        }
    }

    // A C++ lvalue expression (Value& / assignable) for a variable or index target.
    // the place a `++`/`--` steps: as lvalueExpr, but the outermost subscript
    // knows the operator, so a Pair refuses it as `++` does rather than as `=`
    std::string stepLvalueExpr(Unary* u) {
        stepOp_ = std::string(u->postfix ? "postfix" : "prefix") + ":<" + u->op + ">";
        return lvalueExpr(u->operand.get());
    }
    std::string lvalueExpr(Expr* e) {
        // only the outermost place a step resolves is the one it writes
        const std::string stepOp = std::exchange(stepOp_, std::string());
        noteVarWrite(e);
        // (`self = …` in a container's method stores INTO the invocant; native, it wrote a copy)
        if (e->kind == NK::SelfTerm) throw CodegenError{"a store into `self`", /*routineWide=*/true};
        if (e->kind == NK::VarExpr) {
            auto* v = static_cast<VarExpr*>(e);
            if (v->declare) refuseDeclTraits(v);
            if (v->name.size() > 2 && (v->name[0] == '$' || v->name[0] == '@' || v->name[0] == '%')
                && (v->name[1] == '!' || v->name[1] == '.')) { // $!x = .. / @!y = ..
                if (self_.empty()) unsupported("attribute assignment outside a method");
                if (moduleMode_)
                    return "rtAotAttrRef(RT, " + self_ + ", " + delegateNode(v) + ", " +
                           (inClosure() ? "true" : "false") + ")";
                return "rtAttrRef(" + self_ + ", " + cesc(v->name.substr(2)) + ")";
            }
            if ((v->name == "$!" || v->name == "$/") && boundSpecials.count(v->name))
                return mangleVar(v->name);
            if ((v->name.size() > 1 && v->name[1] == '*') || v->name == "$!" || v->name == "$/")
                // (`PROCESS::<$X> = …` installs it: dynVarRef, as declaring does)
                return std::string(v->declare || v->processScoped ? "RT.dynVarRef(" : "RT.dynVarWrite(") + cesc(v->name) + ")";
            if (v->name == "$_")
                return topics.empty() ? "RT.dynVarRef(\"$_\")" : topics.back();
            if ((v->name.size() && v->name[0] == '&') ||
                (v->name.size() > 1 && v->name[1] == '?'))
                unsupported("assignment to '" + v->name + "'");
            refusePackageVar(v->name);
            return varRef(v->name);
        }
        if (e->kind == NK::Index) {
            auto* ix = static_cast<Index*>(e);
            if (!ix->adverb.empty()) unsupported("index adverb on assignment");
            // `@a[0, 1] = 7, 8`: a SLICE is several places, and rtIndexRef is
            // one — the whole list landed in the element its count named
            // (`[1 2 (7 8)]`)
            if (ix->index && isSliceSubscript(ix->index.get())) unsupported("assignment to a slice");
            // A multi-dim slot is not a plain reference into the top-level buffer;
            // assign() routes `@a[i;j] = v` through ASSIGN-POS before reaching here.
            if (ix->multiDim) unsupported("a multi-dimensional index in this position");
            noteIndexWrite(ix->base->kind == NK::Unary ? nullptr : ix->base.get());
            // nested indices chain: @g[$r][$c] = v → rtIndexRef(rtIndexRef(v_g, r), c)
            // (rtIndexRef returns an autovivifying Value&, so the chain is natural)
            // `@$h[$i] = v` / `%$h<k>++`: the base is the Array (Hash) the scalar
            // holds — never autovivified, as `$h[$i]` would be (#122)
            if (ix->base->kind == NK::Unary) {
                auto* cu = static_cast<Unary*>(ix->base.get());
                bool arr = cu->op == "ctx@", hsh = cu->op == "ctx%" || cu->op == "ctx%{}";
                if ((arr || hsh) && hsh == ix->isHash && cu->operand && !ix->multiDim &&
                    ((cu->operand->kind == NK::VarExpr && static_cast<VarExpr*>(cu->operand.get())->name[0] == '$') ||
                     cu->operand->kind == NK::Index)) {   // `@(@aoa[1])[0] = v`
                    std::string base = "rtDerefRef(" + lvalueExpr(cu->operand.get()) + ", " + (hsh ? "true" : "false") + ")";
                    if (!ix->isHash && hasStarLit(ix->index.get()))
                        return "rtIndexRefW(" + base + ", " + exArg(ix->index.get()) + ")";
                    return "rtIndexRef(" + base + ", " + ex(ix->index.get()) + ", " + (hsh ? "true" : "false") + ")";
                }
            }
            if (ix->base->kind != NK::VarExpr && ix->base->kind != NK::Index)
                unsupported("assignment to nested index");
            // `@a[*-1] = v`: the subscript counts from the END — resolved against
            // the array as the read side's idxW does (it was element 0)
            if (!ix->isHash && hasStarLit(ix->index.get()))
                return "rtIndexRefW(" + lvalueExpr(ix->base.get()) + ", " + exArg(ix->index.get()) + ")";
            return "rtIndexRef(" + lvalueExpr(ix->base.get()) + ", " + ex(ix->index.get()) + ", "
                 + (ix->isHash ? "true" : "false") + (stepOp.empty() ? "" : ", " + cesc(stepOp)) + ")";
        }
        if (e->kind == NK::MethodCall) { // $obj.accessor = v (rw accessors; RO check at runtime)
            auto* mc = static_cast<MethodCall*>(e);
            // In a module routine the object is the interpreter's, and so is the
            // meaning of writing through its method — an `is rw` method of its
            // own, a Proxy, a role mixed into a built-in (`$attr does R;
            // $attr.x = v`) — which accessorRef's direct attribute store does
            // not have. The statement goes to the interpreter instead.
            if (moduleMode_) unsupported("an assignment through a method call");
            if (nativeMemoryField(classDecls_, mc->methodExpr ? std::string() : mc->method)) unsupported("`op=` or `++` on a field of a native-memory class");
            if (!mc->mutate && !mc->hyper && !mc->meta && mc->args.empty()) {
                // An INDIRECT call as a target — `$obj."$name"() = v` — carries its
                // name in methodExpr and leaves `method` EMPTY. Reading `method`
                // unconditionally compiled that to accessorRef(obj, ""), which
                // wrote an attribute called "" and left the real one untouched:
                // the program ran, printed the old value, and reported nothing.
                const std::string nm = mc->methodExpr
                    ? "(" + ex(mc->methodExpr.get()) + ").toStr()"
                    : cesc(mc->method);
                return "RT.accessorRef(" + lvalueExpr(mc->inv.get()) + ", " + nm + ")";
            }
        }
        unsupported("assignment to this target");
    }

    // What a store of `rhs` into the scalar `v` is, by the declaration the
    // parser resolved it to (VarExpr::lexResolved / readType, or its own when
    // it declares). An untyped one resets to Any on a Nil, as `=` resets a
    // container to its default (`my $r = try die` held Nil); a typed one is
    // checked as the interpreter checks it, and resets to its type
    // (rtTypedStore — compiled code checked nothing, so `my Int $x; $x = "a"`
    // stored the Str). A name the program does not declare lexically (a
    // dynamic, a package's) is stored as it is.
    static bool plainScalarName(const std::string& n) {
        return n.size() > 1 && n[0] == '$' && n != "$_" && n != "$/" && n != "$!" &&
               !std::strchr("!.*?^=~<", n[1]);
    }
    // Which store that is: 'p' as it is, 'a' Nil to Any, 'o' the interpreter's,
    // 't' checked against `ty`
    char storeKind(const VarExpr* v, std::string& ty) const {
        const std::string& n = v->name;
        if (!plainScalarName(n) || v->viaPseudoPkg || v->pkgSymbol || v->processScoped) return 'p';
        // a module routine's store into a variable of the scope around it, which
        // is the interpreter's: by the declaration the interpreter keeps (its
        // `is default`, its constraint), which this routine cannot see
        if (moduleMode_ && !v->declare && aotFree_.count(n)) return 'o';
        if (v->declare) ty = v->d().declType;
        else if (v->lexResolved) ty = v->d().readType;
        else if (topVars_.count(n)) { auto t = topVarTypes_.find(n); if (t != topVarTypes_.end()) ty = t->second; }
        else return 'p';
        if (ty.empty() || ty == "Any") return 'a';
        // (a native: the native store has it; a lowercase `class foo_t` is no native)
        return nominalDeclType(ty) || classNames.count(ty) ? 't' : 'p';   // (`class long`: the program's own)
    }
    std::string scalarStore(const VarExpr* v, const std::string& rhs) {
        std::string ty;
        const char k = storeKind(v, ty);
        if (k == 'p') return rhs;
        if (k == 'o') return "RT.rtOuterScalarStore(" + rhs + ", " + cesc(v->name) + ")";
        const char sm = varSmiley(v);
        const Expr* w = varWhere(v);
        if (!sm && !w) return typedStore(v, k, ty, rhs);
        // its `where` on the value, its `:D`/`:U`, then its type, as
        // enforceTypedAssign asks the interpreter's; a Nil skips the `where`
        std::string st = "([&]()->Value{ Value __cv = " + rhs + "; ";
        if (w) st += "if (__cv.t != VT::Nil && !" + whereTest(w, "__cv") + ") RT.rtWhereRefused(__cv, " + cesc(v->name) + "); ";
        if (sm) st += "rtSmileyCheck(RT, __cv, '" + std::string(1, sm) + "', " + cesc(k == 'a' ? std::string("Any") : ty) +
                      ", " + cesc(v->name) + "); ";
        return st + "return " + typedStore(v, k, ty, "std::move(__cv)") + "; }())";
    }
    // …by its type alone: a subset's `where` inline (inlineSubsets_) for a value
    // of its base type, which is all its check asks of one
    std::string typedStore(const VarExpr* v, char k, const std::string& ty, const std::string& rhs) {
        if (k == 'a') return "rtNilToAny(" + rhs + ")";
        auto si = inlineSubsets_.find(ty);
        if (si != inlineSubsets_.end()) {
            Param bp; bp.type = si->second->baseType;
            return "([&]()->Value{ Value __sv = " + rhs + "; if (rtTypedFast(__sv, " + typedFastCode(bp) + ")) { if (!" +
                   whereTest(si->second->where.get(), "__sv") + ") RT.rtStoreRefused(__sv, " + cesc(ty) + ", " +
                   cesc(v->name) + "); return __sv; } return rtTypedStore(RT, std::move(__sv), RTB_NONE, " + cesc(ty) +
                   ", " + cesc(v->name) + "); }())";
        }
        Param tp; tp.type = ty;
        return "rtTypedStore(RT, " + rhs + ", " + typedFastCode(tp) + ", " + cesc(ty) + ", " + cesc(v->name) + ")";
    }
    // A `where` asked of the Value `val` at a store, as varWhereCheck asks it: a
    // Code is called with the value, anything else smartmatched (rtWhenMatch),
    // `$_` the value. A WhateverCode's body and a block's one expression are
    // inlined, so a store builds no closure.
    std::string whereTest(const Expr* w, const std::string& val) {
        struct Topic {
            Codegen* g;
            Topic(Codegen* c, const std::string& t) : g(c) { g->topics.push_back(t); }
            ~Topic() { g->topics.pop_back(); }
        } topic{this, val};
        Expr* e = const_cast<Expr*>(w);
        if (e->kind == NK::BlockExpr)
            return "RT.boolify(" + ex(static_cast<ExprStmt*>(static_cast<BlockExpr*>(e)->body[0].get())->e.get()) + ")";
        if (e->kind == NK::Whatever || rxValueLit(e) || !hasWhatever(e)) return "rtWhenMatch(RT, " + val + ", " + matcher(e) + ")";
        struct Wc {
            Codegen* g;
            explicit Wc(Codegen* c) : g(c) { g->wcDepth++; g->wcArity.push_back(0); }
            ~Wc() { g->wcDepth--; g->wcArity.pop_back(); }
        } wc{this};
        const std::string an = "__w" + std::to_string(wcDepth);
        const std::string body = ex(e);
        if (wcArity.back() > 1) unsupported("a `where` WhateverCode of more than one `*`");
        return "([&]()->bool{ RtOneArg " + an + "{" + val + "}; return RT.boolify(" + body + "); }())";
    }
    // …the store of what an increment or `op=` computes, checked as `=` checks
    // it: `my Small $x = 5; $x += 100` kept 105, `my Int $i = 1; $i ~= "a"` "1a"
    // (an outer scalar the parser resolved untyped is stored as it was)
    std::string checkedStore(const Expr* t, const std::string& rhs) {
        std::string ty;
        if (t->kind != NK::VarExpr) return rhs;
        auto* v = static_cast<const VarExpr*>(t);
        const char k = storeKind(v, ty);
        const bool untypedOuter = k == 'o' && v->lexResolved && (v->d().readType.empty() || v->d().readType == "Any") &&
                              !whereScalars_.count(v->name);
        return k == 't' || (k == 'o' && !untypedOuter) || constrainedVar(v) ? scalarStore(v, rhs) : rhs;
    }
    // …and whether every Int passes the check (every Num and Str too, with
    // `lane`: a loop lane's guard lets in only the slot's own kind), so a lane
    // may write `.i` in place. Not under `my Num`, a subset, UInt or a class;
    // an outer scalar is judged by the type the parser resolved it to.
    bool storeOpen(const VarExpr* v, bool lane) const {
        static const std::set<std::string> ints = {"", "Any", "Int", "Cool", "Numeric", "Real", "Mu"};
        if (varWhere(v) || varSmiley(v) == 'U') return false;   // (an Int passes a `:D`)
        std::string ty;
        const char k = storeKind(v, ty);
        if (k == 'o') { if (!v->lexResolved || whereScalars_.count(v->name)) return false; ty = v->d().readType; }
        return k == 'p' || ints.count(ty) || (isNativeTypeName(ty) && !classNames.count(ty)) || (lane && (ty == "Num" || ty == "Str"));
    }
    // An assignment's native target of exactly full width: 'i' (`int`, `int64`),
    // 'n' (`num`, `num64`), else 0 (a sized one wraps or rounds on the store)
    static char fullWidthNative(const VarExpr* v) {
        if (!v->lexResolved) return 0;
        const std::string& t = v->d().readType;
        if (v->nativeIntRead) return t == "int" || t == "int64" ? 'i' : 0;
        if (v->nativeNumRead) return t == "num" || t == "num64" ? 'n' : 0;
        return 0;
    }
    // …and a native READ whose every value fits an int64 (a `uint64` may not)
    static char nativeLeafKind(const VarExpr* v) {
        if (!v->lexResolved) return 0;
        static const std::set<std::string> fits = {"int", "int64", "int32", "int16", "int8",
                                                   "uint32", "uint16", "uint8", "byte"};
        const std::string& t = v->d().readType;
        if (v->nativeIntRead) return fits.count(t) ? 'i' : 0;
        if (v->nativeNumRead) return t == "num" || t == "num64" || t == "num32" ? 'n' : 0;
        return 0;
    }
    // A value already in the form a full-width native store of `kind` leaves
    // (rtNativeIntOf, rtNativeNumOf), so the store can go: a native `+ - *` or
    // prefix `-` (nativeArithCall, rtNativeNeg) whose leaves are such natives
    // and literals, all of the kind. Each of those answers a fresh number of
    // the kind or throws. A `%` or `div` on top keeps the store unless its
    // divisor is a non-zero literal: under 6.e a zero divisor answers a
    // Failure, which the store refuses.
    static bool nonZeroIntLit(const Expr* e) {
        if (e && e->kind == NK::Unary && !static_cast<const Unary*>(e)->postfix && static_cast<const Unary*>(e)->op == "-")
            e = static_cast<const Unary*>(e)->operand.get();
        return e && e->kind == NK::IntLit && static_cast<const IntLit*>(e)->big.empty() && static_cast<const IntLit*>(e)->v != 0;
    }
    bool freshNative(const Expr* e, char kind, bool top = true) const {
        if (!e) return false;
        switch (e->kind) {
            case NK::IntLit: return !top && kind == 'i' && static_cast<const IntLit*>(e)->big.empty();
            case NK::NumLit: {
                auto* l = static_cast<const NumLit*>(e);
                return !top && kind == 'n' && !l->isRat && !l->imaginary;
            }
            case NK::VarExpr: return !top && nativeLeafKind(static_cast<const VarExpr*>(e)) == kind;
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                if (u->postfix || u->op != "-" || !u->operand || opDeclared("prefix:<->")) return false;
                const NK ok = u->operand->kind;
                if (!top && (ok == NK::IntLit || ok == NK::NumLit)) return freshNative(u->operand.get(), kind, false);
                char k = 0;
                return nativeNumericStatic(u, &k) && k == kind && freshNative(u->operand.get(), kind, false);
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                const std::string& o = b->op;
                if (!(o == "+" || o == "-" || o == "*" ||
                      (kind == 'i' && (o == "%" || o == "div") && (!top || nonZeroIntLit(b->rhs.get())))))
                    return false;
                char k = 0;
                return nativeNumericStatic(b, &k) && k == kind && !opDeclared("infix:<" + b->written() + ">") &&
                       freshNative(b->lhs.get(), kind, false) && freshNative(b->rhs.get(), kind, false);
            }
            default: return false;
        }
    }
    // Assigning a list to an @-array materializes a fresh (bracket-gisting) Array.
    std::string coerceFor(Expr* tgt, const std::string& rhs, Expr* value = nullptr) {
        if (tgt->kind == NK::VarExpr) {
            auto* v = static_cast<VarExpr*>(tgt);
            const std::string& n = v->name;
            // (`@a = Nil` is one element, the default: [Any], as coerceArray has it)
            // A native array is filled as the interpreter fills it (arrayStore),
            // and so is `@a = …` into any array that turns out typed, through the
            // place the store writes (lvalueExpr: `@!a` is no C++ local, nor `@*a`)
            if (!n.empty() && n[0] == '@') {
                const bool dollar = value && value->kind == NK::VarExpr &&
                                    !static_cast<VarExpr*>(value)->name.empty() && static_cast<VarExpr*>(value)->name[0] == '$';
                if (v->declare && nativeArrayType(v->d().declType))
                    return "rtNativeArrayNew(RT, " + cesc(v->d().declType) + ", " + cesc(n) + ", " + rhs + ", " +
                           (dollar ? "true" : "false") + ")";
                if (!v->declare && !moduleMode_)
                    return "rtArrayAssignTo(RT, " + lvalueExpr(tgt) + ", " + rhs + ", " + cesc(n) + ", " +
                           (dollar ? "true" : "false") + ")";
                if (v->declare && v->d().declScope == "constant") return "rtConstPositional(RT, " + rhs + ")";   // (a List stays one)
                return std::string(v->declare && v->d().declType.empty() ? "rtSelfPack(" : "(") + "rtArrayVal(rtNilToAny(" + rhs + ")))";
            }
            if (!n.empty() && n[0] == '&' && !(v->declare && v->d().declScope == "constant")) return "rtCodeStore(" + rhs + ", " + cesc(n) + (routineRefExpr(value) ? ", true)" : ", false)");   // (#301)
            if (!n.empty() && n[0] == '%') return !v->declare && !moduleMode_ ? "rtHashAssignTo(" + lvalueExpr(tgt) + ", rtCoerceHash(" + rhs + "))" : "rtCoerceHash(" + rhs + ")"; // my %h = a=>1,…
            // A store into a NATIVE scalar converts, checks and wraps as the
            // interpreter's does, and the value comes back carrying the width,
            // so the plain assignment around it keeps the variable native.
            if (!n.empty() && n[0] == '$') {
                const std::string src = value && nativeNumericStatic(value) ? "true" : "false";
                if (v->declare && isNativeScalarDecl(v->d().declType)) {
                    const std::string& dt = v->d().declType;
                    const char* kind = dt == "num" || dt == "num64" ? "1" : dt == "int" || dt == "int64" ? "2" : "0";
                    if (*kind != '0' && freshNative(value, *kind == '1' ? 'n' : 'i')) return rhs;
                    return "rtNativeStoreK(" + rhs + ", " + kind + ", " + cesc(dt) + ", " + cesc(n) + ", " + src + ")";
                }
                if (!v->declare && (v->nativeIntRead || v->nativeNumRead)) {
                    const char k = fullWidthNative(v);
                    if (k && freshNative(value, k)) return rhs;
                    return "rtNativeStoreLike(" + lvalueExpr(tgt) + ", " + rhs + ", " + cesc(n) + ", " + src + ")";
                }
                // a `$` container ITEMIZES a list it holds, as the interpreter's
                // `=` does: `my $a = [1, 2]; for $a { … }` is one iteration, and
                // `.raku` says `$[1, 2]`. (What can only be a scalar skips it.)
                const std::string st = scalarStore(v, rhs);
                if (!scalarOnly(value)) return "rtItemized(" + st + ")";
                return retBoxed(value, st);   // (a boxed `$` holds a native's value boxed: rtBoxedNum)
            }
        }
        // …and so does an element: `@a[0] = $n`, `%h<k> = $n + 1` (a native
        // array's own store, rtElemStoreN, makes its native again). One element
        // is a Scalar container, which holds a list as ONE item: `%h<k> = @x;
        // my @i = %h<k>` is one element, not three. (Not a slice's: `@a[0, 1] = …`
        // spreads its list over them.)
        if (tgt->kind == NK::Index) {
            auto* ix = static_cast<Index*>(tgt);
            const Expr* k = ix->index.get();
            const bool one = !ix->multiDim && !ix->zen && !ix->semicolonSub && ix->adverb.empty() && k &&
                (k->kind == NK::IntLit || k->kind == NK::StrLit || k->kind == NK::InterpStr ||
                 (k->kind == NK::VarExpr && static_cast<const VarExpr*>(k)->name.rfind('$', 0) == 0));
            // (…and a Nil stored into an element is the element's default, Any: `@a[0] = Nil`)
            if (scalarOnly(value)) return retBoxed(value, rhs);
            return one ? "rtItemized(rtNilToAny(" + retBoxed(value, rhs) + "))" : "rtNilToAny(" + retBoxed(value, rhs) + ")";
        }
        return rhs;
    }
    // an expression that can only produce a scalar: a literal, an arithmetic or
    // string operator
    static bool scalarOnly(const Expr* e) {
        if (!e) return false;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::InterpStr: return true;
            case NK::Binary: {
                static const std::set<std::string> k = {"+", "-", "*", "/", "~", "%", "**", "div", "mod",
                                                        "==", "!=", "<", "<=", ">", ">=", "eq", "ne", "lt", "gt", "le", "ge"};
                return k.count(static_cast<const Binary*>(e)->op) > 0;
            }
            default: return false;
        }
    }
    // A read of a variable declared native int or num (the parser resolved it).
    static VarExpr* nativeScalarRef(Expr* e) {
        if (!e || e->kind != NK::VarExpr) return nullptr;
        auto* v = static_cast<VarExpr*>(e);
        return !v->declare && (v->nativeIntRead || v->nativeNumRead) ? v : nullptr;
    }
    static bool isNativeScalarDecl(const std::string& t) {
        static const std::set<std::string> k = {
            "int", "int8", "int16", "int32", "int64", "uint", "uint8", "uint16", "uint32", "uint64",
            "byte", "num", "num32", "num64"};
        return k.count(t) > 0;
    }

    // A write into an element of a `$` variable — which may hold a list of an
    // Array's elements (ElemView, `my $r = @a.reverse`) — copies the list back
    // into its array afterwards, as the interpreter mirrors it; one test when
    // the variable holds anything else. (An `@` array is never such a view.)
    std::string viewSyncWrap(Expr* tgt, const std::string& inner) {
        if (!tgt || tgt->kind != NK::Index) return inner;
        auto* ix = static_cast<Index*>(tgt);
        if (ix->isHash || ix->multiDim || !ix->base || ix->base->kind != NK::VarExpr) return inner;
        auto* bv = static_cast<VarExpr*>(ix->base.get());
        if (bv->declare || bv->name.size() < 2 || bv->name[0] != '$') return inner;
        return "rtViewSync(" + lvalueExpr(ix->base.get()) + ", " + inner + ")";
    }
    std::string assign(Assign* a) { return viewSyncWrap(a->target.get(), assignImpl(a)); }
    std::string assignImpl(Assign* a) {
        Expr* tgt = a->target.get();
        if (a->containerSigil) throw CodegenError{"a container-typed assignment (`=$=`, `=@=`, `=%=`)", /*routineWide=*/true};
        noteKeptList(a);
        // `$!x = v` in a module routine: stored as the interpreter stores it
        // (rtAotAttrAssign) — Nil resets the attribute to its default, a `$`
        // attribute itemizes, a Proxy STOREs.
        if (moduleMode_ && a->op == "=" && tgt->kind == NK::VarExpr && !self_.empty()) {
            auto* v = static_cast<VarExpr*>(tgt);
            if (!v->declare && v->name.size() > 2 && std::strchr("$@%&", v->name[0]) &&
                (v->name[1] == '!' || v->name[1] == '.'))
                return "rtAotAttrAssign(RT, " + self_ + ", " + delegateNode(v) + ", " +
                       (inClosure() ? "true" : "false") + ", " +
                       coerceFor(tgt, exArg(a->value.get()), a->value.get()) + ")";
        }
        checkWritable(tgt);
        if (a->op == "=" && tgt->kind == NK::Index && !preKeyNode_)
            if (auto* ix = static_cast<Index*>(tgt); ix->index && !ix->multiDim && ix->adverb.empty() &&
                ix->base->kind != NK::Unary && (ix->index->kind == NK::MethodCall || ix->index->kind == NK::Call))
                return runtimeSlice(a);
        if (tgt->kind == NK::ListExpr)
            for (auto& it : static_cast<ListExpr*>(tgt)->items) checkWritable(it.get());
        if (tgt->kind == NK::VarExpr && static_cast<VarExpr*>(tgt)->declare) { // `my $x = ..`
            auto* dv = static_cast<VarExpr*>(tgt);
            refuseDeclTraits(dv);
            // a routine's `constant X = …` may be named where only the runtime looks — `Buf[X]`, a type's
            // argument — and a native local is not there (a top level's is a global it finds)
            if (dv->d().declScope == "constant" && !atTopLevel_ && !dv->name.empty() && !std::strchr("$@%&", dv->name[0]))
                unsupported("a constant inside a routine or block");
            // `my $b := $q` / `my @a := @b` alias a container, which a C++ local
            // cannot: as a copy, a later write to $q (or a push to @b) did not
            // show through (see the `:=` arm in assignImpl's tail)
            if (a->op == ":=" && dv->name.size() > 1) {
                const Expr* v = a->value.get();
                const bool container = v && (v->kind == NK::VarExpr || v->kind == NK::Index);
                // …but `my @a := gather {…}` / `:= Array.new(:shape(2;2))` binds a value no one else
                // holds: the name takes it as the interpreter's bind does (bindPositional, its checks too)
                if (dv->name[0] == '@' && !container && dv->d().declType.empty() && !dv->d().declShape) {
                    const std::string b = "rtBindPositional(RT, " + exArg(a->value.get()) + ", " + cesc(dv->name) + ")";
                    return atTopLevel_ && topVars_.count(dv->name) ? mangleVar(dv->name) + " = " + b : declVar(dv->name, b);
                }
                // …and `my $x := (1, 2)` gives the name the value itself, unitemized (the `=` store itemizes a list)
                if (dv->name[0] == '$' && !container && dv->name[1] != '*' && dv->d().declType.empty()) {
                    const std::string b = exArg(a->value.get());
                    return atTopLevel_ && topVars_.count(dv->name) ? mangleVar(dv->name) + " = " + b : declVar(dv->name, b);
                }
                if (dv->name[0] == '@' || dv->name[0] == '%' || (dv->name[0] == '$' && container))
                    throw CodegenError{"binding a declaration to a container (`my " + dv->name + " := …`)",
                                       /*routineWide=*/true};
            }
            if (std::string sh = shapedInit(dv, exArg(a->value.get())); !sh.empty()) // `my @a[3;2] = …`
                return atTopLevel_ && topVars_.count(dv->name) ? mangleVar(dv->name) + " = " + sh
                                                               : declVar(dv->name, sh);
            const std::string& nm = static_cast<VarExpr*>(tgt)->name;
            if (nm.size() > 1 && nm[1] == '*') // `my $*X = ..`: dynamics live in the runtime env
                return dynDecl(nm) + " = " + coerceFor(tgt, exArg(a->value.get()), a->value.get());
            if (nm.size() > 1 && nm[0] == '&') codeVars.insert(nm.substr(1));
            if (atTopLevel_ && topVars_.count(nm)) // hoisted to a global: assign it
                return mangleVar(nm) + " = " + coerceFor(tgt, exArg(a->value.get()), a->value.get());
            // the slot already exists: a `my` in expression position, or one a
            // lexical sub captured (see hoistLexicalSubs)
            if (hoisted.count(nm))
                return mangleVar(nm) + " = " + coerceFor(tgt, exArg(a->value.get()), a->value.get());
            return declVar(nm, coerceFor(tgt, exArg(a->value.get()), a->value.get()));
        }
        // List-assignment target: `($a, $b) = …` / `my ($a, $b) = …` — RHS evaluates
        // fully into a temp first (so `($a, $b) = $b, $a` swaps), then assigns by position.
        if (tgt->kind == NK::ListExpr && a->op == "=") {
            auto* le = static_cast<ListExpr*>(tgt);
            bool allDecl = !le->items.empty(), anyDecl = false, allScalar = true;
            for (auto& it : le->items) refuseConstrainedWrite(it.get(), "a list assignment");
            for (auto& it : le->items) {
                if (it->kind != NK::VarExpr) { allScalar = false; break; }
                auto* v = static_cast<VarExpr*>(it.get());
                if (v->name.empty() || v->name[0] != '$') allScalar = false;
                if (v->declare) anyDecl = true;
                else allDecl = false;
            }
            if (allScalar && le->items.size() && (!anyDecl || allDecl)) {
                std::string t = gensym("__lt");
                if (allDecl) { // `my ($a, $b) = …` — statement position only
                    std::string o = "Value " + t + " = rtArrayVal(" + exArg(a->value.get()) + ")";
                    for (size_t i = 0; i < le->items.size(); i++)
                        o += "; " + declOrAssign(static_cast<VarExpr*>(le->items[i].get())->name,
                                                 "rtIndexGet(" + t + ", Value::integer(" + std::to_string(i) + "LL), false)");
                    return o;
                }
                std::string o = "([&]()->Value{ Value " + t + " = rtArrayVal(" + exArg(a->value.get()) + ");";
                for (size_t i = 0; i < le->items.size(); i++)
                    o += " " + lvalueExpr(le->items[i].get()) + " = rtIndexGet(" + t
                       + ", Value::integer(" + std::to_string(i) + "LL), false);";
                return o + " return " + t + "; }())";
            }
        }
        // Scalar `:=` to a VALUE binds as an assignment does; to a CONTAINER —
        // a variable or an element — it aliases, and a C++ local cannot alias
        // another: compiled as a copy, `my $b := $q; $q = 5` left $b at the old
        // value, where the interpreter and Rakudo see 5. Refused (routine-wide,
        // as a module routine's statements cannot alias its C++ locals either),
        // so the program bundles and binds as the interpreter does.
        if (a->op == ":=") {
            if (tgt->kind == NK::VarExpr && !static_cast<VarExpr*>(tgt)->name.empty() && static_cast<VarExpr*>(tgt)->name[0] == '$') {
                const Expr* v = a->value.get();
                if (v && (v->kind == NK::VarExpr || v->kind == NK::Index))
                    throw CodegenError{"binding a scalar to a container (`" + static_cast<VarExpr*>(tgt)->name +
                                       " := …`)", /*routineWide=*/true};
                refuseConstrainedWrite(tgt, "a binding");
                return lvalueExpr(tgt) + " = " + exArg(a->value.get());
            }
            // (routine-wide: a delegated `%h{k} := v` binds into a COPY of the routine's %h)
            throw CodegenError{"binding (:=) of a non-scalar", /*routineWide=*/true};
        }
        std::string rhs = exArg(a->value.get());
        // `$fh.out-buffer = N` is not a slot write: the resize has to flush what
        // is pending, and $*OUT/$*ERR keep the setting process-wide because the
        // dynamic synthesizes a fresh handle on every read. Through the generic
        // accessorRef path this compiled to a write into `dynVarRef("$*OUT")`,
        // which for an unbound dynamic is a fresh Any — "Target is not
        // assignable" at runtime, where the interpreter honoured it.
        if (a->op == "=" && tgt->kind == NK::MethodCall) {
            auto* mc = static_cast<MethodCall*>(tgt);
            if (mc->method == "out-buffer" && mc->args.empty() && !mc->meta &&
                !mc->hyper && !mc->bang && !mc->methodExpr)
                return "RT.fhSetOutBuffer(" + ex(mc->inv.get()) + ", " + rhs + ")";
        }
        // A method can return a mutable Hash without exposing a writable
        // scalar. Assign through the returned container's associative store.
        if (a->op == "=" && tgt->kind == NK::Index) {
            const auto* ix = static_cast<const Index*>(tgt);
            if (ix->isHash && ix->adverb.empty() && !ix->multiDim && ix->index &&
                ix->index->kind == NK::StrLit && ix->base->kind == NK::MethodCall)
                return "([&]() -> Value { Value __rhs = " + rhs + "; Value __base = " +
                       ex(ix->base.get()) + "; Value __key = " + ex(ix->index.get()) +
                       R"cpp(; if (__base.hashKind == "Map" && __base.hash()) {
                           const std::string __name = __key.toStr();
                           throw RakuError{Value::typeObj("X::AdHoc"),
                               (__base.hash()->count(__name) ? "Cannot change key '" : "Cannot add key '")
                               + __name + "' in an immutable Map"};
                       }
                       if (__base.hashKind == "Set" || __base.hashKind == "Bag" || __base.hashKind == "Mix")
                           throwImmutable(__base);
                       RT.checkElemType(__base, __rhs);
                       return RT.methodCall(__base, "ASSIGN-KEY", ValueList{__key, std::move(__rhs)}); }()))cpp";
        }
        // `@a[$i; $j] = v` — ASSIGN-POS descends the dimensions and writes the
        // leaf, which is what the interpreter does with the same node.
        if (a->op == "=" && tgt->kind == NK::Index && static_cast<Index*>(tgt)->multiDim) {
            auto* ix = static_cast<Index*>(tgt);
            return "RT.dimsSet(" + lvalueExpr(ix->base.get()) + ", ValueList{"
                 + multiDimArgs(ix) + "}, " + rhs + ")";
        }
        // `$s = $s ~ X` is `$s ~= X` for a Str in $s: the same text, appended in
        // place instead of copying all of $s first (issue #130: 40,000 of them
        // 0.7 s compiled, where the interpreter's loop kernel already did this).
        // `$s = X ~ $s` prepends the same way, into the free space in front of a
        // shared buffer (APPEND-PLAN.md). X is a literal or a variable, so
        // evaluating it after $s is read cannot change what $s held; anything
        // else in $s takes the ordinary `~`.
        if (a->op == "=" && tgt->kind == NK::VarExpr && a->value->kind == NK::Binary) {
            auto* tv = static_cast<VarExpr*>(tgt);
            auto* b = static_cast<Binary*>(a->value.get());
            auto self = [&](const ExprPtr& e) {
                if (!e || e->kind != NK::VarExpr) return false;
                auto* v = static_cast<VarExpr*>(e.get());
                return !v->declare && v->name == tv->name && !v->nativeStrRead &&   // a `str` keeps its native store
                       !v->nativeIntRead && !v->nativeNumRead;
            };
            auto plainX = [](const ExprPtr& e) {
                if (!e) return false;
                if (e->kind == NK::InterpStr) {   // "abcde": a constant when nothing in it interpolates
                    for (auto& part : static_cast<InterpStr*>(e.get())->parts)
                        if (!part || part->kind != NK::StrLit) return false;
                    return true;
                }
                return e->kind == NK::StrLit || e->kind == NK::IntLit || e->kind == NK::NumLit || e->kind == NK::VarExpr;
            };
            const bool back = self(b->lhs) && plainX(b->rhs);
            const bool front = !back && self(b->rhs) && plainX(b->lhs);
            const std::string co = (back || front) ? coerceFor(tgt, rhs, a->value.get()) : std::string();
            if (b->op == "~" && (back || front) &&
                tv->name.size() > 1 && tv->name[0] == '$' &&
                (nameLetterAt(tv->name, 1) || tv->name[1] == '_') &&
                !opDeclared("infix:<~>") && (co == rhs || co == "rtNilToAny(" + rhs + ")")) {   // (`~` is never Nil)
                return "([&]()->Value&{ Value& __l = " + lvalueExpr(tgt) + ";"
                       " if (__l.t == VT::Str && __l.hashKind.empty() && __l.enumName().empty()) " +
                       (back ? "rtCatAssign(__l, " + exArg(b->rhs.get()) + ");"
                             : "rtCatPrepend(__l, " + exArg(b->lhs.get()) + ");") +
                       " else __l = " + co + "; return __l; }())";
            }
        }
        // `$!x = Nil` resets the attribute to its default (rtAttrNil), as
        // the interpreter's assignment does
        if (a->op == "=" && tgt->kind == NK::VarExpr && !self_.empty()) {
            auto* v = static_cast<VarExpr*>(tgt);
            if (!v->declare && v->name.size() > 2 && v->name[0] == '$' && (v->name[1] == '!' || v->name[1] == '.')) {
                // …and a constrained one checks what it takes (`has Int $.x; $!x = "a"`)
                const std::string bare = v->name.substr(2); const AttrDecl* ad = nullptr;
                if (auto ci = classDecls_.find(curClass_); !curClass_.empty() && ci != classDecls_.end())
                    for (auto& at : ci->second->attrs) if (at.name == bare && at.sigil == '$') ad = &at;
                const bool unq = ad && !ad->whereExpr && !ad->defConstraint && !ad->coerce;   // (no where, smiley or coercion)
                if (unq && (ad->type.empty() || ad->type == "Any" || ad->type == "Mu"))
                    return lvalueExpr(tgt) + " = rtAttrNil(" + self_ + ", " + cesc(bare) + ", " +
                           coerceFor(tgt, rhs, a->value.get()) + ")";
                Param tp; tp.type = unq ? ad->type : std::string();
                return lvalueExpr(tgt) + " = rtAttrStore(RT, " + self_ + ", " + cesc(bare) + ", " +
                       coerceFor(tgt, rhs, a->value.get()) + ", " + typedFastCode(tp) + ")";
            }
        }
        // A module routine's `X[k] = v` may write through a List the interpreter
        // kept (keepListContainers), whose item for a TYPED variable checks what
        // it takes (rtKeptAssign). The value first, as `=` has it; a native
        // program never holds such a List.
        bool ask = false;
        Index* nix = nativeElemTarget(tgt, ask);
        if (a->op == "=" && moduleMode_ && nix) {   // (…and an element of a native array, nativeElemTarget)
            noteIndexWrite(nix->base.get());
            const std::string base = lvalueExpr(nix->base.get());
            return "([&]() -> Value { Value __kv = " + coerceFor(tgt, rhs, a->value.get()) + "; Value& __b = " + base +
                   "; Value __k = " + ex(nix->index.get()) + "; " + starKey(nix) + "if (rtNatArr(RT, __b)) return rtElemStoreN(RT, __b, __k, "
                   "std::move(__kv), '='); t_keptItem = {}; return rtKeptAssign(RT, rtIndexRef(__b, __k, false, nullptr), "
                   "std::move(__kv)); }())";
        }
        if (a->op == "=" && moduleMode_ && tgt->kind == NK::Index)
            return "([&]() -> Value& { Value __kv = " + coerceFor(tgt, rhs, a->value.get()) +
                   "; t_keptItem = {}; return rtKeptAssign(RT, " + lvalueExpr(tgt) + ", std::move(__kv)); }())";
        if (a->op == "=" && nix) {   // (the value first, as the assignment's own order has it)
            noteIndexWrite(nix->base.get());
            const std::string base = lvalueExpr(nix->base.get());
            if (ask)
                return "([&]()->Value{ Value __v = " + coerceFor(tgt, rhs, a->value.get()) + "; Value& __b = " + base +
                       "; Value __k = " + ex(nix->index.get()) + "; " + starKey(nix) + "if (rtNatArr(RT, __b)) return rtElemStoreN(RT, __b, "
                       "__k, std::move(__v), '='); return rtIndexRef(__b, __k, false, nullptr) = std::move(__v); }())";
            return "([&]()->Value{ Value __v = " + coerceFor(tgt, rhs, a->value.get()) + "; return rtElemStoreN(RT, " +
                   base + ", " + ex(nix->index.get()) + ", std::move(__v), '='); }())";
        }
        if (a->op == "=" && tgt->kind == NK::MethodCall && !moduleMode_) {   // (the interpreter's own store: rtAccessorAssign)
            auto* mc = static_cast<MethodCall*>(tgt);
            if (!mc->mutate && !mc->hyper && !mc->meta && mc->args.empty()) {
                const std::string name = mc->methodExpr ? "(" + ex(mc->methodExpr.get()) + ").toStr()" : cesc(mc->method);
                // The inner method only supplies the receiver. Its return
                // value need not itself be writable.
                if (mc->inv->kind == NK::MethodCall)
                    return "([&]() { Value __inv = " + ex(mc->inv.get()) +
                           "; return rtAccessorAssign(RT, __inv, " + name + ", " + rhs + "); }())";
                return "rtAccessorAssign(RT, " + lvalueExpr(mc->inv.get()) + ", " + name + ", " + rhs + ")";
            }
        }
        if (a->op == "=") return lvalueExpr(tgt) + " = " + coerceFor(tgt, rhs, a->value.get());
        std::string binop = a->op.substr(0, a->op.size() - 1);  // strip '='
        const std::string ubinop = a->written().substr(0, a->written().size() - 1);   // `×=`: `infix:<×>`
        // A user `infix:<op>` in reach goes ahead of every lane below, each of
        // which computes the built-in itself
        if (metaOverDeclared(binop)) unsupported("the metaoperator assignment `" + a->op + "` over the program's own infix");
        if (const char* why = zipAssignRefusal(a)) unsupported(why);   // (Refusals.cpp)
        if (std::string ua = userOpAssign(tgt, ubinop, binop, rhs); !ua.empty()) return ua;
        knownOp(binop);
        // `@a[$y; $x] += 1` — a multi-dim slot is not a reference into a buffer, so
        // the read and the write are AT-POS and ASSIGN-POS around the operator.
        // The indices are evaluated ONCE, into a list both calls use.
        if (tgt->kind == NK::Index && static_cast<Index*>(tgt)->multiDim) {
            auto* ix = static_cast<Index*>(tgt);
            std::string fb = fastBin(binop);
            std::string nv = binop == "||" ? "RT.boolify(__r) ? __r : (" + rhs + ")"
                           : binop == "&&" ? "RT.boolify(__r) ? (" + rhs + ") : __r"
                           : binop == "//" ? "!rtIsDefined(__r) ? (" + rhs + ") : __r"
                           : binop == "~"  ? "applyArith(\"~\", __r, " + rhs + ")"
                           : binop == ","  ? "([&]{ Value __c = __r; rtCommaAssign(__c, " + rhs + "); return __c; }())"
                           : !userOpFn("infix:<" + ubinop + ">").empty()
                                           ? "rtUserInfix(" + userOpPtr(userOpFn("infix:<" + ubinop + ">")) +
                                             ", " + cesc(binop) + ", __r, " + rhs + ")"
                           : !fb.empty()   ? fb + "(__r, " + rhs + ")"
                           : "applyArith(" + cesc(binop) + ", __r, " + rhs + ")";
            return "([&]()->Value{ Value& __b = " + lvalueExpr(ix->base.get()) + ";"
                   " ValueList __ix{" + multiDimArgs(ix) + "};"
                   " Value __r = RT.methodCall(__b, \"AT-POS\", __ix); __r = " + nv + ";"
                   " ValueList __as = __ix; __as.push_back(__r);"
                   " RT.methodCall(__b, \"ASSIGN-POS\", __as); return __r; }())";
        }
        // compound assignment to an index binds the slot once (avoids double side effects)
        if (tgt->kind == NK::Index) {
            std::string fb = binop == "*" || binop == "~" || binop == "," ? std::string() : fastBin(binop); // see `*=` note below
            std::string nv = binop == "||" ? "RT.boolify(__r) ? __r : (" + rhs + ")"
                           : binop == "&&" ? "RT.boolify(__r) ? (" + rhs + ") : __r"
                           : binop == "//" ? "!rtIsDefined(__r) ? (" + rhs + ") : __r"
                           : !fb.empty() ? fb + "(__r, " + rhs + ")"
                           : "applyArith(" + cesc(binop) + ", __r, " + rhs + ")";
            const bool into = fb.empty() && binop != "||" && binop != "&&" && binop != "//";
            const std::string op = binop == "~" ? "rtCatAssign(__r, " + rhs + ");"   // in place (O(n) string building)
                                 : binop == "," ? "rtCommaAssign(__r, " + rhs + ");"  // the metaop over `infix:<,>`
                                 : into ? "applyArithInto(" + cesc(binop) + ", __r, " + rhs + ");"
                                 : "__r = " + nv + ";";
            // (an element of a native array: computed on its value, and stored
            // as through the element's container, rtElemStoreN 'o')
            if (nix) {
                noteIndexWrite(nix->base.get());
                const std::string base = lvalueExpr(nix->base.get());
                const std::string native = "Value __r = rtIndexGetP(__b, __ek); " + op +
                                           " return rtElemStoreN(RT, __b, __ek, std::move(__r), 'o');";
                // (an array not native after all: the operation as it was)
                const std::string other = moduleMode_
                    ? "t_keptItem = {}; Value& __r = rtIndexRef(__b, __ek, false, nullptr); RtKept __k(__r); " + op +
                      " __k.check(RT, __r); return __r;"
                    : "Value& __r = rtIndexRef(__b, __ek, false, nullptr); " + op + " return __r;";
                return "([&]()->Value{ Value& __b = " + base + "; Value __ek = " + ex(nix->index.get()) + "; " + starKey(nix, "__ek") +
                       (ask ? "if (rtNatArr(RT, __b)) { " + native + " } " + other : native) + " }())";
            }
            std::string ref = lvalueExpr(tgt);
            // (in a module routine, through a kept item for a typed variable,
            // the result is checked, and a refusal leaves the old value: RtKept)
            if (moduleMode_)
                return "([&]()->Value{ t_keptItem = {}; Value& __r = " + ref + "; RtKept __k(__r); " + op +
                       " __k.check(RT, __r); return __r; }())";
            return "([&]()->Value{ Value& __r = " + ref + "; " + op + " return __r; }())";
        }
        std::string lhs = lvalueExpr(tgt);
        // `$n op= V` into a native scalar is `$n = $n op V`, stored as any
        // native store is (see coerceFor): native when V is a native, or a
        // literal of the target's own kind
        if (tgt->kind == NK::VarExpr && !static_cast<VarExpr*>(tgt)->declare &&
            (static_cast<VarExpr*>(tgt)->nativeIntRead || static_cast<VarExpr*>(tgt)->nativeNumRead) &&
            (binop == "+" || binop == "-" || binop == "*" || binop == "**" || binop == "/" ||
             binop == "div" || binop == "%" || binop == "mod")) {
            auto* tv = static_cast<VarExpr*>(tgt);
            Expr* ve = a->value.get();
            const bool vInt = ve->kind == NK::IntLit;
            const bool vNum = ve->kind == NK::NumLit && !static_cast<NumLit*>(ve)->isRat &&
                              !static_cast<NumLit*>(ve)->imaginary;
            const bool nativeOp = binop != "/" &&
                (nativeNumericStatic(ve) || (tv->nativeIntRead ? vInt : vNum));
            std::string val = nativeOp ? nativeArithCall(binop, lhs, rhs)
                                       : "applyArith(" + cesc(binop) + ", " + lhs + ", " + rhs + ")";
            return lhs + " = rtNativeStoreLike(" + lhs + ", " + val + ", " + cesc(tv->name) + ", " +
                   (nativeOp && binop != "div" && binop != "%" && binop != "mod" ? "true" : "false") + ")";
        }
        // …and into a scalar whose declaration checks what it holds, `$x = $x op V`
        if (tgt->kind == NK::VarExpr) {
            const std::string fb = fastBin(binop);
            const std::string nv =
                binop == "||" ? "(RT.boolify(" + lhs + ") ? " + lhs + " : (" + rhs + "))"
              : binop == "&&" ? "(RT.boolify(" + lhs + ") ? (" + rhs + ") : " + lhs + ")"
              : binop == "//" ? "(!rtIsDefined(" + lhs + ") ? (" + rhs + ") : " + lhs + ")"
              : binop == ","  ? "([&]{ Value __c = " + lhs + "; rtCommaAssign(__c, " + rhs + "); return __c; }())"
              : !fb.empty()   ? fb + "(" + lhs + ", " + rhs + ")" : "applyArith(" + cesc(binop) + ", " + lhs + ", " + rhs + ")";
            if (std::string st = checkedStore(tgt, nv); st != nv) return lhs + " = " + st;
        }
        if (binop == "||") return lhs + " = RT.boolify(" + lhs + ") ? " + lhs + " : (" + rhs + ")";
        if (binop == "&&") return lhs + " = RT.boolify(" + lhs + ") ? (" + rhs + ") : " + lhs;
        if (binop == "//") return lhs + " = !rtIsDefined(" + lhs + ") ? (" + rhs + ") : " + lhs;
        if (binop == "~") // in-place append (O(n) string building) — default, not -O-gated
            return "([&]()->Value&{ rtCatAssign(" + lhs + ", " + rhs + "); return " + lhs + "; }())";
        // `,=` is the metaop over `infix:<,>`: the same rtCommaAssign the
        // interpreter calls, so a compiled binary cannot mean something else by it
        // (it used to reach applyArith and die "Unsupported operator ','").
        if (binop == ",")
            return "([&]()->Value&{ rtCommaAssign(" + lhs + ", " + rhs + "); return " + lhs + "; }())";
        // `*=` skips the -O shortcut on purpose: `lhs = rtMul(lhs, rhs)` names the
        // destination twice and so can never multiply over it, and rtMul's inline
        // small-Int case is the first thing applyArith tests anyway, so
        // applyArithInto gives up nothing and gains the BigInt in-place path.
        if (std::string f = fastBin(binop); !f.empty() && binop != "*")
            return lhs + " = " + f + "(" + lhs + ", " + rhs + ")"; // -O
        // applyArithInto, not `lhs = applyArith(...)`: same result, but the
        // destination is named once, so a BigInt accumulator can be multiplied
        // over instead of copied in and out (rtMulAssignBig).
        return "applyArithInto(" + cesc(binop) + ", " + lhs + ", " + rhs + ")";
    }

    // An `if` block reading `@_` is the interpreter's: it CALLS the block with the
    // condition, which is its `@_`, where a compiled branch is inline and reads the
    // routine's. (A postfix `STMT if COND` reads the routine's in both.)
    void refuseIfAtArgs(const IfStmt* f) {
        if (f->modifier) return;
        for (auto& br : f->branches)
            if (bodyImplicitArgs(br.second->stmts) & 1) unsupported("`@_` in an `if` block");
        if (f->elseBlock && (bodyImplicitArgs(f->elseBlock->stmts) & 1)) unsupported("`@_` in an `else` block");
    }
    ExprStmt* hoistModifierAssignment(const IfStmt* f, const Block* body, int ind) {
        if (!f->modifier || !body || body->stmts.size() != 1 || body->stmts[0]->kind != NK::ExprStmt)
            return nullptr;
        auto* statement = static_cast<ExprStmt*>(body->stmts[0].get());
        if (!plainDecl(statement->e.get())) return nullptr;
        const auto* target = static_cast<const VarExpr*>(static_cast<const Assign*>(statement->e.get())->target.get());
        if (!atTopLevel_ || !topVars_.count(target->name))
            hoistExprDecls(statement->e.get(), ind, true);
        return statement;
    }

    void ifStmt(IfStmt* f, int ind, const std::string* dst = nullptr) { SigillessScope __ss{this};
        refuseIfAtArgs(f);
        for (auto& bp : f->branchParams)
            if (!bp.empty()) unsupported("if EXPR -> ($a, $b) destructuring binder");
        if (!f->elseParams.empty()) unsupported("else -> ($a, $b) destructuring binder");
        if (!f->thenVar.empty()) { // if EXPR -> $x { … } — bind the condition value; only a single branch
            if (f->branches.size() != 1) unsupported("if EXPR -> $x with elsif");
            std::string v = mangleVar(f->thenVar);
            line(ind, "{");   // (declVar: a sigilless `-> \x` is a local its term reads)
            ReadonlyScope ro(this);
            line(ind + 1, pointyVar(f->thenVar, ex(f->branches[0].first.get())) + ";");
            std::string c = "RT.boolify(" + v + ")";
            line(ind + 1, (f->isUnless ? "if (!" : "if (") + c + ") {");
            auto body = [&](Block* b) { if (dst) blockValue(b, ind + 2, *dst); else block(b, ind + 2); };
            body(f->branches[0].second.get());
            line(ind + 1, "}");
            if (f->elseBlock) { line(ind + 1, "else {"); body(f->elseBlock.get()); line(ind + 1, "}"); }
            line(ind, "}");
            return;
        }
        for (size_t i = 0; i < f->branches.size(); i++) {
            auto* assignment = hoistModifierAssignment(f, f->branches[i].second.get(), ind);
            std::string c = exBool(f->branches[i].first.get());
            if (f->isUnless) c = "!" + c;
            line(ind, (i == 0 ? "if (" : "else if (") + c + ") {");
            if (assignment) stmt(assignment, ind + 1);
            else block(f->branches[i].second.get(), ind + 1);
            line(ind, "}");
        }
        if (f->elseBlock) { line(ind, "else {"); block(f->elseBlock.get(), ind + 1); line(ind, "}"); }
    }

    // A native loop body: catches the thrown forms of next/last (expression
    // position, or propagated out of a closure) and maps them to continue/break.
    // Does this loop body contain an expression-position `redo` (its own, not a
    // nested loop's)? Descends into everything except nested loop statements.

    bool exprHasRedo(Expr* e) {
        if (!e) return false;
        switch (e->kind) {
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                if (u->op == "redo" && !u->postfix) return true;
                return exprHasRedo(u->operand.get());
            }
            case NK::Binary: { auto* b = static_cast<Binary*>(e); return exprHasRedo(b->lhs.get()) || exprHasRedo(b->rhs.get()); }
            case NK::Ternary: { auto* t = static_cast<Ternary*>(e); return exprHasRedo(t->cond.get()) || exprHasRedo(t->then.get()) || exprHasRedo(t->els.get()); }
            case NK::Assign: { auto* a = static_cast<Assign*>(e); return exprHasRedo(a->target.get()) || exprHasRedo(a->value.get()); }
            case NK::Call: { auto* c = static_cast<Call*>(e); for (auto& x : c->args) if (exprHasRedo(x.get())) return true; return c->callee && exprHasRedo(c->callee.get()); }
            case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); if (exprHasRedo(m->inv.get())) return true; for (auto& x : m->args) if (exprHasRedo(x.get())) return true; return false; }
            case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) if (exprHasRedo(x.get())) return true; return false;
            case NK::Index: { auto* ix = static_cast<Index*>(e); return exprHasRedo(ix->base.get()) || (ix->index && exprHasRedo(ix->index.get())); }
            default: return false;
        }
    }

    // The labelled native loop `next L` / `last L` can jump to, or null when
    // there is none in this C++ function (the exception form then).
    LoopLabel* nativeLoopLabel(const std::string& label) {
        if (loopDepth_ == 0) return nullptr;
        for (auto it = loopLabels_.rbegin(); it != loopLabels_.rend(); ++it)
            if (it->label == label) return &*it;
        return nullptr;
    }

    void loopBody(Block* b, int ind, const std::string& label = "", bool topicFor = false) {
        // A topical for can use its element as the subject of a when chain.
        // A match ends this iteration, including one reached via succeed.
        const bool whenChain = topicFor && !b->stmts.empty() &&
            std::all_of(b->stmts.begin(), b->stmts.end(),
                        [](const StmtPtr& s) { return s->kind == NK::WhenStmt; });
        auto emitBody = [&](int depth) {
            if (!whenChain) { block(b, depth); return; }
            const std::string done = gensym("__fdone");
            const std::string topic = curTopicExpr();
            line(depth, "{");
            line(depth + 1, "SucceedHome " + gensym("__sh") + "{true}; try {");
            for (auto& s : b->stmts)
                emitWhenBranch(static_cast<WhenStmt*>(s.get()), topic, done, depth + 2);
            succeedHomeClose(true, depth + 1, "");
            line(depth + 1, done + ": ;");
            line(depth, "}");
        };
        // A gather probe spends its budget on WORK, not only on takes: a block
        // that stops taking and keeps looping (`gather for 1..* { take $_ if 45
        // < $_ < 55 }`) would never consult the budget again and never return.
        // Interpreted loops check it in runLoopBody; compiled ones check it here.
        if (gatherDepth_ > 0) line(ind, "RT.gatherProbePoint();");
        bool hasRedo = false;
        for (auto& st : b->stmts) if (stmtHasRedo(st.get())) { hasRedo = true; break; }
        std::string pass = label.empty() ? "!__e.label.empty()"
                                         : "!__e.label.empty() && __e.label != " + cesc(label);
        if (hasRedo) {
            // retry shape: `redo` re-runs the body with the same topic. Statement
            // next/last inside must THROW (loopDepth_ 0) so the retry catches see
            // them and translate to outer-loop continue/break via __lc.
            std::string lc = gensym("__lc"), ag = gensym("__ag");
            line(ind, "{ int " + lc + " = 0;");
            line(ind, "for (bool " + ag + " = true; " + ag + "; ) { " + ag + " = false;");
            line(ind + 1, "try {");
            {
                LoopJumpBarrier __bar{this};
                emitBody(ind + 2);
            }
            line(ind + 1, "} catch (const RedoEx& __e) { if (" + pass + ") throw; " + ag + " = true; }");
            line(ind + 1, "catch (const NextEx& __e) { if (" + pass + ") throw; " + lc + " = 1; }");
            line(ind + 1, "catch (const LastEx& __e) { if (" + pass + ") throw; " + lc + " = 2; }");
            line(ind, "}");
            line(ind, "if (" + lc + " == 1) continue;");
            line(ind, "if (" + lc + " == 2) break;");
            line(ind, "}");
            return;
        }
        if (!label.empty()) loopLabels_.push_back({label, gensym("__nx"), gensym("__lx")});
        loopDepth_++;
        std::string body = capture([&]() { emitBody(ind + 1); });
        loopDepth_--;
        LoopLabel jumps;
        if (!label.empty()) { jumps = std::move(loopLabels_.back()); loopLabels_.pop_back(); }
        // what a `next`/`last` of this label jumped to: this loop's continue
        // point (the body's end) and its break point. The body goes in a scope
        // of its own first, so no jump passes a declaration still in scope.
        auto jumpTargets = [&]() {
            if (jumps.usedLast) line(ind, "if (false) { " + jumps.lastAt + ": break; }");
            if (jumps.usedNext) line(ind, jumps.nextAt + ": ;");
        };
        const bool jumped = jumps.usedNext || jumps.usedLast;
        // a body that provably cannot raise a control signal (no user-code calls,
        // no closures, no throw helpers) runs bare — the hot benchmark kernels
        // (loopsum) stay wrapper-free for the optimizer
        bool canSignal = body.find("RT.") != std::string::npos ||
                         body.find("rtThrow") != std::string::npos ||
                         body.find("u_") != std::string::npos ||
                         body.find("m_") != std::string::npos ||
                         body.find("rtCallB(") != std::string::npos || // a stored closure invoked via a builtin can signal too
                         body.find("v_c") != std::string::npos ||      // code-var reads (grep(&f, @a) where &f says `last`)
                         body.find("Value::closure") != std::string::npos;
        if (!canSignal) {
            if (!jumped) { out << body; return; }
            line(ind, "{");
            out << body;
            line(ind, "}");
            jumpTargets();
            return;
        }
        // the cycle collector's safe point (Cycle.h): compiled frames are not
        // Envs, so no scope exit of theirs offers one; the previous
        // iteration's locals are gone here, as an interpreted loop's are
        line(ind, "cycleMaybeCollect();");
        line(ind, "try {");
        out << body;
        // an unlabelled signal stops here; a labelled one only if this loop wears it
        line(ind, "} catch (const NextEx& __e) { if (" + pass + ") throw; continue; }"
                  " catch (const LastEx& __e) { if (" + pass + ") throw; break; }"
                  " catch (const RedoEx& __e) { throw; }");
        jumpTargets();
    }

    // Does a statement WRITE the topic — `$_ = …`, `$_ /= 2`, `$_++`, `.=`, a
    // bare `s///`? Within closures too: they see the same `$_`.
    bool writesTopicE(Expr* e) {
        if (!e) return false;
        auto topic = [](Expr* t) { return t && t->kind == NK::VarExpr && static_cast<VarExpr*>(t)->name == "$_"; };
        switch (e->kind) {
            case NK::Assign: { auto* a = static_cast<Assign*>(e); return topic(a->target.get()) || writesTopicE(a->value.get()) || writesTopicE(a->target.get()); }
            case NK::Unary: { auto* u = static_cast<Unary*>(e); return ((u->op == "++" || u->op == "--") && topic(u->operand.get())) || writesTopicE(u->operand.get()); }
            case NK::Binary: { auto* b = static_cast<Binary*>(e); return writesTopicE(b->lhs.get()) || writesTopicE(b->rhs.get()); }
            case NK::Ternary: { auto* t = static_cast<Ternary*>(e); return writesTopicE(t->cond.get()) || writesTopicE(t->then.get()) || writesTopicE(t->els.get()); }
            // …or hands it to a parameter that writes back (`clip-to 0, $_, 255`)
            case NK::Call: { auto* c = static_cast<Call*>(e);
                for (auto& x : c->args) if (writesTopicE(x.get()) || (rwSubNames_.count(c->name) && topic(x.get()))) return true;
                return writesTopicE(c->callee.get()); }
            case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); if (m->mutate && topic(m->inv.get())) return true; if (writesTopicE(m->inv.get())) return true;
                for (auto& x : m->args) if (writesTopicE(x.get()) || (rwMethodNames_.count(m->method) && topic(x.get()))) return true;
                return false; }
            case NK::ListExpr: for (auto& x : static_cast<ListExpr*>(e)->items) if (writesTopicE(x.get())) return true; return false;
            case NK::Index: { auto* ix = static_cast<Index*>(e); return writesTopicE(ix->base.get()) || writesTopicE(ix->index.get()); }
            case NK::SubstLit: return true;
            case NK::BlockExpr: for (auto& st : static_cast<BlockExpr*>(e)->body) if (writesTopicS(st.get())) return true; return false;
            default: return false;
        }
    }
    bool writesTopicS(Stmt* s) {
        if (!s) return false;
        switch (s->kind) {
            case NK::ExprStmt: return writesTopicE(static_cast<ExprStmt*>(s)->e.get());
            case NK::ReturnStmt: return writesTopicE(static_cast<ReturnStmt*>(s)->value.get());
            case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s);
                for (auto& br : f->branches) { if (writesTopicE(br.first.get())) return true; for (auto& x : br.second->stmts) if (writesTopicS(x.get())) return true; }
                if (f->elseBlock) for (auto& x : f->elseBlock->stmts) if (writesTopicS(x.get())) return true;
                return false; }
            case NK::Block: for (auto& x : static_cast<Block*>(s)->stmts) if (writesTopicS(x.get())) return true; return false;
            case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s);
                if (writesTopicE(w->cond.get())) return true;
                for (auto& x : w->body->stmts) if (writesTopicS(x.get())) return true;
                return false; }
            case NK::LoopStmt: { auto* l = static_cast<LoopStmt*>(s);
                if (writesTopicE(l->init.get()) || writesTopicE(l->cond.get()) || writesTopicE(l->incr.get())) return true;
                for (auto& x : l->body->stmts) if (writesTopicS(x.get())) return true;
                return false; }
            case NK::RepeatStmt: { auto* r = static_cast<RepeatStmt*>(s);
                if (writesTopicE(r->cond.get())) return true;
                for (auto& x : r->body->stmts) if (writesTopicS(x.get())) return true;
                return false; }
            case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s);
                if (writesTopicE(f->list.get())) return true;
                // a topic-form `for` rebinds `$_` for its body; a pointy one does not
                if (f->vars.empty() && f->params.empty()) return false;
                for (auto& x : f->body->stmts) if (writesTopicS(x.get())) return true;
                return false; }
            case NK::GivenStmt: return writesTopicE(static_cast<GivenStmt*>(s)->topic.get());   // rebinds `$_` inside
            case NK::WhenStmt: { auto* w = static_cast<WhenStmt*>(s);
                if (writesTopicE(w->cond.get())) return true;
                for (auto& x : w->body->stmts) if (writesTopicS(x.get())) return true;
                return false; }
            default: return false;
        }
    }

    // `for @a.kv -> $i, $x is rw` / `for @$h.kv …` / `for %$h.kv -> $k, $v is rw`:
    // the interpreter's own model (its rw multi-variable arm) — each value is
    // copied into the variable and copied back into its slot after the body,
    // `next` and `last` included. Only `.kv` over a container variable: a
    // one-variable `<->` loop ALIASES the element mid-body in the interpreter,
    // which a copy cannot show, so it keeps the interpreted form.
    bool rwKvForStmt(ForStmt* f, int ind) {
        if (f->destructure || !f->params.empty() || f->vars.size() != 2 || f->list->kind != NK::MethodCall)
            return false;
        auto* mc = static_cast<MethodCall*>(f->list.get());
        if (mc->method != "kv" || !mc->args.empty() || mc->hyper || mc->meta || mc->methodExpr || !mc->inv)
            return false;
        Expr* le = mc->inv.get();
        std::string ref;
        bool isHash = false;
        if (le->kind == NK::VarExpr) {               // @a.kv / %h.kv
            const std::string& n = static_cast<VarExpr*>(le)->name;
            if (n.size() < 2 || (n[0] != '@' && n[0] != '%') || n[1] == '*') return false;
            isHash = n[0] == '%';
            ref = lvalueExpr(le);
        }
        else if (le->kind == NK::Unary) {            // @$h.kv / %$h.kv (#123)
            auto* cu = static_cast<Unary*>(le);
            if ((cu->op != "ctx@" && cu->op != "ctx%") || !cu->operand || cu->operand->kind != NK::VarExpr ||
                static_cast<VarExpr*>(cu->operand.get())->name[0] != '$')
                return false;
            isHash = cu->op == "ctx%";
            ref = lvalueExpr(cu->operand.get());
        }
        else return false;
        const bool valRw = f->varTraits.size() > 1 && (f->varTraits[1] & ForStmt::VT_RW);
        std::string hold = gensym("__rwh"), src = gensym("__rws"), keys = gensym("__rwk"), i = gensym("__rwi"),
                    key = gensym("__rwkey"), slot = gensym("__rwslot"), wb = gensym("__rwwb");
        line(ind, "{");
        line(ind + 1, "Value " + hold + ";");
        line(ind + 1, "Value* " + src + " = rtRwSource(" + ref + ", " + (isHash ? "true" : "false") + ", " + hold + ");");
        line(ind + 1, "Value " + keys + " = rtRwKeys(*" + src + ");");
        line(ind + 1, "for (size_t " + i + " = 0; " + i + " < " + keys + ".arr()->size(); " + i + "++) {");
        line(ind + 2, "const Value " + key + " = (*" + keys + ".arr())[" + i + "];");
        line(ind + 2, "Value* " + slot + " = rtRwSlot(*" + src + ", " + key + ");");
        line(ind + 2, "if (!" + slot + ") continue;   // removed by an earlier iteration");
        line(ind + 2, declVar(f->vars[0], key) + ";");
        line(ind + 2, declVar(f->vars[1], "*" + slot) + ";");
        if (valRw) {
            line(ind + 2, "auto " + wb + "f = [&]() { if (Value* __p = rtRwSlot(*" + src + ", " + key + ")) *__p = " +
                          mangleVar(f->vars[1]) + "; };");
            line(ind + 2, "struct " + wb + "t { decltype(" + wb + "f)& f; ~" + wb + "t() { f(); } } " + wb + "{" + wb + "f};");
        }
        loopBody(f->body.get(), ind + 2, f->label);
        line(ind + 1, "}");
        line(ind, "}");
        return true;
    }

    void forStmt(ForStmt* f, int ind) { SigillessScope __ss{this};
        if (f->list && f->list->kind == NK::VarExpr && bareParams_.count(static_cast<VarExpr*>(f->list.get())->name))
            throw CodegenError{"a `for` over a typed parameter, which walks the value's .list", /*routineWide=*/true};
        // `$_ /= 255 for $r, $g, $b`, `clip-to 0, $_, 255 for @$rgb`: the topic
        // ALIASES each element, so a write to it is a write to the element — and
        // every branch below iterates copies. Such a loop keeps its interpreted
        // form.
        if (f->vars.empty() && f->params.empty())
            for (auto& st : f->body->stmts)
                if (writesTopicS(st.get()))
                    unsupported("a loop that writes `$_` (the topic aliases each element)");
        // The loop's own names, for its body: a `-> &f` variable is CALLED by
        // that name (`f(…)` was "Undefined routine 'f'"), and a plain one is
        // read-only. Restored after the loop.
        struct LoopNames {
            Codegen* g; std::set<std::string> cv, ro;
            explicit LoopNames(Codegen* c) : g(c), cv(c->codeVars), ro(c->readonlyVars_) {}
            ~LoopNames() { g->codeVars = std::move(cv); g->readonlyVars_ = std::move(ro); }
        } __ln{this};
        {
            std::vector<std::string> names = f->vars;
            if (f->destructure && names.empty() && !f->params.empty() && f->params[0].subSig) {
                // `-> ($a is copy, &f)` — a real sub-signature keeps its traits
                for (auto& sp : *f->params[0].subSig)
                    if (sp.name.size() > 1 && sp.name[0] == '&') codeVars.insert(sp.name.substr(1));
                markParams(*f->params[0].subSig);
            }
            else for (size_t k = 0; k < names.size(); k++) {
                const std::string& n = names[k];
                if (n.size() < 2) continue;
                if (n[0] == '&') codeVars.insert(n.substr(1));
                const unsigned char tr = k < f->varTraits.size() && !f->destructure ? f->varTraits[k] : 0;
                if (n[0] == '$' && !(tr & (ForStmt::VT_RW | ForStmt::VT_RAW))) readonlyVars_.insert(n);
                else readonlyVars_.erase(n);
            }
        }
        if (f->rwVars) {
            if (rwKvForStmt(f, ind)) return;
            unsupported("a read-write (<->) loop parameter"); // every branch below binds a COPY
        }
        // …and so does a RAW one: `-> $e is raw` binds the element itself, and a write through it
        // reaches the array. (A sigilless `-> \e` is never written natively: no check here.)
        if (!f->destructure) {
            bool raw = false;
            for (size_t k = 0; k < f->vars.size() && k < f->varTraits.size(); k++)
                if ((f->varTraits[k] & ForStmt::VT_RAW) && f->vars[k].size() > 1 && f->vars[k][0] == '$') raw = true;
            for (auto& p : f->params) if (p.isRaw && !p.isCopy && p.sigil == '$') raw = true;
            if (raw) unsupported("a raw (`is raw`) loop parameter");
        }
        if (f->destructure) { // for LIST -> ($a, $b) { … } : unpack each element
            // names live in f->vars, or — when the parser produced a real signature (ForStmt.params,
            // one param with a sub-signature) — in that sub-signature, whose named ones (`-> (:$key,
            // :$value)`) bind from the element's accessors, as subSigCapture does: by position, Nil (#162)
            std::vector<std::string> names = f->vars;
            const std::vector<Param>* sig = names.empty() && !f->params.empty() ? f->params[0].subSig.get() : nullptr;
            std::string keys;   // (the keys Interpreter::subSigNamedKeys names)
            if (sig) for (auto& sp : *sig) {
                if (!sp.name.empty()) names.push_back(sp.name);
                if (sp.named) keys += (keys.empty() ? "" : ", ") + cesc(sp.namedKey.empty() ? (sp.name.size() > 1 ? sp.name.substr(1) : sp.name) : sp.namedKey);
            }
            std::string lst = gensym("__lst"), el = gensym("__e"), fi = gensym("__fi");
            line(ind, "{");
            line(ind + 1, "Value " + lst + " = rtForList(" + ex(f->list.get()) + ");");
            line(ind + 1, "for (size_t " + fi + " = 0; rtForHas(" + lst + ", " + fi + "); ++" + fi + ") {");
            line(ind + 2, "auto& " + el + " = (*" + lst + ".arr())[" + fi + "];");
            if (!keys.empty())
                line(ind + 2, "ValueList __a = RT.subSigCapture(" + el + ", std::vector<std::string>{" + keys + "});"), bindParams(*sig, ind + 2, false), names.clear();
            for (size_t k = 0; k < names.size(); k++)
                line(ind + 2, declVar(names[k], bindAs(names[k][0], "rtIndexGet(" + el +
                              ", Value::integer(" + std::to_string(k) + "LL), false)")) + ";");
            loopBody(f->body.get(), ind + 2, f->label);
            line(ind + 1, "}");
            line(ind, "}");
            return;
        }
        if (!f->params.empty() && !singleLoopParam(f)) {
            // `-> $x is copy`, `-> $a, Int $b`, `-> $a, $b?`, `-> *@rest` come as a signature
            // (Parser's pointyParamNeedsBinding), with no `vars`. Each iteration binds its chunk
            // through bindParams, as the interpreter does: one element per positional parameter
            // (one a time for a lone slurpy); `$_` stays the outer topic unless one is named so.
            // Binding only `vars` left the names undeclared, and the C++ did not compile.
            for (auto& p : f->params) {
                if (p.named) unsupported("a named loop parameter");
                if (p.subSig) unsupported("a sub-signature on a loop parameter");
                if (p.codeSig || p.typeCapture || !p.captureName.empty() || !p.userTraits.empty() || !p.shapeDims.empty())
                    unsupported("a `for` parameter of this form");
            }
            // (`redo` binds the parameters afresh — a fresh `is copy` — which loopBody's retry does not)
            for (auto& st : f->body->stmts)
                if (stmtHasRedo(st.get())) unsupported("`redo` in a loop with a typed or `is copy` parameter");
            size_t np = 0;
            for (auto& p : f->params) np += !p.named && !p.slurpy;
            const std::string n = std::to_string(np ? np : 1);
            CellScope __cs{this};   // (a parameter a closure captures leaves scope with the loop)
            std::string lst = gensym("__lst"), i = gensym("__fi"), k = gensym("__k");
            line(ind, "{");
            line(ind + 1, "Value " + lst + " = rtForList(" + ex(f->list.get()) + ");");
            line(ind + 1, "for (size_t " + i + " = 0; rtForHas(" + lst + ", " + i + "); " + i + " += " + n + ") {");
            line(ind + 2, "ValueList __a;");   // (a loop's element is a VALUE, never a named argument)
            line(ind + 2, "for (size_t " + k + " = 0; " + k + " < " + n + " && rtForHas(" + lst + ", " + i + " + " + k +
                          "); ++" + k + ") { __a.push_back((*" + lst + ".arr())[" + i + " + " + k + "]); __a.back().namedArg = false; }");
            bindParams(f->params, ind + 2, false);
            const bool tv = std::any_of(f->params.begin(), f->params.end(), [](const Param& p) { return p.name == "$_"; });
            if (tv) topics.push_back(mangleVar("$_"));   // `-> $_, $name`: the parameter is the topic
            loopBody(f->body.get(), ind + 2, f->label);
            if (tv) topics.pop_back();
            line(ind + 1, "}");
            line(ind, "}");
            return;
        }
        if (f->vars.size() > 1) { // for @a -> $x, $y { … } : take vars.size() elements per iteration
            size_t n = f->vars.size();
            std::string lst = gensym("__lst"), i = gensym("__fi");
            line(ind, "{");
            line(ind + 1, "Value " + lst + " = rtForList(" + ex(f->list.get()) + ");");
            line(ind + 1, "for (size_t " + i + " = 0; rtForHas(" + lst + ", " + i + "); " + i + " += " + std::to_string(n) + ") {");
            for (size_t k = 0; k < n; k++)
                line(ind + 2, declVar(f->vars[k], bindAs(f->vars[k][0], "(rtForHas(" + lst + ", " + i + "+" + std::to_string(k) +
                              ") ? (*" + lst + ".arr())[" + i + "+" + std::to_string(k) + "] : Value::any())")) + ";");
            const bool tv = std::find(f->vars.begin(), f->vars.end(), "$_") != f->vars.end();
            if (tv) topics.push_back(mangleVar("$_"));   // (as a signature's `$_` above)
            loopBody(f->body.get(), ind + 2, f->label);
            if (tv) topics.pop_back();
            line(ind + 1, "}");
            line(ind, "}");
            return;
        }
        // `for @v -> num $x` / `-> Int $i` / `-> int $i`: a signature of ONE
        // typed parameter, which the parser keeps in `params` rather than
        // `vars`. It binds as a routine's typed parameter does (rtBindTyped:
        // the type check, the coercion, a native's tags). Left to the paths
        // below it was never declared, and clang refused the program
        // ("undeclared identifier 'v_sx'") instead of it being bundled.
        // (every other signature took the general arm above: singleLoopParam)
        const Param* tp = singleLoopParam(f);
        if (tp) readonlyVars_.insert(tp->name);
        std::string topic = tp ? mangleVar(tp->name) : f->vars.empty() ? gensym("v__t") : mangleVar(f->vars[0]);
        // Only a loop WITHOUT a signature binds `$_` (or one that names it,
        // `-> $_`): `for @a -> $x { … $_ … }` reads the topic outside the loop,
        // as the interpreter's and Rakudo's do. Pushing `$x` as the topic made
        // `$_` the element in compiled code.
        const bool topicLoop = tp ? tp->name == "$_" : f->vars.empty() || f->vars[0] == "$_";
        line(ind, "{");
        std::string tpd;   // the typed parameter's descriptor, built once (typedParamDesc)
        if (tp && checkedParam(*tp)) tpd = typedParamDesc(*tp, ind + 1);
        // the loop variable's declaration, from the element expression: a `$`
        // variable holds it as ONE item (bindAs), and the topic is an item over
        // an ARRAY's elements (`ae`, the interpreter's arrayElemSrc)
        auto declLoopVar = [&](const std::string& elem, const std::string& ae) {
            if (tp) return declVar(tp->name, bindAs('$', tpd.empty() ? elem : bindTypedExpr(elem, tpd, *tp), natParamKind(tp->type))) + ";";
            if (!f->vars.empty()) return declVar(f->vars[0], bindAs(f->vars[0][0], elem)) + ";";
            return "Value " + topic + " = " + (ae.empty() ? elem : ae + " ? itemizedScalar(" + elem + ") : " + elem) + ";";
        };
        // `^N` is `0..^N`: the same counted loop, rather than a list of N
        // elements built first (and a fractional N keeps its last element)
        Unary* upto = nullptr;
        if (f->list->kind == NK::Unary) {
            auto* u = static_cast<Unary*>(f->list.get());
            if (u->op == "^" && !u->postfix && !opDeclared("prefix:<^>")) upto = u;
        }
        if (f->list->kind == NK::Range || upto) {
            // `for A..B` counts with a raw long long — but ONLY when the range is
            // numeric. A Str range ('a'..'c', or two Str variables) used to reach
            // this loop too, where `.toInt()` made both endpoints 0 and the body
            // ran exactly once with the topic 0: `for 'a'..'c' { .say }` printed
            // "0" natively and "a b c" interpreted. The endpoints are only known
            // at runtime ($x..$y), so the kind test is a runtime one; the counter
            // then indexes either the integers or a materialised element list.
            std::string rv = gensym("__rv"), lst = gensym("__rl"), isInt = gensym("__ri");
            std::string lo = gensym("__lo"), hi = gensym("__hi"), i = gensym("__i");
            std::string bc = gensym("__bc"), big = gensym("__bg");
            if (upto)
                line(ind + 1, "Value " + rv + " = rtRangeVal(Value::integer(0), " + ex(upto->operand.get()) + ", false, true);");
            else {
                auto* r = static_cast<RangeExpr*>(f->list.get());
                line(ind + 1, "Value " + rv + " = rtRangeVal(" + ex(r->from.get()) + ", " + ex(r->to.get()) +
                              ", " + (r->exFrom ? "true" : "false") + ", " + (r->exTo ? "true" : "false") + ");");
            }
            // (a fractional range, `0..^2.5`, is no integer range: its elements are listed)
            line(ind + 1, "bool " + isInt + " = (" + rv + ".t == VT::Range && " + rv + ".ofType().empty() && !" + rv + ".rNum());");
            line(ind + 1, "Value " + lst + "; long long " + lo + ", " + hi + ";");
            // (a BigInt end is not in the integer fields: `bc` holds the element,
            // stepped through the carried ends by rtBigRangeStep as the
            // interpreter's walk is, and the counter only counts)
            line(ind + 1, "Value " + bc + "; const int " + big + " = " + isInt + " ? rtBigRangeStep(" + rv + ", " +
                          bc + ", true) : -1;");
            line(ind + 1, "if (" + big + " >= 0) { " + lo + " = 0; " + hi + " = " + big +
                          " ? 9223372036854775807LL : -1; }");
            line(ind + 1, "else if (" + isInt + ") { " + lo + " = " + rv + ".rFrom() + (" + rv + ".rExFrom() ? 1 : 0); "
                                                 + hi + " = " + rv + ".rTo() - (" + rv + ".rExTo() ? 1 : 0); }");
            line(ind + 1, "else { " + lst + " = rtListVal(" + rv + "); " + lo + " = 0; "
                                    + hi + " = (long long)" + lst + ".arr()->size() - 1; }");
            line(ind + 1, "for (long long " + i + " = " + lo + "; " + i + " <= " + hi + " && (" + big + " < 0 || " + i +
                          " == 0 || rtBigRangeStep(" + rv + ", " + bc + ", false) == 1); " + i + "++) {");
            std::string elem = big + " >= 0 ? " + bc + " : " + isInt + " ? Value::integer(" + i + ") : (*" + lst +
                               ".arr())[" + i + "]";
            line(ind + 2, declLoopVar(elem, ""));
            if (topicLoop) topics.push_back(topic);
            loopBody(f->body.get(), ind + 2, f->label, f->vars.empty() && f->params.empty());
            if (topicLoop) topics.pop_back();
            line(ind + 1, "}");
        } else {
            std::string lst = gensym("__lst"), el = gensym("__e");
            std::string fi = gensym("__fi"), src = gensym("__src"), ae = gensym("__ae"), nt = gensym("__nt");
            const bool natTopic = f->vars.empty() && !tp && mayBeNativeArray(f->list.get());
            // Each element of an ARRAY lives in a scalar container, so `$_` over
            // one is an item (`for @rows { my @r = $_ }` takes each row whole);
            // a List's elements are bare. The interpreter's arrayElemSrc.
            // …and a native array's are the natives they hold, to the topic
            // (the interpreter's nativeLoopElemType / nativeElemTag)
            if (f->vars.empty()) {
                line(ind + 1, "Value " + src + " = " + ex(f->list.get()) + ";");
                line(ind + 1, "const bool " + ae + " = " + src + ".t == VT::Array && !" + src + ".isList;");
                if (natTopic) line(ind + 1, "const std::string " + nt + " = RT.nativeElemTypeOf(" + src + ");");
                line(ind + 1, "Value " + lst + " = rtForList(" + src + ");");
            }
            else line(ind + 1, "Value " + lst + " = rtForList(" + ex(f->list.get()) + ");");
            line(ind + 1, "for (size_t " + fi + " = 0; rtForHas(" + lst + ", " + fi + "); ++" + fi + ") {");
            line(ind + 2, "auto& " + el + " = (*" + lst + ".arr())[" + fi + "];");
            line(ind + 2, declLoopVar(el, f->vars.empty() && !tp ? ae : std::string()));
            if (natTopic) line(ind + 2, "if (!" + nt + ".empty()) RT.nativeElemTag(" + nt + ", " + topic + ");");
            if (topicLoop) topics.push_back(topic);
            loopBody(f->body.get(), ind + 2, f->label, f->vars.empty() && f->params.empty());
            if (topicLoop) topics.pop_back();
            line(ind + 1, "}");
        }
        line(ind, "}");
    }

    // A bare block runs where it stands, and as a body's last statement its
    // last statement's value is the body's: `sub f { { 3 } }` is 3 (roast
    // S02-types/anon_block.t). Run as a plain statement it was Any. An empty
    // one keeps that path.
    static bool valueBlock(Stmt* s) {
        if (s->kind != NK::Block) return false;
        auto* b = static_cast<Block*>(s);
        return !b->isCatch && b->phaser.empty() && !b->stmts.empty();
    }
    // …and one holding a phaser or a CATCH is emitSeq's, which orders them
    static bool holdsPhaser(Block* b) {
        for (auto& x : b->stmts)
            if (x && x->kind == NK::Block &&
                (static_cast<Block*>(x.get())->isCatch || !static_cast<Block*>(x.get())->phaser.empty()))
                return true;
        return false;
    }

    // A body's last statement that is an `if`, a `given` or a bare block: the
    // matched branch's value, or the block's, is the body's. Every body's tail
    // asks: a sub's, a method's, a pointy or a bare block's, `do`'s and `try`'s
    // (t/siblings/families/a-body-that-ends-in-a-bare-block.txt). False: not
    // such a statement, and nothing emitted.
    bool tailStatement(Stmt* s, int ind) {
        if (s->kind != NK::IfStmt && s->kind != NK::GivenStmt && !valueBlock(s)) return false;
        std::string rv = gensym("__rv");
        line(ind, "Value " + rv + " = " + tailSeed(s) + ";");   // the seed IS the answer for an empty branch
        stmtValue(s, ind, rv);
        line(ind, "return " + rv + ";");
        return true;
    }
    // ---- value-position statements: a sub body ending in if/given returns the branch value ----
    void stmtValue(Stmt* s, int ind, const std::string& dst) {
        if (s->kind == NK::ExprStmt) {   // (a block's `if` branch reading a container keeps it unsunk too: tailValue)
            Expr* e = static_cast<ExprStmt*>(s)->e.get();
            const bool held = tailResets_ && !nestKinds_.empty() && nestKinds_.back() == 'b' && exprHandsContainer(e);
            line(ind, dst + " = " + (held ? containedTail(e, exArg(e)) : exArg(e)) + ";"); return;
        }
        if (s->kind == NK::IfStmt)    { ifValue(static_cast<IfStmt*>(s), ind, dst); return; }
        if (s->kind == NK::GivenStmt) { givenValue(static_cast<GivenStmt*>(s), ind, dst); return; }
        if (valueBlock(s)) { line(ind, "{"); blockValue(static_cast<Block*>(s), ind + 1, dst); line(ind, "}"); return; }
        stmt(s, ind); // no value to capture; dst keeps its prior content
    }
    void blockValue(Block* b, int ind, const std::string& dst) {
        if (b->stmts.empty()) { line(ind, dst + " = Value::nil();"); return; }   // taken and empty: Nil, not the seed
        if (holdsPhaser(b)) { block(b, ind, &dst); return; }
        CellScope __cs{this};
        DeclScope __ds{this};
        hoistLexicalSubs(b->stmts, ind);
        for (size_t i = 0; i + 1 < b->stmts.size(); i++) stmt(b->stmts[i].get(), ind);
        stmtValue(b->stmts.back().get(), ind, dst);
    }
    void ifValue(IfStmt* f, int ind, const std::string& dst) {
        refuseIfAtArgs(f);
        // (with no `else` and nothing firing it is Empty, wherever it stands:
        // a branch of another `if`, a block, a `when`. tailSeed says so for a
        // body's own tail, and this for one further in.)
        if (!f->elseBlock) line(ind, dst + " = emptySlipSingleton();");
        if (!f->thenVar.empty()) { ifStmt(f, ind, &dst); return; } // `if EXPR -> $x` in value position
        for (size_t i = 0; i < f->branches.size(); i++) {
            auto* assignment = hoistModifierAssignment(f, f->branches[i].second.get(), ind);
            std::string c = exBool(f->branches[i].first.get());
            if (f->isUnless) c = "!" + c;
            line(ind, (i == 0 ? "if (" : "else if (") + c + ") {");
            if (assignment) stmtValue(assignment, ind + 1, dst);
            else blockValue(f->branches[i].second.get(), ind + 1, dst);
            line(ind, "}");
        }
        if (f->elseBlock) { line(ind, "else {"); blockValue(f->elseBlock.get(), ind + 1, dst); line(ind, "}"); }
    }
    void bindGivenCollection(const std::vector<Param>& params, const std::string& topic, int ind) {
        if (const Param* p = givenCollectionParam(params)) {
            const std::string desc = typedParamDesc(*p, ind);
            line(ind, declVar(p->name, bindAs(p->sigil, "rtSigilArg(RT, " + topic + ", " + desc + ", true)")) + ";");
        }
    }

    void givenValue(GivenStmt* g, int ind, const std::string& dst) {
        ReadonlyScope ro(this);   // (pointyVar)
        if (const char* why = givenRefusal(g, [&](Stmt* s) { return writesTopicS(s); })) unsupported(why);   // (Refusals.cpp)
        if (g->defGuard != 0) { // with / without in value position
            std::string topic = gensym("v__w");
            if (!g->hasElse) line(ind, dst + " = emptySlipSingleton();");   // (as ifValue)
            line(ind, "{");
            line(ind + 1, "Value " + topic + " = " + ex(g->topic.get()) + ";");
            std::string def = "rtIsDefined(" + topic + ")"; // one definedness rule (Failure/enum-type aware), same as `//`
            line(ind + 1, "if (" + (g->defGuard == 1 ? def : "!" + def) + ") {");
            if (!g->var.empty()) line(ind + 2, pointyVar(g->var, topic) + ";");   // `with X -> $y`
            bindGivenCollection(g->params, topic, ind + 2);
            const bool own = g->params.empty() && (g->var.empty() || g->var == "$_");   // a pointy one leaves `$_` alone
            if (own) topics.push_back(topic);
            blockValue(g->body.get(), ind + 2, dst);
            if (own) topics.pop_back();
            line(ind + 1, "}");
            if (g->hasElse && g->elseBody) {
                line(ind + 1, "else {");
                if (!g->elseVar.empty()) line(ind + 2, declVar(g->elseVar, topic) + ";");
                // a plain `else` has the tested value as `$_`; a pointy one does not
                bindGivenCollection(g->elseParams, topic, ind + 2);
                const bool ownElse = g->elseParams.empty() && (g->elseVar.empty() || g->elseVar == "$_");
                if (ownElse) topics.push_back(topic);
                blockValue(g->elseBody.get(), ind + 2, dst);
                if (ownElse) topics.pop_back();
                line(ind + 1, "}");
            }
            line(ind, "}");
            return;
        }
        std::string topic = gensym("v__g"), done = gensym("__gdone");
        line(ind, "{");
        line(ind + 1, "Value " + topic + " = " + ex(g->topic.get()) + ";");
        if (!g->var.empty()) line(ind + 1, pointyVar(g->var, topic) + ";");   // `given X -> $y`
        // a pointy `given X -> $y` leaves `$_` alone, and its `when` tests that
        bindGivenCollection(g->params, topic, ind + 1);
        const bool own = g->params.empty() && (g->var.empty() || g->var == "$_");
        const std::string wt = own ? topic : curTopicExpr();
        if (own) topics.push_back(topic);
        const bool home = succeedHomeOpen(g, ind + 1);
        for (size_t si = 0; si < g->body->stmts.size(); si++) {
            Stmt* st = g->body->stmts[si].get();
            if (st->kind == NK::WhenStmt) {
                auto* w = static_cast<WhenStmt*>(st);
                if (w->isDefault) line(ind + 1, "{");
                else line(ind + 1, "if (" + whenCond(wt, w->cond.get()) + ") {");
                blockValue(w->body.get(), ind + 2, dst);
                line(ind + 2, "goto " + done + ";");
                line(ind + 1, "}");
            } else if (si + 1 == g->body->stmts.size()) {
                stmtValue(st, ind + 1, dst);   // the block's last statement is its value
            } else {
                stmt(st, ind + 1);
            }
        }
        if (own) topics.pop_back();
        succeedHomeClose(home, ind + 1, dst);
        line(ind + 1, done + ": ;");
        line(ind, "}");
    }
    // A `given` with a `when` of its own is where a `succeed` ends, however far
    // down the calls it runs, as the interpreter's execWhenHome is: counted while
    // it runs (SucceedHome), and the value the `succeed` carries is the given's.
    // (A `goto` to the given's end leaves the `try`; it never enters one.)
    bool succeedHomeOpen(GivenStmt* g, int ind) {
        bool home = false;
        for (auto& st : g->body->stmts) home |= st->kind == NK::WhenStmt;
        if (home) line(ind, "SucceedHome " + gensym("__sh") + "{true}; try {");
        return home;
    }
    void succeedHomeClose(bool home, int ind, const std::string& dst) {
        if (!home) return;
        line(ind, "} catch (BreakGivenEx& __e) {" +
                      (dst.empty() ? std::string() : " " + dst + " = __e.hasVal ? std::move(__e.v) : Value::any();") + " }");
    }

    void givenStmt(GivenStmt* g, int ind) { SigillessScope __ss{this};
        ReadonlyScope ro(this);   // (pointyVar)
        if (const char* why = givenRefusal(g, [&](Stmt* s) { return writesTopicS(s); })) unsupported(why);   // (Refusals.cpp)
        if (g->defGuard != 0) {
            // with / without EXPR { body } [else { elseBody }]: run guarded on (un)definedness
            std::string topic = gensym("v__w");
            line(ind, "{");
            line(ind + 1, "Value " + topic + " = " + ex(g->topic.get()) + ";");
            std::string def = "rtIsDefined(" + topic + ")"; // one definedness rule (Failure/enum-type aware), same as `//`
            line(ind + 1, "if (" + (g->defGuard == 1 ? def : "!" + def) + ") {");
            // `with X -> $y { }` binds $y to the topic as well (it was dropped,
            // and $y read an outer variable or a type object of that name)
            if (!g->var.empty()) line(ind + 2, pointyVar(g->var, topic) + ";");
            bindGivenCollection(g->params, topic, ind + 2);
            const bool own = g->params.empty() && (g->var.empty() || g->var == "$_");   // a pointy one leaves `$_` alone
            if (own) topics.push_back(topic);
            block(g->body.get(), ind + 2);
            if (own) topics.pop_back();
            line(ind + 1, "}");
            if (g->hasElse && g->elseBody) {
                line(ind + 1, "else {");
                if (!g->elseVar.empty()) line(ind + 2, declVar(g->elseVar, topic) + ";");
                bindGivenCollection(g->elseParams, topic, ind + 2);
                const bool ownElse = g->elseParams.empty() && (g->elseVar.empty() || g->elseVar == "$_");   // (as the value form)
                if (ownElse) topics.push_back(topic);
                block(g->elseBody.get(), ind + 2);
                if (ownElse) topics.pop_back();
                line(ind + 1, "}");
            }
            line(ind, "}");
            return;
        }
        std::string topic = gensym("v__g"), done = gensym("__gdone");
        line(ind, "{");
        line(ind + 1, "Value " + topic + " = " + ex(g->topic.get()) + ";");
        if (!g->var.empty()) line(ind + 1, pointyVar(g->var, topic) + ";");   // `given X -> $y { }`
        bindGivenCollection(g->params, topic, ind + 1);
        const bool own = g->params.empty() && (g->var.empty() || g->var == "$_");   // (as the value form above)
        const std::string wt = own ? topic : curTopicExpr();
        if (own) topics.push_back(topic);
        const bool home = succeedHomeOpen(g, ind + 1);
        for (auto& st : g->body->stmts) {
            if (st->kind == NK::WhenStmt) {
                auto* w = static_cast<WhenStmt*>(st.get());
                if (w->isDefault) line(ind + 1, "{");
                else line(ind + 1, "if (" + whenCond(wt, w->cond.get()) + ") {");
                block(w->body.get(), ind + 2);
                line(ind + 2, "goto " + done + ";");
                line(ind + 1, "}");
            } else {
                stmt(st.get(), ind + 1); // a bare statement inside given runs unconditionally
            }
        }
        if (own) topics.pop_back();
        succeedHomeClose(home, ind + 1, "");
        line(ind + 1, done + ": ;");
        line(ind, "}");
    }

    // ---- integer kernels (the interpreter's src/IntKernel.cpp, compiled) ----
    // A top-level sub whose body is closed integer arithmetic gets an int64
    // twin, `k_<name>`, beside its Value function, which tries the twin first
    // when every argument is a plain Int. The body has no side effects, so a
    // twin that meets what it cannot answer exactly (int64 overflow, a zero
    // divisor, past __KR's depth) bails, and the Value function runs as it
    // always did: same results, same errors. Which subs qualify, and the
    // operators they use, are decided here at compile time, against the same
    // facts the Value code is emitted from (userOpFn, userSubs, multiNames).
    std::map<std::string, int> kernelSubs_;   // name -> arity
    std::string kernelText_;                  // preamble + forward decls + definitions

    // (an `Int` parameter is one: the entry guard's __kInt already proves it;
    // an `int` one too, whose guard __kIntN also takes a native int's value)
    static bool kernelNativeInt(const std::string& t) { return t == "int" || t == "int64"; }
    static bool kernelParams(const std::vector<Param>& ps) {
        if (ps.size() > 6) return false;
        for (const Param& p : ps)
            if (p.sigil != '$' || p.named || p.slurpy || p.optional || p.invocant || p.isCopy ||
                p.isRw || p.isRaw || p.defaultVal || p.subSig || p.litVal || p.whereExpr ||
                p.hadWhere || p.defConstraint || p.coerce || p.typeCapture || p.codeSig ||
                !p.captureName.empty() || (!p.type.empty() && p.type != "Int" && !kernelNativeInt(p.type)) ||
                p.name.size() < 2 ||
                (p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.' || p.name[1] == '^')))
                return false;
        return true;
    }
    bool kernelOpFree(const std::string& routine) const { return !opDeclared(routine); }
    static bool loopLanesByDefault() {
        static const bool on = [] {
            const char* nk = std::getenv("RAKUPP_NO_KERNELS");
            return !(nk && *nk && *nk != '0');
        }();
        return on;
    }
    std::string kName(const std::string& sub) const { return "k_" + mangleSub(sub); }

    // An expression of a kernel body as C++ over int64 (`p0`… the parameters,
    // `__r` the run), or "" when it is not one. `isInt`: an Int value, else a
    // truth value (a comparison); `cond`: only a condition's truth is read.
    std::string kExpr(const Expr* e, const std::vector<Param>& ps, bool cond, bool& isInt,
                      const std::set<std::string>& ok) {
        if (!e) return "";
        switch (e->kind) {
            case NK::IntLit: {
                auto* l = static_cast<const IntLit*>(e);
                if (!l->big.empty()) return "";
                isInt = true;
                return l->v == LLONG_MIN ? "INT64_MIN" : "INT64_C(" + std::to_string(l->v) + ")";
            }
            case NK::NameTerm: {   // a literal constant (litConsts_)
                auto* n = static_cast<const NameTerm*>(e);
                auto it = litConsts_.find(n->name);
                if (it == litConsts_.end() || !n->ofType.empty() || n->defConstraint) return "";
                return kExpr(it->second, ps, cond, isInt, ok);
            }
            case NK::VarExpr: {
                auto* v = static_cast<const VarExpr*>(e);
                if (v->declare || v->viaPseudoPkg || v->pkgSymbol || v->processScoped ||
                    v->nativeNumRead || v->nativeStrRead || v->synthTopic)
                    return "";
                for (size_t i = 0; i < ps.size(); i++)
                    if (ps[i].name == v->name) {
                        // an `int` parameter's reads are marked native; to the
                        // twin, which holds every value as an int64, it is a
                        // parameter like any other (an overflow bails, and the
                        // Value function then wraps as a native int does)
                        if (v->nativeIntRead && !kernelNativeInt(ps[i].type)) return "";
                        isInt = true;
                        return "p" + std::to_string(i);
                    }
                return "";
            }
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                if (u->postfix || !u->operand) return "";
                bool oi = false;
                if (u->op == "-") {
                    if (!kernelOpFree("prefix:<->")) return "";
                    std::string a = kExpr(u->operand.get(), ps, false, oi, ok);
                    if (a.empty() || !oi) return "";
                    isInt = true;
                    return "__kNeg(" + a + ", __r)";
                }
                if ((u->op == "!" || u->op == "not") && cond) {
                    if (!kernelOpFree("prefix:<" + u->op + ">")) return "";
                    std::string a = kExpr(u->operand.get(), ps, true, oi, ok);
                    if (a.empty()) return "";
                    isInt = false;
                    return "((" + a + ") == 0)";
                }
                return "";
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                const std::string& op = b->op;
                static const std::map<std::string, std::string> arith = {
                    {"+", "__kAdd"}, {"-", "__kSub"}, {"*", "__kMul"}, {"div", "__kDiv"},
                    {"%", "__kMod"}, {"mod", "__kMod"}, {"%%", "__kDivBy"}};   // `mod` is `%` over Ints
                static const std::set<std::string> cmp = {"<", "<=", ">", ">=", "==", "!="};
                const bool logical = cond && (op == "&&" || op == "and" || op == "||" || op == "or");
                const auto ai = arith.find(op);
                if (ai == arith.end() && !cmp.count(op) && !logical) return "";
                if (!kernelOpFree("infix:<" + b->written() + ">")) return "";   // (`×`: `infix:<×>`)
                bool li = false, ri = false;
                std::string l = kExpr(b->lhs.get(), ps, logical, li, ok);
                std::string r = l.empty() ? "" : kExpr(b->rhs.get(), ps, logical, ri, ok);
                if (r.empty()) return "";
                if (logical) {
                    isInt = false;
                    const char* j = (op == "&&" || op == "and") ? " && " : " || ";
                    return "((" + l + ") != 0" + j + "(" + r + ") != 0)";
                }
                if (!li || !ri) return "";
                if (ai != arith.end()) {
                    isInt = op != "%%";
                    return ai->second + "(" + l + ", " + r + ", __r)";
                }
                isInt = false;
                return "((" + l + ") " + op + " (" + r + "))";
            }
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                bool ci = false, ai = false, bi = false;
                std::string c = kExpr(t->cond.get(), ps, true, ci, ok);
                std::string a = c.empty() ? "" : kExpr(t->then.get(), ps, cond, ai, ok);
                std::string b = a.empty() ? "" : kExpr(t->els.get(), ps, cond, bi, ok);
                if (b.empty() || ai != bi) return "";
                isInt = ai;
                return "((" + c + ") != 0 ? (int64_t)(" + a + ") : (int64_t)(" + b + "))";
            }
            case NK::Call: {
                auto* c = static_cast<const Call*>(e);
                if (c->callee || c->name.empty() || c->dotAmp || !ok.count(c->name)) return "";
                auto it = kernelSubs_.find(c->name);
                if (it == kernelSubs_.end() || it->second != (int)c->args.size()) return "";
                std::string s = kName(c->name) + "(";
                for (auto& a : c->args) {
                    if (!a || a->kind == NK::Pair) return "";
                    bool ai = false;
                    std::string x = kExpr(a.get(), ps, false, ai, ok);
                    if (x.empty() || !ai) return "";
                    s += x + ", ";
                }
                isInt = true;
                return s + "__r)";
            }
            default:
                return "";
        }
    }
    // A statement list of a kernel body; `tail`: it produces the result.
    bool kStmts(const std::vector<StmtPtr>& ss, const std::vector<Param>& ps, bool tail, int ind,
                std::string& o, const std::set<std::string>& ok) {
        if (ss.empty()) return false;
        for (size_t i = 0; i < ss.size(); i++) {
            const Stmt* s = ss[i].get();
            const bool last = tail && i + 1 == ss.size();
            if (!s || !s->label.empty()) return false;
            const std::string pad(ind * 4, ' ');
            bool isInt = false;
            switch (s->kind) {
                case NK::ExprStmt: {
                    if (!last) return false;
                    std::string x = kExpr(static_cast<const ExprStmt*>(s)->e.get(), ps, false, isInt, ok);
                    if (x.empty() || !isInt) return false;
                    o += pad + "return " + x + ";\n";
                    break;
                }
                case NK::ReturnStmt: {
                    auto* r = static_cast<const ReturnStmt*>(s);
                    if (r->isRw || !r->value) return false;
                    std::string x = kExpr(r->value.get(), ps, false, isInt, ok);
                    if (x.empty() || !isInt) return false;
                    o += pad + "return " + x + ";\n";
                    break;
                }
                case NK::IfStmt: {
                    auto* is = static_cast<const IfStmt*>(s);
                    if (!is->thenVar.empty() || !is->elseVar.empty() || !is->elseParams.empty() ||
                        is->branches.empty() || (last && !is->elseBlock) ||
                        (is->isUnless && is->branches.size() > 1))
                        return false;
                    for (auto& bv : is->branchVars) if (!bv.empty()) return false;
                    for (auto& bp : is->branchParams) if (!bp.empty()) return false;
                    for (size_t bi = 0; bi < is->branches.size(); bi++) {
                        auto& br = is->branches[bi];
                        if (!br.second || !br.second->label.empty()) return false;
                        bool ci = false;
                        std::string c = kExpr(br.first.get(), ps, true, ci, ok);
                        if (c.empty()) return false;
                        if (is->isUnless) c = "!(" + c + ")";
                        o += pad + (bi ? "else if ((" : "if ((") + c + ") != 0) {\n";
                        if (!kStmts(br.second->stmts, ps, last, ind + 1, o, ok)) return false;
                        o += pad + "}\n";
                    }
                    if (is->elseBlock) {
                        if (!is->elseBlock->label.empty()) return false;
                        o += pad + "else {\n";
                        if (!kStmts(is->elseBlock->stmts, ps, last, ind + 1, o, ok)) return false;
                        o += pad + "}\n";
                    }
                    break;
                }
                default:
                    return false;
            }
        }
        return true;
    }
    // Decide the kernel subs (a fixpoint: a sub qualifies only if every sub it
    // calls does) and render them. A program that mentions `wrap` anywhere gets
    // none: a wrapper must see every call, and a kernel's calls go direct.
    void planKernels(const std::vector<SubDecl*>& subs, const std::string& srcText) {
        // RAKUPP_NO_KERNELS=1 at compile time leaves them out, as it does in the interpreter
        if (const char* nk = std::getenv("RAKUPP_NO_KERNELS")) if (*nk && *nk != '0') return;
        if (srcText.find("wrap") != std::string::npos) return;
        std::map<std::string, SubDecl*> cand;
        for (SubDecl* d : subs) {
            // `--> Int` / `--> int`: what a twin returns, a plain Int, is what
            // the Value function gives back for either
            const bool retOk = d->retType.empty() || d->retType == "Int" || d->retType == "Int:D" ||
                               kernelNativeInt(d->retType);
            if (d->isMulti || d->isProto || d->isMethod || d->isNative || d->retRw ||
                d->retLiteralPresent || !retOk || d->deprecated || d->testAssertion ||
                !d->traits.empty() || !d->altParams.empty() || d->nameExpr || d->body.empty() ||
                multiNames.count(d->name) || rwSubs.count(d->name) || moduleExports_.count(d->name) ||
                d->name.find(':') != std::string::npos)
                continue;
            if (!kernelParams(sigOf(d))) continue;
            cand[d->name] = d;
        }
        std::map<std::string, std::string> bodies;
        for (bool changed = true; changed;) {
            changed = false;
            std::set<std::string> ok;
            kernelSubs_.clear();
            for (auto& c : cand) { ok.insert(c.first); kernelSubs_[c.first] = (int)sigOf(c.second).size(); }
            bodies.clear();
            for (auto it = cand.begin(); it != cand.end();) {
                std::string o;
                if (kStmts(it->second->body, sigOf(it->second), true, 1, o, ok)) {
                    bodies[it->first] = o;
                    ++it;
                }
                else { it = cand.erase(it); changed = true; }
            }
        }
        kernelSubs_.clear();
        for (auto& c : cand) kernelSubs_[c.first] = (int)sigOf(c.second).size();
        if (kernelSubs_.empty()) return;
        std::string t =
            "// integer kernels (see Codegen::planKernels): int64 twins of closed\n"
            "// integer subs; a bail leaves the answer to the Value function\n"
            "// (the limits a guarded frame has: the stack, and behind it kCallDepthBackstop, InterpreterParts.h)\n"
            "namespace rakupp { char* kernelStackFloor(char* here); }\n"
            "struct __KR { int depth = 4000000; bool bail = false; char* floor = rakupp::kernelStackFloor(RT_HERE());\n"
            "    void stop() { bail = true; floor = reinterpret_cast<char*>(UINTPTR_MAX); } };   // (no frame is entered after it)\n"
            "static inline bool __kInt(const Value& v) {\n"
            "    return v.t == VT::Int && !v.x_ && v.pk_ == PK::None && !v.natBits() && !v.natSigned &&\n"
            "           !v.natFloat && !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() &&\n"
            "           v.enumType().empty() && v.hashKind.empty() && v.s.empty();\n"
            "}\n"
            "// …an `int` parameter's: that, or a native int's own value\n"
            "static inline bool __kIntN(const Value& v) {\n"
            "    if (!v.natBits()) return __kInt(v);\n"
            "    return v.natBits() == 64 && v.natSigned && !v.natFloat && v.t == VT::Int && !v.x_ && v.pk_ == PK::None &&\n"
            "           !v.b && !v.isList && !v.objKeyed && !v.namedArg && v.enumName().empty() &&\n"
            "           v.enumType().empty() && v.hashKind.empty() && v.s.empty();\n"
            "}\n"
            "static inline int64_t __kAdd(int64_t a, int64_t b, __KR& r) { long long z = 0; if (rakupp::add_ovf(a, b, &z)) r.stop(); return z; }\n"
            "static inline int64_t __kSub(int64_t a, int64_t b, __KR& r) { long long z = 0; if (rakupp::sub_ovf(a, b, &z)) r.stop(); return z; }\n"
            "static inline int64_t __kMul(int64_t a, int64_t b, __KR& r) { long long z = 0; if (rakupp::mul_ovf(a, b, &z)) r.stop(); return z; }\n"
            "static inline int64_t __kDiv(int64_t a, int64_t b, __KR& r) {\n"
            "    if (b == 0 || (b == -1 && a == INT64_MIN)) { r.stop(); return 0; }\n"
            "    int64_t q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) q--; return q;\n"
            "}\n"
            "static inline int64_t __kMod(int64_t a, int64_t b, __KR& r) {\n"
            "    if (b == 0) { r.stop(); return 0; }\n"
            "    if (b == -1) return 0;\n"
            "    int64_t m = a % b; if (m && ((m < 0) != (b < 0))) m += b; return m;\n"
            "}\n"
            "static inline int64_t __kDivBy(int64_t a, int64_t b, __KR& r) {\n"
            "    if (b == 0) { r.stop(); return 0; }\n"
            "    return b == -1 || a % b == 0;\n"
            "}\n"
            "static inline int64_t __kNeg(int64_t a, __KR& r) { if (a == INT64_MIN) { r.stop(); return 0; } return -a; }\n";
        auto sig = [&](const std::string& n, int ar) {
            std::string s = "static int64_t " + kName(n) + "(";
            for (int i = 0; i < ar; i++) s += "int64_t p" + std::to_string(i) + ", ";
            return s + "__KR& __r)";
        };
        for (auto& k : kernelSubs_) t += sig(k.first, k.second) + ";\n";
        for (auto& k : kernelSubs_) {
            t += sig(k.first, k.second) + " {\n"
                 "    if (RT_HERE() <= __r.floor || --__r.depth < 0) { __r.stop(); return 0; }\n"
                 "    struct __D { __KR& r; ~__D() { ++r.depth; } } __d{__r};\n" +
                 bodies[k.first] + "    return 0;\n}\n";
        }
        kernelText_ = t + "\n";
    }
    // ---- native routines (planNative) -----------------------------------
    // A top-level sub whose every parameter is a full-width `int` or `num`, and
    // whose result is one of those or nothing, also compiles to a plain C++
    // function, `n_<name>`, over int64_t and double. Its native locals are C++
    // scalars, its native arithmetic is machine arithmetic (an `int` wraps, a
    // `num` is a double: the interpreter's native semantics), and a call to
    // another routine of the kind is a direct C++ call. It never bails, so it
    // needs no exact re-run: wherever a native operation could answer other
    // than a number (a zero divisor), it takes the boxed path, which answers or
    // throws from the same point. A statement it has no native form for is
    // emitted as the boxed code emits it, each native local read as the boxed
    // value it stands for (varRef); one that could write a native local, leave
    // the routine or a native loop, or read the routine's frame refuses the
    // routine instead (nrSafe).
    struct NrSub { std::vector<char> pk; char rk = 0; bool nilValued = false; std::string sig; };
    std::map<std::string, NrSub> nrSubs_;          // name -> its native function
    std::map<std::string, std::string> nrBodies_;  // name -> the function's definition
    struct NrVar { char k = 0; std::string c; };   // 'i' int64_t, 'n' double, 0 a boxed local of that name
    struct NrT { std::string c; char k = 0; bool tagged = false; };   // k: 'i', 'n', 'b' (a bool); 0 = none
    bool nrMode_ = false;                          // emitting a native routine's body
    std::vector<std::map<std::string, NrVar>> nrScopes_;
    std::vector<std::string> nrLoopNext_;          // the open native loops' `next` labels, innermost last
    char nrRk_ = 0;                                // the routine's own result: 'i', 'n', or 0 (none)
    bool nrSixE_ = false;                          // 6.e: an integer `%` / `div` by zero answers a Failure
    std::vector<std::string> nrDeclared_;          // the boxed locals a delegated statement declares
    std::string nrWrapFor_;                        // the sub whose Value function bodyDef emits next (subDef)
    std::vector<std::string>* nrGuards_ = nullptr; // while set: a guarded form's tests, in evaluation order
    int nrGuardOff_ = 0;                           // > 0: no guarded form (the boxed side of one)
    struct NrCache { std::string base; char k = 0; std::string c; };   // one array's facts in an open native loop
    std::vector<std::vector<NrCache>> nrCaches_;   // per open native loop, innermost last
    bool nrCacheOff_ = false;                      // the per-access forms only (nrGuarded's second run)
    bool nrOn_ = false;                            // planNative ran (not refused for the program as a whole)
    bool nrMain_ = false;                          // emitting a top-level loop natively (nrMainline)

    static std::string nrName(const std::string& sub) { return "n_" + mangleSub(sub).substr(2); }
    static char nrParamKind(const Param& p) {
        if (p.sigil != '$' || p.named || p.slurpy || p.optional || p.invocant || p.isCopy || p.isRw ||
            p.isRaw || p.defaultVal || p.subSig || p.litVal || p.whereExpr || p.hadWhere || p.defConstraint ||
            p.coerce || p.typeCapture || p.codeSig || !p.captureName.empty() || p.name.size() < 2 ||
            !(nameLetterAt(p.name, 1) || p.name[1] == '_') || p.name == "$_")
            return 0;
        if (p.type == "int" || p.type == "int64") return 'i';
        if (p.type == "num" || p.type == "num64") return 'n';
        return 0;
    }
    // The native local a name resolves to here; `shadowed` says a boxed local
    // of that name hides it (and any global of the name) instead.
    const NrVar* nrLookup(const std::string& n, bool& shadowed) const {
        shadowed = false;
        for (auto s = nrScopes_.rbegin(); s != nrScopes_.rend(); ++s) {
            auto it = s->find(n);
            if (it == s->end()) continue;
            if (!it->second.k) { shadowed = true; return nullptr; }
            return &it->second;
        }
        return nullptr;
    }
    const NrVar* nrLocal(const std::string& n) const { bool sh = false; return nrMode_ ? nrLookup(n, sh) : nullptr; }
    // A native local as the boxed code holds it: a value carrying the native tags
    static std::string nrBox(const NrT& t) {
        if (t.k == 'i') return t.tagged ? "rtNativeIntOf((unsigned long long)(" + t.c + "))" : "Value::integer((long long)(" + t.c + "))";
        if (t.k == 'n') return t.tagged ? "rtNativeNumOf(" + t.c + ")" : "Value::number(" + t.c + ")";
        return "Value::boolean(" + t.c + ")";
    }
    // A top-level variable declared a full-width native, read or written here
    // (a C++ global holding its Value): 'i', 'n', or 0
    char nrGlobalKind(const VarExpr* v) const {
        if (v->declare || !topVars_.count(v->name)) return 0;
        bool sh = false;
        if (nrLookup(v->name, sh) || sh) return 0;
        auto t = topVarTypes_.find(v->name);
        if (t == topVarTypes_.end()) return 0;
        if ((t->second == "int" || t->second == "int64") && v->nativeIntRead) return 'i';
        if ((t->second == "num" || t->second == "num64") && v->nativeNumRead) return 'n';
        return 0;
    }
    static bool nonZeroNumLit(const Expr* e) {
        if (e && e->kind == NK::Unary && !static_cast<const Unary*>(e)->postfix && static_cast<const Unary*>(e)->op == "-")
            e = static_cast<const Unary*>(e)->operand.get();
        return e && e->kind == NK::NumLit && !static_cast<const NumLit*>(e)->isRat &&
               !static_cast<const NumLit*>(e)->imaginary && static_cast<const NumLit*>(e)->v != 0.0;
    }
    // `floor` / `ceiling` as the built-in: nothing of the program's own by the name
    bool nrBuiltin(const std::string& n) const {
        return !userSubs.count(n) && !multiNames.count(n) && !envSubs.count(n) && !codeVars.count(n) &&
               !lexOps_.count(n) && !moduleExports_.count(n) && !callEnvNames_.count(n);
    }
    // A routine call's arguments as the native function takes them, or false
    bool nrArgs(const Call* c, const NrSub& s, std::string& out) {
        if (c->args.size() != s.pk.size()) return false;
        out.clear();
        for (size_t i = 0; i < c->args.size(); i++) {
            const Expr* a = c->args[i].get();
            if (!a || a->kind == NK::Pair) return false;
            NrT t = nrExpr(const_cast<Expr*>(a));
            if (t.k != s.pk[i]) return false;
            out += (i ? ", " : "") + t.c;
        }
        out += out.empty() ? "__fl" : ", __fl";   // (the stack floor, handed on: rtStackFloor)
        return true;
    }

    // Guarded forms. An element of an array declared native is a machine word
    // while the array is packed, and a `/` with a Num on either side (an Int on
    // the other, or a Num) is a double division by a non-zero divisor: both
    // have a native form behind a test (the array packed with words of the
    // kind and the index in range, as rtIndexGetP has it; the divisor not
    // zero, as rtSlash has it). A statement or condition holding such parts is
    // emitted twice, `(TESTS) ? NATIVE : BOXED`, the boxed side as before.
    // Inside a guarded form nothing calls out or runs boxed, so nothing
    // between the tests and the reads can change an array.
    struct NrGuardOff {
        Codegen* g;
        explicit NrGuardOff(Codegen* c) : g(c) { g->nrGuardOff_++; }
        ~NrGuardOff() { g->nrGuardOff_--; }
    };
    // `@a[I]` of an array declared native of one kind: 'i' or 'n', else 0
    char nrWordArray(const Index* ix) const {
        if (!ix || ix->isHash || ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() ||
            !nativeArrayBase(ix->base.get()))
            return 0;
        const char k = nativeArrays_.at(static_cast<const VarExpr*>(ix->base.get())->name);
        return k == '?' ? 0 : k;
    }
    // Could the expression have a guarded form (an element read of a native
    // array, or a `/` by something other than a literal)? A cheap look first.
    bool nrWordish(const Expr* e) const {
        if (!e) return false;
        switch (e->kind) {
            case NK::Index: { auto* i = static_cast<const Index*>(e); return nrWordArray(i) || nrWordish(i->index.get()); }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                if (b->op == "/" && !nonZeroNumLit(b->rhs.get())) return true;
                return nrWordish(b->lhs.get()) || nrWordish(b->rhs.get());
            }
            case NK::ChainExpr: for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (nrWordish(o.get())) return true; return false;
            case NK::Unary: return nrWordish(static_cast<const Unary*>(e)->operand.get());
            case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); return nrWordish(t->cond.get()) || nrWordish(t->then.get()) || nrWordish(t->els.get()); }
            case NK::Call: for (auto& a : static_cast<const Call*>(e)->args) if (nrWordish(a.get())) return true; return false;
            default: return false;
        }
    }
    // Run `f` collecting the tests its native form needs; its C++ and the tests
    // joined with && (`guard`), or "" when it has no native form or needs none.
    // Inside a loop with facts, `f` runs twice: with them, and with the
    // per-access tests, which take over while the facts answer no words.
    template <class F> std::string nrGuarded(F&& f, std::string& guard) {
        if (nrGuards_ || nrGuardOff_ || !nrMode_) return "";
        auto run = [&](std::string& g) -> std::string {
            std::vector<std::string> gs;
            nrGuards_ = &gs;
            std::string c;
            try { c = f(); } catch (...) { nrGuards_ = nullptr; throw; }
            nrGuards_ = nullptr;
            if (c.empty() || gs.empty()) return "";
            g.clear();
            std::set<std::string> seen;   // a test met twice is made once, where first met
            for (auto& x : gs) if (seen.insert(x).second) g += (g.empty() ? "" : " && ") + x;
            return c;
        };
        std::string g1, g2, c2;
        const std::string c1 = run(g1);
        if (c1.empty() || nrCaches_.empty() || nrCacheOff_) { guard = g1; return c1; }
        nrCacheOff_ = true;
        try { c2 = run(g2); } catch (...) { nrCacheOff_ = false; throw; }
        nrCacheOff_ = false;
        if (c2.empty() || (c1 == c2 && g1 == g2)) { guard = g1; return c1; }
        guard = "(" + g1 + ") || (" + g2 + ")";
        return "((" + g1 + ") ? (" + c1 + ") : (" + c2 + "))";
    }
    // Loop facts. A native loop checks what the element forms test (the array
    // packed with words of its kind, no element default, no worker running)
    // once on entry, for each file-scope native array it reads or writes by
    // word (__nCache), and keeps the words' address and length in a local: an
    // element's test is then its index against that length. Anything boxed
    // that runs in the loop, a guarded form's boxed side among them, and a
    // native routine's call may change an array, so after each the facts of
    // every open loop are checked again (nrRefresh). While a worker thread
    // runs they answer a length of 0, and the per-access forms take over.
    const NrCache* nrCacheFor(const VarExpr* v, const std::string& base) const {
        if (nrCacheOff_) return nullptr;
        bool sh = false;
        if (nrLookup(v->name, sh) || sh) return nullptr;   // a local of the name hides the array
        for (auto s = nrCaches_.rbegin(); s != nrCaches_.rend(); ++s)
            for (auto& c : *s) if (c.base == base) return &c;
        return nullptr;
    }
    std::string nrRefresh() const {
        std::string t;
        for (auto& s : nrCaches_)
            for (auto& c : s) t += "__nCache(" + c.base + ", " + (c.k == 'n' ? "true" : "false") + ", " + c.c + "); ";
        return t;
    }
    // a value that may have run boxed code, the facts checked again after it
    std::string nrAfter(const std::string& x) const {
        if (nrCaches_.empty()) return x;
        return "([&]() { auto __r = (" + x + "); " + nrRefresh() + "return __r; }())";
    }
    void nrRefreshLine(int ind) { if (!nrCaches_.empty()) line(ind, nrRefresh()); }
    // Each expression of the kinds a native body is made of, and each of its
    // parts, in a statement or its subexpressions (nrVisit)
    using NrSee = std::function<void(const Expr*)>;
    void nrVisit(const Expr* e, const NrSee& f) const {
        if (!e) return;
        f(e);
        switch (e->kind) {
            case NK::Index: { auto* i = static_cast<const Index*>(e); nrVisit(i->base.get(), f); nrVisit(i->index.get(), f); return; }
            case NK::Binary: { auto* b = static_cast<const Binary*>(e); nrVisit(b->lhs.get(), f); nrVisit(b->rhs.get(), f); return; }
            case NK::ChainExpr: for (auto& o : static_cast<const ChainExpr*>(e)->operands) nrVisit(o.get(), f); return;
            case NK::Unary: nrVisit(static_cast<const Unary*>(e)->operand.get(), f); return;
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                nrVisit(t->cond.get(), f); nrVisit(t->then.get(), f); nrVisit(t->els.get(), f);
                return;
            }
            case NK::Call: for (auto& a : static_cast<const Call*>(e)->args) nrVisit(a.get(), f); return;
            case NK::Assign: { auto* a = static_cast<const Assign*>(e); nrVisit(a->target.get(), f); nrVisit(a->value.get(), f); return; }
            case NK::ListExpr: for (auto& x : static_cast<const ListExpr*>(e)->items) nrVisit(x.get(), f); return;
            default: return;
        }
    }
    void nrVisit(const Stmt* s, const NrSee& f) const {
        if (!s) return;
        switch (s->kind) {
            case NK::ExprStmt: nrVisit(static_cast<const ExprStmt*>(s)->e.get(), f); return;
            case NK::ReturnStmt: nrVisit(static_cast<const ReturnStmt*>(s)->value.get(), f); return;
            case NK::IfStmt: {
                auto* i = static_cast<const IfStmt*>(s);
                for (auto& br : i->branches) { nrVisit(br.first.get(), f); if (br.second) nrVisit(br.second->stmts, f); }
                if (i->elseBlock) nrVisit(i->elseBlock->stmts, f);
                return;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<const WhileStmt*>(s);
                nrVisit(w->cond.get(), f);
                if (w->body) nrVisit(w->body->stmts, f);
                return;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<const LoopStmt*>(s);
                nrVisit(l->init.get(), f); nrVisit(l->cond.get(), f); nrVisit(l->incr.get(), f);
                if (l->body) nrVisit(l->body->stmts, f);
                return;
            }
            case NK::Block: nrVisit(static_cast<const Block*>(s)->stmts, f); return;
            default: return;
        }
    }
    void nrVisit(const std::vector<StmtPtr>& ss, const NrSee& f) const { for (auto& s : ss) nrVisit(s.get(), f); }
    // An Int or Num operand of a double operation, as rtNumOperand reads it
    static std::string nrDouble(const NrT& t) { return t.k == 'i' ? "((double)(" + t.c + "))" : t.c; }
    // A value in the form of a native of kind `k`, when that is native
    static std::string nrConvT(const NrT& t, char k) {
        if (t.k == k) return t.c;
        if (k == 'n' && t.k == 'i' && t.tagged) return "((double)(" + t.c + "))";
        if (k == 'i' && t.k == 'n' && t.tagged) return "__nToI(" + t.c + ")";
        if (k == 'i' && t.k == 'b') return "((int64_t)(" + t.c + "))";
        return "";
    }

    // An expression with a native form: its C++ over int64_t/double/bool. It has
    // one exactly where the boxed code computes a native value (a native read,
    // a literal, a nativeNumericStatic operation), compares numbers, or calls a
    // native routine; anything else answers k == 0, and the caller takes the
    // boxed form. While nrGuards_ is set it also has the guarded forms above.
    NrT nrExpr(Expr* e) {
        NrT r;
        if (!e) return r;
        switch (e->kind) {
            case NK::IntLit: {
                auto* l = static_cast<IntLit*>(e);
                if (!l->big.empty()) return r;
                r.c = l->v == LLONG_MIN ? "INT64_MIN" : "INT64_C(" + std::to_string(l->v) + ")";
                r.k = 'i';
                return r;
            }
            case NK::NumLit: {
                auto* l = static_cast<NumLit*>(e);
                if (l->isRat || l->imaginary) return r;
                r.c = "((double)(" + cDouble(l->v) + "))";
                r.k = 'n';
                return r;
            }
            case NK::VarExpr: {
                auto* v = static_cast<VarExpr*>(e);
                if (v->declare) return r;
                bool sh = false;
                if (const NrVar* nv = nrLookup(v->name, sh)) { r.c = nv->c; r.k = nv->k; r.tagged = true; return r; }
                if (sh) return r;
                if (char gk = nrGlobalKind(v)) {
                    r.c = std::string(gk == 'i' ? "__nGI(" : "__nGN(") + varRef(v->name) + ", " + cesc(v->name) + ")";
                    r.k = gk; r.tagged = true;
                }
                return r;
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                if (u->postfix || !u->operand) return r;
                if (u->op == "-") {
                    if (opDeclared("prefix:<->")) return r;
                    const NK ok = u->operand->kind;
                    if (ok == NK::IntLit || ok == NK::NumLit) {   // a negative literal
                        NrT a = nrExpr(u->operand.get());
                        if (a.k) { r.c = "(-(" + a.c + "))"; r.k = a.k; }
                        return r;
                    }
                    if (!nativeNumericStatic(u)) return r;
                    NrT a = nrExpr(u->operand.get());
                    if (a.k == 'i') { r.c = "((int64_t)(0ULL - (uint64_t)(" + a.c + ")))"; r.k = 'i'; r.tagged = true; }
                    else if (a.k == 'n') { r.c = "(-(" + a.c + "))"; r.k = 'n'; r.tagged = true; }
                    return r;
                }
                if (u->op == "!" || u->op == "not") {
                    if (opDeclared("prefix:<" + u->op + ">")) return r;
                    std::string c = nrCond(u->operand.get(), false);
                    if (!c.empty()) { r.c = "(!(" + c + "))"; r.k = 'b'; }
                    return r;
                }
                return r;
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(e);
                const std::string& o = b->op;
                if (opDeclared("infix:<" + b->written() + ">")) return r;
                if (o == "<" || o == "<=" || o == ">" || o == ">=" || o == "==" || o == "!=") {
                    NrT a = nrExpr(b->lhs.get());
                    if (a.k != 'i' && a.k != 'n') return r;
                    NrT c = nrExpr(b->rhs.get());
                    if (c.k != a.k) return r;
                    r.c = "((" + a.c + ") " + o + " (" + c.c + "))";
                    r.k = 'b';
                    return r;
                }
                if (o == "+" || o == "-" || o == "*" || o == "%" || o == "div") {
                    char k = 0;
                    if (!nativeNumericStatic(b, &k)) {
                        // a Num and a Num or an Int, not both natives (an element,
                        // a `/`, a call's result, an int with a num): the boxed
                        // operation is the double one (rtAdd's Num arm), its
                        // result a plain Num. Two Ints of that kind grow instead
                        // of wrapping: no native form.
                        if (o == "%" || o == "div") return r;
                        NrT a = nrExpr(b->lhs.get());
                        if (a.k != 'n' && a.k != 'i') return r;
                        NrT c = nrExpr(b->rhs.get());
                        if ((c.k != 'n' && c.k != 'i') || (a.k != 'n' && c.k != 'n')) return r;
                        r.c = "((" + nrDouble(a) + ") " + o + " (" + nrDouble(c) + "))"; r.k = 'n';
                        return r;
                    }
                    NrT a = nrExpr(b->lhs.get()), c = nrExpr(b->rhs.get());
                    if (a.k != k || c.k != k) return r;
                    if (k == 'n') { r.c = "((" + a.c + ") " + o + " (" + c.c + "))"; r.k = 'n'; r.tagged = true; return r; }
                    if (o == "%" || o == "div") {
                        const std::string f = o == "%" ? "__nMod" : "__nDiv";
                        if (nonZeroIntLit(b->rhs.get())) r.c = f + "(" + a.c + ", " + c.c + ")";
                        else if (!nrSixE_ && !nrGuards_) r.c = f + "Z(" + a.c + ", " + c.c + ")";   // (it may throw)
                        else return r;
                    }
                    else r.c = "((int64_t)((uint64_t)(" + a.c + ") " + o + " (uint64_t)(" + c.c + ")))";
                    r.k = 'i'; r.tagged = true;
                    return r;
                }
                // `/` is never a native operation: two Nums give a plain Num, and
                // a zero divisor a Failure, which only the boxed path holds. By
                // anything but a non-zero literal it is a guarded form.
                if (o == "/") {
                    const bool lit = nonZeroNumLit(b->rhs.get());
                    if (!lit && !nrGuards_) return r;
                    NrT a = nrExpr(b->lhs.get());
                    if (lit ? a.k != 'n' : a.k != 'n' && a.k != 'i') return r;
                    NrT c = nrExpr(b->rhs.get());
                    if (lit ? c.k != 'n' : (c.k != 'n' && c.k != 'i') || (a.k != 'n' && c.k != 'n')) return r;   // (two Ints: a Rat)
                    if (!lit) nrGuards_->push_back("((" + nrDouble(c) + ") != 0.0)");
                    r.c = "((" + nrDouble(a) + ") / (" + nrDouble(c) + "))";
                    r.k = 'n';
                    return r;
                }
                return r;
            }
            case NK::Index: {   // a guarded form only
                auto* ix = static_cast<Index*>(e);
                const char ak = nrGuards_ ? nrWordArray(ix) : 0;
                if (!ak) return r;
                NrT i = nrExpr(ix->index.get());
                if (i.k != 'i') return r;
                auto* bv = static_cast<VarExpr*>(ix->base.get());
                const std::string base = varRef(bv->name);
                if (const NrCache* ch = nrCacheFor(bv, base)) {   // the loop's facts
                    nrGuards_->push_back("((uint64_t)(" + i.c + ") < " + ch->c + ".n)");
                    r.c = std::string(ak == 'n' ? "__nCWN(" : "__nCWI(") + ch->c + ", " + i.c + ")";
                }
                else {
                    nrGuards_->push_back("__nPk(" + base + ", " + (ak == 'n' ? "true" : "false") + ", " + i.c + ")");
                    r.c = std::string(ak == 'n' ? "__nWN(" : "__nWI(") + base + ", " + i.c + ")";
                }
                r.k = ak;   // the plain Int or Num the element unpacks to
                return r;
            }
            case NK::Ternary: {
                auto* t = static_cast<Ternary*>(e);
                std::string c = nrCond(t->cond.get(), !nrGuards_);
                if (c.empty()) return r;
                NrT a = nrExpr(t->then.get()), x = nrExpr(t->els.get());
                if (!a.k || a.k != x.k || a.tagged != x.tagged) return r;
                r.c = "((" + c + ") ? (" + a.c + ") : (" + x.c + "))";
                r.k = a.k; r.tagged = a.tagged;
                return r;
            }
            case NK::Call: {
                auto* c = static_cast<Call*>(e);
                if (c->callee || c->dotAmp || c->name.empty()) return r;
                auto it = nrSubs_.find(c->name);
                if (it != nrSubs_.end()) {
                    std::string a;
                    if (nrGuards_ || !it->second.rk || !nrArgs(c, it->second, a)) return r;
                    r.c = nrAfter(nrName(c->name) + "(" + a + ")");
                    r.k = it->second.rk;   // a plain value: the call hands back no native tags
                    return r;
                }
                if ((c->name == "floor" || c->name == "ceiling") && c->args.size() == 1 && nrBuiltin(c->name)) {
                    NrT a = nrExpr(c->args[0].get());
                    // a native num stays one (rtNativeNumOp); an Int is its own floor
                    if (a.k == 'n' && a.tagged) {
                        r.c = std::string(c->name == "floor" ? "std::floor(" : "std::ceil(") + a.c + ")";
                        r.k = 'n'; r.tagged = true;
                        return r;
                    }
                    if (a.k == 'i') return a;
                }
                return r;
            }
            default:
                return r;
        }
    }
    // A condition as a C++ bool: natively where it has a native form, else (when
    // `boxedOk`) as the boxed `if` tests it (exBool)
    std::string nrCond(Expr* e, bool boxedOk) {
        if (!e) return "";
        if (boxedOk && nrWordish(e)) {
            std::string g;
            const std::string w = nrGuarded([&] { return nrCond(e, false); }, g);
            if (!w.empty()) {
                NrGuardOff off{this};
                const std::string plain = nrCond(e, true);
                return plain.empty() ? "" : "((" + g + ") ? (" + w + ") : (" + plain + "))";
            }
        }
        if (e->kind == NK::Binary) {
            auto* b = static_cast<Binary*>(e);
            const bool andOp = b->op == "&&" || b->op == "and", orOp = b->op == "||" || b->op == "or";
            if ((andOp || orOp) && !opDeclared("infix:<" + b->written() + ">")) {
                std::string l = nrCond(b->lhs.get(), boxedOk);
                std::string r = l.empty() ? "" : nrCond(b->rhs.get(), boxedOk);
                if (r.empty()) return "";
                return "((" + l + ")" + (andOp ? " && " : " || ") + "(" + r + "))";
            }
        }
        NrT t = nrExpr(e);
        if (t.k == 'b') return t.c;
        if (t.k == 'i') return "((" + t.c + ") != 0)";
        if (t.k == 'n') return "((" + t.c + ") != 0.0)";
        if (!boxedOk || !nrSafeNoDecl(e)) return "";
        return nrAfter(exBool(e));
    }
    // A value converted as a store into a native of kind `k` converts it
    // (rtNativeStoreK): directly when the native form allows it, through the
    // boxed store otherwise (which also refuses what a native cannot hold)
    std::string nrConv(Expr* value, char k, const std::string& type, const std::string& name) {
        std::string g;
        const std::string w = nrWordish(value) ? nrGuarded([&] { return nrConvT(nrExpr(value), k); }, g) : "";
        if (!w.empty()) {
            NrGuardOff off{this};
            const std::string plain = nrConv(value, k, type, name);
            return plain.empty() ? "" : "((" + g + ") ? (" + w + ") : (" + plain + "))";
        }
        NrT t = nrExpr(value);
        std::string c = nrConvT(t, k);
        if (!c.empty()) return c;
        std::string boxed;
        if (t.k) boxed = nrBox(t);
        else if (nrSafeNoDecl(value)) boxed = exArg(value);
        else return "";
        const std::string src = nativeNumericStatic(value) ? "true" : "false";
        const std::string st = "rtNativeStoreK(" + boxed + ", " + (k == 'i' ? "2" : "1") + ", " + cesc(type) + ", " +
                               cesc(name) + ", " + src + ")" + (k == 'i' ? ".i" : ".n");
        return t.k ? st : nrAfter(st);
    }
    // Declare a native local in the innermost scope; a second `my` of the name
    // in the same scope is the same C++ variable, assigned
    void nrDecl(const std::string& name, char k, const std::string& init, int ind) {
        auto& sc = nrScopes_.back();
        auto it = sc.find(name);
        if (it != sc.end() && it->second.k == k) { line(ind, it->second.c + " = " + init + ";"); return; }
        std::string c = "n" + mangleVar(name) + "_" + std::to_string(tmp++);
        line(ind, std::string(k == 'i' ? "int64_t " : "double ") + c + " = " + init + "; (void)" + c + ";");
        sc[name] = {k, c};
    }

    // Does this expression read (or name) a native local anywhere? Over-answers
    // yes for a node it does not know.
    bool nrMentions(const Expr* e) const {
        if (!e) return false;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: return false;
            case NK::VarExpr: return nrLocal(static_cast<const VarExpr*>(e)->name) != nullptr;
            case NK::Binary: { auto* b = static_cast<const Binary*>(e); return nrMentions(b->lhs.get()) || nrMentions(b->rhs.get()); }
            case NK::ChainExpr: for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (nrMentions(o.get())) return true; return false;
            case NK::Unary: return nrMentions(static_cast<const Unary*>(e)->operand.get());
            case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); return nrMentions(t->cond.get()) || nrMentions(t->then.get()) || nrMentions(t->els.get()); }
            case NK::Index: { auto* i = static_cast<const Index*>(e); return nrMentions(i->base.get()) || nrMentions(i->index.get()); }
            case NK::Call: { auto* c = static_cast<const Call*>(e); if (nrMentions(c->callee.get())) return true; for (auto& a : c->args) if (nrMentions(a.get())) return true; return false; }
            case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e); if (nrMentions(m->inv.get()) || nrMentions(m->methodExpr.get())) return true; for (auto& a : m->args) if (nrMentions(a.get())) return true; return false; }
            case NK::Pair: { auto* p = static_cast<const PairExpr*>(e); return nrMentions(p->keyExpr.get()) || nrMentions(p->value.get()); }
            case NK::ListExpr: for (auto& it : static_cast<const ListExpr*>(e)->items) if (nrMentions(it.get())) return true; return false;
            case NK::ArrayLit: for (auto& it : static_cast<const ArrayLit*>(e)->items) if (nrMentions(it.get())) return true; return false;
            case NK::HashLit: for (auto& it : static_cast<const HashLit*>(e)->items) if (nrMentions(it.get())) return true; return false;
            case NK::InterpStr: for (auto& it : static_cast<const InterpStr*>(e)->parts) if (nrMentions(it.get())) return true; return false;
            case NK::Assign: { auto* a = static_cast<const Assign*>(e); return nrMentions(a->target.get()) || nrMentions(a->value.get()); }
            case NK::Range: { auto* r = static_cast<const RangeExpr*>(e); return nrMentions(r->from.get()) || nrMentions(r->to.get()); }
            default: return true;
        }
    }
    // Is this assignment target, or the thing it subscripts, a native local?
    bool nrWritesNative(const Expr* t) const {
        if (!t) return false;
        if (t->kind == NK::VarExpr) return nrLocal(static_cast<const VarExpr*>(t)->name) != nullptr;
        if (t->kind == NK::Index) return nrWritesNative(static_cast<const Index*>(t)->base.get());
        if (t->kind == NK::ListExpr) { for (auto& it : static_cast<const ListExpr*>(t)->items) if (nrWritesNative(it.get())) return true; return false; }
        return nrMentions(t);
    }
    // A boxed expression a native routine may hand to the boxed emitter: it
    // writes no native local and takes none as a container, neither leaves the
    // routine nor a native loop, and reads nothing of the routine's frame. A
    // node it does not know refuses. The boxed locals it declares are recorded
    // (nrDeclared_), to hide natives and globals of the same name after it.
    bool nrSafe(const Expr* e) {
        if (!e) return true;
        switch (e->kind) {
            case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::BoolLit: return true;
            case NK::VarExpr: {
                auto* v = static_cast<const VarExpr*>(e);
                const std::string& n = v->name;
                if (n == "$_" || n == "$/" || n == "$!" || n == "@_" || n == "%_" || n.size() < 2) return false;
                if (ascii::isdigit((unsigned char)n[1]) || n[1] == '?' || n[1] == '=' || n[1] == '~') return false;
                if (v->declare) {
                    if (n[0] == '$' && isNativeScalarDecl(v->d().declType)) return false;   // (nrStmts declares those)
                    nrDeclared_.push_back(n);
                }
                return true;
            }
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                if ((b->op == "~~" || b->op == "!~~") && nrMentions(b->lhs.get())) return false;
                return nrSafe(b->lhs.get()) && nrSafe(b->rhs.get());
            }
            case NK::ChainExpr:
                for (auto& o : static_cast<const ChainExpr*>(e)->operands) if (!nrSafe(o.get())) return false;
                return true;
            case NK::Unary: {
                auto* u = static_cast<const Unary*>(e);
                static const std::set<std::string> pure = {"-", "+", "!", "not", "?", "so", "~", "+^", "?^", "^"};
                if (!pure.count(u->op)) return false;   // ++/--, `\`, temp, let, and the statement prefixes
                return nrSafe(u->operand.get());
            }
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                return nrSafe(t->cond.get()) && nrSafe(t->then.get()) && nrSafe(t->els.get());
            }
            case NK::Index: {
                auto* i = static_cast<const Index*>(e);
                return nrSafe(i->base.get()) && nrSafe(i->index.get());
            }
            case NK::Call: {
                auto* c = static_cast<const Call*>(e);
                static const std::set<std::string> ctl = {
                    "return", "return-rw", "fail", "take", "take-rw", "emit", "done", "leave", "succeed",
                    "proceed", "callsame", "callwith", "nextsame", "nextwith", "samewith", "nextcallee",
                    "lastcall", "next", "last", "redo", "goto", "EVAL", "EVALFILE", "callframe", "gather",
                    "start", "lazy", "eager", "temp", "let"};
                if (c->callee || c->name.empty() || ctl.count(c->name)) return false;
                if (rwSubs.count(c->name))
                    for (auto& a : c->args) if (nrMentions(a.get())) return false;
                for (auto& a : c->args) if (!nrSafe(a.get())) return false;
                return true;
            }
            case NK::MethodCall: {
                auto* m = static_cast<const MethodCall*>(e);
                if (!m->inv || nrMentions(m->inv.get())) return false;   // the topic's; or a native as an invocant
                if (m->methodExpr && !nrSafe(m->methodExpr.get())) return false;
                if (!nrSafe(m->inv.get())) return false;
                for (auto& a : m->args) if (!nrSafe(a.get())) return false;
                return true;
            }
            case NK::Pair: {
                auto* p = static_cast<const PairExpr*>(e);
                return nrSafe(p->keyExpr.get()) && nrSafe(p->value.get());
            }
            case NK::ListExpr:
                for (auto& it : static_cast<const ListExpr*>(e)->items) if (!nrSafe(it.get())) return false;
                return true;
            case NK::ArrayLit:
                for (auto& it : static_cast<const ArrayLit*>(e)->items) if (!nrSafe(it.get())) return false;
                return true;
            case NK::HashLit:
                for (auto& it : static_cast<const HashLit*>(e)->items) if (!nrSafe(it.get())) return false;
                return true;
            case NK::InterpStr:
                for (auto& it : static_cast<const InterpStr*>(e)->parts) if (!nrSafe(it.get())) return false;
                return true;
            case NK::Assign: {
                auto* a = static_cast<const Assign*>(e);
                if (a->op == ":=" || a->op == "::=" || nrWritesNative(a->target.get())) return false;
                return nrSafe(a->target.get()) && nrSafe(a->value.get());
            }
            case NK::Range: {
                auto* r = static_cast<const RangeExpr*>(e);
                return nrSafe(r->from.get()) && nrSafe(r->to.get());
            }
            default:
                return false;
        }
    }
    // …and one that declares nothing (a condition, a value, a loop header's
    // part): only a whole statement may declare, in the scope it is in
    bool nrSafeNoDecl(const Expr* e) {
        nrDeclared_.clear();
        const bool ok = nrSafe(e) && nrDeclared_.empty();
        nrDeclared_.clear();
        return ok;
    }
    // An expression statement handed to the boxed emitter, its boxed locals
    // then hiding natives of their names
    bool nrDelegate(Stmt* s, Expr* e, int ind) {
        nrDeclared_.clear();
        if (!nrSafe(e)) return false;
        std::vector<std::string> decl = std::move(nrDeclared_);
        if (nrMain_ && !decl.empty()) return false;   // (a refused top-level loop is emitted again, boxed)
        stmt(s, ind);
        nrRefreshLine(ind);
        for (auto& n : decl) nrScopes_.back()[n] = NrVar{};
        return true;
    }

    // An expression in statement position: a native declaration, store or step,
    // a native routine's call, or else the boxed statement. `s` is its
    // statement, or null for a loop header's part.
    bool nrEffect(Stmt* s, Expr* e, int ind) {
        if (!e) return true;
        if (e->kind == NK::VarExpr && static_cast<VarExpr*>(e)->declare &&
            static_cast<VarExpr*>(e)->name[0] == '$') {   // `my int $x;` (`my int @a` is the boxed code's)
            auto* v = static_cast<VarExpr*>(e);
            const std::string& dt = v->d().declType;
            if (dt == "int" || dt == "int64") { nrDecl(v->name, 'i', "0", ind); return true; }
            if (dt == "num" || dt == "num64") { nrDecl(v->name, 'n', "0.0", ind); return true; }
        }
        if (e->kind == NK::Assign) {
            auto* a = static_cast<Assign*>(e);
            if (a->target->kind == NK::VarExpr) {
                auto* v = static_cast<VarExpr*>(a->target.get());
                const std::string& op = a->op;
                if (v->declare) {
                    const std::string& dt = v->d().declType;
                    const char k = v->name[0] != '$' ? 0 : dt == "int" || dt == "int64" ? 'i' : dt == "num" || dt == "num64" ? 'n' : 0;
                    if (k) {
                        if (op != "=" || v->d().declDefault) return false;
                        std::string c = nrConv(a->value.get(), k, dt, v->name);
                        if (c.empty()) return false;
                        nrDecl(v->name, k, c, ind);
                        return true;
                    }
                }
                else if (const NrVar* nv = nrLocal(v->name)) {
                    const char k = nv->k;
                    if (op == "=") {
                        std::string c = nrConv(a->value.get(), k, k == 'i' ? "int" : "num", v->name);
                        if (c.empty()) return false;
                        line(ind, nv->c + " = " + c + ";");
                        return true;
                    }
                    if (op == "+=" || op == "-=" || op == "*=") {
                        const std::string bop = op.substr(0, 1);
                        if (opDeclared("infix:<" + bop + ">") || opDeclared("infix:<" + op + ">")) return false;
                        Expr* val = a->value.get();
                        // a num's guarded form; its boxed side the boxed operation
                        // (rtAdd and kin), stored as into the native
                        std::string g;
                        const std::string w = k == 'n' && nrWordish(val)
                            ? nrGuarded([&] { NrT t = nrExpr(val); return t.k == 'n' ? t.c : std::string(); }, g) : "";
                        if (!w.empty()) {
                            NrGuardOff off{this};
                            if (!nrSafeNoDecl(val)) return false;
                            const std::string fn = bop == "+" ? "rtAdd(" : bop == "-" ? "rtSub(" : "rtMul(";
                            line(ind, nv->c + " = (" + g + ") ? (" + nv->c + " " + bop + " (" + w + ")) : " +
                                      nrAfter("rtNativeStoreK(" + fn + nrBox(NrT{nv->c, 'n', true}) + ", " + exArg(val) +
                                              "), 1, \"num\", " + cesc(v->name) + ", false).n") + ";");
                            return true;
                        }
                        NrT r = nrExpr(val);
                        if (r.k != k) return false;
                        if (k == 'i') line(ind, nv->c + " = (int64_t)((uint64_t)" + nv->c + " " + bop + " (uint64_t)(" + r.c + "));");
                        else line(ind, nv->c + " = " + nv->c + " " + bop + " (" + r.c + ");");
                        return true;
                    }
                    return false;
                }
                else if (char gk = nrGlobalKind(v)) {
                    const std::string g = varRef(v->name);
                    if (op == "=") {
                        std::string gd;
                        const std::string w = nrWordish(a->value.get())
                            ? nrGuarded([&] { NrT t = nrExpr(a->value.get()); return t.k == gk ? t.c : std::string(); }, gd) : "";
                        NrT t;
                        if (w.empty()) t = nrExpr(a->value.get());
                        if (t.k == gk) {
                            line(ind, g + " = " + nrBox(NrT{t.c, gk, true}) + ";");
                            return true;
                        }
                        NrGuardOff off{this};
                        if (!nrSafeNoDecl(a->value.get())) return false;
                        const std::string src = nativeNumericStatic(a->value.get()) ? "true" : "false";
                        const std::string boxed = nrAfter("rtNativeStoreLike(" + g + ", " + exArg(a->value.get()) + ", " +
                                                          cesc(v->name) + ", " + src + ")");
                        if (!w.empty()) line(ind, g + " = (" + gd + ") ? " + nrBox(NrT{w, gk, true}) + " : " + boxed + ";");
                        else line(ind, g + " = " + boxed + ";");
                        return true;
                    }
                    if (op == "+=" || op == "-=" || op == "*=") {
                        const std::string bop = op.substr(0, 1);
                        if (opDeclared("infix:<" + bop + ">") || opDeclared("infix:<" + op + ">")) return false;
                        NrT r = nrExpr(a->value.get());
                        if (r.k != gk) return false;
                        const std::string cur = std::string(gk == 'i' ? "__nGI(" : "__nGN(") + g + ", " + cesc(v->name) + ")";
                        const std::string nv = gk == 'i' ? "(int64_t)((uint64_t)" + cur + " " + bop + " (uint64_t)(" + r.c + "))"
                                                         : cur + " " + bop + " (" + r.c + ")";
                        line(ind, g + " = " + nrBox(NrT{nv, gk, true}) + ";");
                        return true;
                    }
                    return false;
                }
            }
            // `@a[I] = V;` into an array declared native: the word written in
            // place behind the guarded form's tests and rtPackedStore's (no
            // worker running, not read-only), else the boxed statement
            if (a->op == "=" && a->target->kind == NK::Index && s) {
                auto* ix = static_cast<Index*>(a->target.get());
                if (const char ak = nrWordArray(ix)) {
                    std::string g;
                    const std::string set = nrGuarded([&]() -> std::string {
                        NrT i = nrExpr(ix->index.get());
                        if (i.k != 'i') return "";
                        NrT v = nrExpr(a->value.get());
                        if (v.k != ak) return "";
                        auto* bv = static_cast<VarExpr*>(ix->base.get());
                        const std::string base = varRef(bv->name);
                        // (the value's read of the same element takes the stricter test)
                        if (const NrCache* ch = nrCacheFor(bv, base)) {
                            const std::string rd = "((uint64_t)(" + i.c + ") < " + ch->c + ".n)";
                            const std::string wr = "((uint64_t)(" + i.c + ") < " + ch->c + ".n && " + ch->c + ".w)";
                            auto it = std::find(nrGuards_->begin(), nrGuards_->end(), rd);
                            if (it != nrGuards_->end()) *it = wr;
                            else nrGuards_->push_back(wr);
                            return std::string(ak == 'n' ? "__nCSetWN(" : "__nCSetWI(") + ch->c + ", " + i.c + ", " + v.c + ")";
                        }
                        const std::string args = base + ", " + (ak == 'n' ? "true" : "false") + ", " + i.c + ")";
                        auto rd = std::find(nrGuards_->begin(), nrGuards_->end(), "__nPk(" + args);
                        if (rd != nrGuards_->end()) *rd = "__nPkW(" + args;
                        else nrGuards_->push_back("__nPkW(" + args);
                        return std::string(ak == 'n' ? "__nSetWN(" : "__nSetWI(") + base + ", " + i.c + ", " + v.c + ")";
                    }, g);
                    if (!set.empty()) {
                        line(ind, "if (" + g + ") " + set + ";");
                        line(ind, "else {");
                        NrGuardOff off{this};
                        if (!nrDelegate(s, e, ind + 1)) return false;
                        line(ind, "}");
                        return true;
                    }
                }
            }
        }
        if (e->kind == NK::Unary) {
            auto* u = static_cast<Unary*>(e);
            if ((u->op == "++" || u->op == "--") && u->operand && u->operand->kind == NK::VarExpr) {
                auto* v = static_cast<VarExpr*>(u->operand.get());
                const char* d = u->op == "++" ? " + " : " - ";
                if (const NrVar* nv = nrLocal(v->name)) {
                    if (nv->k == 'i') line(ind, nv->c + " = (int64_t)((uint64_t)" + nv->c + d + "1ULL);");
                    else line(ind, nv->c + " = " + nv->c + d + "1.0;");
                    return true;
                }
                if (char gk = nrGlobalKind(v)) {
                    const std::string g = varRef(v->name);
                    const std::string cur = std::string(gk == 'i' ? "__nGI(" : "__nGN(") + g + ", " + cesc(v->name) + ")";
                    const std::string nv = gk == 'i' ? "(int64_t)((uint64_t)" + cur + d + "1ULL)" : cur + d + "1.0";
                    line(ind, g + " = " + nrBox(NrT{nv, gk, true}) + ";");
                    return true;
                }
            }
        }
        if (e->kind == NK::Call) {
            auto* c = static_cast<Call*>(e);
            auto it = c->callee || c->dotAmp ? nrSubs_.end() : nrSubs_.find(c->name);
            std::string a;
            if (it != nrSubs_.end() && nrArgs(c, it->second, a)) {
                line(ind, nrName(c->name) + "(" + a + ");");
                nrRefreshLine(ind);
                return true;
            }
        }
        if (!s) {   // a loop header's part: a boxed expression, evaluated
            if (!nrSafeNoDecl(e)) return false;
            line(ind, "(void)(" + exArg(e) + ");");
            nrRefreshLine(ind);
            return true;
        }
        return nrDelegate(s, e, ind);
    }
    // A routine's statements. `tail`: the last one produces its native result.
    bool nrStmts(const std::vector<StmtPtr>& ss, int ind, bool tail) {
        if (tail && ss.empty()) return false;
        for (size_t i = 0; i < ss.size(); i++)
            if (!nrStmt(ss[i].get(), ind, tail && i + 1 == ss.size())) return false;
        return true;
    }
    // …one of them (`last`: the one that produces the native result)
    bool nrStmt(Stmt* s, int ind, bool last) {
        if (!s || !s->label.empty()) return false;
        switch (s->kind) {
            case NK::ExprStmt: {
                Expr* e = static_cast<ExprStmt*>(s)->e.get();
                if (last) {
                    NrT t = nrExpr(e);
                    if (t.k != nrRk_) return false;
                    line(ind, "return " + t.c + ";");
                    break;
                }
                if (!nrEffect(s, e, ind)) return false;
                break;
            }
            case NK::ReturnStmt: {
                auto* r = static_cast<ReturnStmt*>(s);
                if (r->isRw || nrMain_) return false;   // (outside a routine it is the boxed code's error)
                if (!r->value) {
                    if (nrRk_) return false;   // a bare `return` answers Nil, which a native result cannot be
                    line(ind, "return;");
                    break;
                }
                NrT t = nrExpr(r->value.get());
                if (nrRk_) {
                    if (t.k != nrRk_) return false;
                    line(ind, "return " + t.c + ";");
                    break;
                }
                if (t.k) line(ind, "(void)(" + t.c + ");");
                else {
                    if (!nrSafeNoDecl(r->value.get())) return false;
                    line(ind, "(void)(" + exArg(r->value.get()) + ");");
                }
                line(ind, "return;");
                break;
            }
            case NK::IfStmt: {
                auto* f = static_cast<IfStmt*>(s);
                if (!f->thenVar.empty() || !f->elseVar.empty() || !f->elseParams.empty() ||
                    f->branches.empty() || (last && !f->elseBlock) || (f->isUnless && f->branches.size() > 1))
                    return false;
                for (auto& bv : f->branchVars) if (!bv.empty()) return false;
                for (auto& bp : f->branchParams) if (!bp.empty()) return false;
                for (size_t bi = 0; bi < f->branches.size(); bi++) {
                    auto& br = f->branches[bi];
                    if (!br.second || !br.second->label.empty()) return false;
                    // a statement-modifier `if`'s statement declares in the scope
                    // around it, which the braces here would not: none may
                    if (f->modifier)
                        for (auto& st : br.second->stmts)
                            if (st->kind == NK::ExprStmt) {
                                Expr* x = static_cast<ExprStmt*>(st.get())->e.get();
                                nrDeclared_.clear();
                                nrSafe(x);
                                const bool decl = !nrDeclared_.empty() || nrDeclaresNative(x);
                                nrDeclared_.clear();
                                if (decl) return false;
                            }
                    std::string c = nrCond(br.first.get(), true);
                    if (c.empty()) return false;
                    if (f->isUnless) c = "!(" + c + ")";
                    line(ind, std::string(bi ? "else if (" : "if (") + c + ") {");
                    nrScopes_.emplace_back();
                    const bool ok = nrStmts(br.second->stmts, ind + 1, last);
                    nrScopes_.pop_back();
                    if (!ok) return false;
                    line(ind, "}");
                }
                if (f->elseBlock) {
                    if (!f->elseBlock->label.empty()) return false;
                    line(ind, "else {");
                    nrScopes_.emplace_back();
                    const bool ok = nrStmts(f->elseBlock->stmts, ind + 1, last);
                    nrScopes_.pop_back();
                    if (!ok) return false;
                    line(ind, "}");
                }
                break;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(s);
                // (a statement-modifier `while` has no block of its own: refused)
                if (last || !w->var.empty() || !w->params.empty() || w->asExpr || w->modifier || !w->body) return false;
                if (!nrLoop(w->cond.get(), w->isUntil, w->body.get(), nullptr, ind)) return false;
                break;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<LoopStmt*>(s);
                if (last || l->asExpr || !l->body) return false;
                if (l->init && !nrEffect(nullptr, l->init.get(), ind)) return false;   // (its `my` is the enclosing scope's)
                if (!nrLoop(l->cond.get(), false, l->body.get(), l->incr.get(), ind)) return false;
                break;
            }
            case NK::Block: {
                auto* b = static_cast<Block*>(s);
                if (b->isCatch || !b->phaser.empty()) return false;
                line(ind, "{");
                nrScopes_.emplace_back();
                const bool ok = nrStmts(b->stmts, ind + 1, last);
                nrScopes_.pop_back();
                if (!ok) return false;
                line(ind, "}");
                break;
            }
            case NK::LastStmt:
                if (last || !static_cast<LastStmt*>(s)->target.empty() || nrLoopNext_.empty()) return false;
                line(ind, "break;");
                break;
            case NK::NextStmt:
                if (last || !static_cast<NextStmt*>(s)->target.empty() || nrLoopNext_.empty()) return false;
                line(ind, "goto " + nrLoopNext_.back() + ";");
                break;
            default:
                return false;
        }
        return true;
    }
    static bool nrDeclaresNative(const Expr* e) {
        if (!e) return false;
        const Expr* t = e->kind == NK::Assign ? static_cast<const Assign*>(e)->target.get() : e;
        return t && t->kind == NK::VarExpr && static_cast<const VarExpr*>(t)->declare &&
               isNativeScalarDecl(static_cast<const VarExpr*>(t)->d().declType);
    }
    // A native loop: the condition (none: true; `until`: negated) tested before
    // each turn, `next` jumping to just before the step; its arrays' facts
    // checked on entry
    bool nrLoop(Expr* condE, bool until, Block* body, Expr* incr, int ind) {
        if (!body->label.empty()) return false;
        std::vector<const VarExpr*> bases;   // the arrays its word forms name
        std::set<std::string> decl;          // …and the names it declares
        const NrSee see = [&](const Expr* x) {
            if (x->kind == NK::VarExpr && static_cast<const VarExpr*>(x)->declare) decl.insert(static_cast<const VarExpr*>(x)->name);
            else if (x->kind == NK::Index && nrWordArray(static_cast<const Index*>(x)))
                bases.push_back(static_cast<const VarExpr*>(static_cast<const Index*>(x)->base.get()));
        };
        nrVisit(condE, see);
        nrVisit(incr, see);
        nrVisit(body->stmts, see);
        std::vector<NrCache> mine;
        for (const VarExpr* v : bases) {
            bool sh = false;
            if (decl.count(v->name) || !topVars_.count(v->name) || nrLookup(v->name, sh) || sh) continue;
            const std::string base = varRef(v->name);
            if (nrCacheFor(v, base)) continue;   // an enclosing loop's
            bool dup = false;
            for (auto& c : mine) dup = dup || c.base == base;
            if (dup) continue;
            NrCache c{base, nativeArrays_.at(v->name), gensym("__nc")};
            line(ind, "__nC " + c.c + "; __nCache(" + base + ", " + (c.k == 'n' ? "true" : "false") + ", " + c.c + ");");
            mine.push_back(std::move(c));
        }
        const bool cached = !mine.empty();
        if (cached) nrCaches_.push_back(std::move(mine));
        struct PopCache { Codegen* g; bool on; ~PopCache() { if (on) g->nrCaches_.pop_back(); } } __pc{this, cached};
        std::string cond = condE ? nrCond(condE, true) : std::string("true");
        if (cond.empty()) return false;
        if (until) cond = "!(" + cond + ")";
        const std::string nx = gensym("__nnext");
        line(ind, "for (;;) {");
        line(ind + 1, "if (!(" + cond + ")) break;");
        line(ind + 1, "{");
        nrScopes_.emplace_back();
        nrLoopNext_.push_back(nx);
        const bool ok = nrStmts(body->stmts, ind + 2, false);
        nrLoopNext_.pop_back();
        nrScopes_.pop_back();
        if (!ok) return false;
        line(ind + 1, "}");
        line(ind + 1, nx + ": ;");
        if (incr) {
            if (incr->kind == NK::ListExpr) {
                for (auto& it : static_cast<ListExpr*>(incr)->items) if (!nrEffect(nullptr, it.get(), ind + 1)) return false;
            }
            else if (!nrEffect(nullptr, incr, ind + 1)) return false;
        }
        line(ind, "}");
        return true;
    }
    // Is a routine's value Nil on every way out: each `return` bare, and its
    // last statement a bare `return`, a call of such a routine, a loop (one
    // not collecting its values answers Nil), or an if/else of those?
    bool nrNilTail(const std::vector<StmtPtr>& ss) const {
        if (ss.empty()) return false;
        const Stmt* s = ss.back().get();
        if (s->kind == NK::ReturnStmt) return !static_cast<const ReturnStmt*>(s)->value;
        if (s->kind == NK::WhileStmt) return !static_cast<const WhileStmt*>(s)->asExpr;
        if (s->kind == NK::LoopStmt) return !static_cast<const LoopStmt*>(s)->asExpr;
        if (s->kind == NK::ExprStmt) {
            const Expr* e = static_cast<const ExprStmt*>(s)->e.get();
            if (!e || e->kind != NK::Call) return false;
            auto it = nrSubs_.find(static_cast<const Call*>(e)->name);
            return it != nrSubs_.end() && !it->second.rk && it->second.nilValued;
        }
        if (s->kind == NK::IfStmt) {
            auto* f = static_cast<const IfStmt*>(s);
            if (!f->elseBlock) return false;
            for (auto& br : f->branches) if (!br.second || !nrNilTail(br.second->stmts)) return false;
            return nrNilTail(f->elseBlock->stmts);
        }
        return false;
    }
    bool nrAllReturnsBare(const std::vector<StmtPtr>& ss) const {
        for (auto& sp : ss) {
            const Stmt* s = sp.get();
            if (!s) continue;
            if (s->kind == NK::ReturnStmt && static_cast<const ReturnStmt*>(s)->value) return false;
            if (s->kind == NK::IfStmt) {
                auto* f = static_cast<const IfStmt*>(s);
                for (auto& br : f->branches) if (br.second && !nrAllReturnsBare(br.second->stmts)) return false;
                if (f->elseBlock && !nrAllReturnsBare(f->elseBlock->stmts)) return false;
            }
            if (s->kind == NK::WhileStmt && static_cast<const WhileStmt*>(s)->body && !nrAllReturnsBare(static_cast<const WhileStmt*>(s)->body->stmts)) return false;
            if (s->kind == NK::LoopStmt && static_cast<const LoopStmt*>(s)->body && !nrAllReturnsBare(static_cast<const LoopStmt*>(s)->body->stmts)) return false;
            if (s->kind == NK::Block && !nrAllReturnsBare(static_cast<const Block*>(s)->stmts)) return false;
        }
        return true;
    }
    // One routine's native function, into nrBodies_; false if any part of it
    // has no form here (the routine then keeps its boxed body alone)
    bool nrEmit(SubDecl* d) {
        NrSub& s = nrSubs_[d->name];
        const auto& ps = sigOf(d);
        BodyScope __bs{this, /*closure=*/false};
        lexDirect_.clear();
        struct CurParams { Codegen* g; const std::vector<Param>* saved; ~CurParams() { g->curParams_ = saved; } }
            __cp{this, std::exchange(curParams_, &ps)};
        std::set<std::string> params;
        for (auto& p : ps) insertName(params, p.name);
        analyzeCells(d->body, params);
        if (!cellVars_.empty()) return false;   // a local a closure shares: none here
        markParams(ps);
        std::string sig = std::string(s.rk == 'i' ? "int64_t " : s.rk == 'n' ? "double " : "void ") + nrName(d->name) + "(";
        nrScopes_.assign(1, {});
        nrLoopNext_.clear();
        for (size_t i = 0; i < ps.size(); i++) {
            const std::string c = "n" + mangleVar(ps[i].name);
            nrScopes_.back()[ps[i].name] = {s.pk[i], c};
            sig += (i ? ", " : "") + std::string(s.pk[i] == 'i' ? "int64_t " : "double ") + c;
        }
        sig += std::string(ps.empty() ? "" : ", ") + "std::uintptr_t __fl)";
        nrMode_ = true; nrRk_ = s.rk;
        bool ok = false;
        FrameScope __fs{this};
        std::string text, topic;
        try {
            text = capture([&]() {
                topic = routineTopic(nullptr, 1);
                topics.push_back(topic);
                struct Pop { Codegen* g; ~Pop() { g->topics.pop_back(); } } __pt{this};
                ok = nrStmts(d->body, 1, s.rk != 0);
                if (ok && s.rk) line(1, std::string("return ") + (s.rk == 'i' ? "0" : "0.0") + ";");
            });
        } catch (const CodegenError&) { ok = false; }
        nrMode_ = false; nrScopes_.clear(); nrLoopNext_.clear();
        if (!ok || __fs.used()) return false;
        // the routine's own `$_`, a Value made and destroyed on every call: only
        // when something in the body reads it
        const std::string decl = "    Value " + topic + " = ";
        const size_t eol = text.find('\n');
        if (eol != std::string::npos && text.compare(0, decl.size(), decl) == 0 && text.find(topic, eol) == std::string::npos)
            text.erase(0, eol + 1);
        s.sig = sig;
        nrBodies_[d->name] = "static " + sig + " {\n    rtStackGuard(RT_HERE(), __fl);\n" + text + "}\n";
        return true;
    }
    // A loop of the mainline, as a native routine's loop is emitted, when it
    // reads or writes an element of a native array or calls a native routine
    // (a lane takes neither; other loops keep their emission). Its header's
    // `my` is a native local for the loop's extent, and the boxed variable,
    // declared as the boxed loop declares it, takes its value after the loop.
    // A statement in it that runs boxed may declare nothing: a refused loop
    // is emitted again, boxed, and the first attempt's declarations would
    // stand in the way. Not done where something could read the header's
    // variable while the loop runs, or after an exception leaves it: a CATCH,
    // LEAVE or END at the top level (emitSeq).
    bool nrMainline(Stmt* s, int ind) {
        if (!nrOn_ || moduleMode_ || nrMode_ || inClosure() || !s->label.empty()) return false;
        if (s->kind != NK::LoopStmt && s->kind != NK::WhileStmt) return false;
        bool worth = false;
        nrVisit(s, [&](const Expr* x) {
            if (x->kind == NK::Index && nrWordArray(static_cast<const Index*>(x))) worth = true;
            else if (x->kind == NK::Call && !static_cast<const Call*>(x)->callee &&
                     nrBodies_.count(static_cast<const Call*>(x)->name))
                worth = true;
        });
        if (!worth) return false;
        nrMode_ = true; nrMain_ = true; nrRk_ = 0;
        nrScopes_.assign(1, {});
        nrLoopNext_.clear();
        bool ok = false;
        std::string text;
        std::map<std::string, NrVar> top;
        {
            FrameScope __fs{this};
            try {
                text = capture([&]() { ok = nrStmt(s, ind + 1, false); });
            } catch (const CodegenError&) { ok = false; }
            ok = ok && !__fs.used();
            if (ok) top = nrScopes_.front();
        }
        nrMode_ = false; nrMain_ = false; nrScopes_.clear(); nrLoopNext_.clear();
        if (!ok) return false;
        if (s->kind == NK::LoopStmt) {   // (as stmtNative declares them for the boxed loop)
            auto* l = static_cast<LoopStmt*>(s);
            if (l->init) hoistExprDecls(l->init.get(), ind, /*includeRoot=*/true);
            if (l->cond) hoistExprDecls(l->cond.get(), ind, /*includeRoot=*/true);
            if (l->incr) hoistExprDecls(l->incr.get(), ind, /*includeRoot=*/true);
        }
        else hoistExprDecls(static_cast<WhileStmt*>(s)->cond.get(), ind);
        line(ind, "{");
        out << text;
        for (auto& kv : top)
            if (kv.second.k) line(ind + 1, varRef(kv.first) + " = " + nrBox(NrT{kv.second.c, kv.second.k, true}) + ";");
        line(ind, "}");
        return true;
    }
    // Decide the native routines (a fixpoint: one that falls out changes the
    // calls of every other) and render them into nrBodies_
    void planNative(const std::vector<SubDecl*>& subs, const std::string& srcText) {
        if (moduleMode_) return;
        if (const char* nk = std::getenv("RAKUPP_NO_KERNELS")) if (*nk && *nk != '0') return;
        // a wrapper must see every call, and these name a routine's lexicals at run time
        for (const char* w : {".wrap", "EVAL", "::(", "CALLER::", "CALLERS::", "OUTER::", "MY::", "LEXICAL::", "callframe"})
            if (srcText.find(w) != std::string::npos) return;
        nrSixE_ = srcText.find("v6.e") != std::string::npos;
        nrOn_ = true;
        std::map<std::string, SubDecl*> cand;
        for (SubDecl* d : subs) {
            if (d->isMulti || d->isProto || d->isMethod || d->isNative || d->retRw || d->retLiteralPresent ||
                d->deprecated || d->testAssertion || !d->traits.empty() || !d->altParams.empty() || d->nameExpr ||
                d->body.empty() || d->immediateCall || multiNames.count(d->name) || rwSubs.count(d->name) ||
                moduleExports_.count(d->name) || d->name.find(':') != std::string::npos || d->name == "MAIN" ||
                d->name.empty())
                continue;
            const std::string& rt = d->retType;
            const char rk = rt.empty() ? 0 : rt == "int" || rt == "int64" ? 'i' : rt == "num" || rt == "num64" ? 'n' : '?';
            if (rk == '?') continue;
            NrSub s;
            s.rk = rk;
            bool ok = true;
            for (const Param& p : sigOf(d)) {
                const char k = nrParamKind(p);
                if (!k) { ok = false; break; }
                s.pk.push_back(k);
            }
            if (!ok) continue;
            s.nilValued = !rk;
            cand[d->name] = d;
            nrSubs_[d->name] = s;
        }
        for (bool changed = true; changed;) {
            changed = false;
            nrBodies_.clear();
            for (auto it = cand.begin(); it != cand.end();) {
                if (nrEmit(it->second)) { ++it; continue; }
                nrSubs_.erase(it->first);
                it = cand.erase(it);
                changed = true;
            }
            for (auto& c : cand) {
                NrSub& s = nrSubs_[c.first];
                if (s.rk || !s.nilValued) continue;
                if (!nrAllReturnsBare(c.second->body) || !nrNilTail(c.second->body)) { s.nilValued = false; changed = true; }
            }
        }
        // keep what runs: the routines whose Value function calls the native
        // function, and the native functions those call
        std::set<std::string> keep;
        std::vector<std::string> work;
        for (auto& kv : nrSubs_)
            if (kv.second.rk || kv.second.nilValued) { keep.insert(kv.first); work.push_back(kv.first); }
        while (!work.empty()) {
            const std::string body = nrBodies_[work.back()];
            work.pop_back();
            for (auto& kv : nrSubs_)
                if (!keep.count(kv.first) && body.find(nrName(kv.first) + "(") != std::string::npos) {
                    keep.insert(kv.first);
                    work.push_back(kv.first);
                }
        }
        for (auto it = nrSubs_.begin(); it != nrSubs_.end();) {
            if (keep.count(it->first)) { ++it; continue; }
            nrBodies_.erase(it->first);
            it = nrSubs_.erase(it);
        }
    }
    // The text before the routines: helpers and forward declarations
    std::string nrPreamble() const {
        if (nrBodies_.empty() && !(nrOn_ && !nativeArrays_.empty())) return "";   // (a top-level loop may use it too)
        std::string t =
            "// native routines (see Codegen::planNative): plain C++ functions over\n"
            "// int64_t and double, beside the routines' Value functions\n"
            "static inline int64_t __nToI(double d) {   // as Value::toInt has a Num\n"
            "    if (d != d) return 0;\n"
            "    if (d >= 9223372036854775807.0) return INT64_MAX;\n"
            "    if (d <= -9223372036854775808.0) return INT64_MIN;\n"
            "    return (int64_t)d;\n"
            "}\n"
            "static inline int64_t __nMod(int64_t a, int64_t b) { if (b == -1) return 0; int64_t m = a % b; if (m && ((m < 0) != (b < 0))) m += b; return m; }\n"
            "static inline int64_t __nDiv(int64_t a, int64_t b) {\n"
            "    if (b == -1) return (int64_t)(0ULL - (uint64_t)a);\n"
            "    int64_t q = a / b; if ((a % b != 0) && ((a < 0) != (b < 0))) q--; return q;\n"
            "}\n"
            "// a zero divisor: the boxed operation's answer, as a store into an `int` takes it\n"
            "static int64_t __nZero(const char* op, int64_t a) {\n"
            "    return rtNativeStoreK(rtNativeArith(op, rtNativeIntOf((unsigned long long)a), rtNativeIntOf(0)), 2, \"int\", \"\", true).i;\n"
            "}\n"
            "static inline int64_t __nModZ(int64_t a, int64_t b) { return b ? __nMod(a, b) : __nZero(\"%\", a); }\n"
            "static inline int64_t __nDivZ(int64_t a, int64_t b) { return b ? __nDiv(a, b) : __nZero(\"div\", a); }\n"
            "// a file-scope native's value: the test inline, the conversion out of line\n"
            "[[gnu::noinline]] static int64_t __nGIs(const Value& v, const char* n) { return rtNativeStoreK(v, 2, \"int\", n, false).i; }\n"
            "[[gnu::noinline]] static double __nGNs(const Value& v, const char* n) { return rtNativeStoreK(v, 1, \"num\", n, false).n; }\n"
            "[[gnu::always_inline]] static inline int64_t __nGI(const Value& v, const char* n) {\n"
            "    return v.t == VT::Int && !v.big() ? v.i : __nGIs(v, n);\n"
            "}\n"
            "[[gnu::always_inline]] static inline double __nGN(const Value& v, const char* n) {\n"
            "    return v.t == VT::Num ? v.n : __nGNs(v, n);\n"
            "}\n"
            "static inline int64_t __nArgI(const Value& v) { return v.t == VT::Int && !v.big() ? v.i : v.toInt(); }\n"
            "static inline double __nArgN(const Value& v) { return v.t == VT::Num ? v.n : v.toNum(); }\n"
            "// an element of a packed native array as its word: read under rtIndexGetP's\n"
            "// tests, written under rtPackedStore's too\n"
            "[[gnu::always_inline]] static inline bool __nPk(const Value& a, bool isNum, int64_t i) {\n"
            "    if (a.pk_ != PK::Packed || a.t != VT::Array || !a.packedLive() || !a.hashKind.empty() || a.elemDefault()) return false;\n"
            "    const PackedArr* p = a.packed();\n"
            "    return p->isNum == isNum && i >= 0 && i < (int64_t)p->w.size();\n"
            "}\n"
            "[[gnu::always_inline]] static inline bool __nPkW(const Value& a, bool isNum, int64_t i) {\n"
            "    return __nPk(a, isNum, i) && !a.readonly &&\n"
            "           !(RT.parallelMode_ && RT.liveWorkers_.load(std::memory_order_acquire) > 0);\n"
            "}\n"
            "static inline int64_t __nWI(const Value& a, int64_t i) { return a.packed()->w[(size_t)i]; }\n"
            "static inline double __nWN(const Value& a, int64_t i) { double d; std::memcpy(&d, &a.packed()->w[(size_t)i], 8); return d; }\n"
            "static inline void __nSetWI(const Value& a, int64_t i, int64_t x) { a.packed()->w[(size_t)i] = x; }\n"
            "static inline void __nSetWN(const Value& a, int64_t i, double x) { std::memcpy(&a.packed()->w[(size_t)i], &x, 8); }\n"
            "// …and a native loop's facts of one array (Codegen::nrLoop): the words' address\n"
            "// and length while those tests hold and no worker runs, else a length of 0;\n"
            "// `w` while a store may write them\n"
            "struct __nC { int64_t* d = nullptr; uint64_t n = 0; bool w = false; };\n"
            "[[gnu::always_inline]] static inline void __nCache(const Value& a, bool isNum, __nC& c) {\n"
            "    if (a.pk_ == PK::Packed && a.t == VT::Array && a.packedLive() && a.hashKind.empty() && !a.elemDefault() &&\n"
            "        a.packed()->isNum == isNum && !(RT.parallelMode_ && RT.liveWorkers_.load(std::memory_order_acquire) > 0)) {\n"
            "        PackedArr* p = a.packed();\n"
            "        c.d = p->w.data(); c.n = p->w.size(); c.w = !a.readonly;\n"
            "    }\n"
            "    else { c.d = nullptr; c.n = 0; c.w = false; }\n"
            "}\n"
            "static inline int64_t __nCWI(const __nC& c, int64_t i) { return c.d[i]; }\n"
            "static inline double __nCWN(const __nC& c, int64_t i) { double d; std::memcpy(&d, &c.d[i], 8); return d; }\n"
            "static inline void __nCSetWI(const __nC& c, int64_t i, int64_t x) { c.d[i] = x; }\n"
            "static inline void __nCSetWN(const __nC& c, int64_t i, double x) { std::memcpy(&c.d[i], &x, 8); }\n";
        t += "static struct { operator std::uintptr_t() const { return rtStackFloor(RT_HERE()); } } __fl;\n";
        for (auto& kv : nrSubs_) t += "static " + kv.second.sig + ";\n";
        return t + "\n";
    }
    // The body of a native routine's Value function, after its parameters are
    // bound: the native function's call, or "" to keep the boxed body
    std::string nrWrapper(const std::string& name, const std::vector<Param>& ps) const {
        auto it = nrSubs_.find(name);
        if (it == nrSubs_.end() || !nrBodies_.count(name)) return "";
        const NrSub& s = it->second;
        if (!s.rk && !s.nilValued) return "";
        std::string call = nrName(name) + "(";
        for (size_t i = 0; i < ps.size(); i++)
            call += (i ? ", " : "") + std::string(s.pk[i] == 'i' ? "__nArgI(" : "__nArgN(") + mangleVar(ps[i].name) + ")";
        call += std::string(ps.empty() ? "" : ", ") + "__fl)";
        if (s.rk == 'i') return "        return Value::integer((long long)" + call + ");\n";
        if (s.rk == 'n') return "        return Value::number(" + call + ");\n";
        return "        " + call + ";\n        return Value::nil();\n";
    }
    // The first lines of a kernel sub's Value function: the twin, when every
    // argument is a plain Int (`args`: the C++ expressions for them, or empty
    // for a ValueList `__a`). A twin that keeps bailing stops being tried.
    std::string kernelEntry(const std::string& name, const std::vector<std::string>& args, bool boxed = true) {
        auto it = kernelSubs_.find(name);
        if (it == kernelSubs_.end()) return "";
        const int ar = it->second;
        std::vector<std::string> a = args;
        std::string guard;
        if (a.empty() && ar > 0) {
            guard = "__a.size() == " + std::to_string(ar);
            for (int i = 0; i < ar; i++) a.push_back("__a[" + std::to_string(i) + "]");
        }
        // (none at all: the direct overload of a sub of no parameters, which
        // has no `__a` — its guard named one, and the C++ did not compile)
        else if (a.empty()) guard = boxed ? "__a.empty()" : "true";
        const std::vector<Param>* ps = nullptr;
        if (auto sd = subDecls_.find(name); sd != subDecls_.end()) ps = &sigOf(sd->second);
        for (size_t i = 0; i < a.size(); i++) {
            const bool nat = ps && i < ps->size() && kernelNativeInt((*ps)[i].type);
            guard += (guard.empty() ? "" : " && ") + std::string(nat ? "__kIntN(" : "__kInt(") + a[i] + ")";
        }
        std::string call = kName(name) + "(";
        for (auto& x : a) call += x + ".i, ";
        call += "__kr)";
        return "    { static std::atomic<int> __kb{0};\n"
               "      if (__kb.load(std::memory_order_relaxed) < 8 && " + guard + ") {\n"
               "        __KR __kr; int64_t __kv = " + call + ";\n"
               "        if (!__kr.bail) return Value::integer(__kv);\n"
               "        __kb.fetch_add(1, std::memory_order_relaxed);\n"
               "      } }\n";
    }

    // ---- -O fast-call eligibility ----
    // A sub qualifies for direct `Value` parameters when every param is a plain
    // positional (no named/slurpy/default/destructuring). A `where` or `:D`/`:U`
    // keeps the boxed path, whose bindParams refuses it as the plain build does
    // (the direct body checked neither). A plain `@x` / `%h` qualifies too: the
    // direct body binds and checks it as bindParams does (rtSigilArg); through
    // a ValueList it cost ~12 ns a call more than `$x`. A literal, or an unnamed typed one (`sub f(a)` may name an enum member), is bindParams's too.
    static bool simpleSig(const std::vector<Param>& ps) {
        for (const Param& p : ps)
            if (p.named || p.slurpy || p.invocant || p.defaultVal || p.subSig || p.isRw || p.litVal || (p.name.size() < 2 && !p.type.empty()) || (p.name.size() > 1 && p.name[1] == '*') ||
                (p.sigil != '$' && p.sigil != '@' && p.sigil != '%') || p.whereExpr || p.defConstraint)
                return false;
        return true;
    }
    // A call site can take the fast path only when it passes plain positional args
    // (no `:name(…)` pairs, no `|@slurp`).
    static bool simpleArgs(const std::vector<ExprPtr>& args) {
        for (const ExprPtr& a : args) {
            if (a->kind == NK::Pair || (&a != &args.back() && assignOperand(a.get()))) return false;   // (an assignment is read again: rereadItems)
            if (a->kind == NK::Unary && static_cast<Unary*>(a.get())->op == "|") return false;
        }
        return true;
    }
    // A NATIVE operation (rtNativeArith), through its operator's own helper
    // where it has one
    static std::string nativeArithCall(const std::string& op, const std::string& L, const std::string& R) {
        const char* f = op == "+" ? "rtNativeAdd" : op == "-" ? "rtNativeSub" : op == "*" ? "rtNativeMul"
                      : op == "/" ? "rtNativeDiv" : op == "%" ? "rtNativeMod" : op == "div" ? "rtNativeIntDiv" : nullptr;
        if (f) return std::string(f) + "(" + L + ", " + R + ")";
        return "rtNativeArith(" + cesc(op) + ", " + L + ", " + R + ")";
    }
    // -O: the inline int-fast-path helper for a binary op (empty = use applyArith)
    std::string fastBin(const std::string& op) {
        if (!optimize_) return "";
        static const std::map<std::string, std::string> m = {
            {"+", "rtAdd"}, {"-", "rtSub"}, {"*", "rtMul"}, {"~", "rtConcat"}, {"%", "rtMod"}, {"mod", "rtModOp"}, {"%%", "rtDivides"},
            {"**", "rtPow"}, {"div", "rtDiv"}, {"/", "rtSlash"},
            {"+&", "rtBitAnd"}, {"+|", "rtBitOr"}, {"+^", "rtBitXor"}, {"+<", "rtShl"}, {"+>", "rtShr"},
            {"<", "rtLt"}, {"<=", "rtLe"}, {">", "rtGt"}, {">=", "rtGe"}, {"==", "rtEq"}, {"!=", "rtNe"},
            // string comparisons: plain Str/Str compares byte-wise inline; tagged
            // values (Version/enum/junction/…) fall back to the full chain
            {"eq", "rtEqS"}, {"ne", "rtNeS"}, {"lt", "rtLtS"}, {"gt", "rtGtS"}, {"le", "rtLeS"}, {"ge", "rtGeS"}};
        auto it = m.find(op);
        return it == m.end() ? "" : it->second;
    }

    // ---- -O pass 3: guarded native-int expression lanes ----
    // Straight-line integer arithmetic whose leaves are int literals and plain
    // scalar variables is computed in raw int64: leaf boxes are tag-guarded at
    // runtime, each op is overflow-checked, and the result is stored back into
    // the target's existing box (.i) with no Value construction at all. Any
    // guard, overflow, or domain failure falls through to the untouched boxed
    // emission — the leaves are pure (literals and variable reads), so
    // re-evaluating them on the slow path is safe. Semantics of `%`/`%%` mirror
    // rtMod/rtDivides' int cases exactly (floored mod; 0 divisor → boxed path).
    struct Lane {
        std::vector<std::string> guards; // rtIntBox(...) checks on Value leaves
        std::vector<std::string> steps;  // "…; if (…) break;" tmp defs + overflow/domain checks
    };
    // A scalar a lane may read: a plain lexical/global `$name`, or the current
    // topic. Returns the C++ lvalue name ("" = not laneable).
    std::string laneVar(VarExpr* v) {
        const std::string& n = v->name;
        if (n == "$_") return topics.empty() ? "" : topics.back();
        if (n.size() < 2 || n[0] != '$') return "";
        char c1 = n[1];
        if (!(ascii::isalpha((unsigned char)c1) || c1 == '_')) return ""; // $!, $/, $0, $*X, $?X, $.x …
        if (laxVars_.count(n)) return "";  // a runtime slot, not an unboxable local
        // a module routine's outer name has no C++ local (varRef reaches it
        // through the frame), and its store is the interpreter's
        // (rtOuterScalarStore): the boxed emission has both
        if (moduleMode_ && aotFree_.count(n)) return "";
        if (nrMode_ && nrLocal(n)) return "";   // …and so has a native routine's native local
        return mangleVar(n);
    }
    // Compile e into the lane; returns a C++ `long long` rvalue ("" = lane fails).
    std::string laneInt(Expr* e, Lane& L) {
        switch (e->kind) {
            case NK::IntLit: {
                auto* n = static_cast<IntLit*>(e);
                if (!n->big.empty()) return "";
                return std::to_string(n->v) + "LL";
            }
            case NK::VarExpr: {
                std::string lv = laneVar(static_cast<VarExpr*>(e));
                if (lv.empty()) return "";
                L.guards.push_back("rtIntBox(" + lv + ")");
                return lv + ".i";
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                if (u->postfix || u->op != "-" || opShadows("prefix:<->")) return "";
                std::string a = laneInt(u->operand.get(), L);
                if (a.empty()) return "";
                std::string t = gensym("__ln");
                L.steps.push_back("long long " + t + "; if (rakupp::sub_ovf(0LL, " + a + ", &" + t + ")) break;");
                return t;
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(e);
                const std::string& op = b->op;
                std::string ovf = op == "+" ? "add_ovf" : op == "-" ? "sub_ovf" : op == "*" ? "mul_ovf" : "";
                if ((ovf.empty() && op != "%") || opShadows("infix:<" + op + ">")) return "";
                std::string a = laneInt(b->lhs.get(), L); if (a.empty()) return "";
                std::string c = laneInt(b->rhs.get(), L); if (c.empty()) return "";
                std::string t = gensym("__ln");
                if (op == "%") { // rtMod's int case: floored modulo; 0 divisor → boxed path
                    L.steps.push_back("if (" + c + " == 0) break;");
                    L.steps.push_back("long long " + t + " = " + a + " % " + c + "; if (" + t
                                    + " != 0 && ((" + t + " < 0) != (" + c + " < 0))) " + t + " += " + c + ";");
                } else {
                    L.steps.push_back("long long " + t + "; if (rakupp::" + ovf + "(" + a + ", " + c + ", &" + t + ")) break;");
                }
                return t;
            }
            default: return "";
        }
    }
    // Compile a boolean condition into the lane: int comparisons and `%%`.
    std::string laneBool(Expr* e, Lane& L) {
        if (e->kind != NK::Binary || hasWhatever(e)) return "";
        auto* b = static_cast<Binary*>(e);
        if (opShadows("infix:<" + b->op + ">")) return "";   // (a lane computes the built-in)
        static const std::set<std::string> cmp = {"<", "<=", ">", ">=", "==", "!="};
        // (`!=` on natives is the boxed path's: a uint against a negative int
        // is False there, rtNativeMixedSignNe, which raw int64s cannot see)
        if (b->op == "!=" && (readsNativeInt(b->lhs.get()) || readsNativeInt(b->rhs.get()))) return "";
        if (cmp.count(b->op)) {
            std::string a = laneInt(b->lhs.get(), L); if (a.empty()) return "";
            std::string c = laneInt(b->rhs.get(), L); if (c.empty()) return "";
            return "(" + a + " " + b->op + " " + c + ")";
        }
        if (b->op == "%%") { // rtDivides' int case; 0 divisor → boxed path (throws)
            std::string a = laneInt(b->lhs.get(), L); if (a.empty()) return "";
            std::string c = laneInt(b->rhs.get(), L); if (c.empty()) return "";
            L.steps.push_back("if (" + c + " == 0) break;");
            return "(" + a + " % " + c + " == 0)";
        }
        return "";
    }
    static bool readsNativeInt(Node* n) {
        if (!n) return false;
        if (n->kind == NK::VarExpr && static_cast<VarExpr*>(n)->nativeIntRead) return true;
        bool any = false;
        forEachAstChild(n, [&](Node* c) { if (!any && readsNativeInt(c)) any = true; });
        return any;
    }
    static std::string joinAnd(const std::vector<std::string>& v) {
        std::string s;
        for (auto& g : v) { if (!s.empty()) s += " && "; s += g; }
        return s;
    }
    // Statement-position `$x = <int expr>` / `$x op= <int expr>` on a plain
    // scalar: compute native, store into the existing box; the boxed emission
    // is the fallback. Returns true if the lane was emitted.
    bool tryLaneAssign(Assign* a, int ind) {
        if (a->target->kind != NK::VarExpr) return false;
        auto* tv = static_cast<VarExpr*>(a->target.get());
        if (tv->declare) return false;                 // `my $x = …` declares a C++ var
        noteVarWrite(tv);   // (a lane writes without lvalueExpr)
        if (readonlyVars_.count(tv->name)) return false;   // assign() refuses it
        if (tv->nativeIntRead || tv->nativeNumRead) return false;   // a native store checks and wraps (coerceFor)
        std::string lv = laneVar(tv);
        if (lv.empty()) return false;
        const std::string& op = a->op;
        bool plain = op == "=";
        if (!plain && op != "+=" && op != "-=" && op != "*=" && op != "%=") return false;
        if (!plain && opShadows("infix:<" + op.substr(0, op.size() - 1) + ">")) return false;
        Lane L;
        std::string r = laneInt(a->value.get(), L), store;
        if (r.empty()) return false;
        if (plain && a->value->kind == NK::VarExpr) L.guards.back() = "rtIntCopy(" + r.substr(0, r.size() - 2) + ")";   // (a copy keeps a tag)
        // A declaration that checks the Int (`my Num $g`, a subset, UInt) gets
        // it through that check, as the boxed `=` does: `$g = $one` stored 1
        const bool open = storeOpen(tv, false);
        if (plain) {
            // overwrite: reuse the box when it's a plain int slot, else replace it
            store = (open ? "if (rtIntSlot(" + lv + ")) " + lv + ".i = " + r + "; else " : std::string()) +
                    lv + " = " + checkedStore(tv, "Value::integer(" + r + ")") + ";";
        } else {
            L.guards.push_back("rtIntSlot(" + lv + ")");
            std::string binop = op.substr(0, op.size() - 1), t = gensym("__ln");
            if (binop == "%") {
                L.steps.push_back("if (" + r + " == 0) break;");
                L.steps.push_back("long long " + t + " = " + lv + ".i % " + r + "; if (" + t
                                + " != 0 && ((" + t + " < 0) != (" + r + " < 0))) " + t + " += " + r + ";");
            } else {
                std::string ovf = binop == "+" ? "add_ovf" : binop == "-" ? "sub_ovf" : "mul_ovf";
                L.steps.push_back("long long " + t + "; if (rakupp::" + ovf + "(" + lv + ".i, " + r + ", &" + t + ")) break;");
            }
            store = open ? lv + ".i = " + t + ";" : lv + " = " + checkedStore(tv, "Value::integer(" + t + ")") + ";";
        }
        std::string ok = gensym("__lok");
        line(ind, "{ bool " + ok + " = false; do { // -O int lane");
        if (!L.guards.empty()) line(ind + 1, "if (!(" + joinAnd(L.guards) + ")) break;");
        for (auto& s : L.steps) line(ind + 1, s);
        line(ind + 1, store + " " + ok + " = true;");
        line(ind, "} while (0);");
        line(ind, "if (!" + ok + ") { " + assign(a) + "; } }");
        return true;
    }
    // ---- unboxed loop lanes (UNBOX-PLAN.md) --------------------------------
    //
    // The lanes above remove the operator dispatch and the allocation; they do
    // not remove the BOX. Per statement, every iteration, the emitted code
    // re-checks a type tag, computes, and writes the result back into a Value.
    // Nothing inside a loop that CALLS NOTHING can change a plain scalar's tag,
    // so the check belongs at the entry, once, and the value belongs in a C++
    // local for the loop's extent. Measured 8.6x on an integer loop and 67.7x on
    // a Num one (tools/unbox-probe-{int,num}.cpp) — the second is larger because
    // there has never been a FLOAT lane at all: every `Num` operator in a
    // compiled program dispatches on an operator string today.
    //
    // The whole analysis is a refusal: anything it cannot prove gets no lane and
    // the existing emission runs unchanged, which is what makes it safe to widen
    // one construct at a time.

    enum class LT { I64, F64, STR };   // a slot's lane type; it NEVER changes

    struct ULoop {
        std::map<std::string, LT> slots;   // every lane variable -> its lane type
        // Locals declared native (`my int $k`, `my num $t`): 'i' or 'n'. A num
        // one starts F64, so an integer assigned to it converts as Rakudo's
        // does; an int one that ends F64 would need the truncating store, which
        // a lane does not do, so the lane is refused then.
        std::map<std::string, char> natDecl;
        // Uses the parser resolved to a `num`/`Num` declaration outside the
        // loop (VarExpr::readType): a sub's `my num $g` as well as a top-level one
        std::set<std::string> floatDecl;
        std::set<std::string> written;     // the ones the loop assigns
        // Declared INSIDE the loop (`my $t = …`). These have no box outside the
        // lane at all: they are guarded by nothing, stored back nowhere, and
        // emitted as ordinary C++ locals at the point of declaration, fresh per
        // iteration exactly as Raku scopes them. Supporting them is not a nicety
        // — `my $t = …` inside a loop body is most of what real numeric code
        // looks like, and without it the Mandelbrot kernel got no lane at all.
        std::set<std::string> local;
        // Declared in a loop's HEADER — `loop (my $i = 0; …)`, `while (my $l = …)`.
        // Raku scopes those to the ENCLOSING block, not to the loop: `$i` is
        // still readable after the loop ends, and the interpreter says so in as
        // many words. So they are lane locals that must ALSO be written back,
        // and unlike a slot they are not guarded on the way in — whatever the
        // box held before the loop is about to be overwritten by the init.
        // Missing this was a wrong answer, not a slow one: `loop (my $n = 0; …);
        // say $n` printed the count interpreted and nothing compiled.
        std::set<std::string> escapes;
        // ...and the subset of those belonging to the loop the lane REPLACES.
        // Only those need writing back: the lane stands in for that one loop, so
        // its header `my` has to survive into the code after it. A nested loop's
        // header `my` escapes into the enclosing BODY, which is still inside the
        // lane, so it is declared at the lane's top (one name, one local — the
        // shadow check keeps that honest) and never stored. Writing it back
        // named a C++ variable that no longer exists, because the hoist that
        // would have declared it belongs to an emission the lane replaced.
        std::set<std::string> escapeStore;
        bool atTop = true;
        // The loop variables of lane `for`s currently open. `$_` is only a lane
        // variable while one of them has bound it; anywhere else it belongs to
        // whatever encloses the loop and reading it into a register would be
        // reading something the lane does not own.
        std::set<std::string> topics;
        bool inHeader = false;
        bool atTopHeader = false;   // this header belongs to the loop being replaced
        int givens = 0;             // `given`s open inside the innermost loop (a `when` needs one)
        // Names that are integers whatever the type pass sees: a `for`'s loop
        // variable, a `my int`. A string operator never turns one into a Str slot.
        std::set<std::string> pinned;
        std::vector<Expr*> topicExpr;   // the open `given`s' topics, innermost last (typing)
        // A slot the loop only READS, seen with nothing to type it: every node
        // that reads it (pass 1), and the reads whose other operand is a float
        // (the classifying pass after the fixpoint). When the two agree the box
        // may hold an Int or a Num: each read converts an Int to a Num anyway,
        // so the lane reads either as a double (dualRead).
        std::map<std::string, std::set<Expr*>> readNodes;
        std::set<Expr*> floatReads;
        std::set<std::string> dualRead;
        // `@a[I]` read as a packed Num array's word (selfPack), and whether the
        // lane stores into one: checked once at the lane's entry (rtNumWords)
        std::map<std::string, bool> arrs;
        bool ok = true;
        void fail() { ok = false; }
    };
    bool uClassify_ = false;   // uTypeOf is filling ULoop::floatReads

    // `$name` a lane may hold: exactly what laneVar accepts, minus the topic —
    // `$_` is bound by whatever encloses the loop and a lane must not outlive
    // that binding.
    static bool uScalar(Expr* e, std::string& name) {
        if (!e || e->kind != NK::VarExpr) return false;
        auto* v = static_cast<VarExpr*>(e);
        const std::string& n = v->name;
        if (n.size() < 2 || n[0] != '$') return false;
        if (!(nameLetterAt(n, 1) || n[1] == '_')) return false;
        if (n.find("::") != std::string::npos) return false;
        name = n;
        return true;
    }

    // `@name[I]`, one subscript of a plain `@` variable, which a lane reads
    // (and stores) as a packed Num array's word: the name
    bool uWordIndex(Expr* e, std::string& an) const {
        if (!e || e->kind != NK::Index) return false;
        auto* ix = static_cast<Index*>(e);
        if (ix->isHash || ix->multiDim || ix->zen || ix->semicolonSub || !ix->adverb.empty() || !ix->index ||
            !ix->base || ix->base->kind != NK::VarExpr)
            return false;
        auto* v = static_cast<VarExpr*>(ix->base.get());
        an = v->name;
        return !v->declare && an.size() > 1 && an[0] == '@' && (nameLetterAt(an, 1) || an[1] == '_') &&
               an.find("::") == std::string::npos && !(moduleMode_ && aotFree_.count(an));
    }

    // The Str lane's operators: `~` yields a string, the six comparisons a
    // truth value, and every operand is a string.
    static bool uStrOp(const std::string& op) {
        return op == "~" || op == "eq" || op == "ne" || op == "lt" || op == "gt" || op == "le" || op == "ge";
    }
    // A string literal: a StrLit, or a "…" whose parts are all literal text
    // (each already NFC; pure ASCII joins without renormalizing, so more than
    // one part is taken only then). `out` gets the text when non-null.
    static bool uStrLit(Expr* e, std::string* out) {
        if (!e) return false;
        if (e->kind == NK::StrLit) { if (out) *out = static_cast<StrLit*>(e)->v; return true; }
        if (e->kind != NK::InterpStr) return false;
        auto* is = static_cast<InterpStr*>(e);
        std::string t;
        for (auto& p : is->parts) {
            if (!p || p->kind != NK::StrLit) return false;
            t += static_cast<StrLit*>(p.get())->v;
        }
        if (is->parts.size() > 1)
            for (unsigned char c : t) if (c >= 0x80) return false;
        if (out) *out = t;
        return true;
    }

    // Pass 1: collect the slots and refuse anything outside the whitelist. The
    // lane TYPES are settled by the fixpoint in pass 2; here every slot starts
    // as I64 and a Num literal is the only thing that seeds F64 directly.
    // A program variable's starting lane type (see topNumInit_).
    LT uSeed(const std::string& nm) const {
        return topNameHere(nm) && topNumInit_.count(nm) ? LT::F64 : LT::I64;
    }
    // Is `$name` DECLARED a float: a `num`/`Num` parameter of the routine being
    // emitted, or a top-level `my num`/`my Num`? (A wrong answer costs only the
    // lane: its rtNumSlot guard sends anything else to the boxed loop.)
    bool floatDeclared(const std::string& nm) const {
        auto isFloat = [](const std::string& t) { return t == "num" || t == "num64" || t == "Num"; };
        if (curParams_)
            for (const Param& p : *curParams_)
                if (p.name == nm) return isFloat(p.type) && !p.coerce;
        if (!topNameHere(nm)) return false;
        auto it = topVarTypes_.find(nm);
        return it != topVarTypes_.end() && isFloat(it->second);
    }
    static void uNoteFloatDecl(const VarExpr* v, const std::string& nm, ULoop& U) {
        const std::string& t = v->d().readType;
        if (v->lexResolved && (t == "num" || t == "num64" || t == "Num")) U.floatDecl.insert(nm);
    }
    void uCollectExpr(Expr* e, ULoop& U) {
        if (!U.ok || !e) return;
        switch (e->kind) {
            case NK::IntLit:
                if (!static_cast<IntLit*>(e)->big.empty()) U.fail();
                return;
            case NK::NumLit: {
                // `2.0` is a Rat in Raku — exact rational arithmetic — and only
                // the `2e0` spelling is a Num. A lane that treated a Rat as a
                // double would change the answer, so isRat gets no lane at all.
                auto* n = static_cast<NumLit*>(e);
                if (n->isRat || n->imaginary) U.fail();
                return;
            }
            case NK::StrLit: return;
            case NK::InterpStr:   // "…" with nothing interpolated (see uStrLit)
                if (!uStrLit(e, nullptr)) U.fail();
                return;
            case NK::VarExpr: {
                auto* v = static_cast<VarExpr*>(e);
                std::string nm;
                if (!uScalar(e, nm)) { U.fail(); return; }
                if (laxVars_.count(nm) || cellVars_.count(nm)) { U.fail(); return; }
                if (v->declare) {
                    // A bare `my $x;` has no initialiser and therefore no lane
                    // type; only `my $x = E`, which arrives through Assign.
                    U.fail(); return;
                }
                if (nm == "$_" && !U.topics.count(nm)) { U.fail(); return; }
                U.slots.emplace(nm, uSeed(nm));
                U.readNodes[nm].insert(e);
                uNoteFloatDecl(v, nm, U);
                return;
            }
            case NK::Assign: {
                auto* a = static_cast<Assign*>(e);
                static const std::set<std::string> ops = {"=", "+=", "-=", "*=", "/=", "%=", "~="};
                if (!ops.count(a->op) || a->containerSigil || a->userOp) { U.fail(); return; }
                if (a->op != "=" && opShadows("infix:<" + a->op.substr(0, a->op.size() - 1) + ">")) { U.fail(); return; }
                std::string nm;
                if (a->target && a->target->kind == NK::Index) {   // `@a[I] = E` into a word (selfPack)
                    if (a->op != "=" || !uWordIndex(a->target.get(), nm)) { U.fail(); return; }
                    U.arrs[nm] = true;
                    uCollectExpr(static_cast<Index*>(a->target.get())->index.get(), U);
                    uCollectExpr(a->value.get(), U);
                    return;
                }
                if (!uScalar(a->target.get(), nm)) { U.fail(); return; }
                if (laxVars_.count(nm) || cellVars_.count(nm)) { U.fail(); return; }
                if (U.topics.count(nm)) { U.fail(); return; }   // `for` ALIASES its variable
                auto* tv = static_cast<VarExpr*>(a->target.get());
                if (tv->declare) {
                    if (a->op != "=") { U.fail(); return; }
                    if (!(tv->d().declScope.empty() || tv->d().declScope == "my")) { U.fail(); return; }
                    const char nk = tv->d().declType == "int" || tv->d().declType == "int64" ? 'i'
                                  : tv->d().declType == "num" || tv->d().declType == "num64" ? 'n' : 0;
                    if ((!tv->d().declType.empty() && !nk) || !tv->d().declCoerce.empty() || tv->d().declDefault ||
                        tv->d().declDynamic || tv->d().declExport || !tv->d().containerIs.empty() ||
                        tv->d().declShape || tv->d().declTypeExpr || tv->pkgSymbol || tv->viaPseudoPkg) {
                        U.fail(); return;
                    }
                    // (a native in a loop HEADER outlives the lane: its
                    // store-back builds the native, as its declaration does)
                    if (nk) U.natDecl[nm] = nk;
                    if (nk) U.pinned.insert(nm);
                    // A declaration that SHADOWS a name the lane already holds
                    // needs two locals for one name, and the emitter has one per
                    // name. This must refuse on ANY name already in the lane,
                    // not just on a real slot: `loop (my $i = …) { loop (my $i =
                    // …) { … } }` is legal Raku, and sharing one local between
                    // the two made the inner loop reset the outer's counter — the
                    // outer ran ONCE and the answer came out a sixth of the right
                    // one. Refusing is a slower answer, not a wrong one.
                    if (U.slots.count(nm)) { U.fail(); return; }
                    if (U.inHeader) {
                        U.escapes.insert(nm);
                        if (U.atTopHeader) U.escapeStore.insert(nm);
                    } else U.local.insert(nm);
                }
                // (a slot's store-back is unchecked: `my Small $y` ran boxed)
                if (!tv->declare && !storeOpen(tv, true)) { U.fail(); return; }
                U.slots.emplace(nm, tv->declare ? (U.natDecl.count(nm) && U.natDecl[nm] == 'n' ? LT::F64 : LT::I64)
                                                : uSeed(nm));
                U.written.insert(nm);
                if (!tv->declare) uNoteFloatDecl(tv, nm, U);
                uCollectExpr(a->value.get(), U);
                return;
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(e);
                static const std::set<std::string> ops = {
                    "+", "-", "*", "/", "%", "<", "<=", ">", ">=", "==", "!=", "&&", "||",
                    "~", "eq", "ne", "lt", "gt", "le", "ge", "**", "min", "max" };
                if (!ops.count(b->op) || opShadows("infix:<" + b->op + ">")) { U.fail(); return; }
                if ((b->op == "**" || b->op == "min" || b->op == "max") && !kernelOpFree("infix:<" + b->op + ">")) {
                    U.fail();
                    return;
                }
                // a program that declares its own string operator gets the
                // boxed emission, which consults it (userOpFn)
                if (uStrOp(b->op) && !kernelOpFree("infix:<" + b->op + ">")) { U.fail(); return; }
                uCollectExpr(b->lhs.get(), U); uCollectExpr(b->rhs.get(), U);
                return;
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                if (u->op == "++" || u->op == "--") {
                    std::string nm;
                    if (!uScalar(u->operand.get(), nm)) { U.fail(); return; }
                    if (laxVars_.count(nm) || cellVars_.count(nm)) { U.fail(); return; }
                    if (U.topics.count(nm) || !storeOpen(static_cast<VarExpr*>(u->operand.get()), true)) { U.fail(); return; }
                    U.slots.emplace(nm, uSeed(nm));
                    U.written.insert(nm);
                    return;
                }
                if ((u->op != "-" && u->op != "+" && u->op != "!") || opShadows("prefix:<" + u->op + ">")) { U.fail(); return; }
                uCollectExpr(u->operand.get(), U);
                return;
            }
            case NK::ListExpr:   // a comma sequence in a loop header
                for (auto& it : static_cast<ListExpr*>(e)->items) uCollectExpr(it.get(), U);
                return;
            case NK::Index: {    // a packed Num array's element, read as its word (selfPack)
                std::string an;
                if (!uWordIndex(e, an)) { U.fail(); return; }
                U.arrs.emplace(an, false);
                uCollectExpr(static_cast<Index*>(e)->index.get(), U);
                return;
            }
            default: U.fail(); return;
        }
    }

    // The integer Range a laned `for` walks: `A .. B` with either end open, or
    // `^N` (0 ..^ N, `from` null). Anything else is an iterator.
    static bool uRangeOf(ForStmt* f, Expr*& from, Expr*& to, bool& exFrom, bool& exTo) {
        if (!f->list) return false;
        if (f->list->kind == NK::Range) {
            auto* r = static_cast<RangeExpr*>(f->list.get());
            from = r->from.get(); to = r->to.get(); exFrom = r->exFrom; exTo = r->exTo;
            return from && to;
        }
        if (f->list->kind == NK::Unary) {
            auto* u = static_cast<Unary*>(f->list.get());
            if (u->op != "^" || u->postfix || !u->operand) return false;
            from = nullptr; to = u->operand.get(); exFrom = false; exTo = true;
            return true;
        }
        return false;
    }

    // An unlabelled `next` belonging to THIS loop — so nested loops, which have
    // their own, are not descended into.
    static bool uHasBareNext(Block* b) {
        if (!b) return false;
        std::function<bool(Stmt*)> scan = [&](Stmt* st) -> bool {
            if (!st) return false;
            switch (st->kind) {
                case NK::NextStmt: return static_cast<NextStmt*>(st)->target.empty();
                case NK::Block: for (auto& x : static_cast<Block*>(st)->stmts) if (scan(x.get())) return true;
                                return false;
                case NK::IfStmt: {
                    auto* f = static_cast<IfStmt*>(st);
                    for (auto& br : f->branches) for (auto& x : br.second->stmts) if (scan(x.get())) return true;
                    if (f->elseBlock) for (auto& x : f->elseBlock->stmts) if (scan(x.get())) return true;
                    return false;
                }
                default: return false;   // a nested loop owns its own `next`
            }
        };
        for (auto& x : b->stmts) if (scan(x.get())) return true;
        return false;
    }

    void uCollectStmt(Stmt* st, ULoop& U) {
        if (!U.ok || !st) return;
        if (!st->label.empty()) { U.fail(); return; }
        switch (st->kind) {
            case NK::EmptyStmt: return;
            case NK::ExprStmt: uCollectExpr(static_cast<ExprStmt*>(st)->e.get(), U); return;
            case NK::LastStmt: if (!static_cast<LastStmt*>(st)->target.empty()) U.fail(); return;
            case NK::NextStmt: if (!static_cast<NextStmt*>(st)->target.empty()) U.fail(); return;
            case NK::IfStmt: {
                auto* f = static_cast<IfStmt*>(st);
                if (!f->thenVar.empty() || !f->elseVar.empty() || !f->elseParams.empty()) { U.fail(); return; }
                for (auto& bv : f->branchVars) if (!bv.empty()) { U.fail(); return; }
                for (auto& bp : f->branchParams) if (!bp.empty()) { U.fail(); return; }
                for (auto& br : f->branches) {
                    uCollectExpr(br.first.get(), U);
                    for (auto& x : br.second->stmts) uCollectStmt(x.get(), U);
                    if (!U.ok) return;
                }
                if (f->elseBlock) for (auto& x : f->elseBlock->stmts) uCollectStmt(x.get(), U);
                return;
            }
            case NK::Block: {
                auto* b = static_cast<Block*>(st);
                if (!b->phaser.empty() || b->isCatch) { U.fail(); return; }
                for (auto& x : b->stmts) uCollectStmt(x.get(), U);
                return;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(st);
                if (w->modifier || w->asExpr || !w->var.empty() || !w->params.empty()) { U.fail(); return; }
                { bool outerW = U.atTop; U.atTop = false;
                  bool sv = U.inHeader, svt = U.atTopHeader;
                  U.inHeader = true; U.atTopHeader = outerW;
                  uCollectExpr(w->cond.get(), U);
                  U.atTopHeader = svt; U.inHeader = sv; }
                { int sg = U.givens; U.givens = 0;
                  for (auto& x : w->body->stmts) uCollectStmt(x.get(), U);
                  U.givens = sg; }
                return;
            }
            case NK::ForStmt: {
                // `for A..B { … }` is the loop real Raku is written with — 377
                // of the 701 programs in the corpus have one against 126 with a
                // `while` — so a pass that skipped it would be a pass that
                // almost never fires. Only a RANGE with integer endpoints is
                // taken: everything else is an iterator, and a lane cannot hold
                // one in a register.
                auto* f = static_cast<ForStmt*>(st);
                U.atTop = false;
                if (f->asExpr || f->rwVars || f->destructure) { U.fail(); return; }
                // (`-> int $i` / `-> Int $i` counts as `-> $i` does: countedForParam.
                // A native operation that leaves int64 bails, and the boxed loop
                // binds it as the native it is, which wraps.)
                const Param* cp = countedForParam(f);
                if (f->vars.size() > 1 || (!f->params.empty() && !cp)) { U.fail(); return; }
                Expr* rFrom = nullptr; Expr* rTo = nullptr; bool exF = false, exT = false;
                if (!uRangeOf(f, rFrom, rTo, exF, exT)) { U.fail(); return; }
                { bool sv = U.inHeader; U.inHeader = true;
                  if (rFrom) uCollectExpr(rFrom, U);
                  uCollectExpr(rTo, U);
                  U.inHeader = sv; }
                if (!U.ok) return;
                std::string tv = cp ? cp->name : f->vars.empty() ? std::string("$_") : f->vars[0];
                if (U.topics.count(tv) || U.slots.count(tv)) { U.fail(); return; }  // shadowing
                U.topics.insert(tv);
                U.local.insert(tv);
                U.slots.emplace(tv, LT::I64);
                U.pinned.insert(tv);
                { int sg = U.givens; U.givens = 0;
                  for (auto& x : f->body->stmts) uCollectStmt(x.get(), U);
                  U.givens = sg; }
                U.topics.erase(tv);
                return;
            }
            case NK::GivenStmt: {
                // `given X { when … }` with a plain topic: `$_` is a lane local
                // of X's type for the block. A `my` directly in the block is
                // refused: a matched `when` jumps to the block's end, past it.
                auto* g = static_cast<GivenStmt*>(st);
                if (!g->var.empty() || !g->params.empty() || !g->elseParams.empty() || g->modifier ||
                    g->defGuard != 0 || g->hasElse || g->elseBody || !g->body) { U.fail(); return; }
                if (U.topics.count("$_") || U.slots.count("$_")) { U.fail(); return; }   // shadowing
                uCollectExpr(g->topic.get(), U);
                if (!U.ok) return;
                U.topics.insert("$_");
                U.local.insert("$_");
                U.slots.emplace("$_", LT::I64);
                U.givens++;
                for (auto& x : g->body->stmts) {
                    if (x && x->kind == NK::ExprStmt) {
                        Expr* xe = static_cast<ExprStmt*>(x.get())->e.get();
                        if (xe && xe->kind == NK::Assign && static_cast<Assign*>(xe)->target &&
                            static_cast<Assign*>(xe)->target->kind == NK::VarExpr &&
                            static_cast<VarExpr*>(static_cast<Assign*>(xe)->target.get())->declare) { U.fail(); return; }
                    }
                    uCollectStmt(x.get(), U);
                }
                U.givens--;
                U.topics.erase("$_");
                return;
            }
            case NK::WhenStmt: {
                auto* w = static_cast<WhenStmt*>(st);
                if (U.givens == 0 || !w->body) { U.fail(); return; }
                if (!w->isDefault && w->cond) uCollectExpr(w->cond.get(), U);
                for (auto& x : w->body->stmts) uCollectStmt(x.get(), U);
                return;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<LoopStmt*>(st);
                if (l->asExpr) { U.fail(); return; }
                // A C-style loop's step runs at the BOTTOM of the emitted body,
                // so a `continue` would skip it where a three-clause `for` would
                // run it. Rather than emit the step at every `next` site — which
                // is where the step itself needs overflow checks — a body that
                // carries one is simply not laned.
                if (l->incr && uHasBareNext(l->body.get())) { U.fail(); return; }
                bool outerL = U.atTop; U.atTop = false;
                { bool sv = U.inHeader; U.inHeader = true;
                  bool svt = U.atTopHeader; U.atTopHeader = outerL;
                  uCollectExpr(l->init.get(), U);
                  uCollectExpr(l->cond.get(), U);
                  uCollectExpr(l->incr.get(), U);
                  U.atTopHeader = svt;
                  U.inHeader = sv; }
                { int sg = U.givens; U.givens = 0;
                  for (auto& x : l->body->stmts) uCollectStmt(x.get(), U);
                  U.givens = sg; }
                return;
            }
            default: U.fail(); return;
        }
    }

    // A string operand. A slot the pass has not typed yet (still I64, which
    // is only the starting guess) becomes a Str slot; a float, a pinned
    // integer, or an expression that is not a string refuses the lane. A
    // `given`'s `$_` is its topic, so wanting it a string wants the topic one.
    void uWantStr(Expr* e, ULoop& U, bool& changed) {
        std::string nm;
        if (e && e->kind == NK::VarExpr && uScalar(e, nm)) {
            if (nm == "$_" && !U.topicExpr.empty() && !U.pinned.count(nm)) {
                Expr* t = U.topicExpr.back();
                U.topicExpr.pop_back();
                uWantStr(t, U, changed);
                U.topicExpr.push_back(t);
                if (U.ok && U.slots["$_"] != LT::STR) { U.slots["$_"] = LT::STR; changed = true; }
                return;
            }
            auto it = U.slots.find(nm);
            if (it == U.slots.end() || it->second == LT::F64 || U.pinned.count(nm)) { U.fail(); return; }
            if (it->second == LT::I64) { it->second = LT::STR; changed = true; }
            return;
        }
        if (uTypeOf(e, U, changed) != LT::STR) U.fail();
    }

    // Pass 2: the lane type of an expression, given the slot types decided so
    // far. `changed` is set when a slot has to be widened to F64, which is what
    // drives the fixpoint. Returns F64 if anything in the expression is a float.
    // Set by uTypeCond for the one uTypeOf call it makes: the expression's truth
    // is all that is read. `&&`, `||` and `!` pass it to their operands; every
    // other node clears it.
    bool uCondCtx_ = false;
    LT uTypeOf(Expr* e, ULoop& U, bool& changed) {
        const bool inCond = uCondCtx_;
        uCondCtx_ = false;
        if (!e) return LT::I64;
        switch (e->kind) {
            case NK::IntLit: return LT::I64;
            case NK::NumLit: return LT::F64;
            case NK::StrLit: case NK::InterpStr: return LT::STR;
            case NK::VarExpr: {
                std::string nm;
                if (!uScalar(e, nm)) return LT::I64;
                auto it = U.slots.find(nm);
                return it == U.slots.end() ? LT::I64 : it->second;
            }
            case NK::Assign: {
                auto* a = static_cast<Assign*>(e);
                std::string nm;
                if (a->target && a->target->kind == NK::Index) {   // (uSideEffect wants a Num at an I64)
                    uTypeOf(static_cast<Index*>(a->target.get())->index.get(), U, changed);
                    if (uTypeOf(a->value.get(), U, changed) == LT::STR) U.fail();
                    return LT::F64;
                }
                if (!uScalar(a->target.get(), nm)) { U.fail(); return LT::I64; }
                // `~=`, and `=` of a string, make a Str slot; a Str slot takes
                // nothing else
                if (a->op == "~=") {
                    uWantStr(a->target.get(), U, changed);
                    uWantStr(a->value.get(), U, changed);
                    return LT::STR;
                }
                LT rhs = uTypeOf(a->value.get(), U, changed);
                if (rhs == LT::STR || U.slots[nm] == LT::STR) {
                    if (a->op != "=") { U.fail(); return LT::STR; }
                    uWantStr(a->target.get(), U, changed);
                    uWantStr(a->value.get(), U, changed);
                    return LT::STR;
                }
                LT& cur = U.slots[nm];
                // A comparison, `!`, `&&` or `||` stores a Bool (or one of the
                // operands), which a number slot would turn into 1 or 0.
                if (a->op == "=" && uTruthExpr(a->value.get())) { U.fail(); return cur; }
                // `/` on two integers is a Rat in Raku, never an Int — so a slot
                // written by a division cannot be an I64 lane. Widening it to
                // F64 would be WRONG (`1/3` is exact), so the lane is refused.
                if (a->op == "/=") { U.fail(); return cur; }
                if (rhs == LT::F64 && cur == LT::I64) { cur = LT::F64; changed = true; }
                // The other direction: `=` of an integer into an F64 slot stores
                // an Int in Raku, which the slot would write back as a Num
                // (`$x = 1` came back 1e0). Only a `my num` converts it. The
                // slot only widens, so a refusal on an early pass of the
                // fixpoint is one the last pass would make too. An op= (`+=
                // 1`) on a Num is a Num, and widens as before.
                if (a->op == "=" && rhs == LT::I64 && cur == LT::F64 &&
                    !(U.natDecl.count(nm) && U.natDecl[nm] == 'n')) {
                    U.fail();
                    return cur;
                }
                return cur;
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(e);
                if (uStrOp(b->op)) {
                    uWantStr(b->lhs.get(), U, changed);
                    uWantStr(b->rhs.get(), U, changed);
                    return b->op == "~" ? LT::STR : LT::I64;
                }
                // `&&` / `||` return an operand, not a truth value: the lane's
                // 0 or 1 is right only where the truth is all that is read
                const bool logical = b->op == "&&" || b->op == "||";
                if (logical && !inCond) { U.fail(); return LT::I64; }
                uCondCtx_ = logical;
                LT l = uTypeOf(b->lhs.get(), U, changed);
                uCondCtx_ = logical;
                LT r = uTypeOf(b->rhs.get(), U, changed);
                if (l == LT::STR || r == LT::STR) { U.fail(); return LT::I64; }   // a Str is no number here
                if (uClassify_) {   // a read whose other operand is a float (see ULoop::readNodes)
                    static const std::set<std::string> conv = {
                        "+", "-", "*", "/", "**", "<", "<=", ">", ">=", "==", "!=" };
                    if (conv.count(b->op)) {
                        if (r == LT::F64 && b->lhs && b->lhs->kind == NK::VarExpr) U.floatReads.insert(b->lhs.get());
                        if (l == LT::F64 && b->rhs && b->rhs->kind == NK::VarExpr) U.floatReads.insert(b->rhs.get());
                    }
                }
                static const std::set<std::string> cmp = {
                    "<", "<=", ">", ">=", "==", "!=", "&&", "||" };
                if (cmp.count(b->op)) return LT::I64;              // a truth value
                // Integer `/` is a Rat and integer `%` on floats is not a lane op.
                if (b->op == "/") { if (l == LT::I64 && r == LT::I64) U.fail(); return LT::F64; }
                if (b->op == "%") { if (l == LT::F64 || r == LT::F64) U.fail(); return LT::I64; }
                // `min` / `max` on two Ints only (a Num's NaN has rules of its own)
                if ((b->op == "min" || b->op == "max") && (l == LT::F64 || r == LT::F64)) U.fail();
                return (l == LT::F64 || r == LT::F64) ? LT::F64 : LT::I64;
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                uCondCtx_ = u->op == "!";
                if (uTypeOf(u->operand.get(), U, changed) == LT::STR) { U.fail(); return LT::I64; }
                if (u->op == "!") return LT::I64;
                if (u->op == "++" || u->op == "--") {
                    std::string nm;
                    if (!uScalar(u->operand.get(), nm)) return LT::I64;
                    auto it = U.slots.find(nm);
                    return it == U.slots.end() ? LT::I64 : it->second;
                }
                return uTypeOf(u->operand.get(), U, changed);
            }
            case NK::ListExpr: {
                LT last = LT::I64;
                for (auto& it : static_cast<ListExpr*>(e)->items) last = uTypeOf(it.get(), U, changed);
                return last;
            }
            case NK::Index:   // a word: a Num (its subscript must come out an I64: uWordAt)
                if (uTypeOf(static_cast<Index*>(e)->index.get(), U, changed) == LT::STR) U.fail();
                return LT::F64;
            default: return LT::I64;
        }
    }

    // A `when` condition that IS a truth value (a comparison, a negation, a
    // logical) rather than a value the topic is smartmatched against.
    static bool uTruthExpr(Expr* e) {
        if (!e) return false;
        if (e->kind == NK::Unary) return static_cast<Unary*>(e)->op == "!";
        if (e->kind != NK::Binary) return false;
        static const std::set<std::string> t = {"<", "<=", ">", ">=", "==", "!=", "&&", "||",
                                                "eq", "ne", "lt", "gt", "le", "ge"};
        return t.count(static_cast<Binary*>(e)->op) > 0;
    }
    // A condition: a Str's truth is not a number's, so none is laned.
    void uTypeCond(Expr* e, ULoop& U, bool& changed) {
        uCondCtx_ = true;
        if (uTypeOf(e, U, changed) == LT::STR) U.fail();
    }

    void uTypeStmt(Stmt* st, ULoop& U, bool& changed) {
        if (!U.ok || !st) return;
        switch (st->kind) {
            case NK::ExprStmt: uTypeOf(static_cast<ExprStmt*>(st)->e.get(), U, changed); return;
            case NK::GivenStmt: {
                auto* g = static_cast<GivenStmt*>(st);
                LT t = uTypeOf(g->topic.get(), U, changed);
                if (uTruthExpr(g->topic.get())) { U.fail(); return; }   // a Bool topic
                LT& cur = U.slots["$_"];
                if (cur != t) {
                    // the topic's type moves only from the starting guess
                    if (cur != LT::I64) { U.fail(); return; }
                    cur = t; changed = true;
                }
                U.topicExpr.push_back(g->topic.get());
                for (auto& x : g->body->stmts) uTypeStmt(x.get(), U, changed);
                U.topicExpr.pop_back();
                return;
            }
            case NK::WhenStmt: {
                auto* w = static_cast<WhenStmt*>(st);
                if (!w->isDefault && w->cond) {
                    Expr* c = w->cond.get();
                    if (uTruthExpr(c)) uTypeCond(c, U, changed);
                    else {
                        // `$_ ~~ V`: a string V matches a Str topic by `eq`, a
                        // number a numeric topic by `==`; across the two, the
                        // boxed smartmatch decides
                        LT ct = uTypeOf(c, U, changed);
                        if (ct == LT::STR) {
                            Expr* t = U.topicExpr.back();
                            uWantStr(t, U, changed);
                            if (U.ok && U.slots["$_"] != LT::STR) { U.slots["$_"] = LT::STR; changed = true; }
                        }
                        else if (U.slots["$_"] == LT::STR) U.fail();
                    }
                }
                for (auto& x : w->body->stmts) uTypeStmt(x.get(), U, changed);
                return;
            }
            case NK::IfStmt: {
                auto* f = static_cast<IfStmt*>(st);
                for (auto& br : f->branches) {
                    uTypeCond(br.first.get(), U, changed);
                    for (auto& x : br.second->stmts) uTypeStmt(x.get(), U, changed);
                }
                if (f->elseBlock) for (auto& x : f->elseBlock->stmts) uTypeStmt(x.get(), U, changed);
                return;
            }
            case NK::Block: for (auto& x : static_cast<Block*>(st)->stmts) uTypeStmt(x.get(), U, changed); return;
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(st);
                uTypeCond(w->cond.get(), U, changed);
                for (auto& x : w->body->stmts) uTypeStmt(x.get(), U, changed);
                return;
            }
            case NK::ForStmt: {
                auto* f = static_cast<ForStmt*>(st);
                Expr* rFrom = nullptr; Expr* rTo = nullptr; bool exF = false, exT = false;
                uRangeOf(f, rFrom, rTo, exF, exT);
                // integer ends only: a Num end steps through Nums, which the
                // lane's counter does not
                if ((rFrom && uTypeOf(rFrom, U, changed) != LT::I64) || uTypeOf(rTo, U, changed) != LT::I64)
                    U.fail();
                for (auto& x : f->body->stmts) uTypeStmt(x.get(), U, changed);
                return;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<LoopStmt*>(st);
                uTypeOf(l->init.get(), U, changed);
                if (l->cond) uTypeCond(l->cond.get(), U, changed);
                uTypeOf(l->incr.get(), U, changed);
                for (auto& x : l->body->stmts) uTypeStmt(x.get(), U, changed);
                return;
            }
            default: return;
        }
    }

    // Pass 3: emission. Every slot is a C++ local named `__u<n>`; nothing in the
    // emitted body touches a Value at all. `uName` maps a Raku name to its local.
    std::map<std::string, std::string> uLocal_;
    std::map<std::string, LT> uType_;
    std::set<std::string> uEscape_;     // names declared in a loop header
    std::string uBail_, uBailLabel_;    // "an operation left the lane", and where it lands
    std::map<std::string, std::pair<std::string, std::string>> uArr_;   // @a -> its words' pointer and length
    std::string uUndo_;                 // the lane's RtWordUndo, when it stores into words

    std::string uCast(const std::string& expr, LT from, LT to) {
        if (from == to) return expr;
        if (from == LT::STR || to == LT::STR) return "";   // the type pass keeps these apart
        return to == LT::F64 ? "(double)(" + expr + ")" : "(long long)(" + expr + ")";
    }
    static const char* uCType(LT t) {
        return t == LT::F64 ? "double " : t == LT::STR ? "std::string " : "long long ";
    }

    // An expression in BOOLEAN context. Not the same as asking for it as an
    // I64: `(long long)0.25` is 0, so `while $f` with $f = 0.25 ran zero times
    // compiled and ten times interpreted — a wrong answer produced by a cast
    // that looked harmless. A float is true when it is not zero, and C++'s own
    // truthiness on an integer is already Raku's.
    std::string uCond(Expr* e, std::vector<std::string>& pre) {
        if (uNodeType(e) == LT::STR) return "";
        if (uNodeType(e) == LT::F64) {
            std::string v = uExpr(e, LT::F64, pre);
            return v.empty() ? v : "((" + v + ") != 0.0)";
        }
        return uExpr(e, LT::I64, pre);
    }

    // An expression, as a C++ rvalue of lane type `want`. `into` collects the
    // statements an overflow check needs; expressions themselves stay pure.
    std::string uExpr(Expr* e, LT want, std::vector<std::string>& pre) {
        switch (e->kind) {
            case NK::IntLit:
                return uCast(std::to_string(static_cast<IntLit*>(e)->v) + "LL", LT::I64, want);
            case NK::StrLit: case NK::InterpStr: {
                std::string text;
                if (want != LT::STR || !uStrLit(e, &text)) return "";
                std::string t = gensym("__us");
                pre.push_back("static const std::string " + t + " = " + cesc(text) + ";");
                return t;
            }
            case NK::NumLit: {
                std::ostringstream o;
                o.precision(17);
                o << std::scientific << static_cast<NumLit*>(e)->v;
                return uCast("(" + o.str() + ")", LT::F64, want);
            }
            case NK::VarExpr: {
                std::string nm; uScalar(e, nm);
                return uCast(uLocal_[nm], uType_[nm], want);
            }
            case NK::Unary: {
                auto* u = static_cast<Unary*>(e);
                if (u->op == "!") {
                    std::string c = uCond(u->operand.get(), pre);
                    if (c.empty()) return c;
                    return uCast("(!(" + c + "))", LT::I64, want);
                }
                if (u->op == "+") return uExpr(u->operand.get(), want, pre);
                if (u->op == "-") {
                    LT t = uNodeType(u->operand.get());
                    if (t == LT::F64) return uCast("(-(" + uExpr(u->operand.get(), LT::F64, pre) + "))", LT::F64, want);
                    std::string a = uExpr(u->operand.get(), LT::I64, pre), tv = gensym("__ut");
                    // (a goto, as every bail is: a break left only the innermost
                    // loop, and the ones around it ran on a value already abandoned)
                    pre.push_back("long long " + tv + "; if (rakupp::sub_ovf(0LL, " + a + ", &" + tv + ")) { "
                                  + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                    return uCast(tv, LT::I64, want);
                }
                // ++ / -- in expression position: the statement form is handled
                // by uStmt; here it is the value AFTER the step (prefix) which
                // v1 does not distinguish, so refuse rather than guess.
                return "";
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(e);
                const std::string& op = b->op;
                if (op == "&&" || op == "||") {
                    // The right side's checks (an overflow, a zero divisor) run
                    // only when Raku evaluates that side: hoisted ahead of the
                    // whole condition, `$d != 0e0 && 1e0 / $d > 1e0` left the
                    // lane on every zero `$d` it was written to step around.
                    std::vector<std::string> rpre;
                    std::string l = uCond(b->lhs.get(), pre), r = uCond(b->rhs.get(), rpre);
                    if (l.empty() || r.empty()) return "";
                    if (rpre.empty()) return "((" + l + ") " + op + " (" + r + "))";
                    std::string tv = gensym("__ut");
                    pre.push_back("bool " + tv + " = (" + l + ");");
                    pre.push_back(std::string("if (") + (op == "&&" ? "" : "!") + tv + ") {");
                    for (auto& p : rpre) pre.push_back(p);
                    pre.push_back(tv + " = (" + r + ");");
                    pre.push_back("}");
                    return "(" + tv + ")";
                }
                if (uStrOp(op)) {
                    // the Str lane: the interpreter's answers for two plain Strs
                    // (a byte compare is code-point order; see rtLaneCat for `~`)
                    std::string a = uExpr(b->lhs.get(), LT::STR, pre);
                    std::string c = a.empty() ? a : uExpr(b->rhs.get(), LT::STR, pre);
                    if (c.empty()) return "";
                    if (op == "~") return want == LT::STR ? "rtLaneCat(" + a + ", " + c + ")" : "";
                    std::string r = op == "eq" ? "((" + a + ") == (" + c + "))"
                                  : op == "ne" ? "((" + a + ") != (" + c + "))"
                                  : "((" + a + ").compare(" + c + ") " +
                                        (op == "lt" ? "<" : op == "gt" ? ">" : op == "le" ? "<=" : ">=") + " 0)";
                    return uCast(r, LT::I64, want);
                }
                if (want == LT::STR) return "";
                LT lt = uNodeType(b->lhs.get()), rt = uNodeType(b->rhs.get());
                LT operandT = (lt == LT::F64 || rt == LT::F64) ? LT::F64 : LT::I64;
                static const std::set<std::string> cmp = {"<", "<=", ">", ">=", "==", "!="};
                std::string a = uExpr(b->lhs.get(), operandT, pre);
                std::string c = uExpr(b->rhs.get(), operandT, pre);
                // (an operand the lane refuses — `++$c` as a value — refuses the whole)
                if (a.empty() || c.empty()) return "";
                if (cmp.count(op)) return "((" + a + ") " + op + " (" + c + "))";
                if (op == "**") {
                    // the interpreter's answers: pow() for a Num, and an exact
                    // Int power, whose Rat (a negative exponent) or BigInt leaves
                    // the lane; a Num power that underflows to zero is a Failure
                    std::string tv = gensym("__ut");
                    if (operandT == LT::F64) {
                        std::string x = gensym("__ut"), y = gensym("__ut");
                        pre.push_back("const double " + x + " = " + a + ", " + y + " = " + c + ";");
                        pre.push_back("const double " + tv + " = std::pow(" + x + ", " + y + "); if (" + tv
                                    + " == 0 && " + x + " != 0 && !std::isnan(" + x + ") && std::isfinite(" + y
                                    + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                        return uCast(tv, LT::F64, want);
                    }
                    pre.push_back("long long " + tv + "; if (rakupp::pow_ovf(" + a + ", " + c + ", &" + tv
                                + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                    return uCast(tv, LT::I64, want);
                }
                if (op == "min" || op == "max") {
                    if (operandT != LT::I64) return "";
                    std::string x = gensym("__ut"), y = gensym("__ut");
                    pre.push_back("const long long " + x + " = " + a + ", " + y + " = " + c + ";");
                    return uCast("(" + x + (op == "min" ? " < " : " > ") + y + " ? " + x + " : " + y + ")", LT::I64, want);
                }
                if (operandT == LT::F64) {
                    // IEEE 754 has no overflow trap, but x/0 is not Inf to Raku:
                    // rtSlash hands a zero divisor (-0e0 too) to applyArith,
                    // whose answer is a Failure, so it leaves the lane
                    if (op == "/") {
                        std::string y = gensym("__ut");
                        pre.push_back("const double " + y + " = " + c + "; if (" + y + " == 0.0) { "
                                    + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                        return uCast("((" + a + ") / " + y + ")", LT::F64, want);
                    }
                    return uCast("((" + a + ") " + op + " (" + c + "))", LT::F64, want);
                }
                if (op == "%") {           // rtMod's int case: floored, and 0 leaves the lane
                    std::string tv = gensym("__ut");
                    pre.push_back("if ((" + c + ") == 0) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                    pre.push_back("long long " + tv + " = (" + a + ") % (" + c + "); if (" + tv
                                + " != 0 && ((" + tv + " < 0) != ((" + c + ") < 0))) " + tv + " += (" + c + ");");
                    return uCast(tv, LT::I64, want);
                }
                std::string ovf = op == "+" ? "add_ovf" : op == "-" ? "sub_ovf" : op == "*" ? "mul_ovf" : "";
                if (ovf.empty()) return "";
                std::string tv = gensym("__ut");
                pre.push_back("long long " + tv + "; if (rakupp::" + ovf + "(" + a + ", " + c + ", &" + tv
                            + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                return uCast(tv, LT::I64, want);
            }
            case NK::Index: {   // a word of a packed Num array; out of range leaves the lane
                std::string an, k = uWordAt(e, an, pre);
                return k.empty() || want == LT::STR ? "" : uCast("rtWordN(" + uArr_[an].first + ", " + k + ")", LT::F64, want);
            }
            default: return "";
        }
    }
    // The subscript of a word `@a[I]` the lane holds, checked against the
    // array's length (a bail past it: the boxed loop answers): a C++ local
    std::string uWordAt(Expr* e, std::string& an, std::vector<std::string>& pre) {
        auto* ix = static_cast<Index*>(e);
        if (!uWordIndex(e, an) || !uArr_.count(an) || uNodeType(ix->index.get()) != LT::I64) return "";
        std::string k = uExpr(ix->index.get(), LT::I64, pre), tv = gensym("__ut");
        if (k.empty()) return "";
        pre.push_back("const long long " + tv + " = " + k + "; if ((unsigned long long)" + tv + " >= " +
                      uArr_[an].second + ") { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
        return tv;
    }

    // The settled lane type of a node, for choosing operand width. The fixpoint
    // has already run, so this is a plain read.
    LT uNodeType(Expr* e) {
        if (!e) return LT::I64;
        switch (e->kind) {
            case NK::NumLit: return LT::F64;
            case NK::IntLit: return LT::I64;
            case NK::StrLit: case NK::InterpStr: return LT::STR;
            case NK::VarExpr: { std::string nm; if (!uScalar(e, nm)) return LT::I64;
                                auto it = uType_.find(nm); return it == uType_.end() ? LT::I64 : it->second; }
            case NK::Unary: { auto* u = static_cast<Unary*>(e);
                              if (u->op == "!") return LT::I64;
                              return uNodeType(u->operand.get()); }
            case NK::Binary: { auto* b = static_cast<Binary*>(e);
                if (uStrOp(b->op)) return b->op == "~" ? LT::STR : LT::I64;
                static const std::set<std::string> cmp = {"<","<=",">",">=","==","!=","&&","||"};
                if (cmp.count(b->op)) return LT::I64;
                if (b->op == "/") return LT::F64;
                if (b->op == "%") return LT::I64;
                return (uNodeType(b->lhs.get()) == LT::F64 || uNodeType(b->rhs.get()) == LT::F64)
                           ? LT::F64 : LT::I64; }
            case NK::Index: return LT::F64;   // a word (uWordAt)
            case NK::Assign: { auto* a = static_cast<Assign*>(e); std::string nm;
                               if (a->target && a->target->kind == NK::Index) return LT::F64;
                               if (!uScalar(a->target.get(), nm)) return LT::I64;
                               auto it = uType_.find(nm); return it == uType_.end() ? LT::I64 : it->second; }
            default: return LT::I64;
        }
    }

    // A statement, emitted against the lane locals. Returns false if anything
    // could not be emitted, which abandons the whole lane.
    bool uStmt(Stmt* st, int ind) {
        switch (st->kind) {
            case NK::EmptyStmt: return true;
            case NK::LastStmt:  line(ind, "break;");    return true;
            case NK::NextStmt:  line(ind, "continue;"); return true;
            case NK::ExprStmt: {
                Expr* e = static_cast<ExprStmt*>(st)->e.get();
                if (!e) return true;
                return uSideEffect(e, ind);
            }
            case NK::Block: {
                line(ind, "{");
                for (auto& x : static_cast<Block*>(st)->stmts) if (!uStmt(x.get(), ind + 1)) return false;
                line(ind, "}");
                return true;
            }
            case NK::IfStmt: {
                auto* f = static_cast<IfStmt*>(st);
                // `if / elsif / else` becomes NESTED if-else, because an elsif's
                // own condition may need overflow checks emitted as statements
                // and those cannot live inside an `else if (...)` header.
                int depth = 0;
                bool first = true;
                for (auto& br : f->branches) {
                    std::vector<std::string> pre;
                    std::string c = uCond(br.first.get(), pre);
                    if (c.empty()) return false;
                    int k = ind + depth;
                    for (auto& p2 : pre) line(k, p2);
                    line(k, "if (" + std::string(first && f->isUnless ? "!(" + c + ")" : c) + ") {");
                    for (auto& x : br.second->stmts) if (!uStmt(x.get(), k + 1)) return false;
                    line(k, "} else {");
                    depth++;
                    first = false;
                }
                if (f->elseBlock)
                    for (auto& x : f->elseBlock->stmts) if (!uStmt(x.get(), ind + depth)) return false;
                for (int i = depth; i > 0; i--) line(ind + i - 1, "}");
                return true;
            }
            case NK::WhileStmt: {
                auto* w = static_cast<WhileStmt*>(st);
                std::vector<std::string> pre;
                std::string c = uCond(w->cond.get(), pre);
                if (c.empty()) return false;
                if (pre.empty()) {
                    line(ind, std::string("while (") + (w->isUntil ? "!(" + c + ")" : c) + ") {");
                } else {
                    line(ind, "for (;;) {");
                    for (auto& p2 : pre) line(ind + 1, p2);
                    line(ind + 1, std::string("if (") + (w->isUntil ? "(" + c + ")" : "!(" + c + ")") + ") break;");
                }
                for (auto& x : w->body->stmts) if (!uStmt(x.get(), ind + 1)) return false;
                line(ind, "}");
                return true;
            }
            case NK::ForStmt: {
                auto* f = static_cast<ForStmt*>(st);
                Expr* rFrom = nullptr; Expr* rTo = nullptr; bool exF = false, exT = false;
                if (!uRangeOf(f, rFrom, rTo, exF, exT)) return false;
                const Param* cp = countedForParam(f);
                std::string tv = cp ? cp->name : f->vars.empty() ? std::string("$_") : f->vars[0];
                std::string lv = uLocal_[tv];
                std::vector<std::string> pre;
                std::string lo = rFrom ? uExpr(rFrom, LT::I64, pre) : std::string("0LL");
                std::string hi = uExpr(rTo, LT::I64, pre);
                if (lo.empty() || hi.empty()) return false;
                std::string lon = gensym("__ulo"), hin = gensym("__uhi");
                line(ind, "{");
                for (auto& p2 : pre) line(ind + 1, p2);
                // The endpoints are read ONCE, as the interpreter reads them, and
                // the exclusive markers are folded in here rather than tested per
                // iteration. Both are guaranteed integers: every leaf of a lane
                // I64 expression is either a literal or a slot guarded rtIntSlot,
                // so the runtime kind test the boxed range loop performs cannot
                // fail here.
                // (an open end steps by one, checked: `^N` of the smallest
                // int64 has no top to stand on)
                line(ind + 1, "long long " + lon + "; if (rakupp::add_ovf(" + lo + ", " + (exF ? "1LL" : "0LL") + ", &" + lon
                            + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                line(ind + 1, "long long " + hin + "; if (rakupp::sub_ovf(" + hi + ", " + (exT ? "1LL" : "0LL") + ", &" + hin
                            + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                line(ind + 1, "for (long long " + lv + " = " + lon + "; " + lv + " <= " + hin + "; " + lv + "++) {");
                for (auto& x : f->body->stmts) if (!uStmt(x.get(), ind + 2)) return false;
                line(ind + 1, "}");
                line(ind, "}");
                return true;
            }
            case NK::GivenStmt: {
                // the topic in its own local; each `when` a test whose match
                // runs the body and jumps to the end of the `given` (its
                // `last` / `next` still reach the loop around it)
                auto* g = static_cast<GivenStmt*>(st);
                const LT t = uType_["$_"];
                const std::string tl = uLocal_["$_"];
                std::vector<std::string> pre;
                std::string v = uExpr(g->topic.get(), t, pre);
                if (v.empty()) return false;
                std::string end = gensym("__ugv");
                line(ind, "{");
                for (auto& p2 : pre) line(ind + 1, p2);
                line(ind + 1, uCType(t) + tl + " = " + v + ";");
                for (auto& x : g->body->stmts) {
                    if (!x || x->kind != NK::WhenStmt) {
                        if (!uStmt(x.get(), ind + 1)) return false;
                        continue;
                    }
                    auto* w = static_cast<WhenStmt*>(x.get());
                    std::vector<std::string> wp;
                    std::string c;
                    if (w->isDefault || !w->cond) c = "true";
                    else if (uTruthExpr(w->cond.get())) c = uCond(w->cond.get(), wp);
                    else if (t == LT::STR) {
                        std::string cv = uExpr(w->cond.get(), LT::STR, wp);
                        if (!cv.empty()) c = "(" + tl + " == " + cv + ")";
                    }
                    else {
                        const LT opT = (t == LT::F64 || uNodeType(w->cond.get()) == LT::F64) ? LT::F64 : LT::I64;
                        std::string cv = uExpr(w->cond.get(), opT, wp);
                        if (!cv.empty()) c = "(" + uCast(tl, t, opT) + " == " + cv + ")";
                    }
                    if (c.empty()) return false;
                    line(ind + 1, "{");
                    for (auto& p2 : wp) line(ind + 2, p2);
                    line(ind + 2, "if (" + c + ") {");
                    for (auto& y : w->body->stmts) if (!uStmt(y.get(), ind + 3)) return false;
                    line(ind + 3, "goto " + end + ";");
                    line(ind + 2, "}");
                    line(ind + 1, "}");
                }
                line(ind + 1, end + ": ;");
                line(ind, "}");
                return true;
            }
            case NK::LoopStmt: {
                auto* l = static_cast<LoopStmt*>(st);
                line(ind, "{");
                if (l->init && !uSideEffect(l->init.get(), ind + 1)) return false;
                std::vector<std::string> pre;
                std::string c = l->cond ? uCond(l->cond.get(), pre) : std::string("true");
                if (c.empty()) return false;
                line(ind + 1, "for (;;) {");
                for (auto& p2 : pre) line(ind + 2, p2);
                line(ind + 2, "if (!(" + c + ")) break;");
                for (auto& x : l->body->stmts) if (!uStmt(x.get(), ind + 2)) return false;
                // The step is emitted at the BOTTOM, so a `continue` from the
                // body would skip it — where a three-clause `for` would run it.
                // A body carrying an unlabelled `next` is therefore refused by
                // the analysis (uHasBareNext), and this is the emission that
                // rule protects.
                if (l->incr && !uSideEffect(l->incr.get(), ind + 2)) return false;
                line(ind + 1, "}");
                line(ind, "}");
                return true;
            }
            default: return false;
        }
    }

    // An expression evaluated for its effect: an assignment, a step, or a comma
    // sequence of them.
    bool uSideEffect(Expr* e, int ind) {
        if (!e) return true;
        if (e->kind == NK::ListExpr) {
            for (auto& it : static_cast<ListExpr*>(e)->items) if (!uSideEffect(it.get(), ind)) return false;
            return true;
        }
        if (e->kind == NK::Unary) {
            auto* u = static_cast<Unary*>(e);
            if (u->op != "++" && u->op != "--") return false;
            std::string nm;
            if (!uScalar(u->operand.get(), nm)) return false;
            std::string lv = uLocal_[nm];
            if (uType_[nm] == LT::F64) { line(ind, lv + (u->op == "++" ? " += 1.0;" : " -= 1.0;")); return true; }
            std::string tv = gensym("__ut");
            line(ind, "long long " + tv + "; if (rakupp::" + (u->op == "++" ? "add_ovf" : "sub_ovf")
                    + "(" + lv + ", 1LL, &" + tv + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
            line(ind, lv + " = " + tv + ";");
            return true;
        }
        if (e->kind != NK::Assign) return false;
        auto* a = static_cast<Assign*>(e);
        std::string nm;
        if (a->target && a->target->kind == NK::Index) {
            // `@a[I] = E`: a Num into the word, what it held logged for a bail
            // (an Int would be stored as one, which unpacks the array: boxed)
            std::vector<std::string> pre;
            if (a->op != "=" || uNodeType(a->value.get()) != LT::F64) return false;
            std::string r = uExpr(a->value.get(), LT::F64, pre);
            std::string an, k = r.empty() ? r : uWordAt(a->target.get(), an, pre);
            if (k.empty() || uUndo_.empty()) return false;
            for (auto& p2 : pre) line(ind, p2);
            line(ind, uUndo_ + ".note(" + uArr_[an].first + " + " + k + "); rtSetWordN(" + uArr_[an].first + ", " + k +
                      ", " + r + ");");
            return true;
        }
        if (!uScalar(a->target.get(), nm)) return false;
        LT t = uType_[nm];
        std::string lv = uLocal_[nm];
        std::vector<std::string> pre;
        std::string rhs;
        if (t == LT::STR) {
            // `$s = $s ~ X` is `$s ~= X`: the same text, without building a new
            // string from all of $s each time (issue #130: 40,000 of them 0.74 s)
            if (a->op == "=" && a->value->kind == NK::Binary &&
                !(a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->declare)) {
                auto* b = static_cast<Binary*>(a->value.get());
                std::string ln, rn;
                // `$s = X ~ $s` cannot grow a std::string at its front: declined,
                // the boxed code prepends into a shared buffer (APPEND-PLAN.md)
                if (b->op == "~" && uScalar(b->rhs.get(), rn) && rn == nm) return false;
                if (b->op == "~" && uScalar(b->lhs.get(), ln) && ln == nm) {
                    std::string x = uExpr(b->rhs.get(), LT::STR, pre);
                    if (x.empty()) return false;
                    for (auto& p2 : pre) line(ind, p2);
                    line(ind, "rtLaneAppend(" + lv + ", " + x + ");");
                    return true;
                }
            }
            rhs = uExpr(a->value.get(), LT::STR, pre);
            if (rhs.empty() || (a->op != "=" && a->op != "~=")) return false;
            for (auto& p2 : pre) line(ind, p2);
            if (a->op == "~=") { line(ind, "rtLaneAppend(" + lv + ", " + rhs + ");"); return true; }
            bool decl = a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->declare
                        && !uEscape_.count(nm);
            line(ind, (decl ? "std::string " : "") + lv + " = " + rhs + ";");
            return true;
        }
        if (a->op == "=") {
            rhs = uExpr(a->value.get(), t, pre);
        } else {
            // `$x op= E` is `$x = $x op E`, and the overflow check belongs to
            // the compound operator exactly as it does to the binary one.
            std::string binop = a->op.substr(0, a->op.size() - 1);
            LT rt = uNodeType(a->value.get());
            LT operandT = (t == LT::F64 || rt == LT::F64) ? LT::F64 : LT::I64;
            std::string r = uExpr(a->value.get(), operandT, pre);
            if (r.empty()) return false;
            // `%` has no float form: C++ refuses `double % double` outright, so
            // this emitted a translation unit that would not compile and took
            // the whole program's native build down with it. The binary `%` is
            // refused by the type pass; the COMPOUND one reaches here instead,
            // and is refused in the one place that sees both widths.
            if (operandT == LT::F64 && binop == "%") return false;
            if (operandT == LT::F64) {
                if (binop == "/") {   // a zero divisor leaves the lane, as the binary `/` does
                    std::string y = gensym("__ut");
                    pre.push_back("const double " + y + " = " + r + "; if (" + y + " == 0.0) { "
                                + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                    r = y;
                }
                rhs = uCast("((" + uCast(lv, t, LT::F64) + ") " + binop + " (" + r + "))", LT::F64, t);
            } else if (binop == "%") {
                std::string tv = gensym("__ut");
                pre.push_back("if ((" + r + ") == 0) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                pre.push_back("long long " + tv + " = " + lv + " % (" + r + "); if (" + tv
                            + " != 0 && ((" + tv + " < 0) != ((" + r + ") < 0))) " + tv + " += (" + r + ");");
                rhs = tv;
            } else {
                std::string ovf = binop == "+" ? "add_ovf" : binop == "-" ? "sub_ovf"
                                : binop == "*" ? "mul_ovf" : "";
                if (ovf.empty()) return false;
                std::string tv = gensym("__ut");
                pre.push_back("long long " + tv + "; if (rakupp::" + ovf + "(" + lv + ", " + r
                            + ", &" + tv + ")) { " + uBail_ + " = true; goto " + uBailLabel_ + "; }");
                rhs = tv;
            }
        }
        if (rhs.empty()) return false;
        for (auto& p2 : pre) line(ind, p2);
        // `my $x = E` declares the C++ local right here, so it is fresh on every
        // iteration exactly as Raku scopes it, and goes out of scope with the
        // block. Everything else assigns an already-declared one.
        bool decl = a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->declare
                    && !uEscape_.count(nm);
        std::string pfx = decl ? (uType_[nm] == LT::F64 ? "double " : "long long ") : "";
        line(ind, pfx + lv + " = " + rhs + ";");
        return true;
    }

    // The driver. Returns true when the loop was emitted as an unboxed lane with
    // its boxed self as the fallback; false leaves the caller to emit as before.
    bool tryUnboxedLoop(Stmt* loop, int ind, const std::function<void()>& emitBoxed) {
        // Under -O always; without it too, as the interpreter's loop kernels
        // (src/IntKernel.cpp) are: a lane is the same guarded, bail-and-rerun
        // shape, and RAKUPP_NO_KERNELS=1 at compile time leaves it to -O alone
        if (!optimize_ && !loopLanesByDefault()) return false;
        if (!loop->label.empty()) return false;

        ULoop U;
        uCollectStmt(loop, U);
        bool arrStores = false;
        for (auto& kv : U.arrs) arrStores = arrStores || kv.second;
        if (!U.ok || U.slots.empty() || (U.written.empty() && !arrStores)) return false;
        for (auto& w : U.written) if (readonlyVars_.count(w)) return false;   // the boxed path refuses it
        if (loop->kind == NK::ForStmt)   // …and so its own read-only variable (forStmt marks it)
            for (auto& v : static_cast<ForStmt*>(loop)->vars) if (U.written.count(v)) return false;

        // A slot DECLARED a float (a `num`/`Num` parameter, a `my num`) is a
        // float slot, read or written. Typed only by what reaches it in the
        // loop, a `num` parameter the loop reads, or a `my num $g` it writes
        // with `$g = -$g`, sat at I64 and failed its rtIntSlot guard on every
        // entry, sending the loop to its boxed form. An `=` of an integer into
        // one is still refused by the type pass, below.
        for (auto& kv : U.slots)
            if (kv.second == LT::I64 && !U.pinned.count(kv.first) &&
                (U.floatDecl.count(kv.first) || floatDeclared(kv.first)))
                kv.second = LT::F64;
        // Fixpoint: widen a slot to F64 the moment anything float reaches it, and
        // re-run until nothing moves. Bounded by the slot count (a slot can only
        // widen once), with a margin.
        for (size_t round = 0; round <= U.slots.size() + 1; round++) {
            bool changed = false;
            uTypeStmt(loop, U, changed);
            if (!U.ok) return false;
            if (!changed) break;
        }
        if (!U.ok) return false;
        for (auto& nd : U.natDecl)
            if (nd.second == 'i' && U.slots[nd.first] == LT::F64) return false;
        // …and an UNTYPED read-only slot every read of which meets a float: it
        // is read as a double whether its box holds a Num or an Int, which is
        // what each of those operators does with an Int (see ULoop::readNodes).
        // No expression changes type: every one it is in was a float already.
        {
            bool unused = false;
            uClassify_ = true;
            uTypeStmt(loop, U, unused);
            uClassify_ = false;
            if (!U.ok) return false;
            for (auto& kv : U.slots) {
                const std::string& n = kv.first;
                if (kv.second != LT::I64 || U.written.count(n) || U.pinned.count(n) || U.topics.count(n) ||
                    U.escapes.count(n) || U.local.count(n))
                    continue;
                auto rn = U.readNodes.find(n);
                if (rn == U.readNodes.end() || rn->second.empty()) continue;
                bool all = true;
                for (Expr* x : rn->second) if (!U.floatReads.count(x)) { all = false; break; }
                if (all) { kv.second = LT::F64; U.dualRead.insert(n); }
            }
        }

        // Set up the lane's locals. Order matters only for readability, so the
        // map's own (name) order is used, which makes the emitted C++ stable
        // across runs.
        uLocal_.clear(); uType_.clear(); uEscape_.clear();
        std::vector<std::string> names;      // the SLOTS: guarded, unboxed, stored back
        std::vector<std::string> esc;        // header `my`s: declared up front, not guarded
        std::vector<std::string> escStore;   // ...and of those, the ones that outlive the lane
        for (auto& kv : U.slots) {
            uType_[kv.first] = kv.second;
            uLocal_[kv.first] = gensym("__u");
            if (U.escapes.count(kv.first)) {
                esc.push_back(kv.first); uEscape_.insert(kv.first);
                if (U.escapeStore.count(kv.first)) escStore.push_back(kv.first);
            }
            else if (!U.local.count(kv.first)) names.push_back(kv.first);
        }
        if (names.empty() && escStore.empty() && !arrStores) return false;  // nothing outside the loop to speed up
        uBail_ = gensym("__ubail");
        uBailLabel_ = gensym("__ubl");
        std::string ok = gensym("__ulane");

        // Emit into a buffer first: the body may still refuse (an expression the
        // analysis admitted but the emitter cannot write), and a half-written
        // lane must not reach the output.
        std::ostringstream saved;
        saved.swap(out);
        bool good = true;

        line(ind, "{ bool " + ok + " = false; do { // -O unboxed loop lane (UNBOX-PLAN.md)");
        std::vector<std::string> guards;
        for (auto& n : names) {
            if (U.dualRead.count(n)) {   // a Num, or an Int read as one
                guards.push_back("(rtNumSlot(" + varRef(n) + ") || rtIntBox(" + varRef(n) + "))");
                continue;
            }
            guards.push_back(std::string(uType_[n] == LT::F64 ? "rtNumSlot(" : uType_[n] == LT::STR ? "rtStrSlot("
                                                                                       : "rtIntSlot(") + varRef(n) + ")");
        }
        if (!guards.empty()) line(ind + 1, "if (!(" + joinAnd(guards) + ")) break;");
        // each array read or written by word: a live packed body of Nums,
        // checked once here (nothing in the lane can unpack it), and the
        // words' place and length kept in locals; a store's undo log
        uArr_.clear(); uUndo_.clear();
        if (arrStores) { uUndo_ = gensym("__uu"); line(ind + 1, "RtWordUndo " + uUndo_ + ";"); }
        for (auto& kv : U.arrs) {
            const std::string p = gensym("__uw"), n = gensym("__un");
            uArr_[kv.first] = {p, n};
            line(ind + 1, "int64_t* " + p + " = nullptr; size_t " + n + " = 0; if (!rtNumWords(RT, " + varRef(kv.first) +
                          ", " + p + ", " + n + ", " + (kv.second ? "true" : "false") + ")) break;");
            if (kv.second) line(ind + 1, uUndo_ + ".add(" + p + ", " + n + ");");
        }
        for (auto& n : names) {
            if (U.dualRead.count(n)) {
                line(ind + 1, std::string(uCType(LT::F64)) + uLocal_[n] + " = " + varRef(n) + ".t == VT::Num ? " +
                              varRef(n) + ".n : (double)" + varRef(n) + ".i;");
                continue;
            }
            line(ind + 1, std::string(uCType(uType_[n])) + uLocal_[n] + (uType_[n] == LT::STR ? "(" + varRef(n) + ".s.str());"
                        : " = " + varRef(n) + (uType_[n] == LT::F64 ? ".n;" : ".i;")));
        }
        // A header `my` is declared here rather than where it is written, so the
        // store-back after the loop can still see it. Its value on the way in is
        // never read: the header assigns it before anything else runs.
        for (auto& n : esc)
            line(ind + 1, std::string(uCType(uType_[n])) + uLocal_[n]
                        + (uType_[n] == LT::F64 ? " = 0.0;" : uType_[n] == LT::STR ? ";" : " = 0;"));
        // The ENTRY snapshot. An integer operation that overflows leaves the
        // lane mid-loop, and the boxed loop must then run from a state it can
        // re-derive — so the whole thing is rewound to the loop's entry and the
        // boxed emission runs the loop from scratch. Redoing work is the right
        // trade here: an overflow is rare, and the alternative (resuming the
        // boxed loop mid-flight) has to reproduce the exact point a bail
        // happened, which is where this kind of pass gets its wrong answers.
        // Every lane gets it, not only one holding an I64 slot: a Num `/` with a
        // zero divisor and a Num `**` that underflows bail too, and a bail with
        // no landing fell through to the commit — the loop counted as finished,
        // with the values it held at the bail. Where nothing can bail, the C++
        // compiler drops the snapshot and the pad as dead code.
        std::vector<std::string> entry;
        for (auto& n : names) {
            std::string e = gensym("__ue");
            entry.push_back(e);
            // (a Str slot's box is never written before the commit, so
            // it needs no snapshot to be rewound to — nor is a box the
            // loop only reads, which may even hold an Int read as a double)
            if (uType_[n] != LT::STR && U.written.count(n))
                line(ind + 1, std::string(uCType(uType_[n])) + e + " = " + uLocal_[n] + ";");
        }
        line(ind + 1, "bool " + uBail_ + " = false; (void)" + uBail_ + ";");
        if (!uStmt(loop, ind + 1)) good = false;
        // The landing pad. A bail can happen inside any depth of nested loop, so
        // it is a goto and not a break: a break would leave one loop and let the
        // ones outside it carry on with a value the lane already abandoned.
        // Jumping forward to a label in the same block, out of inner scopes, is
        // the one use of goto this codebase has, and it is the correct one.
        line(ind + 1, uBailLabel_ + ": ;");
        line(ind + 1, "if (" + uBail_ + ") {");
        if (!uUndo_.empty()) line(ind + 2, uUndo_ + ".undo();");
        for (size_t i = 0; i < names.size(); i++)
            if (uType_[names[i]] != LT::STR && U.written.count(names[i]))
                line(ind + 2, varRef(names[i]) + (uType_[names[i]] == LT::F64 ? ".n = " : ".i = ") + entry[i] + ";");
        line(ind + 2, "break;");
        line(ind + 1, "}");
        // Only what the loop WRITES is committed: a slot it merely read must not
        // be re-stored, which would be a no-op on a good day and a retyping on a
        // bad one.
        for (auto& n : names)
            if (U.written.count(n)) {
                if (uType_[n] == LT::STR) line(ind + 1, varRef(n) + ".s = std::move(" + uLocal_[n] + ");");
                else line(ind + 1, varRef(n) + (uType_[n] == LT::F64 ? ".n = " : ".i = ") + uLocal_[n] + ";");
            }
        // An escaping name's box may hold anything at all (it was `Value::any()`
        // a moment ago), so this CONSTRUCTS rather than writing a payload under
        // a tag that was never checked. A native (`loop (my int $i …)`) is built
        // as its declaration builds it, tags and all, so that `$i` after the
        // loop is still the native it was declared.
        for (auto& n : escStore) {
            std::string v = (uType_[n] == LT::F64 ? "Value::number(" : uType_[n] == LT::STR
                                 ? "Value::str(std::move(" : "Value::integer(")
                          + uLocal_[n] + (uType_[n] == LT::STR ? "))" : ")");
            if (auto nd = U.natDecl.find(n); nd != U.natDecl.end())
                v = "rtNativeStoreK(" + v + (nd->second == 'n' ? ", 1, \"num\", " : ", 2, \"int\", ") + cesc(n) + ", false)";
            line(ind + 1, varRef(n) + " = " + v + ";");
        }
        line(ind + 1, ok + " = true;");
        line(ind, "} while (0);");
        line(ind, "if (!" + ok + ") {");
        std::string lane = out.str();
        out.str(""); out.clear();
        out.swap(saved);
        if (!good) return false;            // nothing was written; the caller emits as before
        out << lane;
        emitBoxed();
        line(ind, "} }");                   // the fallback, then the scope the lane opened
        return true;
    }

    // Statement-position `$x++` / `$x--` / `++$x` / `--$x` on a plain scalar.
    bool tryLaneIncDec(Unary* u, int ind) {
        if (u->op != "++" && u->op != "--") return false;
        if (u->operand->kind != NK::VarExpr) return false;
        noteVarWrite(u->operand.get());   // (a lane writes without lvalueExpr)
        if (readonlyVars_.count(static_cast<VarExpr*>(u->operand.get())->name)) return false;   // ex() refuses it
        if (!storeOpen(static_cast<VarExpr*>(u->operand.get()), false)) return false;   // (the boxed step checks it)
        std::string lv = laneVar(static_cast<VarExpr*>(u->operand.get()));
        if (lv.empty()) return false;
        std::string ok = gensym("__lok"), t = gensym("__ln");
        std::string ovf = u->op == "++" ? "add_ovf" : "sub_ovf";
        line(ind, "{ bool " + ok + " = false; do { // -O int lane: " + u->op);
        line(ind + 1, "if (!rtIntSlot(" + lv + ")) break;");
        line(ind + 1, "long long " + t + "; if (rakupp::" + ovf + "(" + lv + ".i, 1LL, &" + t + ")) break;");
        line(ind + 1, lv + ".i = " + t + "; " + ok + " = true;");
        line(ind, "} while (0);");
        line(ind, "if (!" + ok + ") { " + ex(u) + "; } }");
        return true;
    }

    // ---- sub definitions ----
    // A parameter whose type the binding enforces: a `$` or sigilless one with
    // a type. Type captures, and Any / Mu (which only refuse Mu, as an untyped
    // parameter does not here), bind as before.
    static bool checkedParam(const Param& p) {
        if (p.type.empty() || p.slurpy || p.invocant || p.isRw || p.typeCapture || p.typeFromCapture ||
            !p.captureName.empty() || (p.sigil != '$' && p.sigil != '\\')) return false;
        // (a lowercase name too — `buf8`, `blob8`, `utf8` or a lowercase class
        // is checked by the interpreter's binder; left out, `sub f(buf8 $b)` took a blob8)
        return p.type != "Any" && p.type != "Mu";
    }
    // the parameter's descriptor, built once (a function-local static)
    std::string typedParamDesc(const Param& p, int ind) {
        std::string pd = gensym("__pd");
        line(ind, "static const Param& " + pd + " = rtParamOf(RtSigParam" + sigRow(p) + ");");
        return pd;
    }
    // the RTB_* code rtBindTyped passes an instance of the parameter's type by
    static const char* typedFastCode(const Param& p) {
        if (p.defConstraint) return "RTB_NONE";
        const std::string& t = p.type;
        return t == "Int" ? "RTB_INT" : t == "Str" || t == "str" ? "RTB_STR"
             : t == "Num" || t == "num" || t == "num64" ? "RTB_NUM"
             : t == "Rat" ? "RTB_RAT" : t == "Bool" ? "RTB_BOOL"
             : t == "int" ? "RTB_MACHINE_INT" : "RTB_NONE";
    }
    static std::string bindTypedExpr(const std::string& got, const std::string& pd, const Param& p) {
        return "rtBindTyped(" + got + ", " + pd + ", " + typedFastCode(p) + ", [&]() -> Interpreter& { return RT; })";
    }
    // Emit binding lines that pull each parameter out of the call's `__a`
    // ValueList — handling positional, named, optional/default, and slurpy.
    // hasSelf: `__a[0]` is the invocant (methods), so positionals start at 1.
    // A named parameter takes the innermost supplied alias. Any other
    // supplied aliases remain available to a named slurpy.
    static std::vector<std::string> namedParamKeys(const Param& p) {
        const bool attr = p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.');
        const std::string bare = p.name.size() > 1 ? p.name.substr(attr ? 2 : 1) : "";
        std::vector<std::string> keys;
        if (p.aliasBoth && !bare.empty()) keys.push_back(bare);
        for (auto alias = p.aliasKeys.rbegin(); alias != p.aliasKeys.rend(); ++alias)
            if (std::find(keys.begin(), keys.end(), *alias) == keys.end()) keys.push_back(*alias);
        const std::string primary = p.namedKey.empty() ? bare : p.namedKey;
        if (std::find(keys.begin(), keys.end(), primary) == keys.end()) keys.push_back(primary);
        return keys;
    }

    void bindParams(const std::vector<Param>& ps, int ind, bool hasSelf, bool checkedMainWhere = false) {
        // The scalar typed binder handles concreteness. A where expression
        // needs its lexical scope, and compiled locals live outside that scope.
        for (const Param& p : ps) {   // (…and a sub-signature, whose names were never declared)
            if (p.whereExpr && !checkedMainWhere)
                unsupported("a `where` constraint on a routine parameter");
            if (p.defConstraint && (p.sigil != '$' || !checkedParam(p) || p.coerce || p.isRaw ||
                                    natParamKind(p.type)))
                unsupported("a :D/:U constraint on this routine parameter");
            if (p.defaultVal && exprMayUseTopic(p.defaultVal.get()))   // (before the routine's own `$_` exists)
                unsupported("a parameter default that reads `$_`");
            if (p.subSig)         unsupported("a sub-signature on a routine parameter");
            if (p.typeCapture || p.typeFromCapture || !p.captureName.empty()) unsupported("a type capture (::T) on a routine parameter");
            if (!p.shapeDims.empty() || (p.named && (p.isRw || p.isRaw))) unsupported("a shaped, or a named `is rw`/`is raw`, routine parameter");
            // (a literal one is checked by a multi's dispatcher alone; elsewhere neither
            // the binder nor the signature (`-> 'greet', $name`, Cro's routes) knew it)
            if (p.litVal && !litBound_) unsupported("a literal parameter outside a multi candidate");
            if (enumKeys.count(p.type.substr(p.type.rfind(':') + 1)) || isCoreEnumMemberName(p.type)) unsupported("an enum member as a parameter");   // (a literal the interpreter binds: memberParam)
        }
        // (only a top-level sub's direct call copies an `is rw` slot back: subDef)
        const bool rwBack = std::exchange(rwDirect_, false);
        size_t pi = hasSelf ? 1 : 0;
        int anon = 0;
        for (const Param& p : ps) {
            // a typed parameter binds through rtBindTyped: its coercion and its
            // type check, as the interpreter binds it
            const bool typed = checkedParam(p);
            std::string pd;
            if (typed) pd = typedParamDesc(p, ind);
            auto typedInit = [&](const std::string& got) { return typed ? bindTypedExpr(got, pd, p) : got; };
            const auto omittedTyped = [&] {
                const std::string typeObject = "Value::typeObj(" + cesc(p.type) + ")";
                return p.defConstraint == 1 ? typedInit(typeObject) : typeObject;
            };
            // …and an `@` or `%` one refuses what its sigil does, when it came, as the binder's (rtSigilArg)
            const std::string sd = (p.sigil == '@' || p.sigil == '%') && !p.slurpy && !p.invocant && !p.isRw && !p.isRaw ? typedParamDesc(p, ind) : "";
            auto sigilled = [&](const std::string& v, const std::string& came) { return sd.empty() ? v : "rtSigilArg(RT, " + v + ", " + sd + ", " + came + ")"; };
            // a param mutated by an inner closure binds as a shared cell (declVar)
            auto bind = [&](const std::string& got) {
                // (`is raw` binds the container as it came; the invocant and a
                // slurpy are never an item)
                const std::string init = p.invocant || p.slurpy || p.isRaw ? got : bindAs(p.sigil, got, natParamKind(p.type), p.isCopy);
                if (p.name.empty()) line(ind, "Value __anon" + std::to_string(anon++) + " = " + init + ";");
                else line(ind, declVar(p.name, init) + ";");
            };
            std::string pos = std::to_string(pi);
            // An ATTRIBUTIVE parameter (`:$!t`, `method set($!x)`, `*%!opts`)
            // binds its local and then assigns the attribute (rtAttrParam), as
            // the interpreter's binder does; `passed` is false only for a
            // named or optional one given nothing and with no default.
            const bool attributive = p.name.size() > 2 && (p.name[1] == '!' || p.name[1] == '.');
            if (attributive && !hasSelf) unsupported("an attributive parameter outside a method");
            auto attrParam = [&](const std::string& passed) {
                if (attributive)
                    line(ind, "rtAttrParam(RT, __self, " + cesc(p.name) + ", " + mangleVar(p.name) + ", " + passed + ");");
            };
            if (p.isRw && !p.named && !p.slurpy && !p.invocant && !p.name.empty()) {
                // `is rw`: bind a reference into the caller-visible ValueList slot;
                // the call site copies it back into the argument's lvalue.
                if (cellVars_.count(p.name)) unsupported("an `is rw` parameter mutated by a closure");
                if (!rwBack) throw CodegenError{"an `is rw` parameter of a routine called through a Code value", /*routineWide=*/true};
                line(ind, "Value& " + mangleVar(p.name) + " = rtPosRef(__a, " + pos + ");");
                pi++;
                continue;
            }
            if (p.invocant) { bind("__self"); continue; }
            if (p.slurpy && p.sigil == '\\' && !p.slurpyKind && !p.name.empty()) {
                // Take the remaining arguments as passed. A single Array is
                // still one positional argument, and named pairs stay named.
                const std::string capture = gensym("__capture");
                line(ind, "ValueList " + capture + ";");
                line(ind, "{");
                line(ind + 1, "size_t skipped = 0;");
                line(ind + 1, "std::map<std::string, Value> named;");
                line(ind + 1, "for (const Value& arg : __a) {");
                line(ind + 2, "if (arg.t == VT::Pair && arg.namedArg) named[arg.s.copyText()] = arg;");
                line(ind + 2, "else if (skipped++ >= " + pos + ") {");
                line(ind + 3, "if (arg.t == VT::Array && arg.arr() && arg.s == \"Slip\") {");
                line(ind + 4, "for (const Value& item : *arg.arr()) " + capture + ".push_back(item);");
                line(ind + 3, "} else " + capture + ".push_back(arg);");
                line(ind + 2, "}");
                line(ind + 1, "}");
                line(ind + 1, "for (auto& entry : named) " + capture + ".push_back(std::move(entry.second));");
                line(ind, "}");
                bind("rtCapture(std::move(" + capture + "), true)");
                continue;
            }
            if (p.slurpy && p.sigil == '%') {
                const std::string remaining = gensym("__named");
                line(ind, "Value " + remaining + " = rtSlurpyNamed(__a);");
                for (const Param& q : ps) {
                    if (!q.named || q.slurpy || q.invocant) continue;
                    const auto keys = namedParamKeys(q);
                    std::string chosen;
                    for (size_t i = 0; i + 1 < keys.size(); ++i)
                        chosen += "rtHasNamed(__a, " + cesc(keys[i]) + ") ? " + cesc(keys[i]) + " : ";
                    line(ind, remaining + ".hash()->erase(" + chosen + cesc(keys.back()) + ");");
                }
                bind("std::move(" + remaining + ")");
                attrParam("true");
                continue;
            }
            if (p.slurpy) {
                bind("rtSlurpyPos(RT, __a, " + pos + (p.sigil == '@' ? ", true, " : ", false, ") +
                     std::to_string((int)p.slurpyKind) + ")");
                attrParam("true");
                continue;
            }
            if (p.named) {
                const auto keys = namedParamKeys(p);
                std::string chain;
                for (size_t i = 0; i + 1 < keys.size(); i++)
                    chain += "rtHasNamed(__a, " + cesc(keys[i]) + ") ? rtNamed(__a, " + cesc(keys[i]) + ") : ";
                std::string lastKey = cesc(keys.back());
                std::string has;   // any of its keys passed
                for (auto& k : keys) has += (has.empty() ? "" : " || ") + std::string("rtHasNamed(__a, ") + cesc(k) + ")";
                if (p.defaultVal) bind(sigilled(typedInit(chain + "(rtHasNamed(__a, " + lastKey + ") ? rtNamed(__a, " + lastKey + ") : (" + ex(p.defaultVal.get()) + "))"), "true"));
                else if (typed)    // an unpassed typed named parameter holds its type object
                    bind("(" + has + ") ? " + typedInit(chain + "rtNamed(__a, " + lastKey + ")") +
                         " : " + omittedTyped());
                else if (p.sigil == '@' || p.sigil == '%')
                    // …and an unpassed `:@a` or `:%h` an empty container of its
                    // type, as a `my Str @a` starts: `sub MAIN(Str :@mode)` given
                    // no --mode had Any, so `@mode.push` died (issue #191)
                    bind("(" + has + ") ? " + sigilled(chain + "rtNamed(__a, " + lastKey + ")", "true") + " : " + declInit(p.type, p.sigil));
                else bind(chain + "rtNamed(__a, " + lastKey + ")");
                attrParam(p.defaultVal ? "true" : has);
                continue;
            }
            if (p.defaultVal) bind(sigilled(typedInit("rtHasPos(__a, " + pos + ") ? rtPos(__a, " + pos + ") : (" + ex(p.defaultVal.get()) + ")"), "true"));
            else if (typed && p.optional)   // …and so does an unpassed typed optional one
                bind("rtHasPos(__a, " + pos + ") ? " + typedInit("rtPos(__a, " + pos + ")") + " : " + omittedTyped());
            else if (p.optional && (!sd.empty() || p.sigil == '&'))   // (an unpassed `@a?` an empty container, as a named one's; `&c?` is (Callable))
                bind("rtHasPos(__a, " + pos + ") ? " + sigilled("rtPos(__a, " + pos + ")", "true") + " : " + declInit(p.type, p.sigil));
            else bind(sigilled(typedInit("rtPos(__a, " + pos + ")"), "true"));
            attrParam(p.defaultVal || !p.optional ? "true" : "rtHasPos(__a, " + pos + ")");
            if (p.name == "$/" || p.name == "$!") boundSpecials.insert(p.name);
            if (p.name.size() > 1 && p.name[0] == '&') codeVars.insert(p.name.substr(1)); // sub bin(&op) — op(...) calls the param
            pi++;
        }
        markParams(ps);
    }

    // ---- classes ----
    std::string methodFn(const std::string& cls, const std::string& meth) {
        // "__" separates: mangleBody never emits two consecutive underscores
        // (each '_' is followed by 2 hex digits), so the boundary is unambiguous.
        return "m_" + mangleBody(cls) + "__" + mangleBody(meth);
    }

    // one body per multi-method candidate: m_Cls_name__K
    std::string methodCandFn(const std::string& cls, const std::string& meth, int k) {
        return methodFn(cls, meth) + "__" + std::to_string(k);
    }

    // The DISPATCH KEY of a declared method. A private `method !name` is keyed
    // `!name` — the same key the interpreter registers (InterpreterModules.cpp: `md->
    // isPrivate ? "!" + mdName : mdName`) and the same one a `self!name` call
    // site emits. Keying both under the bare name made a class with `method
    // !foo` AND `method foo` emit one C++ body twice (a redefinition error out
    // of the generated file), and let `$obj.foo` reach the private one.
    static std::string methodKey(const SubDecl* md) {
        return md->isPrivate ? "!" + md->name : md->name;
    }
    void classMethodDefs(ClassDecl* cd) {
        if (cd->isPackage) unsupported("a package declaration");
        // an indirect ::() name exists only when the declaration RUNS — the
        // AOT path evaluates it; native emission cannot
        if (cd->nameExpr) unsupported("a type with an indirect ::() name");
        for (auto& mp : cd->methods)
            if (mp->nameExpr) unsupported("a method with an indirect ::() name");
        std::map<std::string, int> multiSeq; // per-name candidate counter
        for (auto& mp : cd->methods) {
            SubDecl* md = mp.get(); if (protoNotCandidate(md)) continue;
            const std::string mkey = methodKey(md);
            std::string fname = md->isMulti ? methodCandFn(cd->name, mkey, multiSeq[mkey]++)
                                            : methodFn(cd->name, mkey);
            BodyScope __bs{this, /*closure=*/false};
            lexDirect_.clear();   // a C++ function of its own: no enclosing handle is in reach
            RoutineScope __rs{this, ""};   // (a routine: its `fail` returns from it)
            FrameScope __fs{this}; MagicScope __ms{this, md->body, &md->params};
            std::string saved = self_; struct CurC { std::string& c; std::string s; ~CurC() { c = s; } } __cc{curClass_, std::exchange(curClass_, cd->isRole ? std::string() : cd->name)};
            std::string mbody = capture([&]() {
                line(1, "Value __self = __a.size() > 0 ? __a[0] : Value::any();");
                self_ = "__self";   // (before the binding: a default may read `$!a` or `self`)
                bindParams(md->params, 1, true);
                topics.push_back(routineTopic(&md->params, 1));   // (a method's own `$_`)
                struct PopTopic { Codegen* g; ~PopTopic() { g->topics.pop_back(); } } __pt{this};
                struct OuterR { const SubDecl*& r; const SubDecl* s; ~OuterR() { r = s; } } __or{outerRoutine_, std::exchange(outerRoutine_, md)};
                hoistLexicalSubs(md->body, 1);
                for (size_t i = 0; i < md->body.size(); i++) {
                    Stmt* s = md->body[i].get();
                    if (bodyLeave(md->body, i)) continue;
                    if (i + 1 == md->body.size() && s->kind == NK::ExprStmt)
                        line(1, "return " + retBoxed(static_cast<ExprStmt*>(s)->e.get(),
                                                     tailValue(static_cast<ExprStmt*>(s)->e.get())) + ";");
                    else if (i + 1 == md->body.size() && tailStatement(s, 1)) ;
                    else stmt(s, 1);
                }
                line(1, std::string("return ") + tailFallback(md->body) + ";");
            });
            self_ = saved;
            line(0, "static Value " + fname + "(ValueList& __a) {");
            // (a METHOD body is a ReturnEx boundary too: same rule as bodyDef)
            out << retWrap(md->retType, __ms.pro + (__fs.used() ? "    " + framePrologue() : std::string()) +
                                        "    try {\n" + mbody + "    } " + routineCatch(__fs.used()) + "\n");
            line(0, "}");
        }
    }

    // The multi-method dispatcher emitted below guards on POSITIONAL arity and
    // nominal type, nothing else. Whatever it cannot decide must go to the
    // interpreter rather than be decided WRONGLY — the same call multiDef()
    // already makes for multi subs. Three things it cannot decide:
    //   · a `where` clause or a :D/:U smiley never enters the guard;
    //   · a named parameter is invisible to it, so a candidate with a REQUIRED
    //     named matches a call that passes none and binds it to Any — that is
    //     how `K.new.g` returned "k" where the interpreter returns "k1";
    //   · a candidate declared in an ANCESTOR is unreachable, and in Rakudo a
    //     multi's candidate set spans the MRO (the interpreter defers up the
    //     chain — the parentNext branch in Interpreter::invokeMethod).
    const char* undecidableMulti(ClassDecl* cd, const std::string& mname,
                                 const std::vector<SubDecl*>& cands) {
        for (SubDecl* c : cands)
            for (auto& pp : c->params) {
                if (pp.whereExpr || pp.defConstraint) return "a where/:D constraint";
                if (pp.named && !pp.slurpy)           return "a named parameter";
            }
        if (nativeWidthTie(cands)) return "natives of one family and two widths"; if (multiDefers(cands)) return "a candidate that defers (`callsame`, `nextsame`, …)";
        if (multiOptionalOverlap(cands)) return "candidates an optional parameter lets take the same call";
        bool unknown = false;
        if (ancestorDeclares(cd, mname, classDecls_, unknown)) return "a candidate in a parent class";
        if (unknown) return "a parent class this compilation cannot see";
        return nullptr;
    }

    void classRegister(ClassDecl* cd) {
        if (std::string why = classRefusal(cd, classNames); !why.empty() || !(why = coreDeferRefusal(cd, classDecls_)).empty()) unsupported(why);
        std::string ci = gensym("ci");
        line(1, "{ auto " + ci + " = std::make_shared<ClassInfo>(); " + ci + "->name = " + cesc(cd->name) + ";");
        if (!cd->repr.empty()) line(1, "  " + ci + "->repr = " + cesc(cd->repr) + ";");   // `is repr('CStruct')`, as the interpreter's
        if (!cd->pod.empty())    // `#| …` on the class: `C.WHY`
            line(1, "  " + ci + "->pod = " + cesc(cd->pod) + "; " + ci + "->podTrail = " + cesc(cd->podTrail) + ";");
        if (!cd->parent.empty())
            line(1, "  { auto __p = RT.classes_.find(" + cesc(cd->parent) + "); if (__p != RT.classes_.end()) " + ci + "->parent = __p->second;" +
                    (classNames.count(cd->parent) ? std::string() : " else " + ci + "->nativeParent = " + cesc(cd->parent) + ";") + " }");   // (`is Cool`: as declared)
        for (auto& a : cd->attrs) {
            std::string d = "  { ClassAttr __at; __at.name = " + cesc(a.name) + "; __at.sigil = '"
                          + std::string(1, a.sigil) + "'; __at.pub = " + (a.pub ? "true" : "false")
                          + "; __at.rw = " + (a.rw ? "true" : "false") + ";";
            if (!a.type.empty()) d += " __at.type = RT.resolveAttrTypeAlias(" + cesc(a.type) + ", " + cesc(cd->name) + ");";   // (`Cursor` is Match, as declared)
            if (a.required)          // `is required("why")`: .new checks it, as for an interpreted class
                d += " __at.required = true;" + (a.requiredWhy.empty() ? std::string()
                                                 : " __at.requiredWhy = " + cesc(a.requiredWhy) + ";");
            if (!a.pod.empty())      // `has $.x; #= …`: the Attribute's .WHY
                d += " __at.pod = " + cesc(a.pod) + "; __at.podTrail = " + cesc(a.podTrail) +
                     "; __at.declLine = " + std::to_string(a.declLine) + ";";
            // A default is computed for EACH instance, as interpreted (`has $.s = []`
            // was one Array for every object, `has $.id = next-id()` one id, and
            // `has @.g = @g` what @g held before it was assigned). Only a literal
            // is its value once: that is what the plain fill stores without a call.
            if (a.def) {
                const Expr* de = a.def.get();
                if (de->kind == NK::Unary && !static_cast<const Unary*>(de)->postfix &&
                    (static_cast<const Unary*>(de)->op == "-" || static_cast<const Unary*>(de)->op == "+") &&
                    static_cast<const Unary*>(de)->operand)
                    de = static_cast<const Unary*>(de)->operand.get();
                const bool literal = de->kind == NK::IntLit || de->kind == NK::NumLit || de->kind == NK::StrLit ||
                                     de->kind == NK::BoolLit || de->kind == NK::AllomorphLit;
                d += literal ? " __at.hasDefVal = true; __at.defVal = " + ex(a.def.get()) + ";"
                             : " __at.buildFn = Value::closure([=](ValueList&)->Value{ return " + ex(a.def.get()) + "; });";
            }
            d += " " + ci + "->attrs.push_back(__at); }";
            line(1, d);
        }
        {
            std::map<std::string, std::vector<SubDecl*>> multis;
            std::map<std::string, int> seq;
            for (auto& mp : cd->methods) {
                if (protoNotCandidate(mp.get())) { multis[methodKey(mp.get())]; continue; } if (mp->isMulti) { multis[methodKey(mp.get())].push_back(mp.get()); continue; }
                line(1, "  " + ci + "->methods[" + cesc(methodKey(mp.get())) + "] = " + withPod(asSubmethod("([&]()->Value{ Value _c = Value::closure(" +   // (marked a user's, so
                        methodFn(cd->name, methodKey(mp.get())) + "); _c.code()->ciM().compiledMethod = true;" +   // a list's .gist asks it:
                        " return _c; }())", mp.get()), mp.get()) + ";");   // objMethodStrHook)
            }
            for (auto& kv : multis) {
                if (const char* why = undecidableMulti(cd, kv.first, kv.second))
                    unsupported(std::string("a multi method with ") + why +
                                " (" + cd->name + "." + kv.first + ")");
                // dispatcher: try candidates in declaration order; arity floor from
                // required params (excluding self), ceiling unless slurpy; typed/literal
                // params guard with rtTypeMatch/eqv
                std::string d = "  " + ci + "->methods[" + cesc(kv.first) + "] = Value::closure([](ValueList& __a)->Value{ size_t __n = __a.size() > 0 ? rtPosCount(__a, 1) : 0;";
                // (the candidates with NATIVE parameters first, as multiDef orders them)
                std::vector<size_t> order(kv.second.size());
                for (size_t k = 0; k < order.size(); k++) order[k] = k;
                std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) {
                    return natParamCount(kv.second[x]) > natParamCount(kv.second[y]);
                });
                for (size_t k : order) {
                    SubDecl* c = kv.second[k];
                    size_t req = 0, opt = 0; bool slurpy = false;
                    for (auto& pp : c->params) {
                        if (pp.invocant) continue;
                        if (pp.slurpy) { slurpy = true; continue; }
                        if (pp.named) continue;
                        if (pp.defaultVal || pp.optional) opt++;
                        else req++;
                    }
                    std::string guard = "__n >= " + std::to_string(req);
                    if (!slurpy) guard += " && __n <= " + std::to_string(req + opt);
                    size_t pi = 1; // positional index; __a[0] is self, so start at 1 (matches bindParams)
                    for (auto& pp : c->params) {
                        if (pp.invocant || pp.slurpy || pp.named) continue;
                        if (const char nk = natParamKind(pp.type))
                            guard += " && rtNatArg(rtPos(__a, " + std::to_string(pi) + "), '" + nk + "')";
                        else if (!pp.type.empty())
                            guard += " && rtTypeMatch(rtPos(__a, " + std::to_string(pi) + "), " + cesc(pp.type) + ")";
                        pi++;
                    }
                    d += " if (" + guard + ") return " + methodCandFn(cd->name, kv.first, (int)k) + "(__a);";
                }
                std::string cl;   // (no candidate: the interpreter's exception, from the candidates' signatures)
                for (size_t k = 0; k < kv.second.size(); k++)
                    cl += (k ? ", " : "") + sigWrap("Value::closure(" + methodCandFn(cd->name, kv.first, (int)k) + ")",
                                                    kv.second[k]->params, kv.first, kv.second[k]->retType, 0u);
                const bool muNew = kv.first == "new" && std::none_of(cd->methods.begin(), cd->methods.end(), [](auto& q) { return q->isProto && q->name == "new"; });   // (Mu's is one more candidate)
                d += muNew ? std::string(" ValueList __r; for (size_t __i = 1; __i < __a.size(); __i++) __r.push_back(__a[__i]); return RT.methodCall(__a[0], \"new\", std::move(__r), nullptr, true); });") : " RT.rtMultiNoMatch(" + cesc(kv.first) + ", ValueList{" + cl + "}, __a, " + cesc(cd->name) + "); });";
                line(1, d);
            }
        }
        if (cd->isGrammar) { // grammar rules are pattern strings — the embedded engine runs them
            line(1, "  " + ci + "->isGrammar = true;");
            // same implicit ancestor the interpreter gives a parentless grammar
            if (cd->parent.empty())
                line(1, "  if (!" + ci + "->parent && " + ci + "->nativeParent.empty()) " + ci + "->nativeParent = \"Grammar\";");
            auto strs = [&](const std::vector<std::string>& v) { std::string l = "std::vector<std::string>{"; for (size_t k = 0; k < v.size(); k++) l += (k ? ", " : "") + cesc(v[k]); return l + "}"; };
            for (auto& r : cd->rules) {
                requireRuleSeesNoNativeVar(r.pattern, "a grammar rule (" + cd->name + "." + r.name + ")");
                // `token t:sym(EXPR)`: the interpreter evaluates the name when it installs the grammar
                if (r.name.find(":sym<\x02") != std::string::npos) unsupported("a grammar rule named by :sym(EXPR)");
                // (as the interpreter installs it: a `multi token e(0)`'s literal candidates too)
                line(1, "  " + ci + "->installRule(" + cesc(r.name) + ", " + cesc(r.pattern) + ", " + cesc(r.kind) + ", " + strs(r.params) + ", " + strs(r.lits) + ");");
            }
        }
        line(1, "  RT.classes_[" + cesc(cd->name) + "] = " + ci + "; }");
        // The class BODY's `my` initialisers. The variables were hoisted to
        // globals in the pre-pass; run their initialisers here, at registration
        // time — the interpreter runs a class body when the declaration runs,
        // which is likewise before the program body. atTopLevel_ makes the
        // assign() path target the global rather than declaring a C++ local
        // that would immediately go out of scope.
        bool savedTop = atTopLevel_;
        atTopLevel_ = true;
        for (auto& bs : cd->body)
            if (bs->kind == NK::ExprStmt) stmt(bs.get(), 1);
        atTopLevel_ = savedTop;
    }

    // Emit the statements of a sub body (last ExprStmt becomes the return value).
    // A routine's OWN `$_` (Rakudo gives every routine one): its `$_` parameter,
    // or a fresh undefined one, so `$_` in its body never reads the caller's or
    // the mainline's, and a write to it stays in the routine. The caller pushes
    // it on `topics` for the body and pops it after.
    std::string routineTopic(const std::vector<Param>* ps, int ind) {
        if (ps) for (auto& p : *ps) if (p.name == "$_") return mangleVar("$_");
        std::string t = gensym("v__rt");
        line(ind, "Value " + t + " = Value::any(); (void)" + t + ";");
        return t;
    }
    // (the topic in force here: `$_` read in this scope)
    std::string curTopicExpr() const { return topics.empty() ? "RT.dynVar(\"$_\")" : topics.back(); }

    // Give a routine's LEAVE access to ordinary scalar lexicals even if an
    // early exit prevents their initializers from running.
    std::set<const VarExpr*> hoistLeaveLocals(const std::vector<StmtPtr>& body, int ind) {
        std::set<std::string> reads;
        std::function<void(Node*)> read = [&](Node* n) {
            if (!n) return;
            if (n->kind == NK::VarExpr) {
                auto* v = static_cast<VarExpr*>(n);
                if (!v->declare) reads.insert(v->name);
            }
            forEachAstChild(n, read);
        };
        std::set<const VarExpr*> early;
        for (auto it = body.rbegin(); it != body.rend(); ++it) {
            Stmt* s = it->get();
            if (isLeaveBlock(s)) { read(s); continue; }
            if (reads.empty() || s->kind != NK::ExprStmt) continue;
            Expr* e = static_cast<ExprStmt*>(s)->e.get();
            if (!e || e->kind != NK::Assign) continue;
            auto* a = static_cast<Assign*>(e);
            if (a->op != "=" || !a->target || a->target->kind != NK::VarExpr) continue;
            auto* v = static_cast<VarExpr*>(a->target.get());
            const auto& d = v->d();
            if (!v->declare || v->name.size() < 2 || v->name[0] != '$' ||
                !nameLetterAt(v->name, 1) || !reads.count(v->name) ||
                d.declScope != "my" || !d.declType.empty() || d.declDynamic ||
                d.declDefault || d.declShape || d.declSmiley || d.declHasWhere) continue;
            if (hoisted.insert(v->name).second)
                line(ind, declVar(v->name, "Value::any()") + ";");
            early.insert(v);
        }
        return early;
    }

    // A routine that initializes a state and returns it needs one slot per
    // compiled routine. Claim initialization before evaluating the RHS:
    // reentry reads the default and an exception leaves it in the slot.
    bool emitStateTail(const std::vector<StmtPtr>& body) {
        if (moduleMode_ || body.size() != 2 || body[0]->kind != NK::ExprStmt ||
            body[1]->kind != NK::ExprStmt) return false;
        auto* init = static_cast<ExprStmt*>(body[0].get())->e.get();
        auto* tail = static_cast<ExprStmt*>(body[1].get())->e.get();
        if (init->kind != NK::Assign || tail->kind != NK::VarExpr) return false;
        auto* a = static_cast<Assign*>(init);
        if (a->op != "=" || a->containerSigil || a->target->kind != NK::VarExpr) return false;
        auto* v = static_cast<VarExpr*>(a->target.get());
        const auto* read = static_cast<VarExpr*>(tail);
        const auto& d = v->d();
        if (!v->declare || read->declare || read->name != v->name || read->viaPseudoPkg ||
            d.declScope != "state" || d.stateInParens || !d.declType.empty() || d.declShape ||
            d.declDynamic || d.declSmiley || d.declWhereExpr || d.declHasWhere ||
            v->name.size() < 2 || !nameLetterAt(v->name, 1) ||
            (v->name[0] != '$' && v->name[0] != '@') || v->name.rfind("$anon--state--", 0) == 0)
            return false;
        refuseDeclTraits(v, true);
        bool readsState = false;
        std::function<void(Node*)> scan = [&](Node* n) {
            if (!n || readsState) return;
            if (n->kind == NK::VarExpr && static_cast<VarExpr*>(n)->name == v->name) readsState = true;
            else forEachAstChild(n, scan);
        };
        scan(a->value.get());
        if (readsState) return false;
        const std::string value = coerceFor(v, exArg(a->value.get()), a->value.get());
        line(1, "static std::mutex __stateMutex;");
        line(1, "static bool __stateClaimed = false;");
        line(1, "static Value __stateValue = " + declInit("", v->name[0]) + ";");
        line(1, "{");
        line(2, "std::lock_guard<std::mutex> __guard(__stateMutex);");
        line(2, "if (__stateClaimed) return __stateValue;");
        line(2, "__stateClaimed = true;");
        line(1, "}");
        line(1, "Value __stateInit = " + value + ";");
        line(1, "std::lock_guard<std::mutex> __guard(__stateMutex);");
        line(1, "__stateValue = std::move(__stateInit);");
        line(1, "return __stateValue;");
        return true;
    }

    void emitBody(const std::vector<StmtPtr>& body, const std::vector<Param>* ps = nullptr) {
        topics.push_back(routineTopic(ps, 1));
        struct PopTopic { Codegen* g; ~PopTopic() { g->topics.pop_back(); } } __pt{this};
        if (emitStateTail(body)) return;
        if (emitCatchSequence(body, 1)) return;
        hoistLexicalSubs(body, 1);
        const auto earlyLocals = hoistLeaveLocals(body, 1);
        for (size_t i = 0; i < body.size(); i++) {
            Stmt* s = body[i].get();
            if (bodyLeave(body, i, earlyLocals)) continue;
            if (i + 1 == body.size() && s->kind == NK::ExprStmt)
                line(1, "return " + retBoxed(static_cast<ExprStmt*>(s)->e.get(), tailExpr(static_cast<ExprStmt*>(s))) + ";");
            else if (i + 1 == body.size() && tailStatement(s, 1)) ;
            else { if (i + 1 == body.size() && s->kind == NK::ForStmt && !static_cast<ForStmt*>(s)->asExpr && static_cast<ForStmt*>(s)->body && !static_cast<ForStmt*>(s)->body->stmts.empty()) unsunkStmt_ = static_cast<ForStmt*>(s)->body->stmts.back().get(); stmt(s, 1); }
        }
        line(1, std::string("return ") + tailFallback(body) + ";");
    }
    // Emit a sub/candidate body given its C++ function name.
    void bodyDef(const std::string& fnName, const std::vector<Param>& ps, const std::vector<StmtPtr>& body, bool fast = false,
                 const std::string& kernelName = "", const std::string& retType = "", bool checkedMainWhere = false) {
        // (planNative: after the binding, the native function's call is the body)
        const std::string nrSub = std::exchange(nrWrapFor_, std::string());
        const std::string nrw = nrSub.empty() ? std::string() : nrWrapper(nrSub, ps);
        BodyScope __bs{this, /*closure=*/false};
        lexDirect_.clear();   // a C++ function of its own: no enclosing handle is in reach
        struct CurParams { Codegen* g; const std::vector<Param>* saved; ~CurParams() { g->curParams_ = saved; } } __cp{this, std::exchange(curParams_, &ps)};
        std::set<std::string> params;
        for (auto& p : ps) if (!p.name.empty()) insertName(params, p.name);
        analyzeCells(body, params);
        if (fast) {
            markParams(ps);   // (bindParams does this on the boxed path)
            // -O: direct-Value signature (params are the C++ args themselves — no
            // ValueList). A param mutated by an inner closure takes the sig slot
            // under a synthetic name and re-binds through a shared cell.
            bool anyCell = false;
            for (auto& p : ps) if (cellVars_.count(p.name)) anyCell = true;
            std::string sig, fwd;
            for (size_t i = 0; i < ps.size(); i++) {
                if (i) { sig += ", "; fwd += ", "; }
                sig += "Value " + (anyCell ? "__p" + std::to_string(i) : mangleVar(ps[i].name));
                // (an unpassed typed optional one is its type object, an `@` or `%` one an empty container)
                const std::string at = std::to_string(i);
                if (ps[i].optional && (checkedParam(ps[i]) || ps[i].sigil != '$'))
                    fwd += "rtHasPos(__a, " + at + ") ? rtPos(__a, " + at + ") : " +
                           (ps[i].sigil != '$' ? declInit(ps[i].type, ps[i].sigil) : "Value::typeObj(" + cesc(ps[i].type) + ")");
                else fwd += "rtPos(__a, " + at + ")";
            }
            line(0, "static Value " + fnName + "(" + sig + ") {");
            line(1, "rtStackGuard(RT_HERE());");   // (a runaway recursion is refused, as the interpreter refuses it)
            for (size_t i = 0; i < ps.size(); i++) {
                std::string nm = anyCell ? "__p" + std::to_string(i) : mangleVar(ps[i].name);
                if (checkedParam(ps[i]) && !ps[i].name.empty()) {
                    // what conforms as it is stays where it is: no descriptor to
                    // build (a function-local static's guard), no 128-byte move
                    // back into the parameter — a `num` sub's two cost it more
                    // than its arithmetic did
                    if (std::string fc = typedFastCode(ps[i]); fc != "RTB_NONE") {
                        const std::string pd = gensym("__pd");
                        line(1, "if (!rtTypedFast(" + nm + ", " + fc + ")) { static const Param& " + pd +
                                " = rtParamOf(RtSigParam" + sigRow(ps[i]) + "); " + nm + " = RT.bindTypedParam(std::move(" +
                                nm + "), " + pd + "); }");
                    }
                    else {
                        std::string pd = typedParamDesc(ps[i], 1);
                        line(1, nm + " = " + bindTypedExpr("std::move(" + nm + ")", pd, ps[i]) + ";");
                    }
                }
                // …and each `$` one holds what it was given as ONE item, and an
                // `@` / `%` one unitemized, as the boxed path's bindParams has it
                // (bindAs)
                // (and a native one boxed, or a native's tag given: bindAs)
                if (!ps[i].isRaw) {   // (an `@` or `%` one refuses what its sigil does: rtSigilArg)
                    const char k = natParamKind(ps[i].type);
                    line(1, ps[i].sigil != '$' ? nm + " = " + bindAs(ps[i].sigil, "rtSigilArg(RT, std::move(" + nm + "), " +
                              typedParamDesc(ps[i], 1) + ", true)", 0, ps[i].isCopy) + ";"
                          : k == 'i' || k == 'n' ? "rtNatItemIn(" + nm + ", '" + k + "');"
                          : k ? "itemizeScalar(" + nm + ");" : "rtBoxItemIn(" + nm + ");");
                }
            }
            if (!kernelName.empty() && !anyCell && nrw.empty()) {
                std::vector<std::string> ka;
                for (auto& p : ps) ka.push_back(mangleVar(p.name));
                out << kernelEntry(kernelName, ka, /*boxed=*/false);
            }
            FrameScope __fs{this}; MagicScope __ms{this, body, &ps};
            std::string text = capture([&]() {
                if (anyCell)
                    for (size_t i = 0; i < ps.size(); i++)
                        line(2, declVar(ps[i].name, "std::move(__p" + std::to_string(i) + ")") + ";");
                if (!nrw.empty()) out << nrw;
                else emitBody(body, &ps);
            });
            out << retWrap(retType, __ms.pro + (__fs.used() ? "    " + framePrologue() : std::string()) +
                                    "    try {\n" + text + "    } " + routineCatch(__fs.used()) + "\n");
            line(0, "}");
            // boxed adapter so named/slurpy/multi call sites still resolve
            line(0, "static Value " + fnName + "(ValueList __a) { " + arityCheck_ + " return " + fnName + "(" + fwd + "); }");
            return;
        }
        bool hasRw = false;
        for (auto& p : ps) if (p.isRw && !p.named && !p.slurpy && !p.invocant) hasRw = true;
        line(0, "static Value " + fnName + "(ValueList" + (hasRw ? "&" : "") + " __a) {");
        line(1, "rtStackGuard(RT_HERE());");
        if (!arityCheck_.empty()) line(1, arityCheck_);
        if (const std::string m = litBound_ ? std::string() : autothreadMask(ps, false); !m.empty())   // (a Junction argument threads)
            line(1, "if (rtJunctionArg(__a, " + m + ")) return rtAutothread(__a, " + m + ", [&](ValueList& __t) { return " + fnName + "(__t); });");
        if (!kernelName.empty() && nrw.empty()) out << kernelEntry(kernelName, {});
        // A ROUTINE BODY IS A ReturnEx BOUNDARY. `return` itself compiles to a C++
        // return, so this catches the ones thrown from elsewhere — a builtin such
        // as `fail`, or an interpreter-evaluated callback. Without it they escaped
        // main() and the binary died with "terminating due to uncaught exception of
        // type rakupp::ReturnEx", where the interpreter answered normally. The
        // interpreter states the same boundary in callCallableRaw (InterpreterCore.cpp).
        FrameScope __fs{this}; MagicScope __ms{this, body, &ps};
        std::string text = capture([&]() {
            bindParams(ps, 2, false, checkedMainWhere);
            if (!nrw.empty()) out << nrw;
            else emitBody(body, &ps);
        });
        out << retWrap(retType, __ms.pro + (__fs.used() ? "    " + framePrologue() : std::string()) +
                                "    try {\n" + text + "    } " + routineCatch(__fs.used()) + "\n");
        line(0, "}");
    }
    void subDef(SubDecl* d) {
        if (d->isNative) { nativeSubDef(d); return; }
        if (const char* why = routineRefusal(d->traits, d->params, srcText_)) throw CodegenError{why, true};   // (Refusals.cpp)
        RoutineScope __rs{this, subRefSig("Value::closure([](ValueList& __a)->Value{ return " + mangleSub(d->name) + "(__a); })", d->name)};
        nrWrapFor_ = d->name;   // a native routine's Value function calls its native function
        rwDirect_ = !moduleMode_ && srcText_.find("&" + d->name) == std::string::npos;
        struct OuterR { const SubDecl*& r; const SubDecl* s; ~OuterR() { r = s; } } __or{outerRoutine_, std::exchange(outerRoutine_, d)};
        { int req, max; bool unb, words;   // (its own arity check: rtArityCheck, emitted by bodyDef)
          arityCheck_ = arityOf(d, req, max, unb, words) ? "rtArityCheck(__a, " + std::to_string(req) + ", " + std::to_string(max) + ", " +
                        (unb ? "true" : "false") + ", " + (words ? "true" : "false") + ");" : std::string(); }
        struct ClearAC { std::string& s; ~ClearAC() { s.clear(); } } __cac{arityCheck_};
        bodyDef(mangleSub(d->name), sigOf(d), d->body, fastSubs.count(d->name) > 0,
                kernelSubs_.count(d->name) ? d->name : std::string(), d->retType);
    }

    size_t runtimeMainCandidates_ = 0;
    std::vector<std::pair<const Param*, std::string>> nativeMainWheres_;

    void emitMainWhere(const Param& p) {
        std::string fn;
        do { fn = gensym("__rakupp_main_where_"); } while (srcText_.find(fn) != std::string::npos);
        nativeMainWheres_.emplace_back(&p, "&" + fn);
        line(0, "static Value " + fn + "(ValueList& __a) {");
        line(1, "const Value& __value = rtPosC(__a, 0);");
        line(1, "return Value::boolean(" + whereTest(p.whereExpr.get(), "__value") + ");");
        line(0, "}");
    }

    // A multi: emit each candidate, then a dispatcher that tries candidates
    // most-specific first (most type constraints) and picks the first that matches.
    void multiDef(const std::string& name, std::vector<SubDecl*> cands) {
        const bool runtimeMain = name == "MAIN" && !moduleMode_ &&
            std::any_of(cands.begin(), cands.end(), [](const SubDecl* c) {
                return std::any_of(c->params.begin(), c->params.end(), [](const Param& p) {
                    return p.defConstraint || (p.named && p.required) || p.whereExpr;
                });
            });
        for (SubDecl* c : cands)
            for (auto& p : c->params) {
                if (p.whereExpr && !(runtimeMain && whereInlinable(p.whereExpr.get())))
                    unsupported("a `where` constraint on multi " + name + " parameter " + p.name);
                if (p.defConstraint && !runtimeMain)
                    unsupported("a multi candidate with a :D/:U constraint");
            }
        if (nativeWidthTie(cands)) unsupported("multi candidates with natives of one family and two widths");
        if (runtimeMain && multiDefers(cands)) unsupported("a native MAIN candidate that redispatches");
        if (runtimeMain)
            for (const SubDecl* c : cands)
                for (const Param& p : c->params)
                    if (p.whereExpr) emitMainWhere(p);
        std::map<SubDecl*, int> idx;
        RoutineScope __rs{this, ""};   // a candidate's &?ROUTINE is the candidate, not the dispatcher
        for (size_t i = 0; i < cands.size(); i++) {
            idx[cands[i]] = (int)i;
            struct LitOk { bool& b; ~LitOk() { b = false; } } __lo{litBound_ = true};
            bodyDef(mangleSub(name) + "__" + std::to_string(i), cands[i]->params, cands[i]->body, false, "",
                    cands[i]->retType, runtimeMain);
        }
        if (runtimeMain) {
            runtimeMainCandidates_ = cands.size();
            line(0, "static Value __compiled_main_dispatcher;");
            line(0, "static Value " + mangleSub(name) + "(ValueList __a) {");
            line(1, "return RT.callCallable(__compiled_main_dispatcher, std::move(__a));");
            line(0, "}");
            return;
        }
        // specificity: literal params (base cases) beat typed params beat untyped —
        // after the NATIVE ones, which a native argument takes over every boxed
        // candidate and a boxed one never takes at all (rtNatArg, scoreCandidate)
        std::stable_sort(cands.begin(), cands.end(), [](SubDecl* a, SubDecl* b) {
            auto spec = [](SubDecl* s) { int n = 0; for (auto& p : s->params) n += p.litVal ? 2 : !p.type.empty() ? 1 : 0; return n; };
            if (natParamCount(a) != natParamCount(b)) return natParamCount(a) > natParamCount(b);
            return spec(a) > spec(b);
        });
        if (std::string why = multiOrderRefusal(cands, {prog_}, natParamCount); !why.empty()) unsupported(why);
        line(0, "static Value " + mangleSub(name) + "(ValueList __a) {");
        line(1, "size_t __n = rtPosCount(__a);");
        for (SubDecl* c : cands) {
            // arity guard: required positionals set the floor; optional/default params
            // raise the ceiling; a slurpy removes the ceiling entirely
            size_t req = 0, opt = 0; bool slurpy = false;
            for (auto& p : c->params) {
                if (p.slurpy) { slurpy = true; continue; }
                if (p.named) continue;
                if (p.defaultVal || p.optional) opt++;
                else req++;
            }
            std::string guard = "__n >= " + std::to_string(req);
            if (!slurpy) guard += " && __n <= " + std::to_string(req + opt);
            size_t pi = 0; // positional index (named params don't consume a slot)
            for (auto& p : c->params) {
                if (p.slurpy || p.named) continue;
                const std::string arg = "rtPosC(__a, " + std::to_string(pi) + ")";
                auto staticStr = [](const std::string& t) {
                    return "([]() -> const std::string& { static const std::string __s = " + cesc(t) + "; return __s; }())";
                };
                const Expr* lit = p.litVal.get();
                const std::string rtGet = "[&]() -> Interpreter& { return RT; }";
                if (lit && lit->kind == NK::IntLit && static_cast<const IntLit*>(lit)->big.empty())
                    guard += " && rtLitInt(" + arg + ", " + std::to_string(static_cast<const IntLit*>(lit)->v) + "LL, " + rtGet + ")";
                else if (lit && lit->kind == NK::StrLit)
                    guard += " && rtLitStr(" + arg + ", " + staticStr(static_cast<const StrLit*>(lit)->v) + ", " + rtGet + ")";
                else if (lit)
                    guard += " && RT.literalAccepts(" + ex(p.litVal.get()) + ", " + arg + ")";
                else if (const char k = natParamKind(p.type))
                    guard += std::string(" && rtNatArg(") + arg + ", '" + k + "')";
                else if (!p.type.empty()) {
                    // (an instance of the core type named passes without the lookup)
                    const std::string& t = p.type;
                    const char* fast = t == "Int" ? "RTB_INT" : t == "Str" ? "RTB_STR" : t == "Num" ? "RTB_NUM"
                                     : t == "Rat" ? "RTB_RAT" : t == "Bool" ? "RTB_BOOL" : nullptr;
                    guard += std::string(" && (") + (fast ? "rtTypedFast(" + arg + ", " + fast + ") || " : "") +
                             "rtTypeMatch(" + arg + ", " + staticStr(t) + "))";
                }
                pi++;
            }
            line(1, "if (" + guard + ") return " + mangleSub(name) + "__" + std::to_string(idx[c]) + "(__a);");
        }
        std::vector<std::string> cs(cands.size());   // (declaration order, each carrying its signature)
        for (SubDecl* c : cands)
            cs[idx[c]] = sigWrap("Value::closure([](ValueList& __c)->Value{ return " + mangleSub(name) + "__" +
                                 std::to_string(idx[c]) + "(__c); })", c->params, name, c->retType, c->hadSig ? RSC_HADSIG : 0u);
        std::string cl;
        for (auto& c : cs) cl += (cl.empty() ? "" : ", ") + c;
        line(1, "RT.rtMultiNoMatch(" + cesc(name) + ", ValueList{" + cl + "}, __a);");
        line(0, "}");
    }
};

} // namespace

void Codegen::scanUserOps(Program& prog, const std::map<std::string, std::vector<SubDecl*>>& multiCands) {
    for (auto& d : declaredOperators(prog)) {
        if (std::string why = operatorDeclRefusal(d.name, d.classBody); !why.empty())
            throw CodegenError{why, false, d.line};
        if (!d.topLevel) lexOps_.insert(d.name);
    }
    std::string cat, op;
    for (auto& n : moduleExports_)
        if (operatorRoutineName(n, cat, op)) {
            if (std::string why = operatorDeclRefusal(n, false); !why.empty()) throw CodegenError{why};
            lexOps_.insert(n);
        }
    for (auto& [name, cands] : multiCands) {
        int line = 0;
        if (std::string why = coreTypedMultiRefusal({&prog}, name, cands, line); !why.empty())
            throw CodegenError{why, false, line};
    }
}

std::string transpileToCpp(Program& prog, bool optimize, const std::string& srcPath,
                           const std::set<std::string>& moduleExports,
                           const std::string& srcText, bool evalCut) {
    if (std::string why = introspectionRefusal(prog, evalCut); !why.empty()) throw CodegenError{why};
    if (std::string why = shadowRefusal(prog); !why.empty() || !(why = importClashRefusal(prog, moduleExports)).empty()) throw CodegenError{why};   // (codegen/Refusals.cpp)
    Codegen g;
    g.optimize_ = optimize;
    g.evalCut_ = evalCut;
    g.labelNames = prog.labelNames;
    g.moduleExports_ = moduleExports;
    g.prog_ = &prog;
    g.magicFacts_ = codegenMagicFacts(prog);
    g.srcText_ = srcText;
    { // every routine name the program declares, at any depth: see hiddenRoutines_
        auto params = [&](const std::vector<Param>& ps) {
            for (auto& p : ps) if (p.name.size() > 1 && p.name[0] == '&') g.hiddenRoutines_.insert(p.name.substr(1));
        };
        std::function<void(Node*)> walk = [&](Node* n) {
            if (!n) return;
            if (n->kind == NK::SubDecl) {
                auto* d = static_cast<SubDecl*>(n);
                if (!d->isMethod && !d->name.empty()) g.hiddenRoutines_.insert(d->name);
                params(d->params);
            }
            if (n->kind == NK::NamedRegexDecl) g.hiddenRoutines_.insert(static_cast<NamedRegexDecl*>(n)->name);
            if (n->kind == NK::BlockExpr) params(static_cast<BlockExpr*>(n)->params);
            forEachAstChild(n, walk);
        };
        for (auto& st : prog.stmts) walk(st.get());
    }
    { // what `no strict` makes legal here — see Codegen::laxVars_
        LaxVars lv = findLaxVars(prog, srcText);
        g.laxVars_ = std::move(lv.names);
        g.laxKnown_ = lv.complete;
    }
    // pre-pass: collect top-level sub declarations (for forward refs) and enum
    // values (bound as globals so subs can see them).
    std::vector<SubDecl*> subs;
    std::vector<ClassDecl*> classes;
    std::map<std::string, std::vector<SubDecl*>> multiCands;
    struct EnumConst { std::string key; long long ord; std::string type; }; // type: "" for an anonymous enum
    std::vector<EnumConst> enumConsts;
    std::string enumReg;   // the startup's enum declarations, in program order
    // Walk a statement's `my` declarations, handing each (name, declared type)
    // to `fn`. Used for BOTH the top level and class bodies (see the ClassDecl
    // branch below), so the two cannot drift.
    using MyDeclFn = std::function<void(const std::string&, const std::string&)>;
    auto forEachMyDecl = [](Stmt* st, const MyDeclFn& fn) {
        auto one = [&](Expr* x) {
            if (x->kind != NK::VarExpr || !static_cast<VarExpr*>(x)->declare) return;
            const std::string& nm = static_cast<VarExpr*>(x)->name;
            // sigilled vars need a name beyond the sigil; sigilless (constant \W) are fine at 1 char
            bool sigilled = !nm.empty() && (nm[0] == '$' || nm[0] == '@' || nm[0] == '%' || nm[0] == '&');
            if (nm.size() > 1 && nm[1] == '*') return; // dynamics live in the runtime env
            if (sigilled ? nm.size() > 1 : !nm.empty()) fn(nm, static_cast<VarExpr*>(x)->d().declType);
        };
        if (!st || st->kind != NK::ExprStmt) return;
        Expr* e = static_cast<ExprStmt*>(st)->e.get();
        if (!e) return;
        if (e->kind == NK::Assign) one(static_cast<Assign*>(e)->target.get());
        else if (e->kind == NK::ListExpr)
            for (auto& it : static_cast<ListExpr*>(e)->items) one(it.get());
        else one(e);
    };
    resolveTypeConsts(prog, g.typeConsts_, g.unresolvedTypeConsts_);   // (codegen/TypeConsts.cpp)
    g.scanRwReach(prog.stmts);
    g.inlineSubsets_ = inlineSubsets(prog);
    MyDeclFn asTopVar = [&](const std::string& nm, const std::string& dt) {
        g.topVars_.insert(nm);
        if (!dt.empty()) g.topVarTypes_[nm] = dt;
    };
    {
        std::set<std::string> otherInit;
        for (auto& s : prog.stmts) {
            if (!s || s->kind != NK::ExprStmt) continue;
            Expr* e = static_cast<ExprStmt*>(s.get())->e.get();
            if (!e || e->kind != NK::Assign) continue;
            auto* a = static_cast<Assign*>(e);
            if (!a->target || a->target->kind != NK::VarExpr || !static_cast<VarExpr*>(a->target.get())->declare)
                continue;
            auto* tv = static_cast<VarExpr*>(a->target.get());
            Expr* v = a->value.get();
            if (v && v->kind == NK::Unary && static_cast<Unary*>(v)->op == "-") v = static_cast<Unary*>(v)->operand.get();
            const bool num = a->op == "=" && tv->d().declType.empty() && v && v->kind == NK::NumLit &&
                             !static_cast<NumLit*>(v)->isRat && !static_cast<NumLit*>(v)->imaginary;
            (num ? g.topNumInit_ : otherInit).insert(tv->name);
            // `constant BIG = 1125899906842624` (or `= -5`): see litConsts_
            if (a->op == "=" && tv->d().declScope == "constant" && tv->d().declType.empty() &&
                !tv->name.empty() && !std::strchr("$@%&", tv->name[0]) && v && v->kind == NK::IntLit &&
                static_cast<IntLit*>(v)->big.empty())
                g.litConsts_[tv->name] = a->value.get();
        }
        for (auto& nm : otherInit) g.topNumInit_.erase(nm);
    }
    // class-body `my` names, checked for collisions once the whole file is seen
    if (const char* why = sigillessSlurpyRefusal(prog); why || (why = pairCellRefusal(prog)) || (why = valueBindRefusal(prog.stmts)) || (why = shapedStoreRefusal(prog.stmts)) || (why = bufParamRefusal(prog, srcText))) throw CodegenError{why};
    { std::function<void(Node*)> w = [&](Node* n) {   // (tailResets_: a block whose value is a container's)
          if (!n || g.tailResets_) return;
          if (n->kind == NK::BlockExpr && !static_cast<BlockExpr*>(n)->isSub && !static_cast<BlockExpr*>(n)->body.empty() &&
              static_cast<BlockExpr*>(n)->body.back()->kind == NK::ExprStmt &&
              exprHandsContainer(static_cast<ExprStmt*>(static_cast<BlockExpr*>(n)->body.back().get())->e.get())) g.tailResets_ = true;
          forEachAstChild(n, w); };
      for (auto& st : prog.stmts) w(st.get()); }
    std::map<std::string, std::pair<std::string, std::string>> classBodyVars; // name -> (class, declType)
    for (Stmt* s : withLiftedClasses(prog)) {   // (a routine's or block's class: see NestedClass.cpp)
        if (s->kind == NK::SubDecl) {
            auto* d = static_cast<SubDecl*>(s);
            if (d->isMethod) throw CodegenError{"a method sub at statement level"};
            if (d->name.empty()) throw CodegenError{"an anonymous sub at statement level"};
            if (d->isMulti) {
                if (auto& mc = multiCands[d->name]; !protoNotCandidate(d)) mc.push_back(d); g.multiNames.insert(d->name);
                if (d->isProto) g.multiProtos_[d->name] = d;
            }
            else {
                const auto& dps = g.sigOf(d);
                g.userSubs[d->name] = (int)dps.size(); g.subDecls_[d->name] = d; subs.push_back(d);
                // native subs emit the ValueList bridge only — no fast-sig overload
                if (optimize && !d->isNative && Codegen::simpleSig(dps)) g.fastSubs[d->name] = (int)dps.size();
                { int pos = 0; std::vector<int> rw;
                  for (auto& p : dps) { if (p.named || p.slurpy || p.invocant) continue;
                      if (p.isRw) rw.push_back(pos); pos++; }
                  if (!rw.empty()) g.rwSubs[d->name] = rw; }
            }
        } else if (s->kind == NK::ClassDecl) {
            auto* cd = static_cast<ClassDecl*>(s);
            if (cd->isRole || cd->isPackage) throw CodegenError{"a role/package"};
            g.classNames.insert(cd->name);
            g.classDecls_[cd->name] = cd;
            g.topDecls_.insert(cd);
            classes.push_back(cd);
            // A class-BODY `my` variable is lexically visible to that class's
            // methods (`class C { my %h = …; method m { %h<a> } }`). Methods are
            // emitted as free functions, so the variable has to live where they
            // can see it — the same globals table top-level `my` uses. Without
            // this the body statement was dropped entirely and the method
            // referenced an undeclared identifier: a hard C++ compile error
            // (found 2026-08-13 compiling a grammar's action class).
            for (auto& bs : cd->body)
                forEachMyDecl(bs.get(), [&](const std::string& nm, const std::string& dt) {
                    auto it = classBodyVars.find(nm);
                    if (it != classBodyVars.end() && it->second.first != cd->name)
                        throw CodegenError{"the same class-body `my " + nm + "` in two classes"};
                    classBodyVars[nm] = {cd->name, dt};
                });
        } else if (s->kind == NK::ExprStmt) {
            forEachMyDecl(s, asTopVar); // top-level `my` → C++ global, so subs see it
        } else if (s->kind == NK::EnumDecl) {
            auto* ed = static_cast<EnumDecl*>(s);
            g.topDecls_.insert(ed);
            Expr* v = ed->values.get();
            std::vector<ExprPtr>* items = v && v->kind == NK::ArrayLit ? &static_cast<ArrayLit*>(v)->items
                                        : v && v->kind == NK::ListExpr ? &static_cast<ListExpr*>(v)->items : nullptr;
            if (!items) throw CodegenError{"a non-literal enum"};
            long long idx = 0;
            std::string keys, slots;   // the startup declares it to the runtime: its type object answers from the table
            if (!ed->name.empty()) g.enumTypes.insert(ed->name);
            for (auto& it : *items) {
                if (it->kind != NK::StrLit) throw CodegenError{"a non-literal enum value"};
                std::string key = static_cast<StrLit*>(it.get())->v;
                enumConsts.push_back({key, idx++, ed->name});
                g.enumKeys.insert(key);
                keys += cesc(key) + ", "; slots += "&" + mangleVar(key) + ", ";
            }
            enumReg += "    RT.declareCompiledEnum(" + cesc(ed->name) + ", {" + keys + "}, {" + slots + "}, " + cesc(ed->pod) + ", " + cesc(ed->podTrail) + ");\n";
        }
    }

    // Class-body `my` variables share the globals table with the top level,
    // and C++ scoping then does the right thing for anything a method declares
    // or binds itself (a local or a parameter of the same name shadows it,
    // which is also the Raku answer). What it CANNOT express is two live
    // bindings of one name — a class-body `my $n` alongside a top-level
    // `my $n` would collapse into a single global, and the top-level
    // initialiser (which runs later) would silently win inside the method.
    // Refuse that: CodegenError falls back to AOT bundling, which is slower
    // but correct — never a wrong answer.
    for (auto& kv : classBodyVars) {
        if (g.topVars_.count(kv.first))
            throw CodegenError{"a class-body `my " + kv.first + "` shadowing a top-level variable"};
        asTopVar(kv.first, kv.second.second);
    }
    // a parent the program does not declare (a module's class, a role) is no
    // ClassInfo the registration can link: `F ~~ Cool` was False. A core type
    // as the first parent links as the interpreter links it: the registered
    // class of that name, else a nativeParent (classRegister)
    for (ClassDecl* cd : classes) {
        std::vector<std::string> ps(cd->extraParents.begin(), cd->extraParents.end());
        const std::string& cp = cd->parent;   // (the core parents tested: a role such as Iterable needs a role's composition)
        if (!cp.empty() && (cd->parentIsDoes || !(cp == "Exception" || cp == "Cool" || cp == "Numeric" || cp == "Real" || cp == "Stringy" || cp.rfind("X::", 0) == 0)))   // (a `does` is a role's composition: #293)
            ps.push_back(cp);
        for (auto& pn : ps)
            if (!g.classDecls_.count(pn) && !ascii::islower((unsigned char)pn[0]))
                throw CodegenError{"a class whose parent " + pn + " this program does not declare"};
    }
    g.scanUserOps(prog, multiCands);
    g.collectNativeArrays(prog.stmts);

    g.out << "// Generated by `rakupp --exe` — native transpilation of a Raku program.\n"
             "#include \"Interpreter.h\"\n#include \"Value.h\"\n#include <cmath>\n#include <vector>\n#include <string>\n#include <iostream>\n#include <utility>\n#include <cstdlib>\n"
             "#ifdef _WIN32\n#define RAKUPP_REALPATH(p, r) _fullpath((r), (p), 4096)\n"
             "#else\n#define RAKUPP_REALPATH(p, r) realpath((p), (r))\n#endif\n"
             "using namespace rakupp;\n"
             "namespace rakupp { Value rtNamedRegexValue(Interpreter&, const std::string&, const std::string&, const std::string&); }\n"
             "// The runtime interpreter is constructed on FIRST USE — which happens on\n"
             "// the big-stack body thread, not the OS main thread. Its constructor\n"
             "// initialises thread-local state (current scope, GIL registration) for\n"
             "// the constructing thread, so it must run where the program runs —\n"
             "// exactly as bundle mode builds its Interpreter inside the worker.\n"
             "static Interpreter& __rakupp_RT() { static Interpreter rt; return rt; }\n"
             "#define RT __rakupp_RT()\n\n";

    // top-level `my` vars as globals (initialised in program order inside main)
    for (auto& nm : g.topVars_) {
        char sg = nm[0]; if (sg == '&') g.codeVars.insert(nm.substr(1));   // (declVar does a local's)
        auto ty = g.topVarTypes_.find(nm);
        g.out << "static Value " << mangleVar(nm) << " = "
              << declInit(ty == g.topVarTypes_.end() ? "" : ty->second, sg) << ";\n";
    }
    if (!g.topVars_.empty()) g.out << "\n";
    // enum values as globals
    for (auto& e : enumConsts)
        g.out << "static Value " << mangleVar(e.key) << " = Value::enumVal(" << cesc(e.key)
              << ", " << e.ord << "LL"
              << (e.type.empty() ? "" : ", " + cesc(e.type)) << ");\n";
    if (!enumConsts.empty()) g.out << "\n";

    g.planKernels(subs, srcText);
    g.planNative(subs, srcText);
    // forward declarations (subs + multis + class methods)
    for (SubDecl* d : subs) {
        auto fit = g.fastSubs.find(d->name);
        if (fit != g.fastSubs.end()) { // -O: both the direct-Value overload and the boxed adapter
            g.out << "static Value " << mangleSub(d->name) << "(";
            for (int i = 0; i < fit->second; i++) g.out << (i ? ", Value" : "Value");
            g.out << ");\n";
        }
        g.out << "static Value " << mangleSub(d->name) << (g.rwSubs.count(d->name) ? "(ValueList&);\n" : "(ValueList);\n");
    }
    for (auto& mc : multiCands)
        g.out << "static Value " << mangleSub(mc.first) << "(ValueList);\n";
    for (ClassDecl* cd : classes)
        for (auto& mp : cd->methods)
            g.out << "static Value " << g.methodFn(cd->name, Codegen::methodKey(mp.get())) << "(ValueList&);\n";
    g.out << "\n";
    g.out << g.kernelText_;   // empty unless a sub qualifies (planKernels)
    g.out << g.nrPreamble();  // …and the same for planNative

    // Generate all code into buffers FIRST (definitions, class registration,
    // program body), so the full set of builtin call sites is known before we
    // emit the cached `__bfN` pointer declarations they reference.
    std::string defs = g.capture([&]() {
        for (auto& nb : g.nrBodies_) g.out << nb.second << "\n";
        for (SubDecl* d : subs) { g.subDef(d); g.out << "\n"; }
        for (auto& mc : multiCands) { g.multiDef(mc.first, mc.second); g.out << "\n"; }
        for (ClassDecl* cd : classes) { g.classMethodDefs(cd); g.out << "\n"; }
    });
    std::string reg = g.capture([&]() {
        for (ClassDecl* cd : classes) g.classRegister(cd);
    });
    std::string body = g.capture([&]() {
        g.atTopLevel_ = g.mainline_ = true;
        g.analyzeCells(prog.stmts, {});
        g.emitSeq(prog.stmts, 2, /*topLevel=*/true);
        g.atTopLevel_ = g.mainline_ = false;
        // auto-invoke MAIN through the interpreter's own command-line protocol
        // (pairing, candidate scoring, usage/--help) via the metadata that
        // __rakupp_register adopted — see mainSigBlob above. Without a blob
        // runCompiledMain degrades to the old direct call.
        bool hasMain = false;
        for (auto& s : prog.stmts)
            if (s->kind == NK::SubDecl && static_cast<SubDecl*>(s.get())->name == "MAIN")
                hasMain = true;
        // A usage exit (>= 0) is an `exit`: Test's END leaves its status alone.
        if (hasMain)
            g.line(2, "{ int __rc = RT.runCompiledMain(&__rakupp_main_entry); if (__rc >= 0) { __rakupp_exit = __rc; __rakupp_exited = true; } }");
        // no MAIN of its own: run one a module exported into it (#112) —
        // unconditionally, as a module found on disk at run time exports too
        else
            g.line(2, "{ int __rc = RT.runImportedMain(); if (__rc >= 0) { __rakupp_exit = __rc; __rakupp_exited = true; } }");
        for (auto it = g.topLevelEnds.rbegin(); it != g.topLevelEnds.rend(); ++it) g.emitPhaserBody(*it, 2);
    });

    // cached builtin pointers: declared before the code that uses them,
    // resolved once at startup in __rakupp_register (see rtCallB)
    std::vector<const std::string*> bfNames(g.usedBuiltins_.size());
    for (auto& kv : g.usedBuiltins_) bfNames[kv.second] = &kv.first;
    for (size_t i = 0; i < bfNames.size(); i++)
        g.out << "static const BuiltinFn* __bfp" << i << " = nullptr; // " << *bfNames[i] << "\n";
    if (!bfNames.empty()) g.out << "\n";

    g.out << defs;

    const std::string mainSig = mainSigBlob(prog, g.nativeMainWheres_);
    // MAIN's uniform entry point plus its signature blob (single subs take
    // ValueList&, the multi dispatcher ValueList by value — the wrapper's
    // by-ref parameter converts for both). hasMainProg mirrors the body
    // emitter's own hasMain scan.
    bool hasMainProg = false;
    for (auto& s : prog.stmts)
        if (s->kind == NK::SubDecl && static_cast<SubDecl*>(s.get())->name == "MAIN")
            hasMainProg = true;
    if (hasMainProg) {
        g.out << "static Value __rakupp_main_entry(ValueList& __a) { return "
              << mangleSub("MAIN") << "(__a); }\n";
        if (!mainSig.empty()) {
            g.out << "static const unsigned char __rakupp_main_sig[] = {";
            for (size_t i = 0; i < mainSig.size(); i++)
                g.out << (i % 24 == 0 ? "\n    " : "") << (unsigned)(unsigned char)mainSig[i] << ",";
            g.out << "\n};\n";
        }
        g.out << "\n";
    }

    // startup registration: resolve builtin pointers first (class registration
    // may call builtins), then register classes/enums
    g.out << "static void __rakupp_register() {\n";
    for (size_t i = 0; i < bfNames.size(); i++)
        g.out << "    __bfp" << i << " = RT.builtinPtr(" << cesc(*bfNames[i]) << ");\n";
    g.out << enumReg;   // each enum, as the interpreter's `enum` statement declares it (declareCompiledEnum)
    if (g.readsPod_) {
        g.line(1, "RT.podDom_ = {");
        for (const Value& block : parsePod(srcText))
            g.line(2, podValueExpr(block) + ",");
        g.line(1, "};");
    }
    // Register the signature before the program body can read $*USAGE.
    if (hasMainProg && !mainSig.empty())
        g.out << "    RT.registerCompiledMain(__rakupp_main_sig, sizeof __rakupp_main_sig, &__rakupp_main_entry);\n";
    // Keep the full signatures (literals, named aliases and concreteness)
    // from the existing CLI metadata, but invoke each candidate's native body.
    for (const auto& entry : g.nativeMainWheres_)
        g.line(1, "RT.dynVarRef(" + cesc(entry.second) + ") = Value::closure(" + entry.second.substr(1) + ");");
    if (g.runtimeMainCandidates_) {
        if (mainSig.empty()) unsupported("a native MAIN dispatcher without signature metadata");
        g.line(1, "__compiled_main_dispatcher = RT.dynVarRef(" + cesc("&MAIN") + ");");
        g.line(1, "if (!__compiled_main_dispatcher.code() || "
                  "__compiled_main_dispatcher.code()->cold().candidates.size() != " +
                  std::to_string(g.runtimeMainCandidates_) +
                  ") throw std::runtime_error(" + cesc("missing native MAIN signature metadata") + ");");
        g.line(1, "auto& __main_candidates = __compiled_main_dispatcher.code()->coldM().candidates;");
        for (size_t i = 0; i < g.runtimeMainCandidates_; ++i) {
            const std::string index = std::to_string(i);
            g.line(1, "__main_candidates[" + index + "].code()->ciM().builtin = "
                      "[](Interpreter&, ValueList& __a) -> Value { return " +
                      mangleSub("MAIN") + "__" + index + "(__a); };");
        }
    }
    // a user &USAGE takes over the failed-dispatch text (mainProtocol looks it
    // up in the runtime env, where top-level compiled subs otherwise never go)
    if (hasMainProg)
        for (SubDecl* d : subs)
            if (d->name == "USAGE") {
                g.out << "    RT.dynVarRef(\"&USAGE\") = Value::closure([](ValueList& __a) -> Value { return "
                      << mangleSub("USAGE") << "(__a); });\n";
                break;
            }
    g.out << reg << "}\n\n";

    // main()
    g.out << "namespace rakupp { int rakuppMainOnBigStack(int (*)(void*), void*); void setupConsole();\n"
             "                  int rakuppRefuseInterpreterEval(int, char**); }\n"
             "static int __rakupp_main_body(void* __ctxp) {\n"
             "    int argc = static_cast<std::pair<int, char**>*>(__ctxp)->first;\n"
             "    char** argv = static_cast<std::pair<int, char**>*>(__ctxp)->second;\n"
             "    { std::vector<std::string> a; for (int i = 1; i < argc; i++) a.push_back(argv[i]); RT.setArgs(a); }\n"
             // srcFile_ names the .raku this was built from ($?FILE, "at FILE line N");
             // the PROGRAM is this binary, named by the command that ran it, which is
             // what the usage text and $*PROGRAM-NAME have to say. $*EXECUTABLE is the
             // same file resolved: a compiled binary is its own interpreter.
             "    RT.srcFile_ = " + cesc(srcPath) + ";\n"
             "    RT.progName_ = argc > 0 ? argv[0] : " + cesc(srcPath) + ";\n"
             "    { std::string __e = RT.progName_; char __rp[4096];\n"
             "      if (RAKUPP_REALPATH(__e.c_str(), __rp)) __e = __rp; RT.execPath_ = __e; }\n"
             "    __rakupp_register();\n"
             "    int __rakupp_exit = 0;\n"         // an `exit`'s status, a usage exit's (2, --help 0), a die's 1
             "    bool __rakupp_exited = false;\n"  // …when it was an `exit`
             "    try {\n";
    g.out << body;
    // Every way out of the mainline ends where the interpreter's run() does, in
    // testRunEnd: Test's summary, and the status it leaves — an `exit` keeps
    // its own, anything else gets Test's (a die's 1 included). The END bodies
    // are still inside the try, so a die or an exit skips them.
    g.out << "    } catch (const ExitEx& e) { __rakupp_exit = e.code; __rakupp_exited = true; }\n"
             "    catch (const LastEx&) { std::cerr << \"last without loop construct\\n\"; __rakupp_exit = 1; }\n"
             "    catch (const NextEx&) { std::cerr << \"next without loop construct\\n\"; __rakupp_exit = 1; }\n"
             "    catch (const RedoEx&) { std::cerr << \"redo without loop construct\\n\"; __rakupp_exit = 1; }\n"
             "    catch (const RakuError& e) { std::cerr << e.message << \"\\n\"; __rakupp_exit = 1; }\n"
             "    catch (const std::exception& e) { std::cerr << \"Internal error: \" << e.what() << \"\\n\"; return 3; }\n"
             "    std::cout.flush();\n"
             "    return RT.testRunEnd(__rakupp_exit, __rakupp_exited);\n}\n"
             "// The whole program runs on the interpreter's 1 GiB big-stack thread:\n"
             "// the OS default main stack (8 MiB, 1 MB on Windows) would give native\n"
             "// recursion a far smaller budget than the interpreter, on every platform.\n"
             "int main(int argc, char** argv) {\n"
             "    rakupp::setupConsole();  // Windows: UTF-8 + VT console (no-op elsewhere)\n"
             // a compiled binary has no source to eval: refuse `-e` instead of
             // silently re-running the embedded program (the gate-4b fork bomb)
             "    if (int __rc = rakupp::rakuppRefuseInterpreterEval(argc, argv)) return __rc;\n"
             "    std::pair<int, char**> __ctx{argc, argv};\n"
             "    return rakupp::rakuppMainOnBigStack(&__rakupp_main_body, &__ctx);\n}\n";
    // (see keptListVar_: only known once every statement is emitted)
    // (two places, neither of them at fault alone: both lines are named)
    if (g.keptListVar_ && g.listWriteVia_)
        unsupported("a List that holds a variable's container (line " + std::to_string(g.keptListLine_) +
                    "), anywhere in a program that writes through a subscript of a scalar or parameter (line " +
                    std::to_string(g.listWriteLine_) + ")");
    if (g.keptForeignLine_)
        unsupported("a List that holds a variable's container, passed to a routine outside the program (line " +
                    std::to_string(g.keptForeignLine_) + "), which may write through it");
    for (const std::string& n : g.keptNames_)
        if (g.writtenNames_.count(n))
            unsupported("a List that holds " + n + "'s container, read after " + n + " is written");
    return g.out.str();
}

// ---- module routines (AotModules.h) ----------------------------------------
//
// One native body per module routine the emitter can compile. The routine's
// declaration, dispatch and signature binding stay the interpreter's; what is
// emitted here replaces only the walk over its statements.
namespace {

std::string emitAotPass(SubDecl* d, const std::string& fn, const AotNames& names,
                        const std::set<std::string>& freeNames, const std::set<std::string>& frameNames,
                        const std::set<std::string>& locals, std::set<std::string>* refsOut,
                        std::vector<int>* delegatedOut, bool optimize) {
    Codegen g;
    g.moduleMode_ = true; g.dynImports_ = names.dynImports;
    g.optimize_ = optimize;
    g.callEnvNames_ = names.callEnv;
    g.rwSubNames_ = names.rwSubs;
    g.rwMethodNames_ = names.rwMethods;
    g.aotTypeNames_ = names.types;
    g.lexOps_ = names.ops;
    g.nativeElemNames_ = names.nativeArrays;
    g.whereScalars_ = names.whereScalars;
    g.inlineSubsets_ = names.subsets;
    g.aotFree_ = freeNames;
    g.aotLocals_ = locals;
    g.aotTag_ = fn;
    g.curParams_ = &d->params;   // (a write into a slurpy's element keeps the routine interpreted: noteIndexWrite)
    std::vector<std::string> copied;   // read out of the frame: parameters, then @_/%_
    for (auto& p : d->params) {
        if (p.name.size() < 2) continue;
        if (p.name[1] == '!' || p.name[1] == '.') continue;   // `:$!x` binds the attribute, no local
        copied.push_back(p.name);
    }
    for (auto& n : frameNames) copied.push_back(n);
    if (const char* why = valueBindRefusal(d->body); why || (why = shapedStoreRefusal(d->body))) throw CodegenError{why, true};   // (as the program's)
    std::string inner = g.capture([&]() {
        Codegen::BodyScope bs{&g, /*closure=*/false};
        std::set<std::string> own(copied.begin(), copied.end());
        g.analyzeCells(d->body, own);
        if (d->isMethod) {
            g.line(2, "Value __self = rtAotSelf(__env); (void)__self;");
            g.self_ = "__self";
        }
        for (auto& n : copied) {
            const std::string k = g.gensym("__pk"), c = g.gensym("__pc");
            g.line(2, "static const std::string " + k + " = " + cesc(n) + "; static std::atomic<uint64_t> " + c + "{0};");
            // a `$` parameter the caller gets back when it changes (a Buf): the body works on
            // a copy, which goes back to the frame on the way out, however the body is left
            // (rtAotParamBack). Named through a reference, so `return $b` copies it: a moved-from
            // local went back, and the caller's Buf came out empty (#313)
            const bool back = n[0] == '$' && n.size() > 1 && n != "$_" && n != "$/" && n != "$!";
            g.line(2, g.declVar(n, "rtAotParamAt(__env, " + k + ", " + c + ")", back) + "; (void)" + mangleVar(n) + ";");
            if (back) g.line(2, "AotParamBack " + g.gensym("__pb") + "{__env, " + k + ", " + mangleVar(n) + "};");
            if (n == "$/" || n == "$!") g.boundSpecials.insert(n);
            if (n[0] == '&') g.codeVars.insert(n.substr(1));
        }
        g.markParams(d->params);
        // (its frame is the interpreter's, and holds its `$/` and `$!`: its blocks go back to that one)
        if (g.touchesMagic(d->body, &d->params, false)) {
            g.line(2, "const std::shared_ptr<Env> __menv = Interpreter::tctx().cur; (void)__menv;");
            g.magicEnv_ = "__menv";
        }
        g.line(2, "try {");
        g.emitBody(d->body, &d->params);
        g.line(2, "} catch (ReturnEx& __r) { if (__r.target && __r.target != __fid) throw; return __r.v; }");
    });
    if (refsOut) *refsOut = g.aotRefs_;
    if (delegatedOut) *delegatedOut = g.aotDelegated_;
    std::ostringstream o;
    o << g.aotPreamble_;
    // `RT` is the interpreter that made the call (the section around these
    // bodies defines it so): a bundled binary has no other to name
    // `__fid` is the frame the interpreter opened for this call: a `return`
    // aimed at it ends the routine, and one aimed at a frame further out — a
    // block of an interpreted caller, returning from THAT routine — passes on.
    o << "static bool " << fn << "(Interpreter& __I, Env* __env, Value& __out) { // "
      << (d->isMethod ? "method " : "sub ") << d->name << "\n    Interpreter* const __RTp = &__I; (void)__RTp;\n"
      << "    const uint64_t __fid = __env ? __env->routineFrameId : 0; (void)__fid;\n";
    for (auto& n : freeNames)
        o << "    Value* __f" << mangleVar(n) << " = rtAotOuter(__env, " << cesc(n) << "); if (!__f"
          << mangleVar(n) << ") return false;\n";
    for (auto& n : g.aotOpt_)
        o << "    Value* __o" << mangleVar(n) << " = rtAotOuterOpt(__env, " << cesc(n) << "); (void)__o" << mangleVar(n) << ";\n";
    o << "    __out =[&]() -> Value {\n" << inner << "    }();\n    return true;\n}\n";
    return o.str();
}

} // namespace

std::set<std::string> nativeArrayNames(const Program& p) {
    Codegen g;
    g.collectNativeArrays(p.stmts);
    return g.nativeElemNames_;
}

std::map<std::string, const SubsetDecl*> inlineSubsets(const Program& p) {
    std::map<std::string, int> seen;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n) return;
        if (n->kind == NK::SubsetDecl) seen[static_cast<SubsetDecl*>(n)->name]++;
        forEachAstChild(n, walk);
    };
    for (auto& s : p.stmts) walk(s.get());
    std::map<std::string, const SubsetDecl*> out;
    for (auto& s : p.stmts) {
        if (!s || s->kind != NK::SubsetDecl) continue;
        auto* d = static_cast<const SubsetDecl*>(s.get());
        Param bp; bp.type = d->baseType;
        if (seen[d->name] == 1 && !d->isMy && !d->isAnon && !d->coerceBase && d->defConstraint != 2 && d->where &&
            !d->baseType.empty() && typeNameLead(d->baseType[0]) && std::strcmp(Codegen::typedFastCode(bp), "RTB_NONE") &&
            Codegen::whereInlinable(d->where.get()))
            out[d->name] = d;
    }
    return out;
}

std::string transpileModuleRoutine(SubDecl* d, const std::string& fnName, const AotNames& callEnvNames,
                                   std::vector<int>* delegatedLines, bool optimize) {
    if (const char* why = aotIneligible(d)) throw CodegenError{why};
    // Pass one learns which names the body reads without declaring; pass two
    // emits them as outer names. `@_`/`%_` are the frame's own (the
    // interpreter binds them for a routine without a signature), so they are
    // copied out of it like parameters.
    std::set<std::string> refs;
    std::string first = emitAotPass(d, fnName, callEnvNames, {}, {}, {}, &refs, nullptr, optimize);
    std::set<std::string> decl = declaredIdents(first);
    std::set<std::string> outer, frame;
    for (auto& n : refs) {
        if (decl.count(mangleVar(n))) continue;
        if (n == "@_" || n == "%_") frame.insert(n);
        else outer.insert(n);
    }
    return emitAotPass(d, fnName, callEnvNames, outer, frame, decl, nullptr, delegatedLines, optimize);
}

}
