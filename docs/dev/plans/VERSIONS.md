# Versions — what each major release set out to do

One section per major version: the goal it was *named* for, where the plan
lived, and (for shipped versions) what actually landed. This is the
forward-looking companion to [MILESTONES.md](../../status/MILESTONES.md) —
that file records what happened and when; this one records what each version
was *for*, so the next campaign is planned the same way the last ones were.

The pattern every shipped major has followed: **one number a stranger can
re-measure**, a written plan before the code, and the standing gates on every
batch (zero Roast regressions, the local suite, `perf-guard --check`,
methodology in [COUNTING.md](../../status/COUNTING.md)).

## v1.0.0 — "it's Raku" (shipped 2026-07-22)

- **The number:** 90% of declared Roast assertions, no architecture changes,
  no performance regressions. Shipped at **194,496 / 216,066 (90.0%)**,
  ~39% of files fully passing.
- **The plan:** the campaign ran off
  [findings/ROAST-GAPS.md](../findings/ROAST-GAPS.md) (the systematic gap
  classification) with [100.md](100.md) as the ceiling analysis, which argued
  that 100% did not exist and ~97% was the real ceiling (v5.0.0 reached
  100.00%; 100.md now says why the argument did not hold). An independent
  pre-1.0 review ([findings/REVIEW-1.0.md](../findings/REVIEW-1.0.md)) and five fix
  waves closed the cycle.

## v1.1.0 — 100% Unicode (shipped 2026-07-24)

- **The number:** all of S15 — **91,752 / 91,752 assertions**. Full UCD case
  tables, NFG-aware regex, complete `uniprop`. A deliberate single-synopsis
  campaign between the 1.0 and ecosystem pushes.

## v1.5.x — conformance measured, properties become gates (shipped 2026-07-29/31)

- **The number (v1.5.0):** the measured divergence gap with Rakudo, halved —
  **202 → 152** across the documentation sweep and the operator behaviour
  matrix. The release's other half was structural: properties we care about
  became **gates that fail a release** (performance among them —
  [RELEASING.md](../RELEASING.md)) instead of numbers someone remembers to
  check.
- **v1.5.1:** speed with zero behaviour change (fib −17.6%), Roast
  byte-identical before and after — the release that proved the perf gate.
- **v1.5.2:** changed a standard rather than a number: a module counts as
  working only when **its own test suite passes** — the bar v2.0.0 was then
  measured on.

## v2.0.0 — other people's code (shipped 2026-08-07)

- **The number:** **50 / 59** top-50 distributions passing their own `zef`
  install-time suites (from 11 when the bar was set), counted honestly —
  the Pair-form subtest fix re-measured the whole suite on the way.
- **The plan:** [ecosystem/V2-MODULES-PLAN.md](../ecosystem/V2-MODULES-PLAN.md),
  with the batch-by-batch record in
  [ecosystem/MODULE-FINDINGS.md](../ecosystem/MODULE-FINDINGS.md) and the
  pre-2.0 source review in [findings/REVIEW-2.0.md](../findings/REVIEW-2.0.md).
  Almost none of the work was module-specific: the modules were the *finder*
  for general interpreter bugs.

## v3.0.0 — the compiler grows up (LANDED 2026-08-09; planned 2026-08-07)

Not framed as Rakudo parity — Rakudo stays the oracle every divergence is
judged against, but the headline items are capabilities, each with its plan
written before any code:

1. **A real command line, with a first profiler**
   ([CLI-PLAN.md](CLI-PLAN.md)) — **DONE 2026-08-07**, the same day the
   campaign was planned: one option parser replacing the position-sensitive
   mode cascade (goldens written against the old binary first); the
   completed Perl one-liner family with `-i` in-place editing, `-a`/`-F`
   autosplit and `-0777` (four live perl differentials in the suite); flags
   borrowed from other compilers (`-M`, `-v`, `--target`); `--profile` —
   routine-level instrumented profiling whose disabled hooks measured at
   zero cost; MAIN usage byte-identical to Rakudo (issue #17); and
   [guide/CLI.md](../../guide/CLI.md). Building `-i` found and fixed a
   general interpreter bug (`my $*OUT = $handle` did not reroute
   say/print/put).
2. **Real multicore parallelism, on by default**
   ([PARALLEL-PLAN.md](PARALLEL-PLAN.md)) — execute the GIL-removal design
   ([PLAN-gil-removal.md](PLAN-gil-removal.md), Option 2): a written memory
   model, a TSan-gated stress suite, runtime hardening so a user data race
   can never crash the interpreter (today it SIGABRTs), a worker pool, then
   flip `RAKUPP_PARALLEL` from opt-in to default with `RAKUPP_GIL=1` as the
   escape hatch.
3. **True Longest-Token Matching** ([LTM-PLAN.md](LTM-PLAN.md)) — replace
   the regex engine's probe-and-rank approximation with a side-effect-free
   declarative-prefix NFA ranking `|` alternations and protoregex dispatch,
   fixing the oracle-verified divergences (ranking by greedy end instead of
   declarative-prefix end; user code running during candidate selection)
   without giving back the engine's measured speed advantage.

**The numbers a stranger can re-measure** at the tag: the unguarded-race
family runs without a native crash and an embarrassingly-parallel benchmark
scales ≥3× on 8 cores at unchanged single-thread speed; the LTM divergences
are gone from the oracle sweep with `longest-alternative.t` at the
fudged-Rakudo score; and the one-liner cookbook runs byte-identical to Perl's
`-i`/`-a`/`-F` behaviour. As with 1.x → 2.0.0, finished work lands in v2.x
minor releases along the way; **v3.0.0 tags when all three pillars hold
their gates at once**.

**All three pillars hold their gates (2026-08-09).** CLI: complete since
2026-08-07. LTM: true NFA ranking is the default (`RAKUPP_LTM=0` = the
legacy probe, one release); Roast/battery/spec-site gates all green in
both settings. Parallel: on by default (`RAKUPP_GIL=1` = the escape
hatch); three consecutive quiet parity runs at 197,186–197,190 with an
identical 5-file timeout list against the GIL's 11, and the shipping
default measures **197,191 / 218,772 declared (90.1%)** — the highest
total recorded on this codebase. Two ledgered post-flip exceptions
(PARALLEL-PLAN.md): nonblocking-await.t and bug-coverage-stress.t.

## v3.5.0 — the 6.e language revision (shipped 2026-08-20)

Numbered below v3.14.0 deliberately: the release is named for the language
revision it carries, and 4.0.0 is reserved for the modules and embedding
milestone. Package managers order 3.5.0 as the older version — a known,
accepted consequence.

- **The number:** the 6.e support matrix, run four ways (both engines × both
  revisions) — **50 of 51 full, 0 divergent, 0 partial**, against 23/1/19/8
  when the plan was written. RakuAST is the one not implemented, deliberately;
  it is [its own campaign](RAKUAST-PLAN.md).
- **The plan:** [6E-PLAN.md](6E-PLAN.md), written before the code, off a
  measured matrix rather than a feature list. Its three decisions — the
  revision is a property of the CODE not the process, under 6.d do the 6.d
  thing always, and the additions are gated too — are what made "a program's
  meaning must not depend on the engine" affordable.
- **What it shipped besides:** the Weekly Challenge round-two corpus from
  74.8% to 90.9% byte-identical over thirteen gated batches, the first
  ecosystem freshness sweep (the 100 newest distributions) and the parse
  cluster it proved ours, and `require ::($name)` — broken for a week by the
  v4 arc and found by the release's own battery gate.

## v3.14.0 — only what the program needs (planned 2026-08-09, shipped 2026-08-11)

**Shipped with the size number met:** `say "Hello"` compiled with `--exe
--slim` is 4,856,936 bytes, against the 5.5 MB line (`--exe` alone, 8,087,112).
See the [CHANGELOG](../../../CHANGELOG.md).

A single-subject minor in the shape of v1.1.0, starting after v3.0.1 ships:
a compiled program should stop carrying the parts of Raku it cannot reach.

- **The number:** `say "Hello"` compiled with `--exe --slim` is **≤ 5.5 MB**,
  down from **9,830,680 bytes** today — while every program in `t/`,
  `examples/` and the module battery produces byte-identical stdout, stderr
  and exit status built slim and built full. The size is only half the
  claim; the differential is the other half.
- **The plan:** [SLIM-PLAN.md](SLIM-PLAN.md), written before any code, off a
  measured breakdown of where the 9.8 MB goes. Today the size is a *constant*
  — 24 examples span 0.8% — because the runtime is one archive in which
  everything is genuinely reachable from `Interpreter::Interpreter()`.
  `-dead_strip` buys 200 KB and LTO measures *worse* than `-O2`, so the cut
  has to be made in the source: Unicode data tables and the parser move
  behind accessors with stub counterparts, and `--exe` links the real archive
  or the stub per feature. Measured on hand-pruned builds that run correctly:
  **−45%** for the Unicode tables, **−51%** with the parser as well.
- **One key, and a plan to make it unnecessary:** the whole surface is
  `--slim[=SPEC]`, where SPEC is a level (`none` / `safe` / `auto` / `max`),
  `±feature` overrides, and directives (`help`, `list`, `why:`, `verify`) —
  the `-fsanitize=`/`-march=native+crypto` idiom rather than six new flags
  on a command line v3.0.0 had just tidied. `safe` (the free 16%: dead-strip
  and symbols, no feature removed) is on with no flag; bare `--slim` is the
  sound automatic level and the only thing most users type. Because `auto`
  is sound by construction, the end state is that it becomes the default
  with `--slim=safe` as the escape — the shape `RAKUPP_PARALLEL` and
  `RAKUPP_LTM` took in v3.0.0. That flip is a phase of its own, explicitly
  outside the 3.14 tag, gated on the differential suite holding across
  several consecutive releases rather than one clean run.
- **Why it is a campaign and not a patch:** the risk is not size, it is
  cutting something a program needs. The plan's centre is the six defences
  that make that impossible-or-loud — prove-unused rather than guess-unused,
  a force-full trigger list, stubs that throw a named exception naming the
  rebuild flag instead of returning empty tables, a manifest in the binary,
  and the differential and negative suites as release gates. Per-builtin code
  pruning is a stated non-goal: cutting only *data* keeps the entire failure
  surface at one function.

## v3.21.0 → v3.23.0 — the consolidation arc (planned 2026-08-28, all three shipped 2026-08-29)

Three releases in a row that add no campaign. Language work has the property
Larry Wall kept pointing at — push the design in one place and something pops
out in another — and after v3.20.1 that is where this engine is: a lot of
correct individual changes, and no single sitting in which all of them were
measured together. The arc exists to get back to a known state before the next
chase starts, and each release is allowed to be boring.

### v3.21.0 — the state after the changes

- **The number:** the full gate set in [RELEASING.md](../RELEASING.md), green,
  on one machine in one sitting — Roast file list with no regressions, the
  local suite, `perf-guard --check`, optbench, the slim pair, a second
  toolchain, and the 59-dist battery back to its v3.7.0 parity figure.
- **What it carries:** what has accumulated on main since v3.20.1 and cannot
  reach anyone until there is a tag — issues [#38](https://github.com/ash/rakupp/issues/38),
  [#39](https://github.com/ash/rakupp/issues/39), [#40](https://github.com/ash/rakupp/issues/40),
  [#41](https://github.com/ash/rakupp/issues/41), [#42](https://github.com/ash/rakupp/issues/42)
  (HTTP::Tiny, broken in the only published release), TAP::Harness going green,
  exact Bag/Mix counts, bound lists refusing the resizing mutators, `--lsp`, the
  installer's uninstall and version-floor fixes, and a build stamp that names
  the release it came from.
- **Not in it:** anything new. A release whose job is to make the next two
  start from a state a stranger can reproduce.

### v3.22.0 — instruments first, then the review

*Planned in [GATES-PLAN.md](GATES-PLAN.md), written the day v3.21.0 shipped.
The order below is not the order this section was first written in: the v3.21.0
sitting put the instruments ahead of the review, because that release passed all
seven gates and shipped a silent wrong answer anyway, and six of the seven
turned out to have a defect of their own.*

- **The number:** every gate detects a planted defect — for each of the seven,
  inject a known break, run the gate unmodified, confirm it goes red. Then the
  review's finding list closed, and a Roast file list re-derived from a clean
  full run rather than carried forward from deltas.
- **The shape:** a complete source review in the form the last two took
  ([findings/REVIEW-1.0.md](../findings/REVIEW-1.0.md),
  [findings/REVIEW-3.7.md](../findings/REVIEW-3.7.md)) — batched, each batch
  gated, every finding either fixed or written down as deliberate. Plus the
  runs that get skipped between releases because they are slow: the whole
  Roast suite, the whole 2,524-distribution sweep, the conformance matrix.
- **It starts with a list it did not have to find.** v3.21.0's own gates left
  seven findings, written up with repros in
  [findings/OPEN-3.21.md](../findings/OPEN-3.21.md). The first is an engine bug
  that release SHIPS — `flat` over a BOUND array stops spreading (`0ae9387`),
  so `Digest`'s RIPEMD hashes wrong, silently, and only the 59-dist battery
  saw it. The second is the perf baseline moving for a reason still unknown.
  The other four are gates that cannot be read or that pass while leaving
  damage. Fixing the first two is this release's floor, not its ceiling.
- **Why it is its own release:** a review that lands inside a feature release
  is a review nobody can bisect against.

### v3.23.0 — the re-baseline

*Planned in [REBASELINE-PLAN.md](REBASELINE-PLAN.md). This section was left open
when the arc was written — "can be traded for something better before the code
starts" — and it was: the plan is the traded-in version, and it grew one step at
the front.*

- **The number:** every figure this project measures itself by, re-measured
  from **one** run on the machine of record, the baselines re-recorded, and
  **each one naming what produced it**.
- **Why this and not more fixes:** the problem the arc is answering is as much
  a measurement problem as a code problem. `perf-baseline.raku` has drifted
  before and passes silently the whole time — RELEASING.md documents four
  releases where it did. The conformance sweep, the doc-example count, the
  Roast map and the ecosystem verdicts are each carried forward between
  releases and re-derived rarely. After a review that touches everything, a
  gate whose baseline predates the review is not a gate. So: re-record the
  perf baseline with the reasons in the CHANGELOG, re-run the conformance
  halves, regenerate the Roast map, and re-sweep the ecosystem from scratch
  rather than from the last verdict file.
- **The step at the front, which the original scope did not have.** Before
  re-measuring anything, the instruments were reviewed —
  [findings/TOOLS-3.23.md](../findings/TOOLS-3.23.md), **twenty-five defects, all
  fixed**. Three of them would have corrupted this release's own numbers:
  nothing recorded *which* rakupp or *which* Roast a run measured (three rakupp
  binaries answer on PATH here, and the right one is first by ordering alone);
  the repo's own docs sweep ran on a v3.20.1 x86_64 build; and
  `perf-guard`'s debt note named one kernel of five, silent about the `rats
  +37.4%` this arc exists to carry. One of them was an engine bug the review
  tripped over — a `:g` match did not carry its subject, so `.from`/`.to` were
  byte offsets on any non-ASCII string.
- **One claim corrected.** v3.22.0 said "every gate detects a planted defect".
  Gate 7 (conformance) **cannot** detect one: none of its four tools has a red
  path — `matrix`, `conformance` and `divergences` contain no `exit`, and
  `typerun` exits only on a timeout or a missing command. It is a report a human
  reads, not a gate that can fail. The figure checker, which *can* fail, is now
  planted and caught.
- **What carries forward:** v3.22.0's source review is 3 files of 83, and its
  two named leads are both places a gate is known not to look — `--exe` failing
  to compile a sub-signature destructure, and a `Range` bound to `@c`.
- **What it buys:** the 1000-module campaign below gets a starting line that
  was measured, not inherited.

### Then: 1000 of 2,524

The standing target after the arc — distributions of the Raku ecosystem
passing **their own** test suites under rakupp, from **637** at the last sweep
to **1000**. The lever is the blocked cohort, not the failing one: 421
distributions never ran their own tests at all because a dependency failed
first, so one fixed dependency releases many dependents at once. A handful of
those dependencies are ours, which makes the first stretch cheaper than the
ratio suggests. Findings drive the work, as they have since v2.0.0 —
[findings/ECOSWEEP-2026-08.md](../findings/ECOSWEEP-2026-08.md), and
[raku.online/modules/ecosystem](https://raku.online/modules/ecosystem/) for
what each distribution did.

## v4.0.0 — Raku that travels (forming 2026-08-08, shipped 2026-09-17)

**Shipped with all three pillars:** `rakupp install` and binaries that carry
their modules or refuse to build (`--standalone`, with `%?RESOURCES` the last
piece), `librakupp` with bindings for C++, Go, JavaScript, Python, Rust and
Wolfram, and grammars driven from every host. The three candidate numbers
below each became a gate: `t/standalone` runs binaries with the module store
hidden, the release wheel runs from a stock CPython in a clean venv
(`tools/build-wheel.sh`), and `tools/grammar-smoke.raku` compares every
host's bytes in CI. At the tag, 1,006 ecosystem distributions passed their own
suites, over the 1,000 line set [above](#then-1000-of-2524), but on a warm
store and not a fresh sweep; none ran that cycle. The first fresh sweep past
the line ran on 2026-09-29 with the v5.0.0 binary: 1,019 of 2,547
([THOUSAND-PLAN.md](THOUSAND-PLAN.md)). Roast stood at 676 of 1,464 files.
See the [CHANGELOG](../../../CHANGELOG.md).

The rest of this section is the plan as it stood while the campaign formed.

Not yet a settled campaign: the pillars below are decided and written, and the
rest of the list is open. They are about the same thing from different
directions — **Raku++ working somewhere other than a developer's own shell**,
which is the one capability the earlier majors never targeted.

1. **Modules that travel** ([MODULES-PLAN.md](MODULES-PLAN.md)) — `rakupp
   install`, so getting a module no longer requires installing Rakudo and zef;
   and binaries from the `--exe`/`--aot`/`--bundle` family that carry their
   modules with a *guarantee* rather than by luck. The compile modes already
   embed the module graph as serialized ASTs, and it already works — what is
   missing is that a module which cannot be embedded is skipped **silently**,
   so a binary that needs the disk at run time builds without complaint. The
   installer is a Raku program shipped with the release, dispatched by `rakupp
   install`, deliberately *not* C++ in the binary — an `--exe` output and an
   embedded rakupp must carry no HTTP client, index parser or tar reader.
2. **rakupp as a library, embedded in other languages**
   ([EMBED-PLAN.md](EMBED-PLAN.md)) — one C API (`rakupp.h`), then thin
   bindings: Python, Node/TypeScript, Rust, and the existing WebAssembly build
   folded onto the same surface. An embedding already ships — the 95-line
   `extern "C"` shim behind raku.online — which is both the proof the idea
   works and the evidence for what a real API has to add: calling a Raku sub,
   getting a value back, and host functions callable from Raku. Zero `exit()`
   calls in the runtime means the hardest precondition already holds; what
   blocks it is a 1 GiB stack thread, a process-wide SIGPIPE change and an
   owned stdout, all of which must become opt-in.

   **The substrate turned out to be its own plan** ([ABI-PLAN.md](ABI-PLAN.md),
   2026-08-09): the native extension ABI that shipped a day after EMBED-PLAN was
   written is the *harder half* of an embedding API, so the two directions share
   one value vocabulary rather than growing two. Phases A0 (a shared
   `librakupp`), A1 (`rk_call` and rooted handles) and A2 (`rakupp.h` —
   lifecycle, eval, output capture, and Raku.js ported onto it) landed on
   2026-08-10; the bindings are A3.

3. **Raku grammars as a service for other languages**
   ([GRAMMAR-PLAN.md](GRAMMAR-PLAN.md)) — the *reason* someone outside this
   project cares about the two pillars above. "Embed Raku in Python" is
   abstract; "use Raku grammars from Python" is a capability the host language
   has no equivalent of — a regex library gives one pattern, not a composable
   grammar with named rules, inheritance and longest-token dispatch, and the
   ANTLR-shaped alternatives want a code-generation step in your build. The
   grammar stays a `.raku` file and any host-language class is a *generator*
   over that text, never a parallel path — the one decision that keeps the API
   from owing a maintenance debt that grows with Raku itself. It needs **no ABI
   change**: ABI 2's `rk_call` and `rk_root` already cover it, which is why it
   can go first and act as evidence about the ABI rather than waiting on it.

   > **G0 landed 2026-08-11** — and the no-ABI-change claim held exactly: the
   > shim plus the Python binding (`bindings/python/`, ctypes, pure source)
   > shipped without touching `src/` at all. Byte-identical host-vs-rakupp
   > outputs gate in CI (`tools/grammar-smoke.raku`); factors documented at
   > parse 1.0× / tree 1.4× / selective ~31×. Outcome details in
   > [GRAMMAR-PLAN.md](GRAMMAR-PLAN.md). This is also A3's first binding.

**The numbers a stranger can re-measure** will be written here when the
campaign is settled. The candidates today: a program using an ecosystem
module, compiled and run on a machine with no Raku and no module store; Raku
called from a stock CPython, with the module installed by rakupp alone; and a
log-parsing grammar driven from Python, against the same grammar run by
`rakupp` directly.

> **Measured so far (2026-08-12), pillars 2+3:** the log-parsing grammar
> from a stock CPython lands at parse 1.0× / eager tree 1.4× / two-fields-
> per-line ~30× of plain `rakupp` (bindings/python/README.md carries the
> table), and the same corpus is byte-identical from five hosts — Python,
> C++, JS (bun), Go, Rust — in `tools/grammar-smoke.raku`, run in CI. "Raku
> called from a stock CPython" needs no rakupp install at all now: the
> release ships a platform wheel with librakupp bundled
> (tools/build-wheel.sh), verified in a clean venv. G1 diagnostics landed
> (line/column/rule in every host's exception type); G3/G4 stay
> evidence-gated; E5 stays a documented limit.
>
> **Pillar 1 landed 2026-08-12 (same day):** "a program using an ecosystem
> module, compiled and run on a machine with no Raku and no module store"
> is now a STANDING CI GATE, not a claim — t/standalone builds binaries and
> runs them with the store hidden, `--standalone` refuses to build a binary
> that would need the disk, and every compile mode reports what it embedded
> and what it could not, with reasons. "The module installed by rakupp
> alone": `rakupp install` resolves the fez index, verifies checksums,
> runs each distribution's own tests, and writes the shared CURI store —
> a 7-dist graph installed by rakupp loads under Rakudo (727 SPDX licenses
> enumerated by both engines from one store). Outcomes in
> [MODULES-PLAN.md](MODULES-PLAN.md). M6 landed the same day — the checker
> first, then uninstall as gated mark-and-sweep under a real flock, with
> shared-blob survival, reverse-dependency and provenance refusals all
> pinned by the 22-check installer gate. **B3 resources landed 2026-09-17** —
> the measurement found `%?RESOURCES` and `$?DISTRIBUTION` arriving EMPTY in
> every compiled binary, under a `--standalone` that reported success, and the
> outcome is in [MODULES-PLAN.md](MODULES-PLAN.md). **Open before tagging
> v4.0.0:** the release-procedure sweep.

## v5.0.0 — 100% Roast, and the errors behind it (planned 2026-09-26, shipped 2026-09-29)

**Shipped with the Roast number met:** 218,421 of 218,422 tests without
skip/todo (100.00%), 1,423 of the 1,424 files `spectest.data` lists at Roast
`1f521d798` (the list lost ten files between planning and the tag). The error
batches below did not land before the tag and continue in v5.x; the plan is
unchanged. See the [CHANGELOG](../../../CHANGELOG.md).


Chosen by the user on 2026-09-26, from [V5-IDEAS.md](V5-IDEAS.md) and a
survey taken that day ([findings/survey-2026-09-26/](../findings/survey-2026-09-26/)).
**v5 is about errors.** That means every measured way the engine gets an answer
wrong: it refuses code Rakudo runs, it crashes, it returns a wrong value without
raising, or a compiled backend fails to build or disagrees with the interpreter.
The plan is [V5-PLAN.md](V5-PLAN.md).

The Roast half is a campaign already running in parallel, taking the remaining
files of the default set (Roast's `spectest.data`, 1,434 files) to passing. v5
is tagged when that campaign has finished and the error batches have landed on
top of it.

**The numbers:**

- Roast: 1,434 of 1,434 files of `spectest.data` fully passing. It is 1,201
  at `f78e5ee7`. Rakudo passes 1,425, and rakupp already passes the 9 it fails.
- 0 battery module files that compiled under the last release and fail at the
  tag. There were 25 at HEAD against v3.27.0.
- 0 crashes:
  - the use smoke finishes without a signal
  - the `evalCall` race repro dies 0 times in 1,000 runs
  - every program `--cpp` accepts builds
- 0 disagreeing programs in the JavaScript gate. There were 102.
- Distributions passing, of the 1,791 Rakudo passes, with none that passed at
  v4.0.0 failing.

### After the tag: v5.0.1 to v5.5.0

As in the earlier lines, finished work landed in minor releases: the rest of
Roast first, then the first v6 speed work. Of the error batches, only B0 (the
instruments) has landed; B1–B6 are open in [TODO.md](TODO.md).

- **v5.0.1** (2026-09-29): fixes only. YAMLish loads from a fresh store and
  parses the Raku course's table of contents in 0.46 s (Rakudo 0.86 s).
- **v5.1.0** (2026-09-30): all 1,424 files of `spectest.data` pass, on Roast
  `1f749e338`. The last file was Roast's change (the macOS TTY test made todo),
  not the engine's. The tree-walker got faster on 16 of 18 kernels.
- **v5.2.0** (2026-10-02): integer and loop kernels
  ([KERNEL-PLAN.md](KERNEL-PLAN.md)) and a leaner tree-walker. Roast unchanged.
- **v5.2.1** (2026-10-03): `pip install rakulang`, Cro at full scale, and
  native module bodies in `--exe`.
- **v5.3.0** (2026-10-09): Unicode 18, which brought Roast to 1,425 files and
  219,207 tests (Roast `da425eb92`), all passing; linear string building
  ([APPEND-PLAN.md](APPEND-PLAN.md)); `--sandbox`; spreadsheets. Shipped with
  method calls 5.8–9.5% slower, measured and not yet fixed.
- **v5.4.0** (2026-10-13): `.hyper` and `.race` on worker threads, JSON in
  the engine, and linear loading again. Shipped with `mainwhen` +11% and
  `sortby` +8% interpreted, not yet found.
- **v5.4.1** (2026-10-13): `use Data::Native` inside a routine works again.
- **v5.5.0** (2026-10-22): reference cycles freed, `rakupp --auto`, Alpine and
  i386, and decimal literals on the fast tiers. Its benchmarks ran on an Apple
  M4, because the M3 machine of record was out of reach, so compare ratios
  with earlier releases, not milliseconds.

## v6.0.0 — Raku that is even faster (planned 2026-09-26, released 2027-01-01)

Chosen with v5, and started after it was tagged. **v6 is about speed** in four
senses:

- time on the workloads where Rakudo still leads
- memory per value
- time to compile and load
- how much of Raku the native compiler handles without falling back

Beside them, one feature: `use` in the web editions (issue #83). The plan is
[V6-PLAN.md](V6-PLAN.md).

**Decided 2026-12-24:** v6.0.0 waited for the first number below only, speed
parity with Rakudo, which the perf-guard kernels met the same day. Issue #47
and memory are met; native coverage, compile and load time, and issue #83 are
postponed to after v6.0.0 or to v7.

**Shipped:** speed parity on all 30 perf-guard kernels, issue #47 at 0.49 of
Rakudo's time, and every row of the memory table below Rakudo's, all on an Apple
M4 and none timed on x86-64.

**The numbers, as set in September:**

- Every perf-guard kernel at or below Rakudo's time at steady state. `objects`
  reads 2.93× and `multiwhere` 4.8× once Rakudo's startup is out of the
  measurement.
- Issue #47 at parity. The Math::NumberTheory driver reads 2.35×.
- Every row of the bytes-per-element table at or below Rakudo's. Seven rows are
  above it today, the worst by 26×.
- `--exe` compiling ≥ 90% of the fully passing `spectest.data` files
  natively. It is 65% today.
- An `--exe` hello's compile time halved, and a warm module load's time halved.
- Issue #83 closed: `use` works in the playground, in embeds and under
  `--target=js`, and the raku.online module collection lists only
  distributions whose tests pass on Raku.js.

## v7.0.0 — many cores by default (headline chosen 2026-12-10, forming since 2026-10-15)

**Raku's own operations use all the machine's cores without a line of the
program changing, and give the same answers.** The user's own loops and blocks
still run in order unless they ask for `.hyper`, `.race` or `start`. It comes
after v6. Three pillars are decided and written, and
the rest of the list is open.

The first two are the headline: built-ins that spread their own work, and
numeric code at the hardware's speed. Text is a pillar of its own, because most
of its gap to Perl is single-core work. Its T6 is the bridge to the numbers,
from fields into native arrays.

1. **Built-ins that use every core**
   ([PARALLEL-PLAN.md](PARALLEL-PLAN.md), P6).
   - **What:** built-ins that run none of the user's code use the spare cores
     without being asked, and give the same answers.
   - **Where it starts:** the hyper operators, factorials and big multiplies
     already do. `.sort`, and `.grep` and `.map` with a built-in method, run on
     one core.
   - **The number:** with no change to the program,
     `(1..2_000_000).grep(*.is-prime)` at least 3× faster than on one core, and
     a 10⁶-Int `.sort` at least 2×.
2. **Parallel numeric Raku**
   ([NUMERIC-PARALLEL-PLAN.md](NUMERIC-PARALLEL-PLAN.md)).
   - **What:** the forms Raku already has for data parallelism run near the
     hardware's speed over native arrays, with no new syntax. The forms are
     the hyper operators, `[op]` and `[\op]`, `.hyper`/`.race`, and `hyper
     for`/`race for`.
   - **Where it starts:** the hyper operators already run as native loops on
     every core, but their answers come back as boxed Values. Reductions of a
     native array read its words, on one core. Worker loops over native arrays
     run interpreted.
   - **The number:** `[+] (@a »*« @b)` over two 10⁷-element `num` arrays within
     2× of a C loop on the same threads. On 2026-12-30 it was 5× a single C
     thread (26 ms on ten threads against 5.5); in October, 62×.
3. **Text Raku** ([TEXT-PLAN.md](TEXT-PLAN.md)).
   - **What:** Perl's job at Perl's speed, keeping Raku's grapheme strings,
     grammars and Unicode by default.
   - **Where it starts:** line input is eager, output unbuffered, `.trans` is
     100× Perl, and `.` in a regex computes a grapheme boundary per character.
     Raku++ already has Perl's one-liner flags, and its regexes are 3–13×
     faster than Rakudo's.
   - **The number:** a 17-task text suite with line-for-line Perl twins, at or
     below Perl's time by geometric mean, and no task worse than 2×. Today the
     mean is 7.3× and the worst is 100×. Also: line reading in memory that does
     not grow with the file, and a `.race` over the lines that beats Perl's
     single thread.

---

*Keeping this current: when a campaign is decided, add its section here
before the code starts — goal, number, plan links. When it ships, fold in
the outcome and add the row to MILESTONES.md.*
