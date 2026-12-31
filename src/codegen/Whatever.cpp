// Does an expression curry over a `*` it holds — the WhateverCode `* + 1`,
// `*.foo`, `1 < * < 5` — or is the star one side's own? Codegen::hasWhatever,
// moved here unchanged (Codegen.cpp sits at its size ceiling): it reads
// nothing of the emitter, only the tree. So do the other walks below
// (codegenHasStarLit, codegenIsSliceSubscript, codegenCtlOnPath).
#include "../Ast.h"
#include "../Codegen.h"
#include <set>
#include <string>
#include <string_view>

namespace rakupp {

bool codegenHasWhatever(Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Whatever: return !e->inParens;   // (`(*)` is the Whatever itself: `5 ~~ (*)` is True)
        // The sequence op CONSUMES its own `*` (seed generators, an infinite or
        // predicate endpoint), so it is never part of a surrounding curry —
        // `say (1 ... * > 5).List` is a say of a Seq, not a say of a closure.
        case NK::Binary: { auto* b = static_cast<Binary*>(e);
            if (b->op == "..." || b->op == "...^" || b->op == "^..." || b->op == "^...^") return false;
            // `xx` never curries either: a RHS `*` means an endless repetition
            // and a LHS `*` is repeated as a plain Whatever VALUE (`* xx 3` is
            // (* * *)) — both handled at runtime, like the interpreter.
            if (b->op == "xx") return false;
            // Nor do the SHORT-CIRCUIT infixes: they inspect the left operand
            // at run time and hand back one side or the other, so `* > 2 && *
            // < 5` is not one two-argument closure — the `&&` sees a truthy
            // WhateverCode on its left and IS the right side, `* < 5`, arity
            // one (Rakudo answers the same, and so does the interpreter).
            // Curried statically it read a second argument that no caller
            // passes: `(* > 2 && * < 5)(9)` came back True.
            if (b->op == "&&" || b->op == "and" || b->op == "||" || b->op == "or" || b->op == "//")
                return false;
            // A smartmatch composes only when a BARE `*` is one side — `.grep(* ~~ /rx/)`,
            // the matcher idiom, and `5 ~~ *` (a WhateverCode, as Rakudo's). A `*` anywhere
            // else is part of ONE SIDE: `(* < 1) ~~ Callable` asks whether
            // that WhateverCode is a Callable (True), and `$x ~~ *.foo` asks
            // the curried method about $x. Currying the whole expression
            // answered a closure to both. This is the rule evalBinary
            // applies, spelled syntactically.
            // (`X~~`, `Z!~~` and a hyper `»~~»` too, which the interpreter's
            // hyperSmartmatchOverCode matches against a WhateverCode on its right)
            std::string_view o = b->op;
            auto hyperSide = [](std::string_view s) { return s == ">>" || s == "<<" || s == "\xC2\xBB" || s == "\xC2\xAB"; };
            if (o.size() >= 6 && hyperSide(o.substr(0, 2)) && hyperSide(o.substr(o.size() - 2)) &&
                o.substr(2, o.size() - 4) == "~~")   // (not `»!~~»`: curried, as Rakudo has it)
                o = "~~";
            if (o.size() >= 2 && o.substr(o.size() - 2) == "~~") return (b->lhs->kind == NK::Whatever && !b->lhs->inParens) || (b->rhs->kind == NK::Whatever && !b->rhs->inParens);
            // (the run-time operator would curry over a `(*)` it is handed)
            if ((b->lhs->kind == NK::Whatever && b->lhs->inParens) || (b->rhs->kind == NK::Whatever && b->rhs->inParens)) throw CodegenError{"`(*)` as an operand"};
            return codegenHasWhatever(b->lhs.get()) || codegenHasWhatever(b->rhs.get()); }
        case NK::Unary:  return static_cast<Unary*>(e)->op != "capture" && codegenHasWhatever(static_cast<Unary*>(e)->operand.get());   // (`\(*)` holds the star)
        case NK::Ternary: { auto* t = static_cast<Ternary*>(e); return codegenHasWhatever(t->cond.get()) || codegenHasWhatever(t->then.get()) || codegenHasWhatever(t->els.get()); }
        // Only the invocant is part of THIS whatever-curry; arguments are their
        // own closure scopes (e.g. `.grep(* %% 3)`), handled when each arg is emitted.
        case NK::MethodCall: {
            auto* m = static_cast<MethodCall*>(e);
            if (!codegenHasWhatever(m->inv.get())) return false;
            // The metamodel MACROS answer about the star itself rather than
            // composing: `*.WHAT` is `(Whatever)` and `(* < 1).WHAT` is
            // `(WhateverCode)`, both on Rakudo and in the interpreter, where
            // curried they answered a closure. `.WHICH` is NOT one of them —
            // `.map(*.WHICH)` asks each element for its identity.
            static const std::set<std::string> kMetaMacros = {"WHAT", "WHO", "HOW", "VAR", "WHY"};
            return m->meta || !kMetaMacros.count(m->method);
        }
        // A CALL whose callee is a `*` expression is the call OF that
        // WhateverCode, not a bigger curry: `(* < 1)(0)` is False. (The
        // interpreter's own whatever-literal walk has no Call arm either.)
        case NK::Call: { auto* c = static_cast<Call*>(e); if (!c->dotAmp || c->args.empty() || !codegenHasWhatever(c->args[0].get())) return false; if (c->args[0]->kind == NK::Whatever) return true; throw CodegenError{"a `.&` call on a `*` chain"}; }   // `*.&{…}` curries (dotAmpCurry); a chain's invocant would curry apart
        case NK::NqpOp:      { for (auto& x : static_cast<NqpOp*>(e)->args) if (codegenHasWhatever(x.get())) return true; return false; }
        case NK::Index:      return codegenHasWhatever(static_cast<Index*>(e)->base.get()); // *<key> / *[0]
        // A chained comparison composes like any other operator chain:
        // `1 < * < 5` is one WhateverCode of arity one (the chain emitter
        // binds each operand once, so the star is read once too).
        case NK::ChainExpr:  { for (auto& o : static_cast<ChainExpr*>(e)->operands) if (codegenHasWhatever(o.get())) return true; return false; }
        // (a LIST does not compose: `(* < 1, * > 9)` is two closures, and a
        // trailing comma makes `(* < 1,)` a one-element list holding one —
        // each item curries on its own, where argList already puts it)
        default: return false;
    }
}

// Is a `*` WRITTEN anywhere in here? Narrower than codegenHasWhatever, which answers
// what COMPOSES; this answers what the emitted code can hand the runtime as a
// Whatever. Where it is false, a whateverish operand arrived as a value — out
// of a variable, a return, an element — and composes no further, which is the
// rule the interpreter's evalBinary applies (`my $c = * > 100; $c eqv True`
// is False, not one more curry).
// (the same shapes the interpreter's exprHasWhateverLit walks, so the two
// backends draw the line in the same place)
bool codegenHasStarLit(Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Whatever:   return true;
        case NK::Binary:     { auto* b = static_cast<Binary*>(e); return codegenHasStarLit(b->lhs.get()) || codegenHasStarLit(b->rhs.get()); }
        case NK::Unary:      return codegenHasStarLit(static_cast<Unary*>(e)->operand.get());
        case NK::MethodCall: return codegenHasStarLit(static_cast<MethodCall*>(e)->inv.get());
        case NK::Index:      return codegenHasStarLit(static_cast<Index*>(e)->base.get());
        case NK::ChainExpr:  { for (auto& o : static_cast<ChainExpr*>(e)->operands) if (codegenHasStarLit(o.get())) return true; return false; }
        case NK::ListExpr:   { auto* l = static_cast<ListExpr*>(e);
                               return l->items.size() == 1 && codegenHasStarLit(l->items[0].get()); }
        default: return false;
    }
}

// The statement giving a WhateverCode `_c` the source text it prints as
// (CurryText.cpp); "" for one that has none.
std::string codegenCurryText(const Expr* e, std::string (*quote)(const std::string&)) {
    const std::string* t = curryTextOf(e);
    return t ? "static const std::string _s = " + quote(*t) + "; _c.code()->ciM().curryText = &_s; " : std::string();
}

// a subscript that names several places: `@a[0, 1]`, `[^3]`, `[1..*]`, `[*]`,
// `[@idx]`, `<a b>`, `[0, 2 ... 8]`, `[1 xx 3]` (the JS emitter's isSliceIndex)
bool codegenIsSliceSubscript(const Expr* i) {
    switch (i->kind) {
        case NK::ListExpr: case NK::Range: case NK::Whatever: return true;
        case NK::ArrayLit: return static_cast<const ArrayLit*>(i)->items.size() != 1;
        case NK::Unary: return static_cast<const Unary*>(i)->op == "^";
        case NK::VarExpr: return static_cast<const VarExpr*>(i)->name[0] == '@';
        case NK::Binary: { const std::string& o = static_cast<const Binary*>(i)->op;
            return o == "..." || o == "...^" || o == "^..." || o == "^...^" || o == "xx"; }
        default: return false;
    }
}

// `f($i) or next`, `$c ?? $v !! return 0`, `my $x = f($i) // next`: a
// `next`, `last` or `return` on the path the interpreter's ctlOnStmtPath
// walks — the right side of `&&`, `and`, `||`, `or` or `//`, a ternary
// branch — all the way up to the statement. As an operand a `next` threw
// (rtThrowNext: ~3 µs a skip, against 0.1 for `continue`) and a `return`
// was refused, which sent the whole program to --aot and kept a module's
// routine interpreted (#195). Lifted out (emitCtlPath), each is its
// statement form's own jump. A `redo` keeps the exception: it has no
// native statement form.
// (Natively a LEFT operand may be one too, unlike in the interpreter:
// `(return 5) or say 'x'` is the `return`, its right side never reached.)
static bool ctlShortCircuit(const std::string& op) {
    return op == "&&" || op == "and" || op == "||" || op == "or" || op == "//";
}
static bool ctlWord(const Expr* e) {
    if (!e || e->kind != NK::Unary) return false;
    auto* u = static_cast<const Unary*>(e);
    return u->op == "return" || ((u->op == "next" || u->op == "last") && !u->operand);
}
bool codegenCtlWord(const Expr* e) { return ctlWord(e); }
bool codegenCtlOnPath(const Expr* e, int depth) {
    for (; e && depth < 64; depth++) {
        switch (e->kind) {
            case NK::Unary: return ctlWord(e);
            case NK::Binary: {
                auto* b = static_cast<const Binary*>(e);
                if (!ctlShortCircuit(b->op)) return false;
                if (ctlWord(b->lhs.get())) return true;
                e = b->rhs.get();
                break;
            }
            case NK::Ternary: {
                auto* t = static_cast<const Ternary*>(e);
                if (codegenCtlOnPath(t->then.get(), depth + 1)) return true;
                e = t->els.get();
                break;
            }
            default: return false;
        }
    }
    return false;
}

}  // namespace rakupp
