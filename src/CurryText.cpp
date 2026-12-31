// The source text of a `*` expression. `say * + 1` prints `* + 1`: a
// WhateverCode's .gist and .raku are what was written, spaces and comments
// kept, enclosing parentheses left out (Rakudo since 2026.08).
//
// The parser stamps the text on the stars themselves (stampCurryText), each
// time the expression around them grows, so a star ends up holding its
// outermost curry; the closure borrows it from there (setCurryText), and both
// compilers write it out as a literal (curryTextOf).
#include "Ast.h"
#include "Value.h"
#include <string>
#include <string_view>

namespace rakupp {

namespace {
bool wordOp(std::string_view op) {
    return !op.empty() && ((op[0] >= 'a' && op[0] <= 'z') || (op[0] >= 'A' && op[0] <= 'Z'));
}
// Calls `f` with each star the curry of `e` is made of; `f` answers true to
// stop. An operand that is a closure of its own (an item of a list, a side of
// `||`, an argument) is not gone into: it has its own text.
template <class F> bool eachCurryStar(const Expr* e, bool top, F& f) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Whatever: return !(e->inParens && !top) && f(static_cast<const WhateverExpr*>(e));
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            const std::string& op = b->op;
            if (b->curryClosed && !top) return false;
            if (op == "&&" || op == "and" || op == "||" || op == "or" || op == "//" || op == "andthen" || op == "orelse" ||
                op == "notandthen" || op == "xx" || op == "..." || op == "...^" || op == "^..." || op == "^...^" || op == "|" || op == "&" || op == "^")
                return false;
            if (op == "~~" || op == "!~~") {   // (a star that is part of one side is that side's)
                for (auto* s : {b->lhs.get(), b->rhs.get()})
                    if (s->kind == NK::Whatever && eachCurryStar(s, false, f)) return true;
                return false;
            }
            return eachCurryStar(b->lhs.get(), false, f) || eachCurryStar(b->rhs.get(), false, f);
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(e);
            if (wordOp(u->op) && u->op != "so" && u->op != "not" && u->op != "decont" && !u->postfix) return false;
            return eachCurryStar(u->operand.get(), false, f);
        }
        case NK::Pair: {
            auto* p = static_cast<const PairExpr*>(e);
            if (!p->keyExpr) return false;   // (`a => *.so` is a Pair that holds one)
            return eachCurryStar(p->keyExpr.get(), false, f) || eachCurryStar(p->value.get(), false, f);
        }
        case NK::MethodCall: {
            auto* m = static_cast<const MethodCall*>(e);
            return !(m->curryClosed && !top) && eachCurryStar(m->inv.get(), false, f);
        }
        case NK::Assign: {   // `* *= 2`
            const Expr* t = static_cast<const Assign*>(e)->target.get();
            return t && t->kind == NK::Whatever && eachCurryStar(t, false, f);
        }
        case NK::Index: return eachCurryStar(static_cast<const Index*>(e)->base.get(), false, f);
        case NK::Range: {
            auto* r = static_cast<const RangeExpr*>(e);
            // (a bare `*` is an endless end: `1..*` is a Range)
            const auto side = [&](const Expr* s) { return s && s->kind != NK::Whatever && eachCurryStar(s, false, f); };
            return side(r->from.get()) || side(r->to.get());
        }
        case NK::ChainExpr:
            for (auto& o : static_cast<const ChainExpr*>(e)->operands)
                if (eachCurryStar(o.get(), false, f)) return true;
            return false;
        case NK::Call: {
            auto* c = static_cast<const Call*>(e);
            const bool op = c->name.rfind("infix:<", 0) == 0 || c->name.rfind("postfix:<", 0) == 0 ||
                            c->name.rfind("prefix:<", 0) == 0 || c->name.rfind("hyper-with:", 0) == 0 ||
                            c->name == "so" || c->name == "not";
            if (!c->dotAmp && (c->callee || !op)) return false;
            for (size_t i = 0; i < c->args.size() && i < (c->dotAmp ? 1u : 2u); i++)
                if (eachCurryStar(c->args[i].get(), false, f)) return true;
            return false;
        }
        default: return false;
    }
}
}  // namespace

void stampCurryText(const Expr* e, const std::string& text) {
    auto put = [&](const WhateverExpr* w) { const_cast<WhateverExpr*>(w)->src = text; return false; };
    eachCurryStar(e, true, put);
}

// Is `e` itself a `*` expression: not one that uses the star up (`0 xx *`,
// `1 ... *`, `1..*`), nor a list that holds one, nor the value `(*)`?
bool isCurryExpr(const Expr* e) {
    auto any = [](const WhateverExpr*) { return true; };
    return e && !(e->kind == NK::Whatever && e->inParens) && eachCurryStar(e, true, any);
}

const std::string* curryTextOf(const Expr* e) {
    const std::string* t = nullptr;
    auto first = [&](const WhateverExpr* w) { if (!w->src.empty()) t = &w->src; return t != nullptr; };
    eachCurryStar(e, true, first);
    return t;
}

void setCurryText(Value& v, const Expr* e) {
    if (v.t != VT::Code || !v.code() || !v.code()->ci().isWhateverCode || v.code()->ci().curryText) return;
    if (const std::string* t = curryTextOf(e)) v.code()->ciM().curryText = t;
}

}  // namespace rakupp
