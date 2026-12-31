#pragma once
// KeptCode.h — a snippet's source, parsed once and run again (KeptCode.cpp)
#include "Ast.h"
#include "Interpreter.h"
#include "InterpreterParts.h"   // g_evalUnits
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace rakupp {

// A snippet is a unit of its own while it runs, whether just parsed
// (evalString) or kept: `SETTING::` is the scope around it, a `use fatal` in
// there does not reach in nor one in here out, and the caller's line comes
// back when it is done.
struct EvalUnitScope {
    std::shared_ptr<Env> env; signed char fatal; Interpreter& I; int line;
    EvalUnitScope(Interpreter& in, const std::shared_ptr<Env>& e) : env(e), fatal(e ? e->fatalPragma : 0), I(in), line(in.testLine()) {
        g_evalUnits.push_back(e);
        if (e) e->fatalPragma = -1;
    }
    ~EvalUnitScope() { g_evalUnits.pop_back(); if (env) env->fatalPragma = fatal; I.restoreTestLine(line); }
    EvalUnitScope(const EvalUnitScope&) = delete;
    EvalUnitScope& operator=(const EvalUnitScope&) = delete;
};

// What a snippet's text alone says of it.
struct CodeFacts {
    bool keep = true;        // nothing in it has to be parsed afresh
    bool declares = false;   // a `my`: run as a block, it needs a scope
    bool stateful = false;   // a `state`, a `once`, an anonymous `$`, a flip-flop
    bool self = false;       // reads `self`, as `$.x` and `$!x` do
    bool cursor = false;     // names `$¢` (or an EVAL might)
    bool priv = false;       // calls `self!name`
    bool marks = false;      // a character past ASCII that is no letter
};

struct KeptCode {
    enum Kind : signed char { None = -1, Regex, Eval, Rule };   // code in a regex, an EVAL, code in a grammar
    Kind kind = None;
    std::string text;
    CodeFacts facts;
    std::shared_ptr<Program> prog;   // null: to be parsed at each run
    DecidedOnce<signed char> hoist{-1};
    // what parsing it took from the scope, asked again before each run:
    std::string pkgPrefix;
    int langRev = 0;
    bool self = false, lax = false;
    const void* selfClass = nullptr;                          // …that has the private methods it calls
    std::vector<std::pair<std::string, signed char>> names;   // whether each of its words is a sub there (1), a name (2)
    std::vector<std::pair<std::string, std::string>> ops;     // …how each user operator spelled in the text parses there (opParseKey)
    int opCount = 0;
    size_t marks = 0;                                         // …and the terms spelled with such characters
    std::vector<std::string> outer;                           // variables it does not declare itself
};

// The scope a piece of a regex's code runs in: a block's `my` is its own, and
// its `state` variables last as long as the match does (`states`).
struct RxCodeScope {
    ExecContext& t; std::shared_ptr<Env> cur; Env* state = nullptr; bool on = false;
    RxCodeScope(Interpreter& I, const std::string& code, const CodeFacts& f, bool block, Interpreter::RxStates* states);
    ~RxCodeScope() { if (on) { t.cur = std::move(cur); t.curStateEnv = state; } }
    RxCodeScope(const RxCodeScope&) = delete;
    RxCodeScope& operator=(const RxCodeScope&) = delete;
};

// Runs one statement of a snippet, and gives the control flow that comes out
// of it the meaning it has there. `run` answers 0, 1 for a statement to go on
// after, or 2 when a handler has finished the snippet (which is Nil). True:
// the snippet is over, and `last` is its value.
template <class Run>
bool Interpreter::snippetStep(bool ownedOutside, Value& last, Run&& run) {
    auto noLoop = [&](const char* word) {
        throwTypedV("X::ControlFlow", {{"illegal", Value::str(word)}, {"enclosing", Value::str("loop construct")}},
                    std::string(word) + " without loop construct");
    };
    try {
        if (const int r = run()) { if (r == 2) last = Value::nil(); return r == 2; }
    }
    // (named as Rakudo names them: the illegal control and what encloses it)
    catch (RedoEx&) { if (ownedOutside) throw; noLoop("redo"); }
    catch (NextEx&) { if (ownedOutside) throw; noLoop("next"); }
    catch (LastEx&) { if (ownedOutside) throw; noLoop("last"); }
    catch (ReturnEx&) {
        // with an enclosing routine, `return` in the EVAL returns from IT;
        // top-level it is the spec'd control-flow error
        if (tctx().curRoutineFrame != 0) throw;
        throw RakuError{Value::typeObj("X::ControlFlow::Return"), "Attempt to return outside of any Routine"};
    }
    // the cooperative flags must not leak out of a TOP-LEVEL EVAL — a phaser's
    // `return` inside an EVAL'd loop would silently unwind the whole program
    if (tctx().returning && tctx().curRoutineFrame == 0) {
        tctx().returning = false;
        throw RakuError{Value::typeObj("X::ControlFlow::Return"), "Attempt to return outside of any Routine"};
    }
    if (tctx().returning) return true; // enclosing routine consumes the flag
    if (tctx().givenCtl) return true;  // enclosing given/loop consumes the flag
    if (tctx().loopCtl) {
        int c = tctx().loopCtl; tctx().loopCtl = 0;
        // An outside loop gets the EXCEPTION form, never the flag. The flag is
        // only safe where the control word IS the statement; an EVAL is an
        // expression, so `my $x = EVAL q[last] + 1` would finish the statement
        // first — the operand trap already documented at evalUnary.
        if (ownedOutside) {
            if (c == 1) throw NextEx{};
            if (c == 2) throw LastEx{};
            throw RedoEx{};
        }
        throw RakuError{Value::typeObj("X::ControlFlow"),
                        std::string(c == 1 ? "next" : c == 2 ? "last" : "redo") +
                        " without a supporting loop construct"};
    }
    return false;
}

} // namespace rakupp
