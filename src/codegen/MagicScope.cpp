// Can a routine's body, or a block's, set or read its routine's `$/` or `$!`?
//
// Rakudo gives every routine a `$/` and a `$!` of its own, which begin as Nil
// and which the blocks written in it share. The emitter opens a scope for them
// (RtMagicScope, and RtMagicIn in such a block) only where this says the body
// can touch one, so a routine that cannot pays nothing. A yes too many costs a
// pooled frame; a no too many is a wrong answer, so what cannot be told is yes.
#include "../Ast.h"
#include "../AsciiCtype.h"
#include "../Codegen.h"
#include <set>
#include <string>
#include <vector>

namespace rakupp {

namespace {
// `$/`, `$0`, `@0`
bool matchName(const std::string& n) {
    if (n.size() < 2) return false;
    if (n == "$/") return true;
    if (n[0] != '$' && n[0] != '@') return false;
    for (size_t i = 1; i < n.size(); i++) if (!ascii::isdigit((unsigned char)n[i])) return false;
    return true;
}
bool scalarRead(const Node* n) {
    if (!n || n->kind != NK::VarExpr) return false;
    const std::string& v = static_cast<const VarExpr*>(n)->name;
    return v.size() > 1 && v[0] == '$' && v[1] != '*' && v[1] != '?';
}
// a matcher that is no regex whatever the program does
bool plainMatcher(const Expr* e) {
    if (!e) return true;
    switch (e->kind) {
        case NK::IntLit: case NK::NumLit: case NK::StrLit: case NK::InterpStr: case NK::BoolLit:
        case NK::Range: case NK::AllomorphLit: case NK::Pair: case NK::Whatever: return true;
        default: return false;
    }
}
}   // namespace

// What the whole program says about regexes held in variables: whether one can
// be, and whether one is (a literal that is not a match on the spot), in which
// case `if $rx` is a match too.
MagicFacts codegenMagicFacts(const Program& prog) {
    MagicFacts f;
    f.anyRegex = f.regexValues = false;
    std::function<void(Node*, Node*)> walk = [&](Node* n, Node* up) {
        if (!n) return;
        if (n->kind == NK::RegexLit) {
            f.anyRegex = true;
            const bool onTheSpot = up && (up->kind == NK::MethodCall || up->kind == NK::WhenStmt || up->kind == NK::IfStmt ||
                (up->kind == NK::Binary && (static_cast<Binary*>(up)->op == "~~" || static_cast<Binary*>(up)->op == "!~~")));
            if (!onTheSpot) f.regexValues = true;
        }
        if (n->kind == NK::NamedRegexDecl || n->kind == NK::UseStmt) f.anyRegex = true;
        if (n->kind == NK::Call && static_cast<Call*>(n)->name.compare(0, 4, "EVAL") == 0) f.anyRegex = f.regexValues = true;
        forEachAstChild(n, [&](Node* c) { walk(c, n); });
    };
    for (auto& s : prog.stmts) walk(s.get(), nullptr);
    return f;
}

// `matchBound`, `errorBound`: the routine has a parameter of that name, which
// its own mentions of it read (a method's `$/`). A routine written inside has
// its own two, so nothing in it counts.
bool codegenTouchesMagic(Node* root, const MagicFacts& f, bool matchBound, bool errorBound) {
    bool yes = false;
    auto cond = [&](const Node* c) { if (f.regexValues && scalarRead(c)) yes = true; };   // `if $rx`: a match on the topic
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || yes) return;
        switch (n->kind) {
            case NK::SubDecl: case NK::ClassDecl: return;
            case NK::BlockExpr: if (n != root && static_cast<BlockExpr*>(n)->isSub) return; break;
            case NK::RegexLit: case NK::SubstLit: yes = true; return;
            case NK::VarExpr: {
                const std::string& v = static_cast<VarExpr*>(n)->name;
                if ((!errorBound && v == "$!") || (!matchBound && matchName(v))) { yes = true; return; }
                break;
            }
            case NK::Block: if (static_cast<Block*>(n)->isCatch) { yes = true; return; } break;
            case NK::Unary: {
                auto* u = static_cast<Unary*>(n);
                if (u->op == "try") { yes = true; return; }
                if (u->op == "!" || u->op == "?" || u->op == "so" || u->op == "not") cond(u->operand.get());
                break;
            }
            case NK::Binary: {
                auto* b = static_cast<Binary*>(n);
                const std::string& o = b->op;
                if (o.size() >= 2 && o.find("~~") != std::string::npos) { if (f.anyRegex && !plainMatcher(b->rhs.get())) { yes = true; return; } }
                else if (o == "&&" || o == "||" || o == "and" || o == "or" || o == "^^" || o == "xor") { cond(b->lhs.get()); cond(b->rhs.get()); }
                break;
            }
            case NK::WhenStmt: if (f.anyRegex && !plainMatcher(static_cast<WhenStmt*>(n)->cond.get())) { yes = true; return; } break;
            case NK::IfStmt: for (auto& br : static_cast<IfStmt*>(n)->branches) cond(br.first.get()); break;
            case NK::Ternary: cond(static_cast<Ternary*>(n)->cond.get()); break;
            case NK::WhileStmt: cond(static_cast<WhileStmt*>(n)->cond.get()); break;
            case NK::RepeatStmt: cond(static_cast<RepeatStmt*>(n)->cond.get()); break;
            case NK::MethodCall: {
                auto* m = static_cast<MethodCall*>(n);
                static const std::set<std::string> kMatches = {"match", "subst", "subst-mutate", "trans", "parse", "subparse",
                                                               "parsefile", "ACCEPTS", "EVAL", "EVALFILE"};
                if (m->methodExpr || kMatches.count(m->method)) { yes = true; return; }
                break;
            }
            case NK::Call: if (static_cast<Call*>(n)->name.compare(0, 4, "EVAL") == 0) { yes = true; return; } break;
            default: break;
        }
        if (!yes) forEachAstChild(n, walk);
    };
    walk(root);
    return yes;
}

}   // namespace rakupp
