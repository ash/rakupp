# docs/dev/ — working notes

Not the manual. This is the engineering record: what we plan to do, what we
found broken, and what we measured. Some of it is historical and deliberately
not maintained — each such entry says so.

The user-facing documentation is one level up, in [../](../README.md).

## Comparisons

- **[RAKUAST-VS-RAKUDO.md](RAKUAST-VS-RAKUDO.md)** — the same RakuAST API over a
  different thing: upstream it *is* the compiler front end, here it is a view
  built on demand over a parse that already happened. What follows from that —
  no RakuAST→AST compiler (`.DEPARSE` plus the parser is the bridge), a tree
  here where upstream has a graph, `.parent` and `@*LINEAGE`, why macros are
  out and how slangs run (the seams of plans/SLANG-PLAN.md; `use L10N::XX;` is a token rewrite) — plus the coverage number
  and how it is measured. Read it before porting a module that uses RakuAST.

## Process

- **[FIXING.md](FIXING.md)** — the rule for a fix that changes behaviour: name the
  class the reported case belongs to, write the sibling probes first (another
  spelling, method family, declarator, type, argument shape), fix where every
  sibling passes through, and list what is left in `t/siblings/known.txt` on
  purpose. Written after an audit found 34 of 40 recent fixes local.
- **[MODULE-HUNTING.md](MODULE-HUNTING.md)** — how to find engine faults by
  running real distributions, staged cheapest-first: a compile pass, then a load
  pass, then the test suite, with Rakudo as the filter that throws out what is
  the machine's fault rather than ours. Why all four stages, the measured cost
  of each, and the traps (`use-ok` swallows the exception; `-c` cannot see a
  load fault; a store is reached with `-I inst#`).
- **[RELEASING.md](RELEASING.md)** — the release checklist: the Roast,
  local-suite, **performance** and compiler-agreement gates that must pass before
  a version is bumped, and why each one exists.
- **[CHANGELOG-NEXT.md](CHANGELOG-NEXT.md)** — the next release's CHANGELOG
  entry, collected as work lands, with the numbers each change measured;
  RELEASING.md step 2 starts from it.

## plans/ — what we intend to build (and what we decided not to)

- **[plans/TODO.md](plans/TODO.md)** — **what is open, across every plan**:
  each unfinished item, the plan that owns it, and its next step. Kept current
  as work starts and finishes; read it first.
- **[plans/SPEED-PLAN.md](plans/SPEED-PLAN.md)** — **every open speed and
  memory item in one order** (2026-12-21): build and measurement first, then
  sealed programs, the walk, the register tier, values, text, threads and
  `--exe`, each row pointing at the plan that owns it. Read it for the order.
- **[plans/SPEED-BACKLOG.md](plans/SPEED-BACKLOG.md)** — the open speed,
  memory and load-time items from TODO.md and V6-PLAN, grouped by theme with a
  complexity estimate for each (2026-10-15).
- **[plans/VERSIONS.md](plans/VERSIONS.md)** — the single per-version plan
  index: what each major release set out to do, where its plan lived, and
  what it shipped — v1.0.0 through v6.0.0,
  with v7.0.0 (many cores by default) forming.

Next up:

- **[plans/V5-PLAN.md](plans/V5-PLAN.md)** — **v5.0.0, 100% Roast and the
  errors behind it** (planned 2026-09-26). Covers:
  - the regressions a battery compile scan found (strictness refusing code
    Rakudo accepts)
  - crashes
  - silent wrong answers
  - the ecosystem queue's clusters
  - compiled backends that disagree
  - the Roast cluster map for the parallel campaign
- **[plans/RAKULAWS-PLAN.md](plans/RAKULAWS-PLAN.md)** — **Raku++ passes
  RakuLaws** (registered 2026-12-21, not started). RakuLaws restates Roast as
  12,993 laws over generated values; Raku++ breaks 1,141 of them, Rakudo 580.
  A gate with a known list that only shrinks, then crashes first, then what only
  Raku++ gets wrong, then the laws both break, after checking the law. The bugs
  are in [findings/laws/](findings/laws/README.md). Three decisions open.
- **[plans/V6-PLAN.md](plans/V6-PLAN.md)** — **v6.0.0, Raku that is even faster**
  (planned 2026-09-26, released 2027-01-01 on its first number, speed parity with
  Rakudo; `--exe` coverage, compile and load time and issue #83 are still open).
  Covers the steady-state kernels where Rakudo leads
  (`objects` 2.93×, `multiwhere` 4.8×), a multi-dispatch cache for issue #47,
  the bytes-per-element table, compile and load time, and `--exe` coverage
  (65% of fully passing `spectest.data` files). It also lists what was measured and not
  pursued.
- **[plans/INTERP-SPEED-PLAN.md](plans/INTERP-SPEED-PLAN.md)** — **the interpreter at
  native speed** (planned 2026-09-30): ten tasks in order, from measuring the
  interp/native gap (7–16× on `fib`, `loopsum`, `streq`) through quickening,
  `tctx_`, frame size and calls to closure compilation, fused integer leaves and
  a `--cnp` tier-up for loops. Schedules V6's P2, P3 and P6 items for the
  interpreter.
- **[plans/FORESIGHT-PLAN.md](plans/FORESIGHT-PLAN.md)** — **walking the tree
  less and computing less** (planned 2026-12-20; its trial passed the
  same day, on a branch). Part R extends
  `--cnp` into a register tier where an unknown construct costs itself and not
  its loop, and which also takes list-method blocks and calls; the trial took
  `nbody` from 12,708 Mi to 2,615, and it still competes with Echo. Part A covers
  answers known in advance: a cheap key for `is cached` and an opt-in `--exe`
  that stores a closed program's output. Counts over 1,918 programs say why the
  rest of that idea is not worth building. Four decisions open.
- **[plans/ECHO-PLAN.md](plans/ECHO-PLAN.md)** — **a hot loop compiled from a
  recording of the interpreter** (planned 2026-12-17, not decided). A prototype
  ran eight loops that no kernel takes in 9 to 266 times fewer instructions than
  the walk. By its method two of the review's seven workloads would gain. Phase 0
  finds out, without touching the engine, whether the others can and whether the
  warm-up can be made short. Five decisions open.
- **[plans/GENERALISE-PLAN.md](plans/GENERALISE-PLAN.md)** — **fix the class,
  not the case** (written 2026-11-27, not started). Six phases against the
  five causes [findings/LOCAL-FIXES-2026-11-27.md](findings/LOCAL-FIXES-2026-11-27.md)
  measured: a sibling gate and a rule for issue fixes, one guard vocabulary
  for the ~90 shortcuts, user code asked before built-in arms, a type that is
  more than its name, properties in place of source-shape tests, and tiers
  that agree or refuse. Four decisions open.
- **[plans/RAKUDO-ISSUES-PLAN.md](plans/RAKUDO-ISSUES-PLAN.md)** — **fixing what
  Rakudo's issue tracker found** (planned 2026-11-12, from
  [findings/RAKUDO-ISSUES-2026-11.md](findings/RAKUDO-ISSUES-2026-11.md)).
  Twelve batches, in this order:
  - crashes and hangs;
  - a phaser used as a value runs late (one fix, 42 cases);
  - objects, dispatch, operators and lists, regexes;
  - valid code we refuse;
  - missing features by usefulness (Telemetry first);
  - strictness;
  - speed;
  - last, Rakudo internals and RakuAST extras.

  Progress is measured by the MATCH count over raku-corpus-snippets.
- **[plans/OBJECT-SLOTS-PLAN.md](plans/OBJECT-SLOTS-PLAN.md)** — **an object's
  attributes in an array its class lays out** (planned 2026-11-05, V6 P3.11
  phase 1): two-attribute objects 512 → ~350 bytes, the 397 uses of the
  attribute table listed by the compiler, five batches, the risks and what
  would stop it.
- **[plans/INFER-PLAN.md](plans/INFER-PLAN.md)**: **inferred native types,
  one set of facts for every engine** (a note for later, 2026-11-06). It
  lists where untyped code wants a native type:
  - the board refuses `my $x = 42`;
  - the `--exe` loop lanes;
  - routine lanes;
  - the interpreter's typed expressions;
  - untyped arrays.

  It also gives the fact layer that would answer all of them, the question
  of width that only the board asks, and the first steps.
- **[plans/CXX20-PLAN.md](plans/CXX20-PLAN.md)**: **moving to C++20, later**
  (a note for later, 2026-11-07; staying on C++17 for now). The tree already
  compiles as C++20, and the users' compilers mostly support it. One language
  mode must cover the build, `--exe` and the JIT. In C++20 mode the
  `--exe`/JIT header parse costs +21%, and what it buys is convenience. It
  also lists the steps for when the move comes.
- **[plans/V5-IDEAS.md](plans/V5-IDEAS.md)** — the candidate list both plans
  were chosen from (collecting, 2026-09-17). What it still holds is
  unscheduled: platforms and hosts, the capability sandbox, modules and the
  supply chain, and developer experience.
- **[plans/IDEAS.md](plans/IDEAS.md)** — new ideas for rakupp, outside any
  version plan (started 2026-11-02): reproducing and debugging a run, seeing
  and getting speed, testing and changing code, the supply chain, text and
  numbers, and where people meet the engine. Each was checked against the
  repository as neither built nor planned elsewhere.
- **[plans/TRANSPILE-PLAN.md](plans/TRANSPILE-PLAN.md)** — `--target=js`, a **second
  Codegen with JavaScript as its output** (design draft 2026-09-03, for
  review): why reach rather than speed justifies it, the probes that fixed the
  Int and Str representations (a JS number until overflow; our own grapheme
  tables, because `Intl.Segmenter` is 150× apart between hosts), the
  whole-program tiering with the WASM engine as the fallback, `use JS` interop,
  the gates, and the `Backend` seam a Rust target would reuse.
- **[plans/ARDUINO-PLAN.md](plans/ARDUINO-PLAN.md)** — `--target=arduino`, **a
  Raku program as firmware** (designed 2026-11-02; A0 landed the same day):
  where it stands — the sketch, `--sim` and the simulated board agreeing byte
  for byte, every gate sketch compiling for a Due — and where it departed from
  the draft; the five ways to program an Arduino in Raku and why the compile
  target won; Raku while building — `BEGIN`, `CHECK` and constants run in the
  interpreter and reach the board as C tables; numbers; `use Arduino`,
  answered by the engine, and the ecosystem stub that tells other
  implementations the program needs Raku++; the gates, phases A0–A5.
- **[plans/MICROBIT-PLAN.md](plans/MICROBIT-PLAN.md)** — `--target=microbit`,
  **a Raku program as micro:bit firmware** (designed 2026-11-09 for #226; M0
  landed 2026-11-15, with parts of M1): where it stands — the C++ and both
  simulated boards agreeing byte for byte, every program building with CODAL,
  real hardware not yet tried — and
  where it departed from the draft; the BBC micro:bit and how schools program
  it, the Arduino emitter given a second board and writing C++ for CODAL,
  `use MicroBit` with MicroPython's names in Raku spelling, pictures computed
  while building, the first strings at run time, `react` / `whenever` over
  CODAL's event bus, the simulated board, phases M0–M3; the browser-only
  chain set aside.
- **[plans/IDE-PLAN.md](plans/IDE-PLAN.md)** — editor support built into the
  engine (2026-10-07): the language server completed (`--lsp`, phases L0–L6),
  then a debugger over the Debug Adapter Protocol (`--dap`, D0–D6) whose
  hooks add nothing to a normal run, with the codegen and timing checks that
  prove it.

- **[plans/SLIM-PLAN.md](plans/SLIM-PLAN.md)** — the **v3.14.0** campaign
  (planned 2026-08-09, starts after v3.0.1): `--exe` output stops carrying
  the parts of Raku the program cannot reach. Where the 9.8 MB actually
  goes, why `-dead_strip` and LTO cannot help, the accessor-and-stub seam
  that makes Unicode tables and the parser optional, the single
  `--slim[=SPEC]` key (levels, `±feature`, directives) with a plan to make
  even that unnecessary, and — the centre of the plan — the six defences
  that make cutting something needed impossible or loud.

- **[plans/FRESHNESS-PLAN.md](plans/FRESHNESS-PLAN.md)** — the **weekly
  freshness sweep** (planned 2026-08-20): a recurring session over what the
  ecosystem published since the last one — the new Weekly Challenge plus the
  REA release delta — with the rolling window, the regression check the
  incremental sweeps cannot make, the four session phases, and the four small
  pieces of tooling it needs first.

- **[plans/NATIVE-MATH-PLAN.md](plans/NATIVE-MATH-PLAN.md)** — native math
  (planned 2026-08-31), and the three things measured to be worth more first.
  Started as "infer numeric types in the AST and stop building `Value`s";
  the profiles taken before any code moved it to fourth and found a
  control-flow defect on the way: every unlabelled `next`/`last` in a
  **mainline** loop throws, at ~80 µs each, because the cooperative flag path
  keys on `curLoopFrame != 0` and the mainline's own frame number is 0.
  Also why a plain integer loop spends 36% in thread-local access and 7% on
  arithmetic, why `my int` currently buys nothing, and why the native-math
  change should be typed *expressions* rather than typed *slots*.

- **[plans/NUMERIC-KERNELS-PLAN.md](plans/NUMERIC-KERNELS-PLAN.md)** — the
  numeric algorithms and shapes still missing (planned 2026-12-29; N0 to
  N4 done, which put `.base`, `expmod`, `is-prime`, big division, `rand` and
  `Complex` ahead of Rakudo, sort Nums by their bits, and took the common shapes
  that missed a loop kernel): what is left is whole-array expressions, and
  whether big integers should become binary.

- **[plans/TYPES-PLAN.md](plans/TYPES-PLAN.md)** — `--types` and
  `RAKUPP_TYPES` (planned 2026-09-29): a contract that a variable keeps the
  type it was declared with or first given, so the engine stores it as a
  native `long long`, `double` or integer pair instead of a `Value`, and
  builds a `Value` only at boundaries such as calls and `say`.
  `--types=check` reports violations without enforcing. Numbers keep their
  Raku meaning, so `0.1 + 0.2` is `0.3` with the option too. Opens with the
  measured inversion that comes first: a `my int` loop gets no `--cnp`
  kernel, so it runs 40× slower than the same loop over `my $`.

The three v3.0.0 pillar plans, smallest first:

- **[plans/CLI-PLAN.md](plans/CLI-PLAN.md)** — a real command-line surface:
  one option parser instead of the position-sensitive `argv[1]` cascade, the
  completed Perl one-liner family (`-i` in-place editing, `-a`/`-F`
  autosplit, `-0777`), flags borrowed from other compilers (`-M`, `-v`,
  `--target`), each with a decision recorded, and `--profile` — a
  routine-level instrumented profiler whose disabled hooks measured at zero
  cost.
- **[plans/PARALLEL-PLAN.md](plans/PARALLEL-PLAN.md)** — the campaign to make
  true multicore parallelism the default: the measured starting point
  (scaling curve, contention, the crash that defines the work), the phases
  (memory model → TSan CI → runtime hardening → container strategy →
  scheduler → flip), and the gates. Executes the Option-2 design chosen in
  PLAN-gil-removal.md. P6, the headline of v7, is built-ins that use the
  spare cores without being asked.
- **[plans/PARALLEL-SCALING-PLAN.md](plans/PARALLEL-SCALING-PLAN.md)** — making
  `start` scale as far as the hardware allows: a per-slot "may be shared" bit
  computed from the source, plus a per-frame escape mask set at run time. A
  variable no other thread can reach skips the lexical stripe, and loops that
  use only such variables stay compiled inside `start`.
- **[plans/LTM-PLAN.md](plans/LTM-PLAN.md)** — true Longest-Token Matching:
  what LTM and the declarative prefix are, the two oracle-verified
  divergences the current probe-and-rank approach has, and the design — a
  side-effect-free NFA per alternative as the ranking oracle for `|` and
  protoregex dispatch, with the probe path kept switchable during rollout.

Earlier plans:

- **[plans/100.md](plans/100.md)** — how v5.0.0 reached 100.00% of Roast, and
  the August ceiling analysis that said it could not.
- **[plans/PLAN-gil-removal.md](plans/PLAN-gil-removal.md)** — the design doc
  behind PARALLEL-PLAN.md: the three options for removing the GIL, why
  Option 2 (harden the runtime, not every user structure) won, and the
  related code.
- **[plans/RAKUAST-PLAN.md](plans/RAKUAST-PLAN.md)** — how RakuAST was added
  **without touching the hot path**: why it had to be a view built on demand
  rather than our internal tree (measured: 2.3× the nodes, ~2.1× the visits in
  the fib inner loop), why `.DEPARSE` + the existing parser replaces a
  RakuAST→AST compiler, and the one case where that text bridge is lossy — plus
  what a node-for-node 1:1 match with Rakudo's own `.AST` costs, and why that
  diff has to run on the tree (Rakudo's `.DEPARSE` and `.raku` both die on
  `RakuAST::Regex::Nested`). **Every phase has landed** (P0, P2c, P3, P1,
  P1-L10N, P4, P5), plus `rakupp --rakuast`, the tree oracle at 72.9% of
  Rakudo's nodes, and `use L10N::XX;` for a program written in the language.
  Part III is the entry point, Part IV the log — including the four things
  measurement said NOT to build.
- **[plans/RELEASE-PLAN.md](plans/RELEASE-PLAN.md)** — releases people can rely
  on: publish only when every archive is there, test the install commands users
  run, and what to decide about candidates and deprecations.
- **[plans/LIBFFI-PLAN.md](plans/LIBFFI-PLAN.md)** — moving NativeCall onto
  `libffi`: where NativeCall was, what libffi bought, and the measurements behind
  each decision (why `dlopen` rather than link or vendor, why one marshaller
  rather than a fast path). Implemented — the file records what landed, and the
  two things deliberately left open: by-value structs (§6) and statically
  linking libffi instead of loading it (§10), which is what would give the
  Windows binaries a full FFI.

## ecosystem/ — the v2.0 campaign

- **[ecosystem/ECOSYSTEM-TOP100.md](ecosystem/ECOSYSTEM-TOP100.md)** — the current
  working set: the top-100 by reverse dependencies over the Raku Ecosystem Archive
  **plus the dependency closure underneath it** (169 dists), each with its sweep
  verdict and its RakuAST flag. Raw data in `top100-battery.tsv` (the pinned
  2026-08-30 sweep) and `top100-battery-2026-09-03.tsv` (the latest refresh:
  67/100 own suite, 60/100 end to end, 103/169 across the battery).
- **[ecosystem/ECOSYSTEM-TOP50.md](ecosystem/ECOSYSTEM-TOP50.md)** — superseded by
  the above; kept for the v2.0.0 record: the ranking, the version pins, and the
  observations that shaped that campaign's working set.
- **[ecosystem/V2-MODULES-PLAN.md](ecosystem/V2-MODULES-PLAN.md)** — the campaign
  plan: why running real zef modules is the layer that makes an implementation
  useful, and the phases to get there.
- **[ecosystem/MODULE-FINDINGS.md](ecosystem/MODULE-FINDINGS.md)** — the triage
  log: every gap found while running battery modules under `rakupp`, batch by
  batch, with what was fixed and what is deliberately left. Kept for us; never
  reported upstream to module authors.
- **[ecosystem/MODULE-WISHLIST.md](ecosystem/MODULE-WISHLIST.md)** — a survey of
  the modules worth *writing* so that Raku is comfortable for ordinary day-to-day
  programming, each annotated with what already exists on raku.land.

## findings/ — what is broken, and where we differ

Living logs. Each one is a corpus we ran both engines over, with the divergences
classified and (mostly) repro'd.

The selection below is the divergence logs and the reviews. The directory also
holds campaign reports, gate post-mortems and performance investigations —
**[findings/README.md](findings/README.md)** indexes all of it, and is the place
to look when what you want is not listed here.

- **[findings/ROAST-GAPS.md](findings/ROAST-GAPS.md)** — classification of
  everything that still blocks a full Roast pass (from a systematic scan of all
  failing files), with a suggested attack order.
- **[findings/TRIAGE.md](findings/TRIAGE.md)** — behavioural quirks found *outside*
  the harness (while writing real programs), each with a minimal repro, the
  correct behaviour, and the workaround used.
- **[findings/BUGS.md](findings/BUGS.md)** — divergences found while writing the
  article series, by cross-checking every snippet under both engines.
- **[findings/BUGS-JS-SHOWCASE.md](findings/BUGS-JS-SHOWCASE.md)** — divergences
  found while building the JavaScript/TypeScript showcase.
- **[findings/SPEC-DIVERGENCES.md](findings/SPEC-DIVERGENCES.md)** — divergences
  found by cross-checking every runnable example on the Raku++ specification site.
- **[findings/COURSE-DIVERGENCES.md](findings/COURSE-DIVERGENCES.md)** —
  divergences over the examples of the Complete Course of the Raku Programming
  Language. Data in [`course-diff/`](findings/course-diff/).
- **[findings/PWC-DIVERGENCES.md](findings/PWC-DIVERGENCES.md)** — divergences over
  six years of Perl Weekly Challenge community solutions, in both `.p6` and
  `.raku` style. Data in [`pwc/`](findings/pwc/).
- **[findings/CORPUS-DIFF.md](findings/CORPUS-DIFF.md)** — the round-by-round
  differential against the raku-corpus of real programs. Data in
  [`corpus-diff/`](findings/corpus-diff/).
- **[findings/ROSETTACODE.md](findings/ROSETTACODE.md)** — Raku++ vs Rakudo on real
  [RosettaCode](https://rosettacode.org/wiki/Category:Raku) programs: the
  `tools/rc-compare.raku` harness, results, and the gaps it surfaces.
- **[findings/LOCAL-FIXES-2026-11-27.md](findings/LOCAL-FIXES-2026-11-27.md)** —
  how often a fix covers the reported case and not its class: 34 of 40 recent
  issue fixes leave a neighbour wrong, 272 of 820 probes of a shadowed
  built-in name diverge, and 22 divergences come from a shortcut's
  hand-written guard.
- **[findings/REVIEW-1.0.md](findings/REVIEW-1.0.md)** — the pre-1.0 independent
  review, and what it turned up.
- **[findings/REVIEW-2.0.md](findings/REVIEW-2.0.md)** — the pre-2.0 review of the
  whole hand-written source: nine parallel fresh-eyes passes, five gated fix
  batches, the gates before and after, and what was deliberately deferred.
- **[findings/REVIEW-3.5.md](findings/REVIEW-3.5.md)** — the pre-3.5 profile-first
  review: where the samples said the time went, and the batches that followed.
- **[findings/REVIEW-3.7.md](findings/REVIEW-3.7.md)** — the post-3.7 cooldown
  review: the perf-gate false red explained by pivot-build forensics, the
  duplication ledger with proven drift, verified silent bugs, and the
  guard-blind cost list — with the three-batch plan.
- **[findings/CONFORMANCE.md](findings/CONFORMANCE.md)** — a dated docs-conformance
  audit log (feature-by-feature against docs.raku.org). Historical, not maintained
  as current reference.
- **[findings/HASHFILL-AND-BIGINT.md](findings/HASHFILL-AND-BIGINT.md)** — the
  two times an outside comparison said we were slower and did not say where
  (`hashfill` against perl, `bigint` against mutsu), what each turned out to be,
  and the one thing they had in common: a large share of both gaps was copying
  rather than computing.

## experiments/ — measured, recorded, sometimes reverted

- **[experiments/PERF-CAMPAIGN.md](experiments/PERF-CAMPAIGN.md)** — interpreter
  performance: where the profile says the time goes, the ranked candidates, and
  what each attempt measured.
- **[experiments/METHOD-DISPATCH-EXPERIMENT.md](experiments/METHOD-DISPATCH-EXPERIMENT.md)**
  — why the interpreter's `if (m == …)` dispatch chain was **not** replaced with a
  hash map or a switch: the measurements, and the direction that would actually pay.
- **[experiments/SITTING-2026-09-02.md](experiments/SITTING-2026-09-02.md)** —
  the sitting that made `ValueList` its own container (one-pass relocating
  growth, a per-capacity free list for the small blocks, `kPromote` 64 → 23),
  written around the four things that went wrong: a 2.4% regression that was
  code layout, a relocatability probe that was wrong for most of the day and
  cost only speed, a free-list block size that cost 56% more memory, and two
  agreeing single runs that agreed on a number 12% off.
- **[experiments/IR-EXPERIMENT.md](experiments/IR-EXPERIMENT.md)** — why the
  tree-walker was **not** replaced with a bytecode/register IR: opcode dispatch
  is worth 0.28 ns per node, the tree-walk fallback costs 11.2 ns per node, and
  the `Env` + `ValueList` a call allocates are ~46% of the whole
  interpreted-vs-compiled gap. Measured before any opcode was written.
  **Re-measured 2026-09-02**: dispatch still under 1% of a node visit, but the
  crossing tax that made a partial lowering impossible is now zero, because it
  was a property of a 376-byte `Value`.
- **[experiments/IR-BOUNDARY.md](experiments/IR-BOUNDARY.md)** — the phase-I0
  measurements IR-EXPERIMENT.md summarises, at full length: how the crossing cost
  was measured, and the per-node/per-call numbers it produced.
- **[experiments/IR-PLAN.md](experiments/IR-PLAN.md)** — the register-IR plan
  I0 was run against, kept because I0 **inverted** it. Filed under experiments,
  not plans: nothing here is intended to be built.
- **[experiments/QUOTE-WORD-SHADOWING.md](experiments/QUOTE-WORD-SHADOWING.md)** —
  a declared `sub s` / `sub q` / `sub ms` versus the quoting syntax. Attempted,
  measured, reverted; the record exists so it does not have to be rediscovered.
- **[experiments/MANDEL.md](experiments/MANDEL.md)** — notes on the Mandelbrot
  example and its performance history.
- **[experiments/SELFPACK-EXPERIMENT.md](experiments/SELFPACK-EXPERIMENT.md)** —
  an untyped `@a` of Nums kept as doubles, JSC's `ArrayWithDouble` on the
  packed body `my num @a` has, with the interpreter's loop kernels and
  `--exe -O`'s lanes reading the words. Prototyped on a branch: the review's
  array kernels go 15–54× faster, compiled `dot` beats Bun's top tier, and the
  suite, the lane fuzz and Rakudo agree on every answer.
- **[experiments/STALE-ELEMENT-POINTER.md](experiments/STALE-ELEMENT-POINTER.md)** —
  the element pointer `lvalue()` hands out, racing a sibling's growth: a lane
  under the array's stripe versus retired buffers, both prototyped, crash rates
  and parallel cost measured, the lane recommended. Nothing landed.

## History

- **[JOURNEY.md](JOURNEY.md)** — a memoir of how Raku++ was built. Historical, not
  maintained as current reference.
