// The program's own operators, for the C++ backend (Codegen.cpp) and the JS
// backend: which routines declare one, and which of those compiled code cannot
// honour. Free functions over the AST, kept apart from Codegen.cpp, which is at
// its size ceiling (tools/source-helpers/budget.txt).
#include <algorithm>
#include <cstring>
#include "../Codegen.h"
#include "../CodegenElem.h"
#include "../Ast.h"
#include "../UserInfix.h"
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

bool codegenHasStarLit(Expr* e); bool codegenIsSliceSubscript(const Expr* i);   // (Whatever.cpp)

// ---- the program's own operators (Codegen::lexOps_, and the JS backend's) ----

// `infix:<+>` → the category and the spelling; false for any other name
bool operatorRoutineName(const std::string& n, std::string& cat, std::string& op) {
    const size_t c = n.find(":<");
    if (c == std::string::npos || n.size() < c + 4 || n.back() != '>') return false;
    cat = n.substr(0, c);
    if (cat != "infix" && cat != "prefix" && cat != "postfix") return false;
    op = n.substr(c + 2, n.size() - c - 3);
    return true;
}

std::vector<OperatorDecl> declaredOperators(Program& prog) {
    std::vector<OperatorDecl> out;
    std::string cat, op;
    // where: 1 the unit's statements, 2 a class body's, 3 inside one of those, 0 anywhere else
    std::function<void(Node*, int)> walk = [&](Node* n, int where) {
        if (!n) return;
        const bool inBody = where >= 2;
        auto binding = [&](const std::string& nm) {
            if (nm.size() > 1 && nm[0] == '&' && operatorRoutineName(nm.substr(1), cat, op))
                out.push_back({nm.substr(1), nullptr, false, inBody, n->line});
        };
        auto params = [&](const std::vector<Param>& ps) { for (auto& p : ps) binding(p.name); };
        switch (n->kind) {
            case NK::SubDecl: {
                auto* d = static_cast<SubDecl*>(n);
                if (!d->isMethod && operatorRoutineName(d->name, cat, op))
                    out.push_back({d->name, d, where == 1, inBody, d->line});
                params(d->params);
                for (auto& a : d->altParams) params(a);
                break;
            }
            case NK::BlockExpr: params(static_cast<BlockExpr*>(n)->params); break;
            case NK::ForStmt: params(static_cast<ForStmt*>(n)->params); break;
            case NK::WhileStmt: params(static_cast<WhileStmt*>(n)->params); break;
            case NK::GivenStmt: params(static_cast<GivenStmt*>(n)->params); break;
            case NK::IfStmt: {
                auto* i = static_cast<IfStmt*>(n);
                for (auto& ps : i->branchParams) params(ps);
                params(i->elseParams);
                break;
            }
            case NK::VarDecl: for (auto& nm : static_cast<VarDecl*>(n)->names) binding(nm); break;
            case NK::VarExpr: if (static_cast<VarExpr*>(n)->declare) binding(static_cast<VarExpr*>(n)->name); break;
            case NK::ClassDecl: {   // (an attribute's default cannot declare an operator)
                auto* c = static_cast<ClassDecl*>(n);
                for (auto& m : c->methods) walk(m.get(), 0);
                for (auto& st : c->body) walk(st.get(), 2);
                return;
            }
            default: break;
        }
        forEachAstChild(n, [&](Node* ch) { walk(ch, inBody ? 3 : 0); });
    };
    for (auto& st : prog.stmts) walk(st.get(), 1);
    return out;
}

std::set<std::string> declaredOperatorNames(Program& prog) {
    std::set<std::string> out;
    for (auto& d : declaredOperators(prog)) out.insert(d.name);
    return out;
}

std::string operatorDeclRefusal(const std::string& name, bool classBody) {
    // Spellings with an arm of their own — a thunk, a list infix, a container
    // test, a sequence or range, a junction, a mixin — in the emitters or in
    // evalBinary: the call to the user's routine is never reached for them.
    static const std::set<std::string> kOwnInfix = {
        "&&", "and", "||", "or", "//", "andthen", "orelse", "notandthen", "^^", "xor", "&", "|", "^",
        "~~", "!~~", "xx", "...", "...^", "^...", "^...^", "..", "..^", "^..", "^..^", "Z", "X",
        "does", "but", "=:=", "!=:=", "==>", "<==", "ff", "fff", "ff^", "fff^", "^ff", "^fff", "^ff^",
        "^fff^", ",", "=>", "o", "\xE2\x88\x98"};
    // The lexer spells `×` `÷` `−` `≤` `≥` `≠` as their ASCII twins, so a
    // routine under one of these names never meets the operator it overloads.
    static const std::set<std::string> kTwins = {
        "\xC3\x97", "\xC3\xB7", "\xE2\x88\x92", "\xE2\x89\xA4", "\xE2\x89\xA5", "\xE2\x89\xA0"};
    std::string cat, op;
    if (!operatorRoutineName(name, cat, op)) return "";
    if ((cat == "infix" && kOwnInfix.count(op)) || (cat == "prefix" && (op == "++" || op == "--")) ||
        (cat == "postfix" && (op == "++" || op == "--" || op == "i")))
        return "the program's own " + name + ", an operator compiled code evaluates itself";
    if (cat == "infix" && kTwins.count(op))
        return "the program's own " + name + ", which compiled code meets under its ASCII twin";
    if (classBody) return "the operator " + name + " declared inside a class body";
    return "";
}

// A candidate over CORE types joins the built-in's own dispatch in the
// interpreter (userInfixOverCore: narrower wins, a tie is ambiguous), which no
// compiled dispatcher models — and a lane that reads only Ints would never ask
// it. Which candidates those are is the interpreter's own test (UserInfix.h,
// which noteUserInfixCandidate arms that dispatch by): `(Cool $a, Str $b)` is
// one, and `1 + "2"` is its. A type the program does not declare is taken to be
// a core one, as the interpreter takes it until the type is declared.
// A candidate naming one of the program's ENUMS is refused too: an enum value
// is a core value (`Green` is an Int), so the built-in has a candidate of its
// own for it and the user's answers only where it is the narrower one
// (userInfixForOperands), which compiled code cannot weigh either.
std::string coreTypedMultiRefusal(const std::vector<Program*>& units, const std::string& name,
                                  const std::vector<SubDecl*>& cands, int& line) {
    std::string cat, op;
    bool stringOp;
    if (!operatorRoutineName(name, cat, op) || cat != "infix" || !userInfixModelledOp(op, stringOp)) return "";
    std::map<std::string, std::string> subsetOf;
    std::set<std::string> classes, enums;
    auto own = [](std::set<std::string>& in, const std::string& n) {   // full and short, as a parameter may spell it
        in.insert(n);
        if (size_t c = n.rfind("::"); c != std::string::npos) in.insert(n.substr(c + 2));
    };
    std::function<void(std::vector<StmtPtr>&)> types = [&](std::vector<StmtPtr>& ss) {
        for (auto& st : ss) {
            if (st->kind == NK::SubsetDecl)
                subsetOf[static_cast<SubsetDecl*>(st.get())->name] = static_cast<SubsetDecl*>(st.get())->baseType;
            else if (st->kind == NK::ClassDecl) {
                own(classes, static_cast<ClassDecl*>(st.get())->name);
                types(static_cast<ClassDecl*>(st.get())->body);
            }
            else if (st->kind == NK::EnumDecl) own(enums, static_cast<EnumDecl*>(st.get())->name);
        }
    };
    for (Program* u : units) types(u->stmts);
    auto baseOf = [&](const std::string& t) { auto it = subsetOf.find(t); return it == subsetOf.end() ? std::string() : it->second; };
    auto isClass = [&](const std::string& t) { return classes.count(t) != 0; };
    auto kind = [&](const Param* p, std::string& t) {
        t = p->type;
        return p->litVal ? InfixParamKind::Core : userInfixTypeKindOf(t, baseOf, isClass);
    };
    for (const SubDecl* d : cands) {
        const Param *a, *b;
        if (!userInfixParams(&d->params, a, b)) continue;
        std::string ta, tb;
        const InfixParamKind ka = kind(a, ta), kb = kind(b, tb);
        if (enums.count(ta) || enums.count(tb)) {
            line = d->line;
            return "a multi " + name + " with a candidate over an enum, whose values meet the built-in operator's "
                   "own candidates";
        }
        if (ka != InfixParamKind::Other && kb != InfixParamKind::Other) {
            line = d->line;
            return "a multi " + name + " with a candidate over core types, which meets the built-in operator's "
                   "own candidates";
        }
    }
    return "";
}

bool calmExpr(const Expr* e, const std::function<bool(const std::string&)>& declared) {
    static const std::set<std::string> kCalm = {"+", "-", "*", "/", "%", "**", "div", "mod", "gcd", "lcm", "~", "x", "min", "max",
        "==", "!=", "<", ">", "<=", ">=", "eq", "ne", "lt", "gt", "le", "ge", "+&", "+|", "+^", "+<", "+>", "%%"};
    if (!e) return false;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: return true;
        case NK::VarExpr: {
            auto* v = static_cast<const VarExpr*>(e);
            return !v->declare && v->name.size() > 1 && (v->name[0] == '$' || v->name[0] == '@' || v->name[0] == '%');
        }
        case NK::InterpStr:
            for (auto& p : static_cast<const InterpStr*>(e)->parts) if (!p || p->kind != NK::StrLit) return false;
            return true;
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            return kCalm.count(b->op) && !declared("infix:<" + b->op + ">") && calmExpr(b->lhs.get(), declared) && calmExpr(b->rhs.get(), declared);
        }
        case NK::Index: {
            auto* ix = static_cast<const Index*>(e);
            return !ix->multiDim && !ix->zen && !ix->semicolonSub && ix->adverb.empty() && calmExpr(ix->base.get(), declared) && calmExpr(ix->index.get(), declared);
        }
        default: return false;
    }
}

std::string opInCode(const std::string& pat, const std::map<std::string, int>& subs, const std::set<std::string>& multis) {
    if (pat.find('{') == std::string::npos) return "";
    auto part = [&](size_t i) { return i < pat.size() && (std::isalnum((unsigned char)pat[i]) || pat[i] == '_' || pat[i] == '-'); };
    auto used = [&](const std::string& name) -> std::string {
        const size_t lt = name.find(":<");
        if (lt == std::string::npos || name.back() != '>') return "";
        const std::string kind = name.substr(0, lt);
        if (kind != "infix" && kind != "prefix" && kind != "postfix" && kind != "circumfix" && kind != "postcircumfix") return "";
        std::string op = name.substr(lt + 2, name.size() - lt - 3);
        if (const size_t sp = op.find(' '); sp != std::string::npos) op.resize(sp);   // (a circumfix by its opener)
        if (op.empty()) return "";
        const bool word = std::isalpha((unsigned char)op[0]) != 0;
        for (size_t at = pat.find(op); at != std::string::npos; at = pat.find(op, at + 1))
            if (!word || !((at > 0 && part(at - 1)) || part(at + op.size()))) return op;
        return "";
    };
    for (auto& s : subs) if (std::string op = used(s.first); !op.empty()) return op;
    for (auto& m : multis) if (std::string op = used(m); !op.empty()) return op;
    return "";
}

bool builtinWordInfix(const std::string& name) {
    static const std::set<std::string> kWords = {
        "x", "xx", "eq", "ne", "lt", "gt", "le", "ge", "cmp", "leg", "coll", "unicmp", "eqv", "min", "max", "minmax",
        "div", "mod", "gcd", "lcm", "before", "after", "but", "does", "o", "and", "or", "xor", "andthen", "orelse", "notandthen"};
    return name.size() > 8 && name.compare(0, 7, "infix:<") == 0 && kWords.count(name.substr(7, name.size() - 8)) > 0;
}

bool keyMayHoldList(const Expr* k, const std::set<std::string>& bound) {
    if (!k) return false;
    if (k->kind == NK::Ternary) {
        auto* t = static_cast<const Ternary*>(k);
        for (const Expr* arm : {t->then.get(), t->els.get()})
            if (arm && (arm->kind == NK::Range || arm->kind == NK::ListExpr || arm->kind == NK::Call || arm->kind == NK::MethodCall || keyMayHoldList(arm, bound)))
                return true;
        return false;
    }
    if (k->kind == NK::NameTerm) return true;   // (`my \r = 1..2; @a[r] = …`)
    if (k->kind != NK::VarExpr) return false;
    auto* v = static_cast<const VarExpr*>(k);
    if (v->declare || v->name.empty()) return false;
    return v->name == "$_" || !std::strchr("$@%&", v->name[0]) || bound.count(v->name);
}

const char* elemOpRefusal(const Index* ix) {
    if (!ix->adverb.empty()) return "index adverb on assignment";
    if (!ix->index || codegenIsSliceSubscript(ix->index.get())) return "assignment to a slice";
    if (ix->multiDim) return "a multi-dimensional index in this position";
    const NK bk = ix->base->kind;
    return bk != NK::VarExpr && bk != NK::Index && bk != NK::Unary ? "assignment to nested index" : nullptr;
}

// How the generated code names the container: its place may be asked for
// twice, so the subscripts on the way to it are taken once, into `decls`
struct ElemPath { std::string decls, place, peek; };
static ElemPath elemPath(Expr* e, const ElemOpWith& w) {
    auto* ix = e->kind == NK::Index ? static_cast<Index*>(e) : nullptr;
    if (!ix || elemOpRefusal(ix) || ix->base->kind == NK::Unary) {
        const std::string place = w.place(e);   // (or it refuses)
        if (!ix) return {"", place, "&" + place};
        return {"Value& __eb = " + place + "; ", "__eb", "&__eb"};
    }
    w.note(ix->base.get());
    ElemPath p = elemPath(ix->base.get(), w);
    const std::string k = "__k" + std::to_string(p.decls.size()), args = ", " + k + (ix->isHash ? ", true)" : ", false)");
    p.decls += "Value " + k + " = " + w.key(ix) + "; ";
    const bool star = !ix->isHash && codegenHasStarLit(ix->index.get());
    p.place = star ? "rtIndexRefW(" + p.place + ", " + k + ")" : "rtIndexRef(" + p.place + args;
    p.peek = "rtElemPeek(" + p.peek + args;
    return p;
}
std::string elemOpText(Index* ix, const char* fn, const std::string& op, const std::string& name, const std::string& rhs,
                       const std::string& via, const ElemOpWith& w) {
    const bool deref = ix->base->kind == NK::Unary;
    w.note(deref ? nullptr : ix->base.get());
    const ElemPath p = deref ? ElemPath{"Value& __eb = " + w.deref(ix) + "; ", "__eb", "&__eb"} : elemPath(ix->base.get(), w);
    return "([&]()->Value{ " + p.decls + "Value __ek = " + w.key(ix) + "; return " + fn + "(RT, " + op + ", " + p.peek +
           ", [&]()->Value&{ return " + p.place + "; }, __ek, " + (ix->isHash ? "true, " : "false, ") + name +
           ", [&]()->Value{ return " + rhs + "; }" + (via.empty() ? "" : ", [&](Value& __ua, const Value& __ub){ " + via + "; }") + "); }())";
}

static std::vector<Expr*> keysToHold(Expr* place, bool ownKey, const HeldKeys& held) {
    PlaceNodes nodes;
    std::vector<Expr*> keys;
    placeNodes(place, ownKey, nodes);
    for (size_t i = 0; i < nodes.n; i++)
        if (nodes[i].key && !held.count(nodes[i].e) && !codegenHasStarLit(nodes[i].e)) keys.push_back(nodes[i].e);
    return keys;
}
std::string withHeldKeys(const std::vector<Expr*>& places, bool ownKey, HeldKeys& held, const std::function<std::string()>& fresh,
                         const std::function<std::string(Expr*)>& ex, const std::function<std::string()>& emit) {
    struct Was { HeldKeys& h; HeldKeys old; ~Was() { h = std::move(old); } } was{held, held};
    std::string taken;
    for (Expr* p : places)
        for (Expr* k : keysToHold(p, ownKey, held)) {
            const std::string name = fresh();
            taken += "Value " + name + " = " + ex(k) + "; ";
            held[k] = name;
        }
    const std::string body = emit();
    return taken.empty() ? body : "([&]()->Value{ " + taken + "return " + body + "; }())";
}
std::vector<Expr*> storePlaces(const Assign* a) {
    const NK k = a->target->kind;
    if (k == NK::Index ? a->op == "=" : k == NK::MethodCall && a->op != ":=") return {a->target.get()};
    return {};
}
bool ownKeyFirst(const Assign* a) {
    if (a->target->kind != NK::Index) return false;
    auto* ix = static_cast<Index*>(a->target.get());
    return (ix->base->kind != NK::VarExpr || !quietExpr(a->value.get())) && ix->index && !ix->multiDim && ix->index->kind != NK::Call && ix->index->kind != NK::MethodCall;
}
// Positions count the positional arguments only: in `f(:k, $x)` position 0 is
// argument 1. Those the call does not have are left out.
std::vector<int> rwArgsAt(const Call* c, const std::vector<int>& rw) {
    std::vector<int> at;
    int pos = 0;
    for (size_t i = 0; i < c->args.size(); i++) {
        if (syntacticNamedPair(c->args[i].get())) continue;
        if (std::find(rw.begin(), rw.end(), pos++) != rw.end()) at.push_back((int)i);
    }
    return at;
}
std::vector<Expr*> heldArgs(const Call* c, const std::vector<int>& rw, const HeldKeys& held, const char*& why) {
    std::vector<Expr*> places;
    size_t upTo = 0;
    for (int i : rwArgsAt(c, rw))
        if (!keysToHold(c->args[i].get(), true, held).empty()) {
            places.push_back(c->args[i].get());
            upTo = std::max(upTo, (size_t)i);
        }
    for (size_t i = 0; i < upTo; i++) {
        const Expr* a = c->args[i].get();
        if (!places.empty() && a->kind != NK::IntLit && a->kind != NK::StrLit && std::find(places.begin(), places.end(), a) == places.end())
            why = "an argument before an `is rw` one whose subscript runs code";
    }
    return places;
}

} // namespace rakupp
