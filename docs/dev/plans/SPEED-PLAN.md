# Plan: speed, all of it in one order

*Written 2026-12-21 at 28adaf04, before any code for its new part. Thirty-odd
plans each own a piece of Raku++'s speed, and many of them are older than the
work that has landed since. This file puts every speed and memory item they
left open into one order, after checking each against main on the day it was
written. The plans keep their details and their numbers; this file keeps the
order, and adds one new part, sealed programs, which goes first.*

**Status, 2026-12-21:** S0 is done, and the main parts of S1, S2 and S3a are
built (see [Phases](#phases)). PGO (0.1) is in the macOS and Linux release
builds. Everything else is listed from the plans that own it, with the commit
that last moved it. Figures are
the owning plans' own unless they say **today**; instruction counts are
exact, wall times on this machine are not (other sessions run gates).

---

## Where we stand

From [BOTTLENECK-PLAN.md](BOTTLENECK-PLAN.md) (its "where this stands" of
2026-12-18) and the commits since:

| measure | now | target |
|---|--:|--:|
| probes slower than Rakudo (`ops.zsh`, 186) | 54 | under 15 |
| …more than 2× slower | 25 | under 5 |
| shapes that are not linear (`scaling.zsh`, 56) | 6 | 0 |
| whole programs slower than Rakudo (41 kernels, 7 workloads) | 1 (`subcalln`, 0.54 s against 0.30) | 0 |

| workload, Mi | now | Rakudo | BOTTLENECK target | met |
|---|--:|--:|--:|---|
| `tokenizer` | 692 | 4,401 | 1,000 | yes |
| `pipeline` | 3,863 | 13,671 | 5,500 | yes |
| `records` | 5,269 | 18,666 | 5,500 | yes |
| `wordfreq` | 6,245 | 10,251 | 5,000 | no |
| `nbody`, the walk | 11,257 | 12,722 | 8,000 | no |
| `nbody`, `--cnp` | 2,346 (f95fb7b8) | | | |

What the last ten days changed, so that nothing below is planned twice:

- **R0 of the register tier is on main** (f5bca103): `--cnp` lowers attributes,
  object elements, nested `for` and `sqrt`, and hands a statement it does not
  know back to the walk. FORESIGHT-PLAN's status line still says it is not.
- **Regexes are prepared once** (da57ce52) and code in them is parsed once
  (5efdabb0): `$t ~~ /foo/` 6,356 → 2,973 instructions.
- **A Seq costs its values** (20825e00), built-in methods are found from the
  call site (235b1a9a, f707c696, adaf3750), class methods and typed containers
  take the short ways (168a81eb), a multi call is as plain as its candidate
  (c3a55a9e), and a junction in a condition costs a quarter (3a74cf72).

Why ordinary programs are still slow, in two lines: they run on the tree walk,
where `$s += $i` costs 1,357 instructions and a kernel 31; and the fast tiers
refuse a whole loop for one construct they do not know, and never look inside
the blocks of `.map`, `.grep` and `.sort`
([FORESIGHT-PLAN.md](FORESIGHT-PLAN.md#why-the-fast-tiers-miss-ordinary-programs)).

---

## The order

| tier | what | size | why here |
|---|---|---|---|
| **0** | Build and measurement: PGO, ThinLTO, jemalloc on Linux, an instruction series per commit | S–M each | every program gains, and every later tier needs the series |
| **S** | **Sealed programs**: settle names, classes, methods and layouts before the first instruction runs | L | the new part; it makes tiers 2 and 4 simpler and their gains larger |
| **1** | The walk's open items: BOTTLENECK stages 1–3 | S–L each | the lane real programs run on until tier 2 is the default |
| **2** | The register tier, R1 to R4, and `--cnp` as the default | XL | the only item that moves a whole program by 2–5× |
| **3** | Values and memory: object slots, the refcount question, leaks | L–XL | half of what is left after the walk is data, not dispatch |
| **4** | Text and I/O | M each | 7.3× behind Perl, and every script reads text |
| **5** | Threads: correctness first, then scaling, then numeric parallelism | L | ten cores are idle in most programs |
| **6** | `--exe`: coverage, native lanes, parity | XL | separate users, separate gates |
| — | Research, not scheduled: Echo, stored output, a 16-byte `Value` | | each waits for a measurement |

Tier 1 does not wait for tier S: its items are small and independent. Tier 2
starts after S1, so that the tier is built on facts rather than guards where
a program is sealed.

---

## Tier 0: build and measurement

| item | from | what | the number |
|---|---|---|---|
| **0.1 PGO** | [MUTSU-BORROW B1](MUTSU-BORROW-PLAN.md#b1-profile-guided-release-builds) | An instrumented build trained on a wide corpus (t/, Roast, raku-corpus, chosen by a hash of the path, never the benchmarks), then the release link with the profile | mutsu's own figures, not ours: method call −39%, multi −32%, L1i misses −31%, two rows worse. **Ours, measured 2026-12-21** ([findings](../findings/pgo-2026-12-21/README.md)): the seven workloads −20.5% wall, 186 probes −16.2% cycles. **In the macOS release build** (`tools/pgo-profile.sh`), −19.2% as shipped, **and in the Linux ones** (arm64: glibc −22.2%, musl −17.6%; x86-64 not measured). Windows is open |
| **0.2 ThinLTO** | MUTSU B6 | One flag, A/B on instructions and wall time | untested on our C++ |
| **0.3 jemalloc on Linux** | MUTSU B2 | `operator new`/`delete` routed to it, not `LD_PRELOAD` | judge on wall time and RSS together; mutsu rejected mimalloc for start-up |
| **0.4 An instruction series** | MUTSU B4, TODO §1 | Instructions and allocations per kit row, per commit, the empty program subtracted, the host CPU recorded | perf-guard measures wall time only, and its baseline is still v5.2.0 on an M3 |
| **0.5 The quiet-machine table** | INTERP-SPEED task 1, V6 P0, SPEED-BACKLOG #34 | One table, re-taken | |
| **0.6 Old slowdowns** | SPEED-BACKLOG #20, #30, TODO §1 | Bisect by instruction counts | `privmeth` +9.5% (v5.3.0), `mainwhen` +11% (v5.4.0), `regex` +4% and `subcall` +7.3% (v5.5.0) |

mutsu takes a different implementation path, so 0.1–0.3 are leads to measure
here, not results: re-measure each, adapt it to our engine, copy nothing.

---

## Part S: sealed programs

### The idea

Most Raku programs never change their own shape while they run. They call no
`EVAL`, look nothing up by a computed name, `augment` no class and add no
method through the meta-object protocol. For such a program every name,
class, attribute and most multi candidates are known when the parse ends.
Today the engine still finds them at run time, or caches what it found behind
a guard.

**Sealed** is a fact the parser establishes about a whole program: nothing in
it can change what a name means after the parse. Where the fact holds, the
engine resolves before running, with no guard and no warm-up, and nothing to
undo, because nothing it relied on can change.

### How common

Counted by `--seal-report` in S0 ([the census](../findings/seal-s0-2026-12-21/README.md)):
900 of the 913 Raku programs in raku-corpus are sealed (98.6%), and so are all
of `examples/`, the seven workloads and `tools/bench`. Each of the 13 that is
not exists to show off `EVAL`, `.wrap` or `.^add_method`. Libraries break
their seal more often: 202 of 300 distributions in the module battery are
sealed. The usual causes are plugin loaders (`require ::($name)`), symbols
named at run time, `EVAL` and the meta-object protocol.

### What is already there

- **Pads** ([Pads.cpp](../../../src/Pads.cpp)) already decides, per owner
  body, when names are reached at run time: `EVAL`, a computed symbolic name
  or method name, a pseudo-stash. `CALLER::`, `CALLERS::`, `DYNAMIC::`,
  `CLIENT::`, `callframe` and `&EVAL` as a value already turn private slots
  off for the whole program (`Interpreter::privateSlotsOff`). Sealing is the
  same test, taken at the program level and widened to classes.
- **`--exe`** already refuses a routine that needs `EVAL` or a run-time name
  (`aotIneligible`, codegen/RoutineScan.cpp).
- **INFER-PLAN** names a board program a closed world and wants one layer of
  facts; FORESIGHT wants the same layer ("what it can touch, what types it
  sees and which variables escape"). Sealing is the condition under which
  that layer's facts are final.

### What breaks a seal

| construct | effect |
|---|---|
| `EVAL`, `&EVAL` as a value, `EVALFILE` | unsealed |
| `::($name)`, `&::($name)`, `."$name"()` on a user class, a pseudo-stash | unsealed |
| `augment`, `use MONKEY…`, `.^add_method`, `.^add_attribute`, `.^compose`, `.^add_multi_candidate` | unsealed |
| `require` with a computed name | unsealed; `require Foo` with a literal name is a module boundary |
| `CALLER::`, `CALLERS::`, `DYNAMIC::`, `CLIENT::`, `callframe` | unsealed for the routines that can be reached that way |
| a module loaded with `use` | a boundary: the module is sealed or not on its own, and a call into an unsealed one is opaque |

An unsealed program runs exactly as today. Sealing only ever removes work.

### What it settles

1. **Names.** Every lexical and package name resolves to a pad slot or a
   symbol at parse time. Pads does most of this already; sealing removes the
   run-time fallback for the rest.
2. **Classes.** A sealed class cannot gain an attribute or a method. Its
   attribute layout is fixed, so an object can keep its attributes in slots
   the class lays out, and a read site can keep the slot index (OBJECT-SLOTS
   batches 3 and 5). R0 found that most of what is left of `nbody` under
   `--cnp` is finding an attribute by the hash of its name.
3. **Methods and multis.** `$o.m` on a variable whose class is known, and a
   multi whose arguments' types are known, resolve once. Where the type is
   not known, the site keeps a cache; mutsu's lesson is that a cache in a
   side table gained nothing for them and a small direct-mapped one did
   (a lead, to measure here).
4. **Chains.** `@a.map({…}).grep({…}).sort.head(10)`, where every method is
   the built-in one (which sealing guarantees), is rewritten into one loop
   before lowering: no Seq, no iterator, no closure call per element. This is
   the second reason the tiers miss ordinary programs; R2 then lowers one loop
   instead of four method calls. 99 corpus programs hold 121 such chains.
   Rakudo runs such a chain as a chain of iterators. S0 found that fusing on
   the walk saves nothing by itself: the loop has to run compiled (S3 below).
5. **Eager lowering.** In a sealed program the register tier lowers every
   routine and loop at load, not when a counter says it is hot, so the first
   iteration already runs compiled and "a loop compiled, never entered"
   stops happening.

### Phases

**S0: measure, change nothing.** A `--seal-report` that runs the check after
the parse and prints, for a program: sealed or not and why; how many name
look-ups, method finds, attribute look-ups and multi selections would be
settled; and which `.map`/`.grep` chains would fuse. Run it on raku-corpus,
`examples/`, the seven workloads and the module battery. Fuse one `pipeline`
chain by hand and measure it.
- *Go on if* at least 80% of the corpus is sealed, the workloads are, and the
  hand-fused chain saves at least 25% of `pipeline`.
- *Stop if* sealing is rare in real modules (the battery), since most programs
  spend their time in module code.
- **Done 2026-12-21** ([findings](../findings/seal-s0-2026-12-21/README.md)):
  98.6% of the corpus and all seven workloads are sealed, and two thirds of the
  battery's distributions are, so neither stop condition holds. The hand-fused
  `pipeline` saves 22%, short of 25%. All of that saving comes from the
  rewritten loops reaching the integer kernels: with `RAKUPP_NO_KERNELS=1` the
  fused program is 5% *slower*. S1 and S2 go ahead; S3 is re-scoped below.
  S1 also needs a rule for modules that `augment` or rewrite a type they do
  not own (four distributions augment core classes): loading one unseals that
  type in the program.

**S1: the sealed flag and static names.** The parser marks a sealed unit; Pads
resolves the rest of its names; a sealed class is marked final. Gate: Roast,
t/run.raku, the sibling gate and the law suite give the same answers with
sealing forced off (`RAKUPP_NO_SEAL=1`) and on.
- **Done 2026-12-21, the names part.** Before the main program runs,
  `markSealedNames` (SealReport.cpp) marks each `f(…)` and bare `Foo` whose
  every declaration is at the unit's top level. The first look-up that finds
  such a name in the program's root scope keeps the slot, and later ones read
  it, instead of walking the scopes with two string hashes a level. About 230
  instructions a look-up: a loop of `f($i)`, `P.new` and `~~ P` −10.8%,
  `$p ~~ P` −9.4%, `C.k($i)` −7.9%, a multi sub −5.2%, `fib` on the walk
  −6.8%. The workloads move 0 to −1.5%, since they call methods and read
  attributes. Roast (1,425 of 1,425 under `ulimit -n 256`), the sibling gate
  and the law suite agree with sealing on. With it off, the engine takes
  today's path.
- **Not done, and why.** The survey found that nearly every shape cache
  checks one counter, `g_symbolGen`, and a sealed program still bumps it: a
  `but`/`does` mixin, a class declared inside a routine or a loop, a named
  regex declaration, the first throw of an exception type. Each check is a
  load and a compare, so marking classes final buys nothing until those bumps
  stop being global. What is left by name: a type object carries its class
  by name, so `C.k`, `P.new` and isa hash the name into `classes_` on every
  call (**S1b**: keep the ClassInfo at a sealed type name's site). The
  attribute storage (`findPre` by name on every read; the write lane has no
  cache at all) is S2's.

**S2: slots for sealed classes.** OBJECT-SLOTS batch 3 (layout mode), for
sealed classes first, then batch 5 (slot index at the read site). Number: the
`objects` row (2 mallocs, 448 B an object **today**); `nbody` under `--cnp`
below 2,000 Mi.
- **Done 2026-12-21, the speed half (batch 5 before batch 3).** An object
  whose table construction found to start with exactly its class's layout
  keys, live and in order, keeps that layout's id (`AttrTable::layoutId`, in
  the table's padding: no object grows). All three ways of building one adopt
  it: runAttrDefaults checks the keys, and a fill plan is checked once.
  Erase and clear drop the id, and a copy keeps it. A site keeps
  `(layout id, entry)` in one word (`SlotMemo`) and reads that entry directly
  while an object has that layout (`attrSlotAt`). That covers `$obj.x`, `$!x`,
  `$!x = V` and `--cnp`'s attribute helpers. `$obj.x = V` also gets a lane
  that keeps, per class, what lvalue() scanned the class for four times per
  assignment. Nothing here needs sealing: the id is checked per object.
  Instructions: `nbody` 12,145 → 11,249 M on the walk (−7.4%) and
  2,620 → 2,346 M under `--cnp` (−10.4%); `$obj.x = …` −9.6%; `records` −0.9%;
  the other workloads and perf-guard's method rows ±0.3%; construction +0.1 to
  +0.2% for the check.
- **Not reached.** `nbody --cnp` is not below 2,000 M: what is left is the
  method `advance`, whose `$!x += …` runs on the walk because `--cnp` does not
  compile that body. That is lowering work (R1/R2), not storage. The memory
  number has not moved (`objects` 2 mallocs, 448 B): batch 3, dropping each
  object's key strings and hashes, is still to do.

**S3: chains into compiled loops.** S0 showed that a fused loop on the walk
costs what the chain does, since the block call per element remains. So S3 lowers
a chain only where the loop then runs compiled:
- **S3a, now:** a chain (or a single `.map`/`.grep`) whose source is a Range or
  a native array, and whose blocks a kernel takes, lowers onto that kernel.
  Number: `pipeline`'s two Range chains from 1,171 M to about 130 M, as
  measured by hand. A single `.map` over a Range is 5–7× its `for` loop today.
  - **Done 2026-12-21 for Range sources** (ChainKernel.cpp). The chain must be
    written in place over a Range, `^N` included, with Int or variable ends,
    and be read whole: its `.sum`, or the right side of `@x = …` (a walk at
    start-up marks those calls, but not a `constant @C =` or an `is`
    container; EVAL'd code and modules get `.sum` only).
    Each `.map`/`.grep` must take a WhateverCode with one `*`, or a block of
    one statement with at most one `$` parameter, over integer arithmetic,
    comparisons and the variables around it. That chain becomes one loop
    kernel: a map stage is a new slot, a grep stage an `If`, and the
    consumer a `+=` or a push (IntKernel's `lchain`). The plan is made once
    per call node. A value that is not an Int, an overflow or a die makes
    the kernel bail, and the chain runs as it always did. A chain that is
    not read whole (`my $s = (1..5).map(…)`) stays a lazy Seq, and an
    endless Range is refused.
    Instructions: `pipeline` 4,891 → 3,863 M (−21%); its line 13 (`@squares`)
    668 → 88 M and line 14 (`.sum`) 503 → 54 M, so the two chains are
    1,171 → 142 M. A lone `.map` over a Range assigned to an array is
    403 → 116 M (its `for` loop is 78 M; the rest is the result array). The
    hook costs other programs under 0.1% (perf-guard's method rows, nbody,
    records).
  - **Not done:** native-array sources, and chains whose stages call subs or
    methods, read strings, or take two parameters. Those wait for S3b.
- **S3b, with R2:** general fusion, with a set that also takes sources
  (`.lines`, `.split`, `.comb`, `.words`, `.keys`, `.values`) and folds (`.min`,
  `.max`, `.Bag`, `.Set`, `.unique`). That set covers 119 of the 121 corpus
  chains; S3's first set covers 46.
- `pipeline` at or below 3,500 Mi is not reachable through chains: they are
  1,171 M of its 4,891, and the rest is 30,000 hashes (S2 and tier 3).

**S4: eager lowering.** With tier 2: a sealed program is lowered at load.
Number: no workload slower than with counters, and start-up within 5% of
today (5 ms for an empty program).

### What sealing is not

- Not speculation: nothing is guessed, so nothing deoptimizes.
- Not a language subset: an unsealed program is never refused.
- Not a substitute for the walk's own items: the walk stays the lane for
  unsealed programs and for everything tier 2 hands back.

---

## Tier 1: the walk

All of these belong to [BOTTLENECK-PLAN.md](BOTTLENECK-PLAN.md), whose section
numbers they keep. Small and independent; any session can take one.

**Stage 1, small, open:**

| # | item | the number |
|---|---|---|
| 1.2b | a churning hash gives memory back | 75 MB after 1M keys |
| 1.6 | the four string sets become flags or ids (`isSetOpStr` is still in 6 files) | `builtin-sub` 2,542 → ≤2,200 |
| 1.7 | `.chop`, `.chomp`, `.flip`, `.comb` lanes | `str-comb` 158,244 → ≤15,000 |
| 1.8 | set operators on QuantHashes | `set-elem` 5,377 → ≤2,500 |
| 1.9 | a built-in sub cached on its node | ≤1,800 |
| 1.10 | a Whatever in a chain at parse time | `chain-compare` 3,055 → ≤2,000 |
| 1.11 | `^`-anchored regex in one attempt (partly done, da57ce52) | 482 Mi → ≤60 |
| 1.12 | an ASCII `.` run in regexes | 1,148 Mi → ≤200 |
| 1.13 | literal `.subst(:g)` | 26,472 → ≤6,000 |
| 1.14 | typed arms for `eqv` | 3,894 → ≤2,000 |
| 1.15 | `.unique` by a hash set | 112,020 → ≤40,000 |
| 1.16 | `.reduce(&op)` | 201,908 → ≤55,000 |
| 1.17 | `$s = "$s…"` appends in place (the `~` form is done, ce5dfe4b) | 74.9 → ≤12 |
| 1.18 | bulk case mapping, non-ASCII | `.uc` 1,410 → ≤40 |
| 1.19 | module names once per compile | 624 → ≤60 ms |
| 1.20 | private-method cache, `~~` on `$_`, user operator names, regex cache eviction | `method-private` 6,631 → ≤4,500 |
| 1.21 | the lexer on `string_view` | `-c` 190 → ≤150 Mi |
| 1.22 | Num → Str by `to_chars` | 4,316 → ≤2,000 |
| 1.23 | a file read by its size | 280 → ≤230 ms |
| — | lazy `.comb`, `.lines`, `.words` on a Str (MUTSU B3, SPEED-BACKLOG #7) | `.comb.head(3)`: 0.16 s at 2M chars, 1.10 s at 8M **today** |
| — | `is cached` keyed without `.gist` (FORESIGHT A1) | a hit costs 7,370; a plain call 2,790 |

**Stage 2, partly done:** 2.1 the rest of the bind plan (non-literal
defaults, native optionals, role and subset types, `@`/`%` parameters, about
900 instructions); 2.2 the multi cache key for enums, `@`/`%` and named
arguments; 2.3 the class lanes' missed gates (`type-user` 2,711/2,500,
`new-custom` 10,868/10,000); 2.4 no text key at run time (method-name
ladders, typed stores, parser tokens); 2.5 the built-in methods not yet taken
(`head`/`tail(n)`, `reverse` 7,217, `AT-KEY` 5,200, `Num.Str` 6,000, `ord`,
`chr`, Rat `floor`/`round`, and the type × name table).

**Stage 3, mostly open:**

| # | item | the number |
|---|---|---|
| 3.1.1 | loop control without a throw: labels, values, phasers, `redo`, `.classify`, `.sort` (partly, 75f7d5c0) | |
| 3.1.2 | short call-site tables, so an exception crosses frames cheaply (SPEED-BACKLOG #55) | `die-depth` 13,391 Mi → ≤1,000; a `die` in a sub 763K |
| 3.1.3 | a Failure as a status, decided after 3.1.2 | |
| 3.2 | the cheaper walk: declaration by slot, a store handler, unread results, list assignment, `given`'s `$_` | `base` 1,357 → 900, `method` 4,070 → 2,200 (Rakudo 1,471), `closure` 3,811 → 2,600, `hash-read` 3,363 → 2,200, `str-concat` 7,536 → 3,000 |
| 3.3 | output: buffered `say` and `print` | `fh-say` 34,332 → ≤12,000 |
| 3.4 | `start` on a pool | 134k → ≤40k |
| 3.5 | views of a hash's keys (partly, 20825e00) | `hash-keys-100` 180,003 → ≤60,000 |
| 3.6 | the size of an object (with S2) | 353 → ≤200 B |
| 3.7 | grammar set-up and `take` | `.parse` 34,000 → ≤10,000 |
| 3.8 | a million levels of recursion, steps 2–5 | 10,358 → ≤3,000 B a level |

**Older items that are the walk too:** pass the thread context down instead of
reading `tctx_` (INTERP-SPEED task 4, NATIVE-MATH phase 2: `_tlv_get_addr` is
10.1% of a walking `loopsum`, target 5%); split the hot and rare halves of
`evalAssignInner` (7.5 KB of frame), `bindParams`, `evalBinary` and the rest
(task 5); operator ids in `applyArith` (task 3, SPEED-BACKLOG #19); the
per-call cost of an `is rw` parameter (REPRESENTATION phase 3, about 430 ns,
not re-measured); `requirePrivateCallScope` (DISPATCH-PERF, private calls 8×,
not re-measured); `my $x = EXPR` with an effectful right side (SPEED-BACKLOG
#56); `$v ~~ Int` (#42).

---

## Tier 2: the register tier

[FORESIGHT-PLAN.md](FORESIGHT-PLAN.md) part R, with
[CNP-PLAN.md](CNP-PLAN.md) as its backend. One item here is four items in the
older plans: **compile the callee** is FORESIGHT R3, TYPES N5's next step,
UNBOX P3 and NUM-UNBOX P1b.

| phase | what | done when | status |
|---|---|---|---|
| R0 | attributes, object elements, nested `for`, statement hand-back | `nbody` ≤4,000 Mi | **done**, 2,615 (f5bca103) |
| R0 tail | the slot index at attribute sites (with S2); the remaining 1,200 Mi of `nbody` is `.advance(…) for @b` on the walk | | open |
| R1 | no construct refuses a loop: a hand-back per expression, its cost measured | no refusal reasons left; no kit program >3% over the walk | partly (statements only) |
| R2 | blocks of `.map`, `.grep`, `.first`, `.sort`, `.classify` (after S3: the fused loop) | `pipeline` ≤3,500 Mi | open |
| R3 | calls with a register frame: plain positional subs and methods | `fib(32)` with kernels off ≤4,000 Mi (21,125); `method` level with Rakudo | open |
| R4 | everywhere and by default: a portable interpreter of the same instructions where there is no stencil table; then retire the IntKernel loop kernels the tier replaces | `--cnp` is the default | open |
| facts | one pass for escape, effects and types; `isPureMethod` (Cnp.cpp) and `sideEffect` (IntKernel.cpp) move into it; INFER-PLAN steps 2–3 | | open |

**What stands between `--cnp` and the default** (CNP-PLAN P1, P4, P5):

1. Linux x86-64: a CI run of the gate there, then remove the refusal in
   `checkTable` (CnpEmit.cpp, `RAKUPP_CNP_X86`). P5a–c are in `release.yml`;
   no CI run is recorded yet.
2. The platforms with no stencil table: GCC before 15 (P5d), OpenBSD (P5e),
   riscv64 (P5f), Windows (P5g). R4's portable interpreter covers them without
   a table, which may be cheaper than four extractors.
3. A loop that touches a variable another thread can reach still refuses
   while workers are live (partly closed, 458886c2).
4. P2, a shared arena: each kernel costs a 16 KB page.

Stencils run **today** on macOS arm64 and x86-64 and on Linux aarch64.

**Kernel leftovers that the tier may make moot**, so do them only if R4 is
far: KERNEL T1 (`%h{EXPR}:exists`, `for @a -> $x` as a source; also
OBJECT-KERNEL phase 6), T4 (`abs`, `chr` as subs). The branch
`cnp-default-benchmarks` has f5501829 (a refused loop stops asking), never
merged; look at it before R1.

---

## Tier 3: values and memory

| item | from | what is left | the number |
|---|---|---|---|
| **object slots** | [OBJECT-SLOTS-PLAN.md](OBJECT-SLOTS-PLAN.md) batches 3–5, DISPATCH-PERF phase 4 | attributes still live in a hash (`AttrTable`, table-only). Batch 3 layout mode (397 uses, 78 make sites), batch 4 one allocation per object, batch 5 the slot index (partly, 664e8acf). Sealed classes first (S2) | `objects`: 2 mallocs, 448 B; 200k two-attribute objects 94.4 MB |
| **the refcount question** | VALUE32 "B versus C", SPEED-BACKLOG #4, V6 P3.10 | refcounts are atomic on every copy (`Ref.h`). Measure what a non-atomic count for values no other thread can reach would save, on wall time, not instructions (MUTSU B5: it showed in wall time only). Pads' ShareSweep already knows which slots another thread may reach | |
| **gates owed at 32 bytes** | VALUE32 | module battery, ASan, Linux, malloc census at 32 bytes | |
| **element cells** | ELEMENT-CELL options 1 and 2 | a per-element container that drops back to a plain value | −3–8% instructions but 3.6–4.7× RSS as tried |
| **small hashes** | REPRESENTATION phase 2 | a sorted-vector small hash | 15 entries 0.78× |
| **leaks the cycle collector misses** | CYCLE-GC "left open" | a group over 1,024 nodes; cycles through a promise, channel, gather or `std::function`; a self-holding array in a count-1 object; nothing collected while workers run | |
| **Rat inline, Bool pair keys** | V6 P3.3, P3.4, INTERP-SPEED task 7 | | 163 B a Rat |

---

## Tier 4: text and I/O

[TEXT-PLAN.md](TEXT-PLAN.md), measured against Perl on 2026-10-15: 7.3×
behind on the geometric mean, 100× at worst. None of its phases has landed
beyond the 256 KiB file windows (5161ce6e) and the prepared regexes.

| phase | what | the number |
|---|---|---|
| T0 | the suite with Perl twins (`tools/bench/text/`, missing) | |
| T1 | streaming from a pipe; buffered writes with a handle that stays open; `$*OUT` buffered (with 3.3) | `-n` from a pipe 3.43 s against 0.31 from the file; `write` 22× |
| T2 | `.trans` by an ASCII table; ASCII `uc`/`lc`; `sprintf` by `to_chars`; `memmem`; a literal `split` | `tr` 100×, `uc` 9.6×, `sprintf` 13.8× |
| T3 | regex: ASCII stepping, a trie for alternations, `:i` by `memmem`, lazy captures, one-pass `s:g`, a DFA | `regex-cap` 14.4×, `alt` 5.9× |
| T4 | parallel text | `.race` 1.06 s against Perl's 0.14 |
| T5 | grammars at 10 MB/s (the compiled matcher is on since a173a6d8; not re-measured) | `jg` 108 ms against 10 |
| T6, T7 | text to numbers; Unicode speed | `uni-uc` 11.9× |

---

## Tier 5: threads

Correctness first: a crash is worse than a slow core.

1. **[PARALLEL-PLAN.md](PARALLEL-PLAN.md) open items:** `classes_` has no lock
   (`nonblocking-await` crashes about 1 run in 10); `ub-indexed-grow` crashes
   about 1 in 50; an array packed before workers start changes form under
   them (3–7 of 200 runs die, PACKED-ARRAY); TSan is not clean.
2. **[PARALLEL-SCALING-PLAN.md](PARALLEL-SCALING-PLAN.md):** each worker is
   9–13% over its solo time (C threads: 5%); N=8 gives 5.32× against C's
   6.13×. P7 (the `--exe` hazard probes) and P8 (re-measure the docs).
3. **[NUMERIC-PARALLEL-PLAN.md](NUMERIC-PARALLEL-PLAN.md),** P0 done: the
   benchmarks and the bit-identity harness. They put two things first: an array
   unpacked once never gets a kernel again (`.sum` 6 ms, 147 after a `.head`)
   and one filled by index is often never packed, and loops on workers run 13 to
   23 times slower than on one thread (P6). Then P1 hyper results into packed
   words (`my num @c = @a »*« @b` 80 ms against C's 5.5); P2 fusion (the numeric
   twin of S3: a dot product 26 ms, 5× C); P3 parallel reductions;
   P4 `.race.map.sum` without the list; P5 the closure tax; P6 native arrays
   in workers; P8 wider kernels. P7, pure user code in `hyper`, is a decision.
   Sealing and the facts pass are what would let P7 be automatic.
4. **PARALLEL-PLAN P6:** built-ins use spare cores. Not started.
5. **[NUMERIC-KERNELS-PLAN.md](NUMERIC-KERNELS-PLAN.md),** N0 to N4
   done (`.base`, `expmod`, `is-prime`, big division, `rand` and `Complex` are
   ahead of Rakudo now, Nums sort by their bits, and the common shapes that
   missed a loop kernel run in one). Its N5 is P0 to P2 of item 3; N6, binary
   big integers, is a decision.

---

## Tier 6: `--exe`

Its own users and gates; it shares the fact layer and, where it can, the
fast paths.

| item | from | the number |
|---|---|---|
| native coverage | V6 #4, SPEED-BACKLOG #3, COMPILER-TODO §0 | 607 of 1,425 Roast files (43%); target 90% |
| never slower than the interpreter | COMPILER-TODO §2 | `objects-steady` with `-O` 2.0 s, 100× behind the interpreter (OBJECT-KERNEL phase 8); an accessor 127 ns against 72 |
| Num twins and native arrays | NUM-UNBOX P1.0–P5 | a census first (`RAKUPP_LANE_REPORT`); `fib(27)` on Num 0.78 ns in C against 10.15 |
| kernel parity | KERNEL T5–T7, UNBOX P5 | Str lanes, closures, the Rat lane |
| loops like Fortran | COMPILER-TODO §5 | axpy 13.76 ms against gfortran's 2.55; matmul 3.3× |
| the build | SPEED-BACKLOG #15, V6 P5 | `range-int.t` takes 52 s to build |
| load time | V6 #5, P1, P4 | warm Cro load 130 ms against 58; `precompRead` reads once |

---

## Research, not scheduled

| item | from | what would schedule it |
|---|---|---|
| **Echo**, compiling a recording of the interpreter | [ECHO-PLAN.md](ECHO-PLAN.md) | its phase 0: a recorder at 50 ns an instruction (the prototype takes 12–40 µs), a compiler at 3 ms for an 8,000-instruction path (about 1 s), and 4 of 7 workloads 1.5× faster at ten times the data. R and Echo are compared after that |
| **stored output** of a closed program | FORESIGHT A2 | the maintainer's call; 22 of 1,388 closed programs use over 50 ms |
| **a 16-byte `Value`** | VALUE32 | values that are not refcounted and a container/value split: a rewrite of assignment and binding |
| **`--types`** | TYPES N1–N3 | paused since 2026-09-29 |

---

## How to measure

- The kit of the December review,
  [perf-review-2026-12/](../findings/perf-review-2026-12/): `ops.zsh` for one
  operation, `progs.zsh` for the 41 kernels and 7 workloads, `scaling.zsh`,
  `mallocs.zsh`. Instructions compare builds; wall time is only trusted on a
  quiet machine, and never across the order bias of an A/B pair.
- Tier 0.4's series, once it exists, for every commit of this plan.
- The law suite (`~/RakuLaws/run.raku --seed=N`) on the old and the new
  build, before the long gates: it finds regressions the sibling gate misses.

## What this plan replaces

Nothing is deleted. [SPEED-BACKLOG.md](SPEED-BACKLOG.md) (2026-10-15) and
[INTERP-SPEED-PLAN.md](INTERP-SPEED-PLAN.md) (2026-10-20) are older than most
of what landed in December; their open rows are all above, so read this file
for the order and those for the history. The status line of FORESIGHT-PLAN
("not on main") is out of date since f5bca103.
