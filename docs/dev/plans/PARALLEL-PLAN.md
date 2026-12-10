# Plan: real multicore parallelism, on by default

**Status: P0–P5 done. Parallel is the default since 2026-08-08 (7d21e141)
and shipped in v3.0.0 on 2026-08-09. Three items are open (below).** `start`
and worker threads run on all cores, and `RAKUPP_GIL=1` selects the
cooperative GIL. The memory model is written
([guide/ASYNC.md](../../guide/ASYNC.md), "The memory model"). `t/stress/`
runs a 30-program × 2-mode matrix (9 programs at P1) with a known-bad ratchet
(a new failure fails the suite; a known-bad that starts passing fails it too,
so the list only shrinks), and `%known-bad` is empty. The `linux-tsan` CI job
arms it with ThreadSanitizer. The suite's first run, on 2026-08-07, found the
three P4 primitive gaps the plan had predicted: `atomicint` lost updates,
`Channel` with N producers hung, and `Supplier.emit` dropped cross-thread
emissions. All three were fixed by 2026-08-08. Bonus datum: Rakudo itself
dies on the unguarded-hash race (`t/stress/ub-hash-write.raku` under real
`rakudo` produced no output), so the no-crash contract aims higher than the
reference's observed behavior.

P3 chose striped locks (`ParStripe`) on 2026-08-08 and has had three
torn-copy deliveries since: scalars (2026-08-08), all four container kinds
(2026-09-21) and compound assignment (2026-10-26). The `start` thread pool is
deferred, since it measured 1.41× CPU inflation; promise continuations run on
a pool since 2026-10-30 (a11aa7ab). P5 flipped after three consecutive Roast
runs at 197,186–197,190 assertions with 5 timeouts, against the GIL's 11. The
battery (47/59) and doc-example (945) gates were judged rather than met, and
the v3.0.0 CHANGELOG gives the reasons. Scaling continues in
[PARALLEL-SCALING-PLAN.md](PARALLEL-SCALING-PLAN.md), and
[RACE-DETECTOR-PLAN.md](RACE-DETECTOR-PLAN.md) adds `--detect-races`.

**P6 is new (2026-12-10) and not started:** built-ins that use the spare cores
without being asked. It is the headline of v7 ([VERSIONS.md](VERSIONS.md)).

Open:
- TSan is not clean in parallel mode: `promise-chain` is skipped,
  `atomic-counter` and `cas-containers` are tolerated, and so are 12
  `private-*` programs ([TODO.md](TODO.md) §1).
- `ub-indexed-grow/parallel` crashes about 1 run in 50: an element pointer
  outlives the stripe while a sibling's growth moves the buffer
  (`%known-flaky` in `t/stress/run.raku`, 2026-10-24).
- `S17-promise/nonblocking-await.t`, ledgered at the flip, still crashes about
  1 run in 10, because `classes_` is written without a lock (TODO.md §2).
  rakudo#5868 is the same race on nearly every run. A `.race` over
  `Foo.new but role :: { … }` declares a role and a mixin class per call,
  and writes `classes_` and `lastDecl_` while other workers read them
  ([RAKUDO-ISSUES-PLAN.md](RAKUDO-ISSUES-PLAN.md) R1, decision 4). Its
  snippet is the reproducer for the lock.

One of the three **v3.0.0** pillars
([VERSIONS.md](VERSIONS.md); the others are [CLI-PLAN.md](CLI-PLAN.md) and
[LTM-PLAN.md](LTM-PLAN.md)). The *design*
decision was already made in [PLAN-gil-removal.md](PLAN-gil-removal.md) —
Option 2, "ownership discipline: harden the runtime, not every user
structure" — and this document is the campaign plan that executed it: the
phases, the measurements it started from, and the gates that decided when the
default flipped.

Measurements: 2026-08-07, `build-arm64/rakupp` at v2.0.0, macOS arm64,
8 cores.

## The concepts, briefly

**The GIL.** Raku++ workers are real OS threads, but by default a single
mutex — the *global interpreter lock*, CPython-style — is held while any
thread runs interpreter code, so only one runs at a time. Blocking
operations (I/O, `sleep`, `await`, subprocess waits) release it, which is
why I/O-bound concurrency already overlaps well. What the GIL buys is
simplicity: no interpreter data structure ever sees two writers. What it
costs is the obvious thing: CPU-bound `start` blocks cannot use a second
core.

**The memory model.** A language's memory model is the contract about what
concurrent programs mean: which outcomes a program that shares data across
threads may observe, and what is undefined. Raku's own position (and
Rakudo's) is that *unsynchronized* mutation of shared plain data is the
user's bug — the language gives you `Lock`, `Channel`, `Supply`, `atomicint`
to do it right. Our bar, set in the design doc, is therefore **not** "make
racy user programs correct" — it is: a race in *user* data must never
corrupt the *interpreter*. Today it does (see below), and that is the core
of this campaign.

**ThreadSanitizer (TSan).** A compiler mode (`-fsanitize=thread`) that
instruments every memory access and reports real data races at runtime.
Races are otherwise invisible — a racy build can pass every test for months.
The parallel configuration is only trustworthy with a TSan job in CI.

## Where we are — measured

The opt-in mode (`RAKUPP_PARALLEL=1`) already works for well-behaved
programs, and its wins and limits are both visible in five minutes of
measurement:

- **It parallelizes.** Four CPU-bound `start` workers: 0.414 s wall under
  the GIL → 0.221 s wall parallel, 374% CPU. Correct sum both ways.
- **The primitives hold.** `Lock.protect` around a shared `@out.push` from
  4 threads × 2000 iterations: 8000 elements, three runs out of three.
  `atomicint`/`⚛` operations exist and work.
- **Contention is real.** Same worker body, scaling the worker count:

  | workers | wall | user CPU | user CPU per worker |
  |---:|---:|---:|---:|
  | 1 | 0.10 s | 0.09 s | 0.09 s |
  | 2 | 0.11 s | 0.21 s | 0.11 s |
  | 4 | 0.21 s | 0.79 s | 0.20 s |
  | 8 | 0.46 s | 2.71 s | 0.34 s |

  Identical per-worker work costs 0.09 s alone and 0.34 s of CPU when eight
  run together — a ~4× inflation. That is cache-line/lock ping-pong
  (`shared_ptr` refcounts, the allocator, shared side tables), and it caps
  the useful speedup today. Finding and killing the top contenders is a
  phase of this plan, not a footnote.
- **The bar is currently failed.** The same push loop *without* the Lock —
  a user bug, UB by the memory model — dies with SIGABRT (exit 134): a
  `std::vector` raced into corruption inside the runtime. Under the
  contract, that program's *output* may be garbage but the runtime must not
  crash. This is the hardest and most important line item.

What already exists from earlier work (see the design doc's "Related code"):
GIL parking at blocking points, interpreter safe points, thread-local
execution registers (`ExecContext`), symbol-table freezing
(`symbolsFrozen_`), worker threads with big stacks.

## The phases

### P0 — write the memory model down (user-facing)

A short section in [guide/ASYNC.md](../../guide/ASYNC.md) (or a new
`guide/CONCURRENCY-MODEL.md` if it outgrows a section): what is guaranteed
(primitives synchronize; independent data parallelizes; the runtime never
crashes on your race), what is UB (unsynchronized shared mutation — your
values, not your process), and how that compares to Rakudo. This is written
*first* because every later decision cites it.

### P1 — stress suite + TSan CI

- `t/stress/` — producer/consumer over `Channel`, contended `Lock`,
  parallel `map`, shared-hash hammering, `Supply` fan-in/fan-out, promise
  chains, each parameterized by thread count and run in both modes.
- A CI job building with `-fsanitize=thread` and running the stress suite
  in parallel mode. It will be red at first; the point is to make the
  backlog visible and monotonically shrinkable.

### P2 — runtime hardening (the "never corrupt the interpreter" work)

**Progress (2026-08-07):** batch 1 thread-localed the per-thread execution
state TSan ranked highest — the five one-shot call registers
(`topicWriteback_`, `builtinTopicWB_`, `noAutothread_`, `loopPhaserCtl_`,
`pendingRwSlots_`), plus `hoistingSubs_` and `curLine_`. parallel-map's
TSan report count: **35 → 6**. Batch 2 (same day) took it to **ZERO**: the
survivors were decided-once caches on SHARED AST nodes (`hoistNeed`, the
four `hasStateCache` loop flags, the node-specialization `simpleOp`/
`fastShape`/`litVal`/`litIdx`), now relaxed atomics via a `DecidedOnce<T>`
wrapper in Ast.h; the regex byteset flag became a real acquire/release
pair (it gates a 32-byte table); `suppressLoopFirst_` joined the
thread_local family. perf-guard passed with three new best-evers (fib
−8.2%, asg −10.6%, hash −9.0%) — relaxed atomics are plain loads/stores
here. Known remaining in this class, deliberately deferred: the Rat
literal's `cacheN`/`cacheD` (`mutable shared_ptr` — needs atomic
shared_ptr ops, a different mechanism), and whatever TSan finds when the
OTHER stress programs run under it (parallel is currently skipped under
TSan; un-skipping program by program as they come clean is the next
ratchet turn).

Audit and fix, in order of blast radius, everything the TSan job and the
design doc's list point at:

- global side tables appended without locks (`keptPrograms_`, interners,
  regex memo tables if any escape per-match state);
- post-freeze symbol-table mutation (runtime `EVAL`, dynamic class/regex
  creation): route through a lock + re-freeze, or a clean "not in parallel
  regions" error — decided case by case, recorded in the doc;
- confirm every remaining execution register / capture register is
  thread-local (most moved in the earlier steps).

**P3 first delivery (2026-08-08): the no-crash contract holds for the
pinned shapes.** TSan enumerated the two contract programs' entire race
surface down to two choke points — the array-mutator block (vector growth)
and the hash find-or-insert in `lvalue()` (tree balance) — now striped in
parallel mode via `ParStripe` (constructs to nothing under the GIL;
perf-guard unchanged). 40/40 hammer runs where SIGABRT was the norm; the
stress matrix reads 18/18 with both ratchet lists EMPTY. Documented
residuals for the next stress programs: iteration during mutation,
object-attribute races, same-slot torn copies of pointer-carrying values —
each wants its own contract program before its fix.

**P3 torn-copy contract, second delivery (2026-09-21): it now covers all four
container kinds.** The rule is that a Value copied OUT of a shared slot is
copied under that slot's stripe, paired with the striped store — and it had
been wired for a plain lexical only. An array element, a hash element and an
object ATTRIBUTE were stored under the stripe (`evalAssignInner` keys on the
slot pointer, so it always was) and read without it, which is the same torn
copy the lexical fix closed: a reader takes half an overwritten pointer and
addrefs a control block that is already gone. `cas` on those three kinds is
exactly that shape — `S17-lowlevel/cas.t` built a CYCLIC linked list about one
run in three and segfaulted in others — and the read sites in `evalIndex`
(fast and general), the hash lookup and the attribute arm of `evalVar` now
take `ParStripe`. New contract program: `t/stress/cas-containers.raku`, which
segfaults on every run of the previous binary and is clean in all four
mode/sanitizer combinations after. Cost: +0.5% instructions retired on a
microbenchmark that does nothing but read elements and attributes.

**P3 torn-copy contract, third delivery (2026-10-25): compound assignment.**
`=` kept the rule and OP= did not:

- `$s ~= "a"` appended into the string's buffer in place, with no stripe.
  Two workers appending to one variable reallocated the same buffer, which
  is a double free in malloc, on every run at 3,000 appends each. A reader
  copying the variable meanwhile copied a buffer freed under it.
- The other arms computed `applyArith(op, *lv, r)` from a reference to the
  slot and stored the result back unstriped. A Rat, a big Int, the List of
  `,=` or the text of `~= $obj` was read from a slot another worker had just
  replaced.

A probe of 48 OP= shapes, each run by two workers on one container, crashed
on 33. The fix covers every OP= arm in `evalAssign` and `evalAssignInner`:

- Each arm computes from `slotView`: the slot itself while no other thread
  can reach it, else a copy taken under its stripe.
- It stores with `slotStore`, under the stripe.
- An append in place happens under the stripe too (`catAssignInPlace`).
- No lock is held while the operator runs, because the operator may run
  user code.
- The typed-container wrapper (`compoundCheckSlot`) copies and restores
  under the stripe.
- The generated accessor's reads take it as well: the `plainAccessorSlot`
  fast path that `$o.a` takes, and methodCallPart2's accessor arm. The
  accessor read was the last crash in the probe, against `$o.a ~= "x"`.

New contract program: `t/stress/ub-opassign.raku`. It crashes on every
parallel run of the previous binary and passes after.

Cost, single-threaded: an interleaved A/B against the same tree without the
fix, 21 pairs per benchmark, with a base-against-base null control,
`RAKUPP_NO_KERNELS=1`, at load 5–6. No benchmark was slower:

| benchmark | change | pairs slower | null |
|---|---|---|---|
| hash element `+=` | −2.0% | 4 of 21 | −0.1% |
| Num and Rat `+=` | −0.5% | 4 of 21 | −0.1% |
| accessor read and `+=` | −0.0% | 10 of 21 | +0.1% |
| element and pad `~=` | −3.0% | 0 of 21 | −0.1% |
| typed `+=` and `~=` | −0.9% | 0 of 21 | −0.2% |
| vars | +0.1% | 11 of 21 | +0.0% |
| strcat | −1.3% | 4 of 21 | −0.4% |

### P3 — container strategy (the crash-elimination decision)

The design choice this plan must make concrete: how shared `Array`/`Hash`/
object-attribute mutation stops being able to corrupt the runtime.
Candidates, to be prototyped and *measured* before committing:

1. **Striped locks, parallel mode only** — a fixed pool of N mutexes hashed
   by container address, taken around structural mutation and iteration.
   Zero per-Value memory cost, zero single-thread cost (guarded by
   `parallelMode_`), bounded contention. The current favorite.
2. Per-container mutex — cleaner isolation, but fattens every container for
   a rare case.
3. Documented-UB-but-no-crash via defensive copies on iteration — cheapest,
   but it does not actually close the `push`/`push` structural race.

Whichever wins must leave the single-threaded hot path untouched —
`perf-guard --check` is a hard gate here, per the standing release rule.

**P4 primitives: DONE 2026-08-07/08, same days they were found.** All three
first-run entries fixed and forced off the ratchet by their own passing
runs: `atomicint` (the lexer DROPPED ⚛ — real operators now, lowered to
atomic-* calls, RMW under a striped recursive-lock pool shared with `cas`;
plus the typed-assign contract and `full-barrier`), `Channel` (every op
under the channel's stripe; blocking `.receive` waits outside it and now
also waits in parallel mode), and `Supplier` (emit/done/quit and tap
registration under the supplier's stripe — the serialized-emissions
contract). The deterministic known-bad list stands EMPTY; only the two
flaky P3 contract cases remain, waiting on the container strategy.

### P4 — scheduler and contention

- Replace unbounded thread-per-`start` (`workers_.push_back(BigStackThread(…))`
  today) with a real pool: cap ≈ core count, reuse threads, keep the
  big-stack property. This is also what fixes the 8-worker inflation being
  *worse* than 4× — today 8 CPU-bound workers oversubscribe and ping-pong.
- Profile and fix the top contention sources found in P1's stress runs
  (likely: allocator pressure and `shared_ptr` refcount traffic on hot
  shared values; possible responses include interning more aggressively and
  copy-on-spawn for values captured by `start` blocks).
- Verify `Channel`/`Supply`/`Promise` internals under parallel mode are
  lock-correct rather than GIL-reliant (some serialize via the GIL today).

**Pillar status after day 2 (2026-08-08)** — everything short of the flip:

- **Contract programs**: four more staged (`ub-iterate-during-push`,
  `ub-object-attrs`, `ub-torn-values`, `ub-env-sharing` — the last covers
  this plan's named Env risk). Torn-values crashed 5/5 → fixed by striping
  the scalar copy WINDOW (VarExpr fast-path copy-out + evalAssignInner
  stores, keyed on the slot); 20/20 after. The native matrix reads
  **26/26, all strict, no tolerances**.
- **Free-when-alone**: `ParStripe` engages only while `liveWorkers_ > 0` —
  the first cut taxed single-threaded programs under `RAKUPP_PARALLEL=1`
  and pushed big compute files (set_addition, relational) past the roast
  timeout with zero threads in them; both back at exact GIL scores now.
- **Scaling gate: met and published** — `tools/bench/parmap.raku`, table
  in [BENCHMARKS.md](../../status/BENCHMARKS.md): 2.96× at 4 workers,
  3.62× at 8, CPU inflation 1.41×, single-thread parity with GIL
  (987 vs 996 ms). **The P4 thread pool is deferred on these numbers** —
  at 1.4× inflation it is an optimization, not a gate.
- **TSan ratchet**: blanket parallel-skip replaced by a per-program list —
  six correctness programs run STRICT under TSan in parallel mode at zero
  reports; the list holds `promise-chain` (3 reports in eval, the last of
  the P2 class) and the deliberate-race `ub-*` family.
- **Parallel-mode Roast distance**: run 1 585 full/37 timeouts; run 2
  (after free-when-alone) **590 full / 33 timeouts** vs GIL's 593/19.
  Real count-drops: only the documented flappers.

**THE FLIP BLOCKER, named and reproducible**: ~14 thread-spawning files
(S17 thread/procasync/promise/supply, S16-io/watch) time out under
parallel mode *in isolation* — and `S17-lowlevel/thread.t` does not finish
in FIVE MINUTES: a livelock, not a tax. Minimal `Thread.start`+`join`
works, so a specific construct inside those files livelocks under real
parallelism (suspects: cooperative-GIL assumptions in waits — code shaped
like "loop until the worker ran" that yields under the GIL but spins in
parallel mode). Bisecting thread.t is the next session's first move; the
default does NOT flip until this class is gone and three consecutive
parallel Roast runs hold parity.

**RESOLVED 2026-08-08 — it was cas, not the waits.** `sample` on the
hung pid showed one worker queued on the cas stripe and two more blocked
on `ParStripe` *inside* the cas code-form's user call: `cas`'s code form
ran the block WHILE HOLDING its pool stripe (the one deliberate
exception to the family's "no user code under the stripe" rule), so
three threads doing `cas %seen{$_}, {.succ}` each held one element's
stripe while the closure's `$_` read took another — a 64-slot collision
makes that ABBA. The code form is now a true compare-and-swap retry
loop: read under the stripe, run the block unlocked, commit only if the
value is unchanged, else retry — Rakudo's documented contract (the
block may run more than once). thread.t: 4 concurrent + 6 sequential
parallel runs all 29/29 (was: zero output, ever); the whole cas roast
family holds its baselines. AUDIT of the same class: `Supplier.emit`
still runs tap blocks under the supplier's pool stripe — same deadlock
shape, needs a per-supplier mutex (serialization stays, cross-object
collisions go); Channel ops only move queue entries under theirs, fine.
NEXT for the flip: re-run the ~14-file timeout list in isolation (the
cas fix may clear several), then the three consecutive parallel Roast
runs.

**The last crash (2026-08-08 night): supplyCloseStack_.** After the
worker registry landed, syntax.t still segfaulted — the symbolized
catch named `supplyCloseStack_.back()` on an empty vector: a PLAIN
MEMBER stack shared by every thread, corrupted by two concurrent
reacts. The fix was priced three ways: plain member = the crash;
`static thread_local` = 6-7% of loopsum (adding a non-trivially-
destructed thread_local reshuffles macOS TLV layout under the
interpreter's hot per-statement thread-locals — the P2 curLine_
mechanism, same magnitude, confirmed by four builds and an interleaved
A/B); ON THE CONTEXT (`ReactCtx.closers` under its mutex,
`SupplyTapCtx.closers`) = correct and +1.4%. Landed as 706c7c3;
syntax.t under parallel is 10/10 crash-free at 64 ok vs the GIL's 63.
Perf lesson recorded: fresh-configure builds differ a few percent from
incremental ones (linker layout) — A/B claims need interleaved runs of
fresh-vs-fresh binaries.

**The wall, torn down piece by piece (same day):** after the cas fix,
isolation re-runs showed procasync/basic and promise/then at their GIL
scores, but S17-supply/syntax.t still WEDGED — the two-channel react.
Debug ladder + an env trace found `spawnChannelWhenever` was never
parallel-audited: the worker took the GIL once at startup and never
released it in parallel mode (yieldToWorkerFor no-ops there), so the
FIRST channel worker owned the lock for life and every later channel
whenever starved at its own gil_.lock(); the idle poll also hot-spun
(same no-op yield) and the pop raced send. All fixed (32a96b7);
syntax.t completes in ~5 s ×3 (50 ok vs GIL 63 = ordinary parity
distance now). Supplier serialization moved off the stripe pool to a
per-supplier mutex (9ace1de) — pool stripes hold user code NOWHERE.
Parity attempt 1 (pre-channel-fix): 41 timeouts at 8 harness workers,
29 at 4 — largely oversubscription tax (pure list files timed out;
thread.t passes in isolation but needs >10 s under load: cas retries
are a tax, not a hang). The harness's fixed TIMEOUT=10 penalizes
parallel legs; consider a ROAST_TIMEOUT env for them before judging
parity.

### P5 — flip the default

`RAKUPP_PARALLEL` behavior becomes the default; `RAKUPP_GIL=1` remains as
the escape hatch (and the GIL build keeps running in CI — it is also our
bisection tool). Only after every gate below is green.

**DONE 2026-08-09 (7d21e14).** The parity trio: three consecutive quiet
serial runs at 197,186–197,190 assertions with an IDENTICAL 5-file
timeout list (four of the five are GIL-TIME files too) against the
GIL's 11; the shipping default measures 197,191. The flip surfaced and
fixed two drain-semantics gaps the GIL's spawn handoff had hidden
(Channel.list drains-until-close; eager supply drains await their
promise-whenevers in parallel). Ledgered exceptions, stable across
every run and accepted with the flip: `S17-promise/nonblocking-await.t`
(completes in isolation, slow and 4 tests short of its GIL 15/28) and
`6.c/MISC/bug-coverage-stress.t` (−1 in a timing-stress file) — against
EIGHT GIL-TIME files the flip recovers (every.t to full PASS; at.t,
in.t, unique.t, lock.t, misc.t now run). Both are open items for the
first v3.x minor.

### P6 — built-ins use the spare cores by default (v7's headline, not started)

P0–P5 let a program that asks for threads use every core. P6 is for programs
that do not ask: `@a.sort` or `(1..2_000_000).grep(*.is-prime)` uses the spare
cores and gives the same answer as before.

**The rule:** only work that runs none of the user's code, and whose answer does
not depend on the order it is done in. A `for` loop, and a `.map` or `.grep`
with the user's own block, stay on one core: the block may print, change a
variable or rely on order. `.hyper` and `.race` are how a program opts in.

**Already done this way:**
- `»op«` and `».method` over plain Ints and Nums (`HyperPool`).
- `[*]` over a big Int range (b12f0275), then factorials by prime swing and the
  large multiply (0a281f53). 1,000,000! went from 0.56 s to 0.12 s, part of it
  from the better algorithm.

**Measured** 2026-12-09 on an Apple M4 (4 performance + 6 efficiency cores),
with `5.12.0-5-gacfc6d1c-modified`. The load average was 4 to 6 and the `.hyper`
rows are single runs, so these are rough. Step 1 measures them again.

| Candidate | One core | Several cores |
|---|---:|---:|
| `(1..2_000_000).grep(*.is-prime)` | 716 ms | 173 ms, with `.hyper` |
| `.map(*.chars)`, 10⁶ Strs | 88 ms | 37 ms, with `.hyper` |
| `.sort`, 10⁶ Ints | 88 ms | not built; see below |
| `.sort`, 10⁶ Strs | 888 ms | not built; see below |

A C++ prototype of the sort step alone (a parallel merge sort, 8 threads) took
the Int keys from 56 to 16 ms, and the Strs sorted through an index from 262 to
157 ms. The Strs gain less, probably because each comparison jumps around
memory.

**Steps, in order:**

1. **Benches and one thread budget.** Put the table above in
   `tools/bench/parallel/`, on a quiet machine. The BigInt code and `HyperPool`
   each count their own threads, and `.hyper` starts new ones on every run. One
   process-wide budget stops them competing. A call that finds no spare thread
   carries on alone, as the BigInt code does now.
2. **`.grep` and `.map` with a built-in method** (`*.is-prime`, `*.chars`,
   `*.uc`).
   - A fixed list of methods known to be pure, over plain built-in values.
   - Only when every result is needed. A lazy `.grep(…).head(3)` must not
     compute the rest.
   - Not when a user's class, role or `augment` may answer the method.
   - An element that dies must give the same exception as the serial run, not
     `X::HyperRace::Died`.
3. **`.sort`** of plain Ints, Nums and Strs with no block, or with one the sort
   already reads as `<=>`, `cmp` or `leg`. It must stay stable. For Strs, try
   keys that hold the first bytes before adding threads.
4. **`rakupp test` and `rakupp install`:** a `--jobs=N` option to run a suite's
   test files side by side. They run one at a time today. It stays off by
   default, because some suites share files or ports. Not measured.
5. **Parsing modules in parallel: probe first.** Loading
   `DSL::Entity::Geographics` took 186 ms. A module can change how the text
   after its `use` is parsed, so only modules shown not to do that could be
   parsed ahead. The gain is not measured.

Integer reductions, `[max]` and `Z+` belong to
[NUMERIC-PARALLEL-PLAN.md](NUMERIC-PARALLEL-PLAN.md) (P1, P3, P8), with the
decision about floating-point sums.

**A better algorithm first, threads later.** These are slow because of the
method used, so more cores are the wrong first fix:

| Operation | Time | Note |
|---|---:|---|
| `(3**40_000).base(2)`, 19,000 digits | 3.5 s | quadratic: half the digits took 0.86 s |
| `div`, 190,000 digits by 85,000 | 1.0 s | long division; it could use the fast multiply, which does 1.9M × 1.9M digits in 16 ms |
| `expmod`, 1,900-digit modulus | 3.4 s | |
| `.is-prime`, 1,000 digits | 4.6 s | |

**Done when:**
- With no change to the program, `.grep(*.is-prime)` above is at least 3×
  faster than on one core, and a 10⁶-Int `.sort` at least 2×. The prototype's
  sort step alone would give about 1.8× (88 → 48 ms), so reading the keys or
  building the result has to get faster too.
- The answers are identical on 1 to 10 threads, under `RAKUPP_GIL=1` and under
  `RAKUPP_PARALLEL=0`.
- Short lists are no slower: each operation has a measured size below which it
  stays on one core.
- The gates below hold, and the WebAssembly build without threads still runs
  everything serially.

## Gates (all must hold, both modes)

- **Full Roast**: parity with the GIL baseline, three consecutive runs
  (the known flap band applies; no *new* down-movers).
- **Battery**: 50/59 distributions passing their own suites, unchanged.
- **Spec site**: 952 byte-identical examples, unchanged.
- **perf-guard --check**: single-threaded numbers at baseline — the
  parallel machinery must be free when one thread runs.
- **Scaling bench**: a new `tools/bench/parmap.raku` (embarrassingly
  parallel map) added to the bench suite; target ≥3× wall-clock on 8 cores
  vs the same binary's single-thread run, and the per-worker CPU inflation
  table above published in BENCHMARKS.md, honestly.
- **TSan**: stress suite clean in the parallel configuration.
- **The abort test**: the unguarded shared-push program (and a family of
  nastier variants: hash rehash races, iteration-during-mutation) runs to
  completion or reports a clean Raku-level error — never a native crash.

## Risks, named

- **Env sharing for closures** is the semantic deep end: two `start` blocks
  closing over one outer `my` share an `Env`. The memory model calls
  unsynchronized use UB, but the *runtime* still must survive concurrent
  map access — P3's strategy has to cover `Env`'s var map, not just user
  containers.
- **Allocator contention** may dominate after the easy locks are fixed;
  if so, the answer is an arena/thread-cache story, which is real work —
  budget for it rather than discovering it at the end.
- **`--exe` parity**: the transpiled path shares the runtime library; every
  P2/P3 change must be built and gated there too (`run-optbench` 4-way
  agreement already exists as the harness).
- **Scope creep toward "make races correct"**: the memory model doc is the
  fence. Anything beyond "no crash, primitives correct" is out.

## Non-goals

- Making unsynchronized shared-mutable programs deterministic (UB stays UB;
  it just stops being *our* crash).
- Removing the GIL code path entirely — it stays as `RAKUPP_GIL=1`.
- Software transactional memory, actor frameworks, or any new user-facing
  concurrency API — Raku already defines the API; we implement it.
