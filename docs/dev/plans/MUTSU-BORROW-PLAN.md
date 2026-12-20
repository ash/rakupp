# What Raku++ can borrow from mutsu

Survey date: 2026-12-01. mutsu is at `3cca122e69`: about 35,700 commits, 253
ADRs and roughly 1.1M lines of Rust. This page is an overview drawn from its
ADRs (`docs/adr/`), design docs, `news/` and commit log, checked against
Raku++ `main` where a claim could be checked cheaply. Treat every number
quoted from mutsu as mutsu's own measurement. Re-measure before designing on
one.

mutsu watches us too. `docs/rakupp-gap-survey.md` in its tree explains why it
trails Raku++ on 18 bench rows. Its bench CI runs Raku++ v5.9.0 on every row
(the `bench-data` branch), so we already have a cross-engine series we never
paid for.

## The headline: the two ecosystem numbers measure different things

| | distributions | denominator | figure |
|---|---|---|---|
| mutsu, 2026-11-25 | 1,339 green | 1,339 that Rakudo passes (of 1,688) | **100%**, per test file |
| Raku++ v5.9.0 sweep | 1,182 pass | 2,584 in the index; Rakudo's ceiling on our machine is ~1,791 ([RAKUDO-BASELINE](../findings/ecosweep/RAKUDO-BASELINE-2026-09-16.md)) | **~66%** of what Rakudo passes |

mutsu's own history matters more than its headline. On 2026-09-12 its first
full sweep read **41.1%** dist parity. Ten weeks later it read 100%. Two
things turned that around: a measurement that charges the engine only for
real gaps, and a work queue fed by that measurement.

Our last sweep (`findings/ecosweep/sweep-2589.tsv`) gave these verdicts:

| verdict | dists |
|---|---:|
| pass | 1,182 |
| self-fail | 1,050 |
| dep-fail | 198 |
| other | 67 |
| dep-build-fail | 34 |
| build-fail | 32 |
| timeout | 20 |
| fetch-fail | 1 |

So **232 distributions never ran their own suite**, because a dependency's
tests failed first. Some of them may already pass.

---

## A. Ecosystem coverage

Ranked by payoff for cost. Items A1 and A2 are tooling only and change what
the 1,182 means, so do them first.

### A1. A per-file parity ledger with Rakudo as the denominator
*mutsu: ADR-0085, `docs/ecosystem-parity.md`*

Every test file runs under both engines with the same `-I` list, working
directory, environment, timeout and sandbox. A file Rakudo fails is
`no_baseline` and leaves the count. Each distribution gets one JSON record
holding both sides' TAP counts, so any figure can be recomputed without
running anything again. The ledger reports three numbers:

- **dist parity**, the published figure: every baseline file of the dist passes;
- **file parity**, the steering figure: it moves smoothly enough to show whether a slice helped;
- **assertion parity**, the finest signal: it moves even when no file flips.

**Raku++ status: partial.** `tools/eco-sweep.raku` gives one verdict per
distribution, and the Rakudo baseline is a separate dist-level TSV from
2026-09-16.

**Payoff:** the 1,050 self-fails turn into a list of specific files that
Rakudo passes, and partial progress becomes visible.

### A2. A flat, offline `-I` dependency closure; dependency suites never run
*mutsu: ecosystem-parity §3*

Dependencies are resolved offline against fez merged with REA and handed to
both engines as `-I` paths. If the closure cannot be resolved, the dist is
`blocked_dep` and runs on neither side. Bundled modules may not fill a gap,
because that would raise the figure without any compatibility improving.

**Raku++ status: no.** `rakupp test` installs dependencies with their tests,
which is how 232 dists end up `dep-fail` or `dep-build-fail`.

**Cost:** low. **Payoff:** each of those failures moves onto the dependency
that actually fails, where it belongs.

### A3. Fairness rules for the harness
*mutsu: ecosystem-parity §2, ADR-0130*

- Both engines run sandboxed, with no network, so a suite that needs the
  network fails on both sides.
- Each engine gets a private precompilation cache per distribution, warmed by
  an untimed load first.
- A failure is retried up to 3 times. A file whose verdict changes between
  runs is marked `flaky` and leaves the count on both sides.
- **A timeout gets one retry at double the budget.** A retry on the same
  budget learns nothing, because a test that runs to the budget ends at the
  same phase again (`DateTime::React` was the case).
- `file-overrides.txt` sets a per-file `timeout=` or `alone`; every line has
  to cite an issue.
- `accepted-divergences.toml` pins a known failure to its exact shape. A file
  that starts failing any other way is graded normally again, so an entry
  cannot hide a new bug.
- `exclude.txt` drops a distribution only with a written reason and a
  decision behind it, never for "looks hard". An example is anything that
  checks `$*VM.name eq 'moar'`.
- The nightly sweep's rollup has a "Regressed since the previous ledger"
  section. Failures are grouped by their first-failure text into root-cause
  clusters. **The work queue is ordered by most dependents first, so nobody
  cherry-picks the cheap ones.**

### A4. Run Rakudo's own `Test.rakumod`, or at least gate ours against it
*mutsu: fairness precondition 4; its native Test was retired on 2026-09-10*

mutsu would not start the parity campaign until both sides counted `ok`
lines from the same Test code. Our Test is native. Rakudo 2026.11's
`Test.rakumod` under Raku++ dies at once on `nqp::getstdout`.

Two ways to borrow this:
- **Full:** run upstream Test. The nqp ops it needs are ones other dists use
  too.
- **Narrow:** keep the native Test, but gate it against upstream Test's
  behaviour: `is-deeply`, `throws-like`, `subtest`, `todo`/`skip`, and the
  diagnostics format.

### A5. Close nqp ops as a set, not one at a time
*mutsu: `docs/nqp-op-coverage.md`, `scripts/nqp-op-coverage.py`; 570 of 575 ops*

The op list comes from NQP's `docs/ops.markdown` plus Rakudo's `Ops.nqp`. A
script probes every op at arities 0–5. An op with no meaning on mutsu gets a
written "Not applicable" reason, never a stub.

mutsu reversed its own earlier rule of adding ops on demand. A distribution
needs its whole op set before it works, so adding one op per failing dist
moved nothing.

**Raku++ status: partial** (`src/BuiltinsNqp.cpp`). A sample of 35 common
ops ran only about 17. Missing ones include `ctx`, `curcode`, `how`,
`iterator`, `radix`, `reprname`, `getcodename`, `setcodename`, `gethllsym`,
`usecapture`, `atomicload_i`, `cpucores`, `getenvhash`, `objectid`,
`bootarray` and `setwho`. Four sweep failures name `nqp::gethllsym`.

### A6. `use` loads modules while the program is parsing
*mutsu: ADR-17558, which replaced 0087, 0124 and 17557*

mutsu first tried to predict what a module exports, with static scans and
then parse-time probes, and gave up on both. Now a `use` loads its module
when the parser reaches it, as Rakudo does.

**Raku++ status: partial.** `sub EXPORT` returning a list works. A computed
export like `OUR::{'&postfix:<USD>'} := …` in a loop gives
`Undeclared name 'USD'`.

### A7. Expose `BUILDPLAN` on the class's HOW
*mutsu: ADR-14162*

`@!BUILDPLAN` uses Rakudo's task encoding, and `create_BUILDPLAN` can be
overridden. Construction stays native until a module replaces a plan. This is
what lets AttrX::Mooish run unmodified, and vrurg's dists depend on it.

**Raku++ status: no.** `.^BUILDPLAN` throws `X::Method::NotFound`.

### A8. Built-in introspection from a generated Rakudo snapshot
*mutsu: ADR-14032, `scripts/gen-rakudo-method-tables.raku`*

`.^methods`, `.^can` and `.^lookup` on built-in types answer from a table
dumped from real Rakudo, filtered to the methods that are actually
implemented.

**Raku++ status: partial.** `Block.^methods.elems` gives 0, and
MODULE-HUNTING records a wrong `.can` on a built-in.

**Cost:** low, because the table is generated data.

### A9. Real `CompUnit::Repository` behaviour, with zef as the acceptance test
*mutsu: runs vendored zef 1.1.4 unmodified as `mzef`; vendors Rakudo's `CompUnit/Repository/Staging.rakumod`*

Keep our installer. The borrow is to add "upstream zef installs and tests
under rakupp" as a compatibility target.

Today `repository-for-spec("file#/tmp")` answers `Installation`, and so does
every entry of `$*REPO.repo-chain`.

### A10. Upstream NativeCall via its backend-neutral path
*mutsu: ADR-11203, ADR-11209*

Upstream NativeCall checks `$*RAKU.compiler.?supports-op('dispatch_v')`. When
that is false it skips the MoarVM dispatcher and builds a closure around
`nqp::nativecall`. That left mutsu only about 14 ops short of running
NativeCall verbatim.

**Payoff:** exact trait, CStruct, CArray and `refresh` semantics for the
9–18% of dists that use NativeCall.

**Cost:** high. It needs native-backed REPR storage, and `--exe` must keep
working. Do it after A5.

### A11. A narrower batteries rule
*mutsu: ADR-0096*

mutsu bans native substitutes outright: a fast path is allowed only if no
program can tell it from the upstream module. It retired its own JSON
interception on that ground.

We have chosen native modules deliberately (JSON::Native, Data::Native, the
`--exe` story), so don't copy the ban. The part worth borrowing is the gate:
**run each upstream module's own test suite against our native replacement**
(JSON::Fast's `t/`, Test's behaviour) so the two cannot drift apart unseen.

---

## B. Performance

The lesson mutsu learned while chasing us: it ran the same number of
instructions as Raku++, or fewer, and still lost. The difference was I-cache
misses, mispredicts, malloc and page faults. So the build-level items come
first.

### B1. Profile-guided release builds
*mutsu: ADR-19644, ADR-19700*

- `scripts/pgo-build.sh` builds an instrumented binary, trains it on 1/8 of
  `t/` and links again with the profile.
- **The training set is chosen by a stable SHA-256 of each path.** Picking
  every 8th file by position reshuffled the set whenever a test was added, and
  moved unrelated rows by 3–12%.
- The benchmarks are never in the training set.
- Measured gains: method-call −39%, yaml-parse −33%, multi-dispatch −32%,
  ctor −21%, regex-capture −13%. L1i misses fell 31%. Two rows got worse:
  hash +13% and num-arith +3%.
- Their first attempt, trained on a narrow corpus, gained 0% on held-out work.
  **Breadth of the training corpus is the whole trick.**

**Raku++ status: none.** `CMakeLists.txt` has no `-fprofile-*` and no LTO.

A tree-walker with large dispatch ladders is exactly the fetch-bound shape
PGO fixes, so this is likely the single largest cheap win.

### B2. A whole-process allocator
*mutsu: ADR-19198*

- **jemalloc** as the global allocator: −5% to −13% wall on allocation-heavy
  rows, for only −1% to −5% instructions. The gain is locality.
- **mimalloc was rejected:** +43% startup and +12 MB RSS.
- **Don't trust an `LD_PRELOAD` A/B.** A preload also replaces the loader's and
  libc's own allocations, which made startup-bound rows 7–11% slower.

**Raku++ status: partial.** We have payload slabs, but Linux releases use
glibc malloc.

**How to test:** route `operator new`/`delete` to jemalloc on Linux first, and
judge on wall time and RSS together.

### B3. Lazy `comb`, `lines` and `words`
*mutsu: ADR-0119*

These are cursor iterators in mutsu, so `.head(n)` costs only the prefix it
reads.

**Raku++ (measured here):** `("x" x 2_000_000).comb.head(3)` takes 0.11 s,
where `.chars` on the same string takes under 10 ms.

Shapes like `$fh.lines.head` and `.words.first` are common. This pairs with
SPEED-BACKLOG #7.

### B4. A deterministic per-commit bench series
*mutsu: `docs/benchmarks.md`, `scripts/bench-det.sh`*

- Callgrind instruction counts and allocation counts per row, per commit.
- An `@net` series: the empty program, measured in the same job, is
  subtracted.
- Each row records the host CPU it ran on. A bimodal runner pool once
  produced fake 30% regressions.
- Cachegrind I1-miss counts tell a layout shift from a real cost change. That
  is the same question as our `-falign-functions=64` practice.

**Raku++ status:** `perf-guard` measures local wall clock only. There is no
bench workflow and no instruction-count series, and our A/B order-bias note
shows the cost of that.

### B5. Kernel-level wins worth comparing against
- **Append-only Str slots in loop kernels** (ADR-19681): the buffer is taken
  out of its slot for the whole run and put back on every exit or bail.
  `$s ~= 'x'` costs ~71 instructions per iteration in mutsu, against our ~148.
- **A literal-regex smartmatch lane** (#19683): a regex with no captures and
  no user code matches as a constant and leaves `$/` alone. Work outside the
  matcher halved. A `"…" ~~ /ab/` costs us ~7.8k instructions per iteration.
- **Built-in methods in kernels:** `$s.contains("ab")` is refused by our
  kernel ("method .contains of this kind") and costs ~5.4k instructions per
  iteration.
- **The dispatch cache shape** (ADR-0066): a per-callsite inline cache
  reached through a side table gained nothing (+0.07%), because the cost is
  the chain of dependent loads. What shipped is a 128-entry direct-mapped
  array inside the interpreter, checked by a never-reused table id.
  SPEED-BACKLOG #6 already noted "hashing the method chain alone measured
  slower", which this explains. The same work found that mutsu's name-keyed
  caches ignored the caller's package: `PkgA::probe()` answered with PkgB's
  `which()`. **That is a ready sibling probe for our caches.**
- **One allocation per object** (ADR-19510): 4 allocations per object down to
  1, with mallocs −25% but instructions only −2%. The gain is locality, so it
  compounds with B2. Re-count our allocations per object with
  `tools/malloc-census.c`.
- **Refcount traffic** (ADR-19599): removing atomic increments showed up in
  wall time but not in instruction counts. Our `Value` refcount is atomic
  (`src/Value.h`), so judge any change there on interleaved wall time.

### B6. What mutsu tried and rejected
- **mimalloc,** and allocator A/Bs done through `LD_PRELOAD`.
- **Lowering typed IR to native code one op at a time** (ADR-0116): ~20%
  *slower* than the switch loop, with a ceiling of 1.27x, because dispatch was
  only ~21% of the cost. Relevant to `--cnp`.
- **Fat LTO:** −2% instructions for a 35-minute link. That was Rust; ThinLTO
  on our C++ is untested.
- **A speculative tier with deoptimization** (ADR-19315): estimated at
  10–20k lines and deferred, because bail-and-rerun (which mutsu took from our
  `IntKernel`) was enough.
- **NaN-boxing** doesn't close the gap. mutsu has 8-byte values and still
  loses on I-cache, so the size of `Value` is not our main lever.

---

## C. Tooling, CLI and process ideas we hadn't covered

Our CLI surface is already broad: LSP, MCP, Jupyter, profiler, `--watch`,
`--fmt`, `--lint`, the JS target, and [CLI-BORROW-PLAN](CLI-BORROW-PLAN.md).
So the gaps are in evidence gathering and process, not flags.

1. **A crash report on fatal signals** (`src/crash_report/`). On SIGSEGV and
   the other fatal signals it writes the backtrace, registers, the stack words
   at `sp` and the matching map lines, to stderr or to a 0600 file in
   `$MUTSU_CRASH_DIR`, then lets the signal through. CI prints those files.
   We have no handler, so a rare SEGV on musl, i386 or riscv64, or the worker
   teardown flake, leaves only `Wstat: 11`. **Small cost.**
2. **Doc-diff over the whole official raku/doc corpus, with error parity**
   (`docs/qa-doc-diff-harness.md`). It runs about 7,800 blocks, with Rakudo as
   the oracle, in three modes:
   - stdout parity;
   - error parity: message and exception type, backtraces stripped;
   - silent parity.
   The last two brought in half the corpus that had never been compared.
   Findings are ranked `accepts-what-Rakudo-rejects` > `hangs` >
   `error-mismatch`. Our `tools/doc-examples-diff.raku` reads only our own
   docs and compares stdout only. The `X::*.rakudoc` pages are pure
   error-parity material. **Small cost: extend the existing tool.**
3. **A job runner for long gates** (ADR-0126, `scripts/dev`). Commands are
   `run`, `gate`, `wait`, `status`, `report`, `log` and `stop`.
   - Each job is a directory holding `meta.json`, a log, the exit code and
     `report.json`.
   - State comes from recorded pids, never `pgrep -f`.
   - `wait` exits 0 for passed, 1 for failed, 70 for died silently and 75 for
     still running.
   - Results are cached by tree, so a no-op rebase doesn't re-run a 20-minute
     gate.
   - Known environment-only failures are subtracted automatically.

   This answers several of our own recurring pains: pgrep loops matching
   themselves, header edits during `t/run.raku`, Roast moving mid-session.
4. **Flake tooling.** Three pieces:
   - `ci-flake-survey.sh N` tallies failures per test from CI history;
   - `flake-repro.sh -n RUNS -l LOAD` re-runs a test beside CPU burners;
   - `flaky-tests.txt` is a quarantine list that needs evidence and expires.

   mutsu measured 42% of its red CI runs as noise.
5. **Pattern ratchets** (~25 `make checks` targets). Each bans one pattern,
   such as run-time `"Pkg::" ~ name` string surgery or hand-built metadata
   keys, against a baseline count that may only go down. This is
   [FIXING.md](../FIXING.md)'s "fix the class" made permanent. Our line budget
   is the only ratchet we have.
6. **A `Cost:` line on every builtin, plus scripts that measure growth**
   (`docs/complexity-annotations.md`). A line like
   `// Cost: O(n), n = …; Rakudo: O(1)` sits next to scripts that time Str and
   List builtins at growing n. They catch accidental quadratics that kernel
   benchmarks never exercise. B3 is one.
7. **Dead code found by corpus-wide coverage**
   (`docs/dead-code-coverage.md`). An instrumented build runs `t/`, Roast and
   a parse-only pass over everything. In mutsu it found about 6k parser lines
   that never ran. That frees room in tight pinned files such as
   `MethodCallPart2.cpp` and `Codegen.cpp`, and finds interpreter paths that
   codegen has replaced.
8. **Profiler twins in the environment, and exact counts** (ADR-0106). Every
   `--profile*` flag has a `MUTSU_PROFILE*` twin, so you can profile under
   `prove`, `zef test` or an embedder. Call counts are exact. Times are
   sampled and labelled as sampled. An opt-in mode attributes allocations to
   Raku lines.
9. **A scheduled JIT stress pass** (ADR-10738). The whole suite runs nightly
   with `JIT_THRESHOLD=2`. We have `RAKUPP_JIT_THRESHOLD`, but nothing sweeps
   with it, and t/jit has only five tier-up cases. **Tiny cost.**
10. **One divergences ledger** (`docs/rakudo-divergences.md`): every
    deliberate difference from Rakudo, with a repro and the decision behind
    it, plus a table of Roast files where mutsu beats Rakudo. Ours are spread
    across the guide, the FAQ and the book.
11. **Pinned runner labels and a pinned Rakudo oracle**
    (`check-runner-pins.sh`, `.rakudo-version`). 17 lines in our workflows
    use `ubuntu-latest` or `macos-latest`, so a release can change toolchain
    silently. The oracle path lives in memory notes and prose.
12. **A `<raku-code>` web component on a versioned CDN**
    (`docs/browser-embedding.md`). `<mutsu-code autorun readonly>` wraps a
    `<script type="text/raku">` and is pinned to an npm version on jsDelivr,
    so any blog, Advent post or raku.org page can embed runnable Raku in two
    lines. raku.online's embed is site-internal.
13. **One news file per change** (`news/YYYY-MM/<slug>.md`). Entries never
    conflict between parallel sessions, and a change takes one commit instead
    of the code commit plus a `CHANGELOG-NEXT.md` follow-up. The files are
    concatenated at release.

---

## Suggested order

1. **A2, then A1 and A3.** These are tooling only, and they turn "1,182 of
   2,584" into "N% of what Rakudo passes, file by file", with a queue ordered
   by dependents.
2. **B1 (PGO) and B2 (jemalloc on Linux).** These are build-only, and on
   mutsu's evidence likely double-digit on several rows.
3. **C1 (crash reports), C9 (JIT stress), C11 (pins).** Each is under a day
   and catches faults that are otherwise invisible.
4. **A5 (nqp ops as a set), then A4 (Test parity).**
5. **B3 and B5.** These are local and measurable.
6. **A6–A10.** These are structural, and each needs its own plan.
