// --rat=num | check — see RatNum.h for what the two modes are.
//
// Everything here works on a unit's tree after it has arrived and before any
// of it runs. One walk (Scan) reads the tree: does the unit name Rat, does it
// declare a division of its own, how many literals and divisions would
// change, and, for `check`, which stores and divisions to watch. A second
// walk (Rewrite) changes it, under `num` only.
//
// THE REWRITE keeps every engine's fast path, because it writes nothing an
// engine has to learn: `0.1` becomes the Num literal `0.1e0`, and `a / b`
// becomes `a / (b * 1e0)`, which the interpreter's typed trees, the loop
// kernels and `--exe -O` already run as machine doubles. An Int literal
// operand becomes a Num literal instead (`1 / $n` is `1e0 / $n`), which costs
// no node at all.
#include "RatNum.h"
#include "AstSerial.h"
#include "Interpreter.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace rakupp {

// The two private evaluators the recorder wraps (a friend of Interpreter).
struct RatNumHooks {
    static Value division(Interpreter& I, Expr* e);
    static Value assign(Interpreter& I, Assign* a, bool sink) { return I.evalAssign(a, sink); }
    static Value overflowed(Value rat);
};
Interpreter* attachedInterpreter() noexcept;   // Cycle.cpp

namespace ratnum {

bool recording = false;

Mode mode() {
    static const Mode m = [] {
        const char* e = std::getenv("RAKUPP_RAT");
        const std::string v = e ? e : "";
        return v == "num" ? Mode::Num : v == "check" ? Mode::Check : v == "fat" ? Mode::Fat : Mode::Off;
    }();
    return m;
}

namespace {

// ---- what a unit says about itself ------------------------------------

// `Rat`, `FatRat`, `Rational` or `RatStr` as a word of its own: a type
// constraint (`Rat:D`, `Array[Rat]`, `Rat(Str)`), a `Rat.new`, a `when Rat`.
bool ratWord(const std::string& s) {
    auto word = [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; };
    for (size_t p = s.find("Rat"); p != std::string::npos; p = s.find("Rat", p + 1)) {
        size_t b = p, e = p + 3;
        if (b >= 3 && s.compare(b - 3, 3, "Fat") == 0) b -= 3;
        if (s.compare(e, 5, "ional") == 0) e += 5;
        else if (s.compare(e, 3, "Str") == 0) e += 3;
        if ((b == 0 || !word((unsigned char)s[b - 1])) && (e >= s.size() || !word((unsigned char)s[e])))
            return true;
    }
    return false;
}
// …and the three questions only a Rat answers.
bool ratOnlyMethod(const std::string& s) { return s == "nude" || s == "numerator" || s == "denominator"; }

// `infix:</>` and its relatives, declared or named: the unit's `/` or `*` may
// not be the built-in, and the rewrite adds a `*` beside every `/`.
bool ownDivision(const std::string& s) {
    size_t p = s.find("infix:");
    if (p == std::string::npos || !(p == 0 || (p == 1 && s[0] == '&'))) return false;
    return s.find_first_of("/*", p + 6) != std::string::npos ||
           s.find("\xC3\xB7", p + 6) != std::string::npos || s.find("\xC3\x97", p + 6) != std::string::npos;
}

// `/` under a hyper (`»/»`, `>>/<<`, …), a cross or a zip: the same division,
// applied to lists.
bool hyperDiv(const std::string& op) { return op == ">>/>>" || op == "<</>>" || op == ">>/<<" || op == "<</<<"; }
bool listDiv(const std::string& op) { return op == "X/" || op == "Z/"; }

bool realLit(const Expr* x) {   // a literal that is, or will be, a Num
    return x && x->kind == NK::NumLit && !static_cast<const NumLit*>(x)->imaginary;
}
// What a value counts as: its VT, except that an Instant or a Duration, which
// is a Rat underneath, is no Rat of the program's.
VT kindOf(const Value& v) { return v.t == VT::Rat && !v.hashKind.empty() ? VT::Object : v.t; }
bool plainScalar(const std::string& n) {   // `$x`, `$!x`: what a store is recorded for
    if (n.size() < 2 || n[0] != '$') return false;
    const unsigned char c = (unsigned char)(n[1] == '!' && n.size() > 2 ? n[2] : n[1]);
    return std::isalpha(c) || c == '_' || c >= 0x80;
}

// ---- the recorder's tables --------------------------------------------

constexpr int kKinds = 18;   // VT's values
struct Seen {
    uint64_t n[kKinds] = {};
    uint64_t first[kKinds] = {};   // the tick each kind was first seen at; 0 = never
    void add(VT t, uint64_t tick) {
        const int k = (int)t < kKinds ? (int)t : 0;
        if (!n[k]++) first[k] = tick;
    }
};
struct UnitInfo {
    std::string name, file;
    bool kept = false;          // names Rat: `num` leaves it as written
    int keptLine = 0;
    std::string keptWord;
    bool ownDiv = false;        // declares a `/` or `*`: its divisions are left alone
    int literals = 0, divisions = 0;
    std::vector<int> literalLines;
};
// How one variable's kind moved from store to store. A variable declared
// inside a loop is a new variable each time round, so a declaring store starts
// the count afresh: what the last one ended as is no change of this one's.
struct Flow {
    int last = -1;                    // the kind after the previous store; -1 = none yet
    uint64_t changes = 0, ratToNum = 0;
};
struct StoreSite {
    int unit = 0, line = 0, declLine = 0;
    std::string name;
    bool declares = false;           // `my $x = …`
    std::unique_ptr<VarExpr> read;   // a plain read of the variable, evaluated after the store
    Flow* flow = nullptr;            // its variable's, shared by every store into it
    Seen seen;
};
struct DivSite {
    int unit = 0, line = 0;
    uint64_t runs = 0, rats = 0;
};

std::mutex g_mu;
std::vector<UnitInfo> g_units;
std::unordered_map<const Assign*, std::unique_ptr<StoreSite>> g_stores;
std::map<std::tuple<int, std::string, int>, Flow> g_flows;   // by unit, name and declaring line
std::unordered_map<const Expr*, DivSite> g_divs;
uint64_t g_tick = 0;
thread_local const Assign* t_inside = nullptr;

// ---- the reading walk --------------------------------------------------

struct Scan : AstVisitor {
    UnitInfo& u;
    const int unit;
    const bool watch;   // `check`: collect the stores and the divisions
    int line = 0;
    int inText = 0;     // inside a string or a regex: its text names nothing
    std::vector<std::unordered_map<std::string, int>> scopes{1};

    Scan(UnitInfo& ui, int idx, bool w) : u(ui), unit(idx), watch(w) {}

    void declare(const std::string& n, int ln) { if (!n.empty()) scopes.back()[n] = ln; }
    void declare(const std::vector<Param>& ps, int ln) { for (auto& p : ps) declare(p.name, ln); }
    int declared(const std::string& n) const {
        for (size_t i = scopes.size(); i-- > 0;)
            if (auto it = scopes[i].find(n); it != scopes[i].end()) return it->second;
        return 0;
    }
    static bool text(NK k) { return k == NK::StrLit || k == NK::InterpStr || k == NK::RegexLit || k == NK::SubstLit; }

    void str(const std::string& s) override {
        if (inText || s.size() < 3) return;
        if (!u.kept && (ratWord(s) || ratOnlyMethod(s))) {
            u.kept = true; u.keptLine = line;
            u.keptWord = ratOnlyMethod(s) ? "." + s : s.size() <= 24 ? s : "Rat";
        }
        if (!u.ownDiv && ownDivision(s)) u.ownDiv = true;
    }
    void expr(Expr& e) override {
        if (e.line > 0) line = e.line;
        if (text(e.kind)) { inText++; return; }
        switch (e.kind) {
            case NK::NumLit: {
                auto& n = static_cast<NumLit&>(e);
                if (n.isRat && !n.imaginary) { u.literals++; u.literalLines.push_back(line); }
                break;
            }
            case NK::Binary: {
                auto& b = static_cast<Binary&>(e);
                if (b.lhs && b.rhs && (hyperDiv(b.op) || listDiv(b.op))) u.divisions++;
                if (b.op != "/" || !b.lhs || !b.rhs) break;
                u.divisions++;
                if (watch) {
                    g_divs[&e] = DivSite{unit, line};
                    e.handler = &RatNumHooks::division;
                }
                break;
            }
            case NK::Assign: {
                auto& a = static_cast<Assign&>(e);
                if (a.op == "/=") u.divisions++;
                if (!watch || !a.target || a.target->kind != NK::VarExpr) break;
                auto& t = static_cast<VarExpr&>(*a.target);
                if (!plainScalar(t.name)) break;
                auto site = std::make_unique<StoreSite>();
                site->unit = unit; site->line = line; site->name = t.name;
                site->declLine = t.declare ? line : declared(t.name);
                site->declares = t.declare;
                site->flow = &g_flows[{unit, t.name, site->declLine}];
                site->read = std::make_unique<VarExpr>(t.name);
                site->read->line = line;
                g_stores[&a] = std::move(site);
                break;
            }
            case NK::VarExpr: {
                auto& v = static_cast<VarExpr&>(e);
                if (v.declare) declare(v.name, line);
                break;
            }
            case NK::BlockExpr:
                scopes.emplace_back();
                declare(static_cast<BlockExpr&>(e).params, line);
                break;
            default: break;
        }
    }
    void exprDone(Expr& e) override {
        if (text(e.kind)) inText--;
        else if (e.kind == NK::BlockExpr) scopes.pop_back();
    }
    static bool opens(NK k) { return k == NK::Block || k == NK::SubDecl || k == NK::ForStmt; }
    void stmt(Stmt& s) override {
        if (s.line > 0) line = s.line;
        if (opens(s.kind)) scopes.emplace_back();
        if (s.kind == NK::SubDecl) declare(static_cast<SubDecl&>(s).params, line);
        else if (s.kind == NK::ForStmt) {
            auto& f = static_cast<ForStmt&>(s);
            for (auto& n : f.vars) declare(n, line);
            declare(f.params, line);
        }
        else if (s.kind == NK::VarDecl)
            for (auto& n : static_cast<VarDecl&>(s).names) declare(n, line);
    }
    void stmtDone(Stmt& s) override { if (opens(s.kind)) scopes.pop_back(); }
};

// ---- the rewriting walk ------------------------------------------------

// The Num a Rat literal stands for. Its spelling is rounded once, as `0.1e0`
// would be; a fraction (`<1/3>`, `½`) is one division of its parts.
bool literalNum(const NumLit& n, double& out) {
    const std::string& r = n.raw;
    if (!r.empty() && r.find('.') != std::string::npos && r.find_first_not_of("0123456789.") == std::string::npos) {
        out = std::strtod(r.c_str(), nullptr);
        return true;
    }
    if (!n.bigNum.empty()) {
        const double d = std::strtod(n.bigDen.c_str(), nullptr);
        if (d == 0) return false;
        out = std::strtod(n.bigNum.c_str(), nullptr) / d;
        return true;
    }
    if (n.ratDen == 0) return false;   // `<1/0>` stays what it is
    out = (double)n.ratNum / (double)n.ratDen;
    return true;
}

std::unique_ptr<NumLit> numLit(double v, const std::string& raw, const Expr& like) {
    auto n = std::make_unique<NumLit>(v);
    n->raw = raw;
    n->line = like.line;
    return n;
}

struct Rewrite : AstVisitor {
    const bool divisions;
    explicit Rewrite(bool d) : divisions(d) {}

    // An Int literal that a double holds exactly.
    static bool smallInt(const Expr* x) {
        if (!x || x->kind != NK::IntLit) return false;
        auto* il = static_cast<const IntLit*>(x);
        return il->big.empty() && il->v > -(1LL << 53) && il->v < (1LL << 53);
    }
    static ExprPtr asNum(const Expr& x) {
        auto& il = static_cast<const IntLit&>(x);
        return numLit((double)il.v, std::to_string(il.v) + "e0", x);
    }
    // Already a Num by its shape, so a division it takes part in gives a Num
    // as it stands: a real literal, a variable declared `num`, a division
    // (which this walk makes a Num), or arithmetic with one of those in it,
    // since a Num makes what it meets a Num. Wrapping such an operand would
    // cost a multiplication for nothing, and in a loop of floats that is
    // 15% (perf-review's numloop: `$sign / (2e0 * $k + 1e0)`).
    static bool numShaped(const Expr* x, int depth = 0) {
        if (!x || depth > 8) return false;
        if (realLit(x)) return true;
        if (x->kind == NK::VarExpr) return static_cast<const VarExpr*>(x)->nativeNumRead;
        if (x->kind == NK::Unary) {
            auto* u = static_cast<const Unary*>(x);
            return !u->postfix && (u->op == "-" || u->op == "+") && numShaped(u->operand.get(), depth + 1);
        }
        if (x->kind != NK::Binary) return false;
        auto* b = static_cast<const Binary*>(x);
        if (b->op == "/") return true;
        if (!(b->op == "+" || b->op == "-" || b->op == "*" || b->op == "%" || b->op == "**" || b->op == ">>*>>")) return false;
        return numShaped(b->lhs.get(), depth + 1) || numShaped(b->rhs.get(), depth + 1);
    }
    // Give a division a Num operand. `lhs` is null for `/=`, whose left side
    // is the variable. `times` is the product that makes the operand a Num:
    // `*`, `>>*>>` over a list (every element, whatever its shape), or none,
    // where only a literal operand is changed (a cross or a zip may be
    // handed a list that never ends).
    static void division(ExprPtr* lhs, ExprPtr& rhs, const char* times = "*") {
        if ((lhs && numShaped(lhs->get())) || numShaped(rhs.get())) return;
        if (lhs && smallInt(lhs->get())) { *lhs = asNum(**lhs); return; }
        if (smallInt(rhs.get())) { rhs = asNum(*rhs); return; }
        if (!times) return;
        auto m = std::make_unique<Binary>();
        m->op = times;
        m->line = rhs->line;
        m->rhs = numLit(1.0, "1e0", *rhs);
        m->lhs = std::move(rhs);
        rhs = std::move(m);
    }
    void expr(Expr& e) override {
        switch (e.kind) {
            case NK::NumLit: {
                auto& n = static_cast<NumLit&>(e);
                double v;
                if (!n.isRat || n.imaginary || !literalNum(n, v)) break;
                n.v = v; n.isRat = false;
                n.bigNum.clear(); n.bigDen.clear();
                break;
            }
            case NK::Binary: {
                auto& b = static_cast<Binary&>(e);
                if (!divisions || !b.lhs || !b.rhs) break;
                if (b.op == "/") division(&b.lhs, b.rhs);
                else if (hyperDiv(b.op)) division(&b.lhs, b.rhs, ">>*>>");
                else if (listDiv(b.op)) division(&b.lhs, b.rhs, nullptr);
                break;
            }
            case NK::Assign: {
                auto& a = static_cast<Assign&>(e);
                if (divisions && a.op == "/=" && a.value && !a.userOp) division(nullptr, a.value);
                break;
            }
            default: break;
        }
    }
};

// ---- the boundary of a kept unit ---------------------------------------

// A unit that names Rat runs as written, and what it declared a Rat stays
// one. But the values that reach it now come from units that compute with
// Nums: a `Rat $x` parameter is handed `19.99e0`, a `has Rat $.price` is built
// from one, a `my Rat $r` is assigned a switched routine's result. Each such
// declaration becomes the coercion type `Rat(Num)`, which Raku already has:
// a Rat is taken as it is, a Num is converted with `.Rat`, and anything else
// is refused as before. A `multi` with other candidates in the unit is left
// alone: a coercion there would take the Nums a sibling candidate is written
// for. A lone `multi` is a routine like any other.
struct MultiNames : AstVisitor {
    std::unordered_map<std::string, int> count;
    void stmt(Stmt& s) override {
        if (s.kind == NK::SubDecl && static_cast<SubDecl&>(s).isMulti) count[static_cast<SubDecl&>(s).name]++;
    }
};
struct Boundary : AstVisitor {
    const std::unordered_map<std::string, int>& multis;
    explicit Boundary(const std::unordered_map<std::string, int>& m) : multis(m) {}
    static void params(std::vector<Param>& ps) {
        for (auto& p : ps) {
            if (p.sigil == '$' && p.type == "Rat" && !p.coerce && !p.typeCapture) { p.coerce = true; p.coerceFrom = "Num"; }
            if (p.subSig) params(*p.subSig);
        }
    }
    void expr(Expr& e) override {
        if (e.kind == NK::BlockExpr) params(static_cast<BlockExpr&>(e).params);
        else if (e.kind == NK::VarExpr) {
            auto& v = static_cast<VarExpr&>(e);
            if (v.declare && v.hasDecl() && !v.name.empty() && v.name[0] == '$' &&
                v.d().declType == "Rat" && v.d().declCoerce.empty()) {
                v.dm().declCoerce = "Rat";
                v.dm().declCoerceFrom = "Num";
            }
        }
    }
    void stmt(Stmt& s) override {
        if (s.kind == NK::SubDecl) {
            auto& d = static_cast<SubDecl&>(s);
            if (d.isProto) return;
            if (d.isMulti) if (auto it = multis.find(d.name); it == multis.end() || it->second != 1) return;
            params(d.params);
            for (auto& alt : d.altParams) params(alt);
        }
        else if (s.kind == NK::ClassDecl)
            for (auto& a : static_cast<ClassDecl&>(s).attrs)
                if (a.sigil == '$' && a.type == "Rat" && !a.coerce) { a.coerce = true; a.coerceFrom = "Num"; }
    }
    static void apply(Program& prog) {
        MultiNames names;
        walkAst(prog, names);
        Boundary b(names.count);
        walkAst(prog, b);
    }
};

// ---- the report --------------------------------------------------------

const char* kindName(int k) {
    switch ((VT)k) {
        case VT::Nil: case VT::Any: case VT::Type: return "undefined";
        case VT::Bool: return "Bool";
        case VT::Int: return "Int";
        case VT::Num: return "Num";
        case VT::Str: return "Str";
        case VT::Rat: return "Rat";
        case VT::Complex: return "Complex";
        case VT::Array: return "Array";
        case VT::Hash: return "Hash";
        default: return "an object";
    }
}
std::string count(uint64_t n) {   // 2000000 -> 2,000,000
    std::string s = std::to_string(n);
    for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
    return s;
}
std::string times(uint64_t n) { return n == 1 ? "once" : count(n) + " times"; }

// A unit's source lines, for the text beside a line number.
struct Lines {
    std::map<std::string, std::vector<std::string>> files;
    std::string at(const std::string& file, int line) {
        auto it = files.find(file);
        if (it == files.end()) {
            std::vector<std::string> ls;
            std::ifstream in(file);
            for (std::string l; in && std::getline(in, l);) ls.push_back(l);
            it = files.emplace(file, std::move(ls)).first;
        }
        if (line < 1 || (size_t)line > it->second.size()) return std::string();
        std::string l = it->second[(size_t)line - 1];
        const size_t b = l.find_first_not_of(" \t");
        l = b == std::string::npos ? std::string() : l.substr(b);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (l.size() > 56) { l.resize(53); while (!l.empty() && ((unsigned char)l.back() & 0xC0) == 0x80) l.pop_back(); l += "..."; }
        return l;
    }
};

} // namespace

// ---- the entry points ---------------------------------------------------

void onUnit(Program& prog, const std::string& name, const std::string& file) {
    const Mode m = mode();
    if (m == Mode::Off || m == Mode::Fat) return;   // (fat changes no tree: it is a default, read at an overflow)
    std::lock_guard<std::mutex> lk(g_mu);
    g_units.emplace_back();
    UnitInfo& u = g_units.back();
    u.name = name; u.file = file;
    Scan scan(u, (int)g_units.size() - 1, m == Mode::Check);
    walkAst(prog, scan);
    if (m == Mode::Check) { recording = true; return; }
    if (u.kept) {
        // The main program is the one the user named: say why nothing changed.
        if (g_units.size() == 1)
            std::fprintf(stderr, "--rat=num: %s names %s (line %d), so it runs as written\n",
                         name.c_str(), u.keptWord.c_str(), u.keptLine);
        Boundary::apply(prog);
        return;
    }
    Rewrite rw(!u.ownDiv);
    walkAst(prog, rw);
}

void compileUnit(Program& prog, const std::string& name, bool program) {
    if (mode() != Mode::Num) return;
    UnitInfo u;
    u.name = name;
    Scan scan(u, 0, false);
    walkAst(prog, scan);
    if (u.kept) {
        if (program)
            std::fprintf(stderr, "--rat=num: %s names %s (line %d), so it is compiled as written\n",
                         name.c_str(), u.keptWord.c_str(), u.keptLine);
        Boundary::apply(prog);
        return;
    }
    Rewrite rw(!u.ownDiv);
    walkAst(prog, rw);
}

bool enter(const Assign* a) {
    if (t_inside == a) { t_inside = nullptr; return false; }   // store()'s own call
    return true;
}

Value store(Interpreter& I, Assign* a, bool sink) {
    t_inside = a;
    Value out = RatNumHooks::assign(I, a, sink);
    StoreSite* site = nullptr;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        if (auto it = g_stores.find(a); it != g_stores.end()) site = it->second.get();
    }
    if (!site) return out;
    VT held;
    try { held = kindOf(I.eval(site->read.get())); }
    catch (...) { return out; }   // the variable is out of reach here: nothing to say
    std::lock_guard<std::mutex> lk(g_mu);
    site->seen.add(held, ++g_tick);
    Flow& f = *site->flow;
    if (site->declares) f.last = -1;
    if (f.last >= 0 && f.last != (int)held) {
        f.changes++;
        if (f.last == (int)VT::Rat && held == VT::Num) f.ratToNum++;
    }
    f.last = (int)held;
    return out;
}

} // namespace ratnum

// `$*RAT-OVERFLOW`, as Rakudo's Rational arithmetic reads it at the moment a
// result no longer fits: the type object the variable holds decides. Its
// messages are Rakudo's. A class of the program's own with an UPGRADE-RAT
// method is not called: the result is a Num, as by default.
Value RatNumHooks::overflowed(Value rat) {
    std::string how = ratnum::mode() == ratnum::Mode::Fat ? "FatRat" : "Num";
    if (Value* p = Interpreter::findDynamicLenient("$*RAT-OVERFLOW")) how = p->typeName();
    if (how == "FatRat") { rat.setFatRat(true); return rat; }
    if (how == "Num") return Value::number(rat.toNum());
    const std::string frac = rat.ratN()->toString() + " / " + rat.ratD()->toString();
    if (how == "CX::Warn") {
        const std::string msg = "Downgrading Rat " + frac + " to Num";
        if (Interpreter* I = attachedInterpreter()) I->warnUninit(msg); else std::fprintf(stderr, "%s\n", msg.c_str());
        return Value::number(rat.toNum());
    }
    const std::string msg = "Upgrading of Rat " + frac + " not allowed";
    if (how == "Exception") throw RakuError{Value::typeObj("X::AdHoc"), msg};
    if (how == "Failure") return armedFailure("X::AdHoc", msg);
    return Value::number(rat.toNum());
}

Value RatNumHooks::division(Interpreter& I, Expr* e) {
    Value v = I.evalBinary(static_cast<Binary*>(e));
    std::lock_guard<std::mutex> lk(ratnum::g_mu);
    if (auto it = ratnum::g_divs.find(e); it != ratnum::g_divs.end()) {
        it->second.runs++;
        if (ratnum::kindOf(v) == VT::Rat) it->second.rats++;
    }
    return v;
}

namespace ratnum {

Value overflowed(Value rat) { return RatNumHooks::overflowed(std::move(rat)); }

void report() {
    if (mode() != Mode::Check || !recording) return;
    recording = false;
    std::lock_guard<std::mutex> lk(g_mu);
    if (g_units.empty()) return;
    Lines src;
    FILE* o = stderr;
    const int ratK = (int)VT::Rat;
    const std::string& prog = g_units[0].name;
    const std::string again = prog == "-e" ? "PROGRAM" : prog;   // what to type after the flag

    // Which units took part: with more than one, every line says whose it is.
    std::vector<char> active(g_units.size(), 0);
    for (auto& d : g_divs) if (d.second.rats) active[(size_t)d.second.unit] = 1;
    for (auto& s : g_stores) if (s.second->seen.n[ratK]) active[(size_t)s.second->unit] = 1;
    active[0] = 1;
    const bool many = std::count(active.begin(), active.end(), 1) > 1;
    auto where = [&](int unit, int line) {
        return (many ? g_units[(size_t)unit].name + " " : std::string()) + "line " + std::to_string(line);
    };
    // Rows of three columns, the first two padded to their widest entry.
    struct Row { std::string a, b, c; };
    auto table = [&](const std::vector<Row>& rows) {
        size_t wa = 0, wb = 0;
        for (auto& r : rows) { wa = std::max(wa, r.a.size()); wb = std::max(wb, r.b.size()); }
        for (auto& r : rows) {
            if (r.c.empty()) std::fprintf(o, "  %-*s  %s\n", (int)wa, r.a.c_str(), r.b.c_str());
            else std::fprintf(o, "  %-*s  %-*s  %s\n", (int)wa, r.a.c_str(), (int)wb, r.b.c_str(), r.c.c_str());
        }
    };

    std::fprintf(o, "\n--rat=check: %s\n", prog.c_str());

    // 1. where Rats were made: the divisions, one row for each line
    std::map<std::pair<int, int>, uint64_t> byLine;
    for (auto& d : g_divs) if (d.second.rats) byLine[{d.second.unit, d.second.line}] += d.second.rats;
    std::vector<std::pair<std::pair<int, int>, uint64_t>> made(byLine.begin(), byLine.end());
    std::stable_sort(made.begin(), made.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
    int litTotal = 0;
    for (size_t i = 0; i < g_units.size(); i++) if (active[i]) litTotal += g_units[i].literals;
    bool anyHeld = false;
    for (auto& s : g_stores) if (s.second->seen.n[ratK]) anyHeld = true;
    if (made.empty() && !litTotal && !anyHeld) {
        std::fprintf(o, "\nNo division made a Rat, no variable held one, and the program writes no\n"
                        "decimal literal: --rat=num would change nothing.\n");
        return;
    }
    if (!made.empty()) {
        std::fprintf(o, "\nDivisions that made a Rat\n");
        std::vector<Row> rows;
        for (size_t i = 0; i < made.size() && i < 12; i++)
            rows.push_back({where(made[i].first.first, made[i].first.second), times(made[i].second),
                            src.at(g_units[(size_t)made[i].first.first].file, made[i].first.second)});
        table(rows);
        if (made.size() > 12) std::fprintf(o, "  ... and %zu more lines\n", made.size() - 12);
    }
    if (litTotal) {
        std::fprintf(o, "\nDecimal literals, each one a Rat\n");
        std::vector<Row> rows;
        for (size_t i = 0; i < g_units.size(); i++) {
            const UnitInfo& u = g_units[i];
            if (!u.literals || !active[i]) continue;
            std::vector<int> ls = u.literalLines;
            std::sort(ls.begin(), ls.end());
            ls.erase(std::unique(ls.begin(), ls.end()), ls.end());
            std::string at = ls.size() == 1 ? "on line " : "on lines ";
            for (size_t k = 0; k < ls.size() && k < 8; k++) at += (k ? ", " : "") + std::to_string(ls[k]);
            if (ls.size() > 8) at += ", ...";
            rows.push_back({u.name, std::to_string(u.literals), at});
        }
        table(rows);
    }

    // 2. the variables that held one
    struct Var { int unit = 0, declLine = 0, firstLine = 0; std::string name; Seen seen; };
    std::map<std::tuple<int, std::string, int>, Var> vars;
    for (auto& s : g_stores) {
        const StoreSite& st = *s.second;
        Var& v = vars[{st.unit, st.name, st.declLine}];
        if (v.name.empty()) { v.unit = st.unit; v.declLine = st.declLine; v.firstLine = st.line; v.name = st.name; }
        v.firstLine = std::min(v.firstLine, st.line);
        for (int k = 0; k < kKinds; k++) {
            if (!st.seen.n[k]) continue;
            if (!v.seen.n[k] || st.seen.first[k] < v.seen.first[k]) v.seen.first[k] = st.seen.first[k];
            v.seen.n[k] += st.seen.n[k];
        }
    }
    std::vector<const Var*> held;
    for (auto& kv : vars) if (kv.second.seen.n[ratK]) held.push_back(&kv.second);
    std::sort(held.begin(), held.end(), [&](const Var* a, const Var* b) {
        return a->seen.n[ratK] != b->seen.n[ratK] ? a->seen.n[ratK] > b->seen.n[ratK]
             : a->unit != b->unit ? a->unit < b->unit : a->name < b->name;
    });
    if (!held.empty()) {
        std::fprintf(o, "\nVariables that held a Rat\n");
        std::vector<Row> rows;
        bool outgrew = false;
        for (size_t i = 0; i < held.size() && i < 16; i++) {
            const Var* v = held[i];
            // the kinds in the order the variable first took them
            std::vector<int> order;
            for (int k = 0; k < kKinds; k++) if (v->seen.n[k]) order.push_back(k);
            std::sort(order.begin(), order.end(), [&](int a, int b) { return v->seen.first[a] < v->seen.first[b]; });
            // "then" only when it is true: each kind held once, one after
            // another. A variable that went back and forth (a Rat again for
            // every point, a Num once it overflowed) is given as counts, with
            // how often it left Rat for Num.
            const Flow& f = g_flows[{v->unit, v->name, v->declLine}];
            const bool inTurn = f.changes + 1 == order.size();
            std::string was;
            for (size_t j = 0; j < order.size(); j++)
                was += std::string(!j ? "" : inTurn ? ", then " : ", ") + kindName(order[j]) + " " + times(v->seen.n[order[j]]);
            // (no change at all, with several kinds: a variable declared anew
            // for every store, each one holding what it was given)
            if (!inTurn && f.changes)
                was += f.ratToNum ? ", going from Rat to Num " + times(f.ratToNum) : std::string(", back and forth");
            rows.push_back({v->name, where(v->unit, v->declLine ? v->declLine : v->firstLine), was});
            if (f.ratToNum) outgrew = true;
        }
        table(rows);
        if (held.size() > 16) std::fprintf(o, "  ... and %zu more\n", held.size() - 16);
        if (outgrew)
            std::fprintf(o, "  A variable usually goes from Rat to Num because exact arithmetic needed a\n"
                            "  denominator past 64 bits, and the result of that is a Num. From that store\n"
                            "  on, until it is given a Rat again, the program computes with Nums already.\n"
                            "  --rat=fat keeps such a result exact, as a FatRat.\n");
    }

    // 3. what --rat=num would do, unit by unit
    std::fprintf(o, "\nWith --rat=num\n");
    std::vector<Row> rows;
    auto n = [](int k, const char* what) { return std::to_string(k) + " " + what + (k == 1 ? "" : "s"); };
    for (size_t i = 0; i < g_units.size(); i++) {
        const UnitInfo& u = g_units[i];
        if (!(active[i] || u.literals)) continue;
        if (u.kept)
            rows.push_back({u.name, "kept as written", "it names " + u.keptWord + " (line " + std::to_string(u.keptLine) + ")"});
        else if (u.ownDiv)
            rows.push_back({u.name, n(u.literals, "literal") + " become Nums",
                            "its divisions are kept: it declares an operator of its own"});
        else
            rows.push_back({u.name, n(u.literals, "literal") + " and " + n(u.divisions, "division") + " give Nums", ""});
    }
    table(rows);
    std::fprintf(o, "\nA Num is a 64-bit float: 0.1 + 0.2 is no longer exactly 0.3, and a division by\n"
                    "zero fails at the division. To see what that does to this program:\n"
                    "  rakupp --rat=compare %s   run it each way; compare the output and the time\n"
                    "  rakupp --rat=num %s       run it with Nums\n"
                    "The other way, where the program has to stay exact:\n"
                    "  rakupp --rat=fat %s       a Rat that outgrows 64 bits becomes a FatRat, not a Num\n",
                 again.c_str(), again.c_str(), again.c_str());
}

} // namespace ratnum
} // namespace rakupp
