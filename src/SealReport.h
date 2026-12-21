#pragma once
#include <iosfwd>
#include <string>
#include <vector>

namespace rakupp {

struct Program;

// SPEED-PLAN Part S, phase S0: is a program SEALED, that is, can nothing in it
// change what a name means once the parse is over? The report only measures:
// nothing reads it while a program runs.
//
// A break unseals the program (EVAL, augment, a symbol named at run time, the
// meta-object protocol, a caller's frame). A reach is softer: a name the run
// picks (`$o."$m"()`) changes nothing, but no site can be settled for it. A
// `use`d module is a boundary, sealed or not on its own.
struct SealFinding { int line = 0; std::string what; };
struct SealChain { int line = 0; std::string links; bool fusable = false; };

struct SealReport {
    std::vector<SealFinding> breaks, reaches;
    std::vector<std::string> modules;          // `use`d / `need`ed / literal `require`d, no pragmas
    // name sites
    int lexicals = 0, dynamics = 0, attrs = 0, pkgNames = 0, specials = 0;
    // routine calls by name
    int userCalls = 0, multiCalls = 0, builtinCalls = 0, codeCalls = 0;
    // method calls
    int methods = 0, userNamed = 0, onSelf = 0, privates = 0, metas = 0, accessors = 0;
    // type names
    int userTypes = 0, builtinTypes = 0;
    // declarations
    int classes = 0, classAttrs = 0, classMethods = 0, subs = 0, multis = 0;
    std::vector<SealChain> chains;
    bool sealed() const { return breaks.empty(); }
};

SealReport sealReport(Program& prog);
// S1: in a program sealed enough that no scope can be handed out or read by name,
// mark each `f(…)` and bare `Foo` whose name every declaration gives at the unit's
// top level (Call/NameTerm::sealedName). Returns how many nodes qualify (marking
// them only when `mark`), or -1 when the program is not sealed.
int markSealedNames(Program& prog, bool mark = true);
// The report as `key: value` lines, the first one `sealed: yes|no`
void printSealReport(const SealReport& r, std::ostream& out);

} // namespace rakupp
