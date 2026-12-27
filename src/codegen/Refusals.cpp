// Constructs `--exe` hands to the interpreter, and the call sites a compiled
// `try` block puts under `use fatal` (Codegen::builtinCall, the MethodCall
// case of Codegen::ex, Codegen::ex's fatal wrapper).
//
// A refusal is ROUTINE-WIDE when the construct is tied to the routine it is
// written in: a module routine (compiled on its own) would otherwise hand just
// that statement to the interpreter, which runs it in a frame of its own.
#include "../Ast.h"
#include "../Codegen.h"
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>

namespace rakupp {
bool exprNamesContainer(const Expr* e);   // Interpreter.cpp
bool rtMutName(const std::string& n);     // Interpreter.cpp

// A call to the built-in `name` that native code cannot do as the interpreter
// does; nullptr for any other. `inTopic`: a native topic is in force (a routine
// body or a loop), which an EVAL'd string would not see.
const char* builtinRefusal(const std::string& name, bool inTopic) {
    // `callframe` reads the interpreter's frames, and native code runs in none
    // of them (`callframe(0).line` was 0, the caller's frame the wrong one)
    if (name == "callframe") return "callframe";
    // `samewith` calls the routine it is WRITTEN in again, found on those frames
    if (name == "samewith") return "samewith";
    // a `react` records the frames it stands in, for the X::React::Died of an
    // error that leaves it: the routine around it has to have one
    if (name == "react") return "react";
    // `proceed` goes back to the matched `when` around it, which the
    // interpreter counts and native code's `when` neither counts nor takes it
    // back from: it was "proceed without when clause" there, at the top
    if (name == "proceed") return "proceed";
    // an EVAL'd string sees the interpreter's lexicals: its `$_` was the
    // mainline's, not the routine's own native one
    if ((name == "EVAL" || name == "EVALFILE") && inTopic) return "an EVAL in a routine";
    // `eager @a` under a `sub eager` is the CORE prefix, which a binary cannot
    // reach: its own subs ARE the builtins of that name (Parser, #304)
    if (name == "CORE::eager" || name == "CORE::lazy" || name == "CORE::hyper" || name == "CORE::race" ||
        name == "CORE::sink" || name == "CORE::react" || name == "CORE::supply" || name == "CORE::start" ||
        name == "CORE::so" || name == "CORE::not")   // `so 0` under a `sub so`
        return "a prefix shadowed by a routine of its name";
    return nullptr;
}

// A reduce with a NAMED argument in its list (`[+] 1, 2, :a`); nullptr for any
// other. The interpreter reads the list as a call's arguments and drops the
// named ones; rtReduce is handed one list value, where the pair is an element
// like the rest.
const char* reduceRefusal(const Unary* u) {
    const Expr* o = u->operand.get();
    if (o && o->kind == NK::ListExpr) {
        for (auto& ie : static_cast<const ListExpr*>(o)->items)
            if (syntacticNamedPair(ie.get())) return "a reduction given a named argument";
        return nullptr;
    }
    return syntacticNamedPair(o) ? "a reduction given a named argument" : nullptr;
}

// A `xx` that native code cannot build as the interpreter does; nullptr when it
// can. Endless (`EXPR xx *`, `xx Inf`): a lazy sequence whose thunk outlives the
// function's locals. A left side that is not a plain value is a THUNK, run once
// per element; a count past the build cap (kXxEagerMax) generates the elements
// as they are read, after the function has returned, so only a literal count
// within the cap keeps such a `xx` native. A plain value (a literal, a
// variable) is handed to rtXxOnDemand at run time instead. `consts`: the
// top-level `constant W = 30`s (Codegen's litConsts_), a count known as well.
const char* xxRefusal(const Binary* b, const std::map<std::string, const Expr*>& consts) {
    const Expr* r = b->rhs.get();
    if (r->kind == NK::Whatever || (r->kind == NK::NameTerm &&
            (static_cast<const NameTerm*>(r)->name == "Inf" ||
             static_cast<const NameTerm*>(r)->name == "\xe2\x88\x9e")))
        return "an endless `xx *` repetition";
    const NK l = b->lhs->kind;
    if (l == NK::IntLit || l == NK::NumLit || l == NK::StrLit || l == NK::BoolLit || l == NK::VarExpr) return nullptr;
    if (r->kind == NK::NameTerm && static_cast<const NameTerm*>(r)->ofType.empty() &&
        !static_cast<const NameTerm*>(r)->defConstraint) {
        auto it = consts.find(static_cast<const NameTerm*>(r)->name);
        if (it != consts.end() && it->second->kind == NK::Unary) return nullptr;   // `= -5`: no elements
        if (it != consts.end()) r = it->second;
    }
    if (r->kind == NK::IntLit && static_cast<const IntLit*>(r)->big.empty() &&
        static_cast<const IntLit*>(r)->v <= 10000000) return nullptr;   // kXxEagerMax (InterpreterParts.h)
    return "a `xx` whose count may pass the build cap";
}

// A subscript written on a `*` whose own index has a `*` in it: `*.[*-1]`,
// `*.[*]`, `*.{*}`. The native curry counts the stars of an expression to know
// how many arguments its closure takes, and here both are one argument's: the
// inner star is the subscript's own (from the end, the whole slice). It
// compiled to a closure of two arguments that died when it was handed one.
// The interpreter's curried subscript reads its index at each call
// (SubscriptCurry.cpp) and has it right.
static bool holdsStar(const Expr* e) {
    if (!e) return false;
    switch (e->kind) {
        case NK::Whatever:   return true;
        case NK::Binary:     return holdsStar(static_cast<const Binary*>(e)->lhs.get()) || holdsStar(static_cast<const Binary*>(e)->rhs.get());
        case NK::Unary:      return holdsStar(static_cast<const Unary*>(e)->operand.get());
        case NK::Index:      return holdsStar(static_cast<const Index*>(e)->base.get()) || holdsStar(static_cast<const Index*>(e)->index.get());
        case NK::MethodCall: return holdsStar(static_cast<const MethodCall*>(e)->inv.get());
        default:             return false;
    }
}
const char* curriedSubscriptRefusal(const Expr* e) {
    if (!e) return nullptr;
    switch (e->kind) {
        case NK::Index: {
            auto* ix = static_cast<const Index*>(e);
            if (holdsStar(ix->base.get()) && holdsStar(ix->index.get())) return "a subscript on a `*` with a `*` in its index";
            if (const char* why = curriedSubscriptRefusal(ix->base.get())) return why;
            return curriedSubscriptRefusal(ix->index.get());
        }
        case NK::Binary: {
            auto* b = static_cast<const Binary*>(e);
            if (const char* why = curriedSubscriptRefusal(b->lhs.get())) return why;
            return curriedSubscriptRefusal(b->rhs.get());
        }
        case NK::Unary:      return curriedSubscriptRefusal(static_cast<const Unary*>(e)->operand.get());
        case NK::MethodCall: return curriedSubscriptRefusal(static_cast<const MethodCall*>(e)->inv.get());
        default:             return nullptr;
    }
}

// …and a method call; `routineWide` says whether the refusal is the routine's
const char* methodRefusal(const MethodCall* m, bool& routineWide) {
    routineWide = true;
    // the frames an exception or Failure carries are the interpreter's, and
    // native code keeps none (main.cpp keeps such a program's routines interpreted)
    if (m->method == "backtrace") return ".backtrace";
    if (m->method == "mess") return ".mess";
    // …and `.resume` goes on after the `die`, whose C++ frames are gone here
    if (m->method == "resume") return ".resume";
    routineWide = false;
    // a wrapper must see every call, and a native call reaches the body directly
    if (m->method == "wrap") return ".wrap";
    if (m->method == "unwrap") return ".unwrap";
    // …and a method called on a routine by a COMPUTED name may be one of them:
    // `&f."$m"(…)` with "wrap" in `$m` wrapped nothing a native call could see
    if (m->methodExpr && m->inv && m->inv->kind == NK::VarExpr) {
        const std::string& n = static_cast<const VarExpr*>(m->inv.get())->name;
        if (n.size() > 1 && n[0] == '&') return "a method called on a routine by a computed name";
    }
    return nullptr;
}

// A program native code cannot run as the interpreter does, whatever its
// statements: one that gives a core type's name another meaning, or adds to a
// built-in type. The interpreter reads such a name from the scope that bound
// it (a user class `Set` is a type of its own, `Int(42)` is the coercion
// whatever `sub Int` says, a `constant Str` is what it was given) and finds an
// augmented method on the built-in. The native backend emits a core type's
// name as the core type and a built-in's methods as the runtime's, so the
// program compiled and answered something else: `5.twice` after `augment
// class Int` was "No such method", `5 ~~ Int` under a user `class Int` True.
// Empty when the program is neither.
bool settingTypeName(std::string_view n);   // MethodCallEntry.cpp: a type Rakudo's setting declares
std::vector<std::string> collectAttrRefs(const std::vector<StmtPtr>& body);   // Interpreter.cpp
std::string shadowRefusal(Program& prog) {
    auto core = [](const std::string& n) { return settingTypeName(n) || n == "Nil"; };
    for (auto& n : prog.declaredTypeNames)
        if (core(n)) return "a type declared under the core type name `" + n + "`";
    for (auto& n : prog.declaredTermNames)
        if (core(n)) return "a term declared under the core type name `" + n + "`";
    std::string why;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || !why.empty()) return;
        if (n->kind == NK::SubDecl) {
            auto* d = static_cast<SubDecl*>(n);
            // (…or like a type of the program's own: `class Foo { }; sub Foo($x) { }; Foo(1)` is the type's call)
            if (!d->isMethod && (core(d->name) || prog.declaredTypeNames.count(d->name)))
                { why = "a routine named like the type `" + d->name + "`"; return; }
        }
        if (n->kind == NK::ClassDecl && static_cast<ClassDecl*>(n)->isAugment) {
            why = "`augment` (" + static_cast<ClassDecl*>(n)->name + ")";
            return;
        }
        // an attribute the class does not declare BY THAT SIGIL (`$!cb` beside `has &.cb`,
        // #301) is the interpreter's compile-time error to report; a role may declare it
        if (n->kind == NK::ClassDecl && static_cast<ClassDecl*>(n)->roles.empty() &&
            !static_cast<ClassDecl*>(n)->parentIsDoes) {
            auto* cd = static_cast<ClassDecl*>(n);
            for (auto& md : cd->methods) {
                std::vector<std::string> refs = collectAttrRefs(md->body);
                for (auto& p : md->params)
                    if (p.name.size() > 2 && p.name[1] == '!') refs.push_back(p.name);
                for (auto& r : refs) {
                    bool have = false;
                    for (auto& at : cd->attrs) have = have || (at.name == r.substr(2) && at.sigil == r[0]);
                    if (!have) { why = "an attribute `" + r + "` the class does not declare"; return; }
                }
            }
        }
        forEachAstChild(n, walk);
    };
    for (auto& st : prog.stmts) walk(st.get());
    return why;
}

// A routine the interpreter runs, whole: one that is `is cached` (callCached
// answers its calls), and one with a parameter default in a program that reads
// `.default` — a compiled signature carries the default's text, not the
// default, so `&f.signature.params[1].default` (and `.assuming`'s residual one,
// rakudo#4553) would have nothing to call. `traits` are a sub's own; a sub
// term's are its userTraits.
const char* routineRefusal(const std::vector<SubTraitSpec>& traits, const std::vector<Param>& ps,
                           const std::string& srcText) {
    for (auto& st : traits) if (st.name == "cached") return "a routine that is cached";
    if (srcText.find(".default") != std::string::npos)
        for (auto& p : ps) if (p.defaultVal) return "a parameter default the program reads with `.default`";
    return nullptr;
}

// Is `e` a call that a `try` block's `use fatal` reaches — one whose Failure
// throws where it is handed back? Not in a boolean or definedness context (the
// parser's fatalExempt), and not a control call, which hands nothing back.
// (`defined X` exempts its X here, as the interpreter's Call eval does: it is
// asked before X is emitted.)
bool fatalCallSite(Expr* e) {
    if (e->kind == NK::MethodCall) return !static_cast<const MethodCall*>(e)->fatalExempt;
    if (e->kind == NK::Index) return !static_cast<const Index*>(e)->fatalExempt;   // (a subscript and a prefix are calls)
    if (e->kind == NK::Unary) return fatalPrefix(static_cast<const Unary*>(e));
    if (e->kind != NK::Call) return false;
    auto* c = static_cast<Call*>(e);
    if (c->args.size() == 1 && c->name == "defined") markFatalExempt(c->args[0].get());
    static const std::set<std::string> ctl = {"return", "return-rw", "fail", "die", "take", "take-rw", "emit",
        "done", "leave", "succeed", "proceed", "next", "last", "redo", "goto", "callsame", "nextsame",
        "callwith", "nextwith", "exit"};
    return !c->fatalExempt && !ctl.count(c->name);
}

// A LEAVE phaser written as a statement
bool isLeaveBlock(const Stmt* s) {
    return s->kind == NK::Block && static_cast<const Block*>(s)->phaser == "LEAVE" &&
           !static_cast<const Block*>(s)->isCatch;
}

// Does a sub declared inside a routine read a variable of the routine around
// it? Its Code object is one slot by name, so a closure handed out reaches the
// latest call's instance — which matters only when instances differ, that is,
// when the sub closes over the enclosing routine's lexicals. One that reads
// only its own parameters and locals, the program's globals and specials is
// the same sub in every call.
bool subReadsOuterLexicals(const SubDecl* d, const std::set<std::string>& globals) {
    std::set<std::string> own;
    for (auto& p : d->params) own.insert(p.name);
    bool outer = false;
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || outer) return;
        if (n->kind == NK::SubDecl && n != d) { outer = true; return; }   // (a sub in it: be unsure)
        if (n->kind == NK::VarExpr) {
            auto* v = static_cast<VarExpr*>(n);
            const std::string& nm = v->name;
            if (v->declare) own.insert(nm);
            else if (nm.size() > 1 && std::strchr("$@%&", nm[0]) && !std::strchr("*?!.^:=~", nm[1]) &&
                     nm != "$_" && nm != "$/" && nm != "$!" && !own.count(nm) && !globals.count(nm))
                outer = true;
        }
        forEachAstChild(n, walk);
    };
    for (auto& st : d->body) walk(st.get());
    return outer;
}

// …and is such a sub's instance one a caller could tell from another's? It
// escapes when it is named as a value (`&f`) or called from a closure in its
// scope (which may run after this call has returned), and the routine around
// it is re-entered when it calls itself; otherwise every call of it runs in
// the one activation whose lexicals it reads (showcase/ledger's `walk`).
bool nestedSubUnsafe(const std::vector<StmtPtr>& scope, const SubDecl* d, const std::set<std::string>& globals,
                     const SubDecl* outer) {
    if (!subReadsOuterLexicals(d, globals)) return false;
    if (!outer) return true;
    bool unsafe = false;
    std::function<void(Node*, bool)> walk = [&](Node* n, bool inClosure) {
        if (!n || unsafe) return;
        if (n->kind == NK::VarExpr && static_cast<VarExpr*>(n)->name == "&" + d->name) unsafe = true;
        if (n->kind == NK::Call && static_cast<Call*>(n)->name == d->name && inClosure) unsafe = true;
        if (n->kind == NK::Call && static_cast<Call*>(n)->name == outer->name) unsafe = true;
        if (n->kind == NK::MethodCall && outer->isMethod && static_cast<MethodCall*>(n)->method == outer->name) unsafe = true;
        const bool closure = inClosure || n->kind == NK::BlockExpr || (n->kind == NK::SubDecl && n != d);
        forEachAstChild(n, [&](Node* c) { walk(c, closure); });
    };
    for (auto& st : scope) walk(st.get(), false);
    return unsafe;
}

// A positional Pair whose value is a variable (`"length=i" => $length`) holds
// that variable's CONTAINER, and a routine handed one may bind it and write
// through it — Getopt::Long's get-options does (issue #255). A native
// program's variable is a C++ value the Pair only copies, so such a call to a
// module's routine is the interpreter's to make.
bool pairHoldsVariable(const std::vector<ExprPtr>& args) {
    for (auto& a : args) {
        if (!a || a->kind != NK::Pair || syntacticNamedPair(a.get())) continue;
        const Expr* v = static_cast<const PairExpr*>(a.get())->value.get();
        if (v && v->kind == NK::VarExpr && !static_cast<const VarExpr*>(v)->declare &&
            static_cast<const VarExpr*>(v)->name.rfind('$', 0) == 0)
            return true;
    }
    return false;
}

// Does the LEAVE at body[j] read a name a statement before it declares? One
// that does not can be armed at the routine's start — where an error in an
// earlier statement cannot leave it unarmed — rather than keep the routine
// interpreted (examples/life.raku's `print …; LEAVE print …`).
bool leaveReadsEarlier(const std::vector<StmtPtr>& body, size_t j,
                       const std::set<const VarExpr*>& earlyLocals) {
    std::set<std::string> declared, read;
    std::function<void(Node*, std::set<std::string>&, bool)> walk = [&](Node* n, std::set<std::string>& out, bool decl) {
        if (!n) return;
        if (n->kind == NK::VarExpr) {
            auto* v = static_cast<VarExpr*>(n);
            if (v->declare == decl && (!decl || !earlyLocals.count(v))) out.insert(v->name);
        }
        // (a declaration the walk cannot see — a sub, a class, a VarDecl — counts as reading anything)
        if (decl && (n->kind == NK::SubDecl || n->kind == NK::ClassDecl || n->kind == NK::VarDecl ||
                     n->kind == NK::EnumDecl || n->kind == NK::SubsetDecl || n->kind == NK::NamedRegexDecl))
            out.insert("\x01");
        forEachAstChild(n, [&](Node* c) { walk(c, out, decl); });
    };
    for (size_t k = 0; k < j; k++) walk(body[k].get(), declared, true);
    if (declared.count("\x01")) return true;
    walk(body[j].get(), read, false);
    for (auto& n : read) if (declared.count(n)) return true;
    return false;
}

// A native top-level routine can bind a trailing capture after required
// positional parameters. Other sigilless slurpies use the interpreter's
// rules for flattening and aliasing.
const char* sigillessSlurpyRefusal(const Program& prog) {
    const char* why = nullptr;
    auto ps = [&](const std::vector<Param>& v, bool captureAllowed = false) {
        for (const auto& p : v) {
            if (p.slurpy && !p.name.empty() && !std::strchr("$@%&", p.name[0])) {
                if (!(captureAllowed && &p == &v.back() && p.sigil == '\\' && !p.slurpyKind &&
                      !p.subSig && !p.whereExpr && p.userTraits.empty()))
                    why = "a sigilless slurpy or capture parameter";
            }
            if (p.named || p.slurpy || p.optional || p.defaultVal || p.invocant || p.isRw || p.isRaw)
                captureAllowed = false;
        }
    };
    std::function<void(Node*, bool)> walk = [&](Node* n, bool top) {
        if (!n || why) return;
        if (n->kind == NK::SubDecl) {
            auto* d = static_cast<SubDecl*>(n);
            ps(d->params, top && !d->isMethod && !d->isNative);
        }
        else if (n->kind == NK::BlockExpr) ps(static_cast<BlockExpr*>(n)->params);
        else if (n->kind == NK::ForStmt) ps(static_cast<ForStmt*>(n)->params);
        else if (n->kind == NK::WhileStmt) ps(static_cast<WhileStmt*>(n)->params);
        else if (n->kind == NK::GivenStmt) ps(static_cast<GivenStmt*>(n)->params);
        else if (n->kind == NK::ClassDecl) for (auto& m : static_cast<ClassDecl*>(n)->methods) ps(m->params);
        forEachAstChild(n, [&](Node* child) { walk(child, false); });
    };
    for (auto& st : prog.stmts) walk(st.get(), true);
    return why;
}

// A node kind as a fallback note names it: the construct `--exe` hands to the
// interpreter, in words (the note said "NK 24" for an allomorph literal).
std::string nkName(NK k) {
    switch (k) {
        case NK::IntLit: return "an Int literal"; case NK::NumLit: return "a numeric literal";
        case NK::StrLit: return "a string literal"; case NK::InterpStr: return "an interpolated string";
        case NK::BoolLit: return "a Bool literal"; case NK::VarExpr: return "a variable";
        case NK::ListExpr: return "a list"; case NK::Assign: return "an assignment";
        case NK::Binary: return "an infix operator"; case NK::Unary: return "a prefix or postfix operator";
        case NK::Call: return "a call"; case NK::MethodCall: return "a method call";
        case NK::Index: return "a subscript"; case NK::Ternary: return "a `?? !!`";
        case NK::Range: return "a range"; case NK::Pair: return "a pair";
        case NK::BlockExpr: return "a block or pointy block"; case NK::ArrayLit: return "an array literal `[ ... ]`";
        case NK::HashLit: return "a hash literal `{ ... }`"; case NK::NameTerm: return "a bare name";
        case NK::RegexLit: return "a regex literal"; case NK::SubstLit: return "an `s///` substitution";
        case NK::ChainExpr: return "a chained comparison";
        case NK::SymbolicRef: return "a symbolic reference (::(\"…\")) — native locals have no runtime names";
        case NK::AllomorphLit: return "an allomorph literal (`<42>`)"; case NK::NqpOp: return "an nqp:: op";
        case NK::ExprStmt: return "an expression statement"; case NK::VarDecl: return "a variable declaration";
        case NK::SubDecl: return "a routine declaration"; case NK::IfStmt: return "an `if`";
        case NK::WhileStmt: return "a `while` or `until` loop"; case NK::ForStmt: return "a `for` loop";
        case NK::LoopStmt: return "a `loop`"; case NK::Block: return "a block";
        case NK::ReturnStmt: return "a `return`"; case NK::LastStmt: return "a `last`";
        case NK::NextStmt: return "a `next`"; case NK::RedoStmt: return "a `redo`";
        case NK::UseStmt: return "a `use`"; case NK::EmptyStmt: return "an empty statement";
        case NK::GivenStmt: return "a `given`"; case NK::WhenStmt: return "a `when` outside `given`";
        case NK::RepeatStmt: return "a `repeat` loop"; case NK::Whatever: return "a `*`";
        case NK::ClassDecl: return "a class/role/grammar declaration"; case NK::SelfTerm: return "`self`";
        case NK::EnumDecl: return "an enum declaration"; case NK::NamedRegexDecl: return "a named regex declaration";
        case NK::SubsetDecl: return "a subset declaration";
    }
    return "an unsupported construct (node kind " + std::to_string((int)k) + ")";
}

// A Pair holds its value's CONTAINER when the value names one (`a => $x`,
// `k => @a[0]`, `Pair.new(k, $x)`): `$p.value = 5` writes $x. A native
// variable is a C++ value the Pair copies, so a program that writes a Pair's
// `.value` (`=`, `+=`, `++`, …) and builds such a Pair is the interpreter's.
// (A Pair of a value refuses the write compiled too: rtPairRO.)
const char* pairCellRefusal(const Program& prog) {
    bool cell = false, writes = false;
    auto isValue = [](const Expr* e) {
        return e && e->kind == NK::MethodCall && static_cast<const MethodCall*>(e)->method == "value";
    };
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || (cell && writes)) return;
        if (n->kind == NK::Pair && exprNamesContainer(static_cast<PairExpr*>(n)->value.get())) cell = true;
        if (n->kind == NK::MethodCall) {
            auto* m = static_cast<MethodCall*>(n);
            if (m->method == "new" && m->inv && m->inv->kind == NK::NameTerm && static_cast<NameTerm*>(m->inv.get())->name == "Pair")
                cell = true;
        }
        if (n->kind == NK::Assign && isValue(static_cast<Assign*>(n)->target.get())) writes = true;
        if (n->kind == NK::Unary && (static_cast<Unary*>(n)->op == "++" || static_cast<Unary*>(n)->op == "--") &&
            isValue(static_cast<Unary*>(n)->operand.get()))
            writes = true;
        forEachAstChild(n, walk);
    };
    for (auto& st : prog.stmts) walk(st.get());
    return cell && writes ? "a write to a Pair's `.value` where a Pair may hold a variable's container" : nullptr;
}

// A `$` name bound to a VALUE (`my $a := 42`, `$a := f()`, `my ($a, $b) :=
// (1, 2)`) has no container behind it: Rakudo and the interpreter refuse a
// later write ("Cannot assign to an immutable value"). Native code binds the
// value into a C++ local as `=` would, which a write then changes: `my $a :=
// 42; $a += 10` ran. A program that binds a name so and writes that name
// anywhere (`=`, an op-assign, `++`, `.=`, `s///`) is the interpreter's.
const char* valueBindRefusal(const std::vector<StmtPtr>& stmts) {
    std::set<std::string> bound, written;
    auto scalar = [](const Expr* e) -> const std::string* {
        if (!e || e->kind != NK::VarExpr) return nullptr;
        const std::string& n = static_cast<const VarExpr*>(e)->name;
        return n.size() > 1 && n[0] == '$' && !std::strchr("*!.?", n[1]) ? &n : nullptr;
    };
    auto write = [&](const Expr* e) { if (auto* n = scalar(e); n && !static_cast<const VarExpr*>(e)->declare) written.insert(*n); };
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n) return;
        if (n->kind == NK::Assign) {
            auto* a = static_cast<Assign*>(n);
            const Expr* v = a->value.get();
            if (a->op != ":=") write(a->target.get());
            else if (auto* t = scalar(a->target.get()); t && v && v->kind != NK::VarExpr && v->kind != NK::Index) bound.insert(*t);
            else if (a->target && a->target->kind == NK::ListExpr)   // (a signature binds each `$` read-only)
                for (auto& it : static_cast<ListExpr*>(a->target.get())->items) if (auto* t2 = scalar(it.get())) bound.insert(*t2);
        }
        if (n->kind == NK::Unary && (static_cast<Unary*>(n)->op == "++" || static_cast<Unary*>(n)->op == "--"))
            write(static_cast<Unary*>(n)->operand.get());
        if (n->kind == NK::MethodCall && static_cast<MethodCall*>(n)->mutate) write(static_cast<MethodCall*>(n)->inv.get());
        if (n->kind == NK::Binary && static_cast<Binary*>(n)->op == "~~" && static_cast<Binary*>(n)->rhs &&
            static_cast<Binary*>(n)->rhs->kind == NK::SubstLit)
            write(static_cast<Binary*>(n)->lhs.get());
        forEachAstChild(n, walk);
    };
    for (auto& st : stmts) walk(st.get());
    for (auto& n : bound) if (written.count(n)) return "a write to a name bound (:=) to a value";
    return nullptr;
}

// A Buf's bytes are the value itself, so one the callee grows through its
// parameter (`sub g($b) { $b.append(5) }; g($x)`) is the caller's only when the
// call copies it back, which the interpreter's binder does (copyOutRw) and a
// call from native code to native code does not: $x kept its old bytes. The
// program bundles; its routines still compile, and give the Buf back
// (AotParamBack). Only for a program whose text has something a Buf comes
// from: elsewhere `$a.push` is an Array's, and an Array is shared as it is.
const char* bufParamRefusal(const Program& prog, const std::string& src) {
    bool bufs = false;
    for (const char* w : {"Buf", "buf8", "buf16", "buf32", "buf64", ":bin", ".read", "recv"})
        if (src.find(w) != std::string::npos) bufs = true;
    if (!bufs) return nullptr;
    const char* why = nullptr;
    auto routine = [&](const std::vector<Param>& ps, const std::vector<StmtPtr>& body) {
        static const std::set<std::string> never = {"Array", "List", "Hash", "Str", "Int", "Supplier", "Channel"};
        std::set<std::string> names;
        for (auto& p : ps)
            if (p.sigil == '$' && p.name.size() > 1 && !p.isCopy && !p.slurpy && !p.invocant && !never.count(p.type)) names.insert(p.name);
        std::function<void(Node*)> walk = [&](Node* n) {
            if (!n || why) return;
            if (n->kind == NK::MethodCall) {
                auto* m = static_cast<MethodCall*>(n);
                auto* v = m->inv && m->inv->kind == NK::VarExpr ? static_cast<VarExpr*>(m->inv.get()) : nullptr;
                if (v && (m->methodExpr || rtMutName(m->method)) && (names.count(v->name) || v->name.rfind("$^", 0) == 0))
                    why = "a routine that may grow a Buf it was passed";
            }
            forEachAstChild(n, walk);
        };
        for (auto& st : body) walk(st.get());
    };
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n || why) return;
        if (n->kind == NK::SubDecl) routine(static_cast<SubDecl*>(n)->params, static_cast<SubDecl*>(n)->body);
        else if (n->kind == NK::BlockExpr) routine(static_cast<BlockExpr*>(n)->params, static_cast<BlockExpr*>(n)->body);
        else if (n->kind == NK::ClassDecl) for (auto& m : static_cast<ClassDecl*>(n)->methods) if (m) routine(m->params, m->body);
        forEachAstChild(n, walk);
    };
    for (auto& st : prog.stmts) walk(st.get());
    return why;
}

// An `@` name declared with a shape (`my @s[2;2]`) and stored into whole
// after its declaration (`@s = …`, `@s .= map(…)`, `my @c[2;2] .= new(…)`):
// the store fills the shaped array in place, structured data checked, as
// the interpreter's assignment does. Native code stored a plain Array: `my
// @s[2]; @s = 3, 4` lost its shape, `@s = ()` left no element. The
// declaration's own `=` (shapedInit) and element stores are compiled.
const char* shapedStoreRefusal(const std::vector<StmtPtr>& stmts) {
    std::set<std::string> shaped, stored;
    auto name = [](const Expr* e) -> const VarExpr* {
        return e && e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->name.size() > 1 &&
               static_cast<const VarExpr*>(e)->name[0] == '@' ? static_cast<const VarExpr*>(e) : nullptr;
    };
    std::function<void(Node*)> walk = [&](Node* n) {
        if (!n) return;
        if (auto* v = n->kind == NK::VarExpr ? name(static_cast<Expr*>(n)) : nullptr; v && v->declare && v->d().declShape)
            shaped.insert(v->name);
        if (n->kind == NK::Assign && static_cast<Assign*>(n)->op != ":=")
            if (auto* v = name(static_cast<Assign*>(n)->target.get()); v && !v->declare) stored.insert(v->name);
        if (n->kind == NK::MethodCall && static_cast<MethodCall*>(n)->mutate)
            if (auto* v = name(static_cast<MethodCall*>(n)->inv.get())) stored.insert(v->name);
        forEachAstChild(n, walk);
    };
    for (auto& st : stmts) walk(st.get());
    for (auto& n : shaped) if (stored.count(n)) return "a store into a shaped array after its declaration";
    return nullptr;
}

// A plain @ or % parameter receives the topic as a single collection.
const Param* givenCollectionParam(const std::vector<Param>& params) {
    if (params.size() != 1) return nullptr;
    const auto& p = params.front();
    if (p.name.size() < 2 || (p.sigil != '@' && p.sigil != '%') || p.name[0] != p.sigil ||
        p.name[1] == '!' || p.name[1] == '.' || p.name[1] == '*') return nullptr;
    if (!p.type.empty() || !p.shapeDims.empty() || p.named || p.slurpy || p.invocant || p.isRw ||
        p.isCopy || p.isRaw || p.coerce || p.litVal || p.defaultVal || p.whereExpr || p.subSig ||
        p.codeSig || p.defConstraint || p.typeCapture || p.typeFromCapture || !p.userTraits.empty())
        return nullptr;
    return &p;
}

// `given X { … }` / `with X { … }`: a destructuring binder, and a body that
// writes the topic. Native code holds the topic in a C++ local of its own, so
// a write changed that copy: `given $s { s/a/X/ }` left $s as it was, and
// `given 3 { $_ = 4 }` ran, where the interpreter aliases the variable and
// refuses a value. `writesTopic` is Codegen::writesTopicS.
bool isTopicVar(const Expr* e) { return e && e->kind == NK::VarExpr && static_cast<const VarExpr*>(e)->name == "$_"; }
const char* givenRefusal(const GivenStmt* g, const std::function<bool(Stmt*)>& writesTopic) {
    if ((!g->params.empty() && !givenCollectionParam(g->params)) ||
        (!g->elseParams.empty() && !givenCollectionParam(g->elseParams)))
        return "given/with EXPR -> ($a, $b) destructuring binder";
    auto writes = [&](const Block* b) {
        if (b) for (auto& s : b->stmts) if (writesTopic(s.get())) return true;
        return false;
    };
    if ((g->params.empty() && (g->var.empty() || g->var == "$_") && writes(g->body.get())) ||
        (g->hasElse && g->elseParams.empty() && (g->elseVar.empty() || g->elseVar == "$_") && writes(g->elseBody.get())))
        return "a write to the topic of `given` or `with`";
    return nullptr;
}

// A routine of the program's own named like one a module it embeds exports
// (`use Foo; sub foo …`, a `multi infix:<+++>` beside the module's): the
// interpreter refuses the clash (X::Redeclaration), merges a multi into the
// imported group, and lets a `use` inside a block shadow an outer one. A
// compiled call to the program's own routine is static and saw none of it:
// the local one answered. Ordinary imports inside a block or routine would
// land in the program's scope. A literal require naming only routines has
// its own lowering to lexical callable slots instead.
bool scopedRoutineRequire(const UseStmt& u) {
    if (!u.isRequire || u.module.empty() || u.fileExpr || u.argExpr || u.ifCond ||
        !u.verReq.empty() || !u.fromLang.empty() || u.importArgs.empty()) return false;
    for (const auto& name : u.importArgs)
        if (name.size() < 2 || name[0] != '&' ||
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-'",
                                   1) != std::string::npos) return false;
    return true;
}

bool isPragmaName(const std::string& n);   // Interpreter.cpp
std::string importClashRefusal(const Program& prog, const std::set<std::string>& exports) {
    if (exports.empty()) return "";
    std::string why;
    std::function<void(Node*, bool)> walk = [&](Node* n, bool top) {
        if (!n || !why.empty()) return;
        if (n->kind == NK::SubDecl) {
            auto* d = static_cast<SubDecl*>(n);
            if (!d->isMethod && !d->name.empty() && exports.count(d->name))
                { why = "a routine of the program's own (" + d->name + ") named like one a module exports"; return; }
        }
        if (n->kind == NK::UseStmt && !top) {
            auto* u = static_cast<UseStmt*>(n);
            if (!u->isNeed && !u->isNo && !u->module.empty() && !isPragmaName(u->module) &&
                !(u->isRequire && u->importArgs.empty()) && !scopedRoutineRequire(*u))
                { why = "a module imported inside a block or routine (" + u->module + ")"; return; }
        }
        forEachAstChild(n, [&](Node* c) { walk(c, false); });
    };
    for (auto& st : prog.stmts) walk(st.get(), true);
    return why;
}


// A zip or cross of an assignment (`@a[0, 1] Z= 7, 8`, `$x Z+= 3, 4`, `@b X+= 10,
// 20`) writes each element or container of its target in turn, Z pairing them
// with the values and X applying every value to each, a missing element made
// by the write (#305). Native code read it as `A = A Z B`, which built a list
// of pairs: `my $x; $x Z= 1, 2` held ((Any) 1). The interpreter's.
const char* zipAssignRefusal(const Assign* a) {
    const std::string& op = a->op;
    if (op.size() >= 2 && (op[0] == 'Z' || op[0] == 'X') && op.back() == '=')
        return "a zip or cross metaoperator over an assignment";
    return nullptr;
}

}  // namespace rakupp
