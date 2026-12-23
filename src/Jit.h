#pragma once
// The tier-up harness (docs/dev/plans/CNP-PLAN.md).
//
// A hot loop is lowered from its AST to machine code by copy-and-patch
// (Cnp.h): snippets compiled when rakupp was built are copied into a buffer
// and patched, and the loop is entered at an iteration boundary. No compiler
// is consulted and nothing is written to disk.
//
// EVERYTHING here is behind `--cnp`. `jit::on()` is false unless the flag was
// given, and every call site in the interpreter tests it first, so a default run
// reaches none of this code and pays one never-taken branch per loop iteration.
//
// The namespace is named for the backend this began with, `--jit`, which
// emitted C++ and ran a compiler; it was removed on 2026-12-10.
#include <string>
#include <vector>

namespace rakupp {
struct LoopStmt;
struct ForStmt;
struct Expr;

struct Stmt;
struct Env;
class Interpreter;

namespace jit {

// ---- the switch ------------------------------------------------------------

struct Options {
    bool on = false;
    bool verbose = false;     // narrate decisions to stderr
    bool stats = false;       // one summary line at exit
    unsigned threshold = 100; // iterations before a loop is considered hot
};

// Parse a `--cnp[=SPEC]` spec (comma-separated words: off, on, verbose, stats,
// threshold=N) and turn the tier-up on. Returns "" on success or a
// human-readable error naming what exists.
std::string parseSpec(const std::string& spec, Options& out);

// Install the options. Called once, from main, before the program runs. It
// asks only whether this build carries a stencil table, and says so when it
// does not.
void configure(const Options& o);

// The one gate every hot-path call site tests first.
bool onSlow();
extern bool g_on;
inline bool on() { return g_on; }

// ---- per-loop state --------------------------------------------------------
//
// A Site is created on a candidate loop's first execution and lives as long as
// the process (the manager is deliberately leaked). `Stmt::jitSite` holds it.

struct Site;

// The site for this loop node, or null when the loop is not a candidate. The
// eligibility walk runs once per node; the answer is remembered on the site.
//
// A `while`, a C-style `loop`, and a `for` whose iteration source is an Int
// Range — the interpreter asks about the third only from the counted fast path
// that already walks a machine integer from `lo` to `hi`, so what tiers up is
// that counter and not the general `for`.
//
// Also null once the loop's site is settled — refused, or its build failed —
// since neither ever changes: a refused loop then costs a later entry exactly
// what it costs with the flag off, rather than two calls per iteration (with
// `--cnp` on, 1.5% of issue #47's `divisors`, a loop entered 6000 times).
Site* siteFor(Stmt* loop);

// Entering / leaving a candidate loop, so a tripped counter can attribute the
// tier-up to the OUTERMOST candidate currently running (in a nest, the inner
// loop gets hot and the outer one is worth compiling).
void pushLoop(Site* s);
void popLoop(Site* s);

// The RAII form the loop runners use. A null site is the whole of the default
// run: construction and destruction are then two predictable branches, and the
// `site` member is the flag the runner tests. A loop can also leave through a
// `die`, so the pop has to be a destructor rather than a statement.
struct LoopGuard {
    Site* site;
    explicit LoopGuard(Site* s) : site(s) { if (site) pushLoop(site); }
    ~LoopGuard() { if (site) popLoop(site); }
    // Stop asking for the rest of this loop: the site is settled (see tick).
    void drop() { popLoop(site); site = nullptr; }
    LoopGuard(const LoopGuard&) = delete;
    LoopGuard& operator=(const LoopGuard&) = delete;
};

// One iteration went by. Trips the threshold and requests a compile. False
// once the site is settled, so the loop running it drops its guard and the
// iterations it has left ask nothing — the same for a refusal as siteFor's
// null is for the entries after it.
bool tick(Site* s);

// Is a kernel published and ready to enter? A cheap atomic load, for the one
// call site that must build a frame before it can call `runIfReady` at all.
bool isReady(Site* s);

// The name a counted `for`'s kernel reads its end bound from. The interpreter
// defines it, with the loop variable, in the frame it hands to `runIfReady`.
// See the comment on it in Jit.cpp: a `for` over an Int Range is lowered as the
// C-style loop it already is, and that loop needs its limit from somewhere.
const char* countedForEndSlot();
const char* arrayForIndexSlot();   // the index slot a `for @a` kernel walks
// A `for` nested in a kernel body, as the C-style loop it lowers as
// (`for ^N` / `for LIT ..[^] N`), or null for any other shape. Cached per node.
LoopStmt* nestedForLoop(ForStmt* fs);
// …the start of its range when only the run can say it is a machine Int (the
// lowering guards it), else null
Expr* guardedFrom(ForStmt* fs);
// The names a statement uses from outside itself, when the tree walk may run it
// in the middle of a kernel (rk_cnp_walk); null when it may not
const std::vector<std::string>* walkNames(Stmt* s);

// A kernel is published for this site: bind its slots against `env` and run it.
// Returns true when the kernel ran the loop to completion and the interpreter
// should stop iterating. False means "not ready" or "cannot bind here" — the
// interpreter simply carries on.
bool runIfReady(Site* s, Interpreter& I, Env* env);

// Print the `--cnp=stats` summary. Called at exit.
void report();

}  // namespace jit

// Turn the tier-up on inside a bundled binary. See Jit.cpp.
void rakuppCnpBundled(bool on, const std::string& selfExe);

}  // namespace rakupp
