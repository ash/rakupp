#pragma once
#include "Ast.h"
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

// Thrown when the program uses a construct the native codegen backend does not
// (yet) support. The caller reports it and suggests --compile (AOT bundling),
// which handles the whole language.
//
// `routineWide`: in a module routine (transpileModuleRoutine) an unsupported
// statement is normally handed to the interpreter on its own; this one is
// not — its meaning depends on how the routine itself was bound (a write to a
// read-only parameter, which the delegated copy would no longer know was
// read-only), so the whole routine stays interpreted.
// `line`: the source line of the innermost statement being emitted when it was
// refused (0 when no one statement is to blame), for the note that says so
struct CodegenError { std::string msg; bool routineWide = false; int line = 0; };

// The one child visitor over the whole polymorphic AST: `f` on each direct
// child of `n`. Defined in codegen/Js.cpp and, like both transpilers, CLI-only
// (CMakeLists.txt keeps them out of rakupp_rt).
void forEachAstChild(Node* n, const std::function<void(Node*)>& f);

// The operator routines a unit declares or binds ANYWHERE (`infix:<+>`,
// `prefix:<->`): a `sub`/`multi` at any depth, a `my &infix:<+>`, an
// `&infix:<+>` parameter. A compiled body that meets one of these spellings
// cannot assume the built-in operator. (Codegen.cpp, for both transpilers.)
struct OperatorDecl {
    std::string name;
    const SubDecl* sub = nullptr;   // the routine; null for a `&`-variable or parameter
    bool topLevel = false;          // a routine among the unit's own statements
    bool classBody = false;         // anything inside a class body (not its methods)
    int line = 0;
};
std::vector<OperatorDecl> declaredOperators(Program& prog);
std::set<std::string> declaredOperatorNames(Program& prog);
// An assignment operand answers its container, read when it is used
// (codegen/Reread.cpp): the infix that reads one again after its right side,
// and the two shapes that do it — two operands, or a list's items in order.
bool assignOperand(const Expr* e);
bool rereadInfix(const std::string& op, const Expr* lhs);
std::string rereadOperands(Expr* lhs, const std::string& lc, const std::string& rc,
                           const std::function<std::string(Expr*)>& read, const std::string& applied);
std::string rereadItems(const std::vector<ExprPtr>& items, const std::string& code, bool vl,
                        const std::function<std::string(Expr*)>& read);
std::string rereadHold(const std::vector<ExprPtr>& items, size_t i, const std::string& code, std::string& pre,
                       const std::function<std::string(Expr*)>& read);
// Why a transpiler cannot call the user's routine where the operator is
// written, or "" when it can: an operator it evaluates itself (a thunk, a list
// infix, `++`), a name the lexer meets only as its ASCII twin (`×`), one
// declared in a class body. `name` that is no operator's is "" too.
std::string operatorDeclRefusal(const std::string& name, bool classBody);
// …and why a top-level multi group cannot be (a candidate over core types,
// which in the interpreter meets the built-in's own candidates), with that
// candidate's line; "" when it can. `units` are where its types are declared.
std::string coreTypedMultiRefusal(const std::vector<Program*>& units, const std::string& name,
                                  const std::vector<SubDecl*>& cands, int& line);

// Transpile a whole program into a self-contained C++ source string that
// implements the program natively (calling the runtime for Value semantics).
// Throws CodegenError on any unsupported construct.
// With optimize=true, fixed-arity positional subs get direct `Value` parameters
// (skipping the per-call ValueList heap allocation) — the `-O` codegen pass.
// `moduleExports` are the `is export` sub names of the modules the program
// `use`s (collectModuleGraph fills them). A call to one of those names is
// resolved through the run-time environment instead of the builtin table, so an
// exported sub shadows a same-named built-in here as it does in the interpreter.
// `srcText` is the unit's source. It is consulted only through DeclCheck's
// findLaxVars, to learn which names a `no strict` region auto-vivifies — those
// have no declaration to emit a C++ local from, so they are compiled as runtime
// slots instead. Passing "" answers "no name is declared anywhere", which is
// safe (a lax unit then falls back to bundling) but coarse.
// `evalCut`: --slim cut the eval feature, so an EVAL can only throw
// X::Feature::NotBuilt. It compiles to that throw instead of refusing for the
// names its code could not see — the refusal's answer, a bundle, IS a parser.
std::string transpileToCpp(Program& prog, bool optimize = false, const std::string& srcPath = "",
                           const std::set<std::string>& moduleExports = {},
                           const std::string& srcText = "", bool evalCut = false);

// ---- module routines (AotModules.h) -----------------------------------------
//
// Emit the native BODY of one routine of an embedded module: a C++ function
// `static bool fnName(Interpreter&, Env* frame, Value& out)` that the
// interpreter enters after binding the routine's signature into `frame`.
// Parameters are copied out of the frame; every other name the body does not
// declare is resolved through the frame's scope chain when the body starts
// (and the function answers false, running nothing, when one is missing).
// `callEnvNames` are the sub names a call must look up in the environment
// before the builtin table — the module's own subs and every module export.
// Throws CodegenError when the routine keeps its interpreted body.
// `rwNames` / `rwMethods`: subs and methods, anywhere in the module graph,
// with a positional parameter that writes back to its argument (`is rw`,
// `is raw`, sigilless). A call passing one of them a variable cannot be made
// with a native local — the write would land in a copy — so the statement is
// handed to the interpreter, which copies the local in and back out.
// `types`: the class/role/grammar names the graph declares, full and short —
// a call to one of them is a coercion, not a sub call.
// `ops`: the operator routines and `&infix:<…>` bindings the graph declares
// anywhere, and the operators its modules export (declaredOperatorNames). A
// statement that meets one of those spellings is handed to the interpreter,
// which resolves the binding in reach; the body cannot.
struct AotNames {
    std::set<std::string> callEnv, rwSubs, rwMethods, types, ops;
    std::set<std::string> nativeArrays;   // the module's `@` names declared native, any width (nativeArrayNames)
    std::set<std::string> whereScalars;   // …and its `$` names declared with a `where` (whereScalarNames)
    std::map<std::string, const SubsetDecl*> subsets;   // …and the subsets a store checks inline (inlineSubsets)
    // the module imports from one whose `sub EXPORT` decides its names at run
    // time: any by-name call may be one of them, a builtin's name included (#307)
    bool dynImports = false;
};
// The `@` names a program declares with a native element type, in any scope
// (`my int @a`, `my int8 @b`, `my str @c`): its routines compiled in module
// mode judge stores into their elements as the interpreter does
std::set<std::string> nativeArrayNames(const Program& p);
// The `$` names a program declares with a `where`, in any scope: a routine
// compiled in module mode checks its stores into an outer one of them, an
// untyped one too, and gives it no lane
std::set<std::string> whereScalarNames(const Program& p);
// The subsets a program declares once, at its top level, of a core type whose
// values are known inline, with a `where` that reads nothing but the value: a
// store into a variable of one asks its `where` inline
std::map<std::string, const SubsetDecl*> inlineSubsets(const Program& p);
// `delegatedLines`, when given, receives the source line of every statement
// the body hands to the interpreter (RAKUPP_AOT_REPORT). `optimize` is the
// program's `-O`.
std::string transpileModuleRoutine(SubDecl* d, const std::string& fnName, const AotNames& names,
                                   std::vector<int>* delegatedLines = nullptr, bool optimize = false);

// ---- the tier-up JIT's entry point (docs/dev/plans/JIT-PLAN.md) -------------
//
// Emit ONE loop statement as a standalone C++ translation unit holding a single
// `extern "C"` function. This is the same emitter `--exe` uses, with `-O` on,
// pointed at a subtree instead of a whole program: the kernel a running
// interpreter compiles, dlopens and enters at an iteration boundary.
//
// `slots` are the Raku names the loop reads or writes but does not declare —
// bound inside the kernel as `Value&` references into the live frame, in the
// order given. The caller (src/Jit.cpp) computes them with a scope-aware walk
// and has already refused anything outside the JIT whitelist; this function
// still throws CodegenError on whatever the emitter itself cannot handle, which
// is the second of the two independent gates on what may tier up.
std::string emitJitKernel(Stmt* loop, const std::string& fnName,
                          const std::vector<std::string>& slots);

}
