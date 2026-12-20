# Plan: the bottlenecks of ordinary programs

*Written 2026-12-12 at 5.12.0-59-g630ec947, before any code. It follows from
[PERF-REVIEW-2026-12-12.md](../findings/PERF-REVIEW-2026-12-12.md), whose
finding numbers (S1–S21, Y1–Y8, X1–X7) it uses, and every figure in it was
measured with the kit in
[perf-review-2026-12/](../findings/perf-review-2026-12/). Instruction counts
are per operation with the kernels off (`RAKUPP_NO_KERNELS=1`, "the walk")
unless a unit is given, because that is the lane real programs run on.*

## What the plan is for

The review measured 186 common operations, 56 shapes that should be linear,
and 48 whole programs against Rakudo 2026.11 without a JIT. This plan closes
what it found, in three stages that match the review's three levels. "Done"
for the plan as a whole is five numbers:

| measure | now | target |
|---|--:|--:|
| probes slower than Rakudo, default lane (`ops.zsh`) | 60 of 186 | under 15 |
| probes more than 2× slower than Rakudo | 36 | under 5 |
| shapes of `scaling.zsh` that are not linear | 13 of 56 | 0 |
| whole programs slower than Rakudo (41 kernels, 7 workloads) | 3 | 0 |
| levels a plain recursion reaches (`stack.zsh`, five shapes, both lanes) | 40,000–99,000 | 1,000,000 |

And one that says the walk itself got cheaper, since the kernels reach none
of the seven workloads:

| workload, Mi | now | Rakudo | target |
|---|--:|--:|--:|
| `records` | 7,997 | 18,666 | 5,500 |
| `wordfreq` | 7,022 | 10,251 | 5,000 |
| `pipeline` | 8,587 | 13,671 | 5,500 |
| `nbody` | 12,810 | 12,722 | 8,000 |
| `tokenizer` | 18,363 | 4,401 | 1,000 |

A target is a ceiling. `tokenizer`'s was 3,000, an estimate made before 1.1
took it to 901; it is 1,000 since 2026-12-17, so that the gain is held.

**Where this stands on 2026-12-18:** of the 186 probes 54 are slower than
Rakudo in the default lane and 25 more than 2× (60 and 36 in the review); six
of the thirteen shapes are still not linear; one whole program is slower,
`subcalln` (0.54 s against 0.30 s), and `multiwhere-steady` is level (0.80 s
against 0.81 s). `tokenizer` (810), `pipeline` (4,899, task 1.24) and
`records` (5,335, task 2.5) meet their targets. `wordfreq` 6,375 and `nbody`
12,665 do not: what was done to the probes moved these by 1 to 6%. `records`
came down from 7,796 when a class named like a core type stopped taking the
general path, and again when `.split(',')` and `.Num` were found from the
call site.

## Rules of the work

1. **A task starts with its number.** Run the task's probe before the change
   and paste the row into the commit message; run it after and paste that
   too. A change that does not move its probe is not finished, whatever the
   profile said.
2. **Instructions decide, time confirms.** A task's target is in
   instructions retired. Wall time is checked for the opposite sign only
   (see the memory note on layout against work).
3. **No probe may get worse.** After each stage, `./ops.zsh -l interp,walk`
   over the whole spec, compared with `results/ops.tsv`: no row more than 3%
   up on either lane without a line in the commit saying why.
4. **A behaviour change follows [FIXING.md](../FIXING.md).** Several tasks
   replace a general routine with a lane for the common case. Each lane needs
   sibling probes in `t/siblings` for the cases it must refuse (user classes
   with their own method of the name, mixins, containers that run code on
   access, non-ASCII, junction invocants).
5. **The gates, in this order:** Roast (6 min), `t/run.raku` (20 min),
   `t/scaling/run.raku`, `t/jit` (0 differing), `t/exe/parity.raku` after
   anything Codegen reads. No header edit while `t/run.raku` runs.
6. **Line budgets.** At the time of writing `MethodCallPart2.cpp` has 0 lines
   of headroom, `Builtins.cpp` 18, `Parser.cpp` 60, `InterpreterCore.cpp` 97.
   New lanes go in their own translation units (`ListReaders.cpp`,
   `BindPlan.cpp`, `StrLanes.cpp`); a task that must add to a pinned file
   takes out at least as much as it puts in.
7. **Portability.** No `__builtin_*_overflow`; `std::to_chars` for doubles
   needs a check on the Arduino and musl toolchains before task 1.22 uses
   it.
8. **One finding, one commit**, with a human-readable message and the
   before/after row.

---

## Stage 0: the baseline becomes a gate

Nothing in this stage makes a program faster. It makes sure that what Stage 1
fixes stays fixed, and it removes the one wrong answer.

**Done 2026-12-13,** all five. What was built differs from the table in three
places, and the table below keeps the plan as it was written:

- 0.1 is two commits, `fdb303c7` (the operators) and `64fe98b0`: six readers
  (`.kxxv`, `.minpairs`, `.maxpairs`, `.grab`, `.grabpairs`, `.pickpairs`)
  and the `for` loop over a SetHash's `.kv` or `.pairs` lost the elements at
  any size, and were fixed with it.
- 0.3 is its own tool, `tools/walk-guard.raku` with
  `tools/walk-baseline.txt`, not a group in `perf-guard`: that one judges
  time on an idle machine, this one judges instructions and needs neither.
  18 lines: the ten probes named below, six more (`base`, `sub-1`, `method`,
  `accessor`, `str-concat`, `hash-read`) and the two programs.
- 0.4 counts the tables (static sets and maps keyed by `std::string`), per
  file, not the lookups in them: 455 in 49 files. A lookup count needs to
  know which variable a `.count(` is called on, and a table that is there is
  a table that is asked. `tools/source-helpers/textkeys.raku`, run by
  `t/run.raku`.
- 0.5 is `tools/kernel-report.raku`, which sums the trace as it is; nothing
  in `IntKernel.cpp` changed. It showed one thing at once: a routine that is
  declined gives no reason (`kernel: expr declined`), where a loop does.
  Giving it one is the first step of the coverage question at the end of
  this plan.

| # | task | where | done when | size |
|---|---|---|---|---|
| 0.1 | **Fix the set operators' wrong answer** past 4,096 elements (review §6.1). The smallest fix is to scope the identity table to one operator evaluation, which is what its comment says it is. Under FIXING.md: sibling probes for `(\|) (&) (-) (^) (<=) (elem) (cont)` on Set, Bag, Mix, SetHash at 5,000 and 50,000 elements, and for mixed Int/Str keys. | `InterpreterCalls.cpp:4839-4845`; `t/siblings/` | the §6.1 one-liners answer `Bag(Int(5001))` and `Bag(Int(5000))`; sibling gate green | S |
| 0.2 | **The 13 non-linear shapes go into `t/scaling/run.raku`** as `work … :known('…')` entries with the finding number in the reason, so each Stage 1 task ends by deleting a `:known`. | `t/scaling/run.raku` | 13 new shapes, all reported as known | S |
| 0.3 | **`perf-guard` learns the walk.** A second group run with `RAKUPP_NO_KERNELS=1`, compared by instructions: `sub-named`, `sub-default`, `multi`, `closure`, `method-named`, `new-custom`, `type-user`, `try-die`, `str-contains`, `hash-keys-small`, and the workloads `records` and `pipeline`. Today's guard kernels are nearly all kernel-taken, so a regression on the walk is invisible to it. | `tools/perf-guard.raku` | `--check` fails on a 3% rise of any of them | S–M |
| 0.4 | **The text-key lint** (Y1): a script that counts `.count(`/`.find(` on static string containers inside the hot translation units, with a recorded ceiling that may only go down. | `tools/source-helpers/` | recorded; wired next to the line budget | S |
| 0.5 | **A trace of why a loop was refused, summed.** `RAKUPP_KERNEL_TRACE` prints one line per refusal; a `--kernel-report` style summary (reason, count, lines) makes X3's coverage measurable per program. | `IntKernel.cpp` | a table per run | S |

---

## Stage 1: simple

Each task is local to one routine. They are independent, so they can be done
in any order and in parallel sessions as long as two sessions do not share a
file. The order below is by gain over effort.

**Done 2026-12-13:** 1.1 to 1.5. Seven of the thirteen shapes of task 0.2
have lost their `known` mark.

| task | commit | measured |
|---|---|---|
| 1.1 | `44fb6f86` | `work/tokenizer` 1.07 s → 0.06 s (Rakudo 0.42 s); `match-pos-walk`, `match-continue-walk` linear. More than the row asked: the Match also shares its subject with the string, and `:pos` asks about one position. |
| 1.2 | `955176e0` | `cliffs/hash-churn` 23,384 Mi → 1,811 Mi; `hash-churn` linear. **The time only.** See 1.2b below. |
| 1.3, 1.4 | `37265365` | `@a.tail` on 200,000 elements 10.2 Mi → 5,337 instructions a call; `$r.elems` 14.4 Mi → 4,522; `$r[5]` 14.8 Mi → 2,147; five shapes linear. `.join` (row 36) is not in it. |
| 1.5 | `2f9d2a6d` | `cliffs/channel-pingpong` 827 ms → 4 ms (Rakudo 93); a pool of 4 workers answering 20,000 jobs 60 s → 65 ms; `S17-channel/stress.t` median 6.76 s → 6.01 s over 30 runs each. A wake per channel, not the global `chanWaitFor` the row names. One shape is slower: 200,000 values to four idle readers, 167 ms → 277 ms (Rakudo 231). |

**1.2b, new: a churning hash gives its memory back.** 1.2 sizes the index
for the entries that are there, which makes the time linear. The entries
of deleted keys still stay until the hash is cleared: 75 MB after a
million keys through a hash of ten, and `%h.keys` on the ten walks them
all. The row's "compact the entry list, or reuse dead slots" is not safe
as written. Reuse was built and taken out again: twelve constructs keep a
raw pointer to a hash element while other code runs (`+=`, `~=`, `max=`,
`given`, `with`, a `for` with `<->`, `temp`, `let`, and the same through
an attribute, an array element and a BagHash), and when that code deletes
the key and adds another, the write that follows lands in the new key.
`t/siblings/families/hash-keys-come-and-go.txt` holds the case
(`an-assignment-that-deletes-on-the-way`). What it takes: each such
construct says while it holds an element (a count per thread that `erase`
reads, so a key deleted during a hold is never reused), and an audit mode
that reports a write to a dead entry, run over Roast and `t/`, to find the
holders no probe names. **Size:** M. **Risk:** silent corruption of a
user's hash if a holder is missed, which is why it is its own task.

| # | finding | the change | where | probe: now → target | size |
|---|---|---|---|---|---|
| 1.1 | S1 | `substSelect` stops at the first match unless `:g`, `:nth`, `:x`, `:ov`, `:ex` ask for more; `.match(:pos/:c)` and non-global `.subst` use it | `InterpreterRegex.cpp:2055-2066`, `MethodCallPart3.cpp:6688-6745` | `scaling match-pos` 62.7 → ≤ 12; `work/tokenizer` 1,035 ms → ≤ 250 | S |
| 1.2 | S2 | hash: compact the entry list (or reuse dead slots) when dead > live and nothing aliases it; size the index from the entries present | `ValueHash.h:267-279, 338-356, 540-556` | `scaling hash-churn` 20.5 → ≤ 12; `cliffs/hash-churn` 23,331 Mi → ≤ 2,500; RSS flat over 1M keys | S–M |
| 1.3 | S3, Y8 | `.tail .head .first .is-lazy` answered from the array in place; then `.join` (row 36) | `MethodCallTail.cpp:3246-3342` (new `ListReaders.cpp`) | `scaling stack-peek`, `queue-head`, `array-first-hit` → ≤ 12; `arr-tail` 5,529 → ≤ 2,500 | S |
| 1.4 | S4 | Int Range answers `.elems .end .head(k) .tail(k) [i] .min .max .sum` by arithmetic | `MethodCallTail.cpp:3297-3413`, `Value.cpp:1881-1891` | `scaling range-elems`, `range-index` → ≤ 12; `cliffs/range-elems` 14,079 Mi → ≤ 100 | S |
| 1.5 | X2 | `Channel.receive`, `.list`, `.Seq` wait on `chanWaitFor` with the GIL released, in place of the 2 ms / 20 ms sleep | `MethodCallPart1c.cpp:684-698, 726-731, 787-804`; `BuiltinsSupply.cpp:26-41` | `cliffs/channel-pingpong` 978 ms → ≤ 100; `S17-channel/stress.t` 30 runs, none slower than today's median | S–M (risk high) |
| 1.6 | S6 | the four string sets: `isSetOpStr` → a flag on the operator; `builtinTakesListAsIs` → a bit on the built-in's record; `kChecked` → a type id on the declaration; `kPathOnly` → tested after the type | `InterpreterCore.cpp:17777, 17257`; `Interpreter.h:6259`; `MethodCallPart3.cpp:1019, 2694, 1805`; `InterpreterCalls.cpp:6274` | `type-user` 5,326 → ≤ 4,600; `builtin-sub` 2,542 → ≤ 2,200; `arr-end-list` 4,715 → ≤ 4,300; `typed-store-str` (walk) 5,934 → ≤ 5,200 | S |
| 1.7 | S7 | `.chop`, `.chomp`, `.flip`, `.comb` (no argument): an ASCII lane, then a byte-offset lane that finds grapheme boundaries from the end | `MethodCallTail.cpp:1695-1706`, `MethodCallPart3.cpp:7694-7725` (new `StrLanes.cpp`) | `strbytes .chop` 473 → ≤ 1; `.comb` 667 → ≤ 60; `.flip` 158 → ≤ 5; `str-comb` 158,244 → ≤ 15,000; `scaling str-chop-loop` → ≤ 12 | S–M |
| 1.8 | S5 | set operators on the QuantHash representation, no `std::map`, no identity table | `InterpreterCalls.cpp:4766-5032` | `set-elem` 5,377 → ≤ 2,500; `cliffs/set-ops` 1,185 Mi → ≤ 600 | M |
| 1.9 | S18 | a built-in sub's resolution cached on the call node, with an epoch bumped by any `&name` definition | `InterpreterCore.cpp:26867-26946` | `builtin-sub` → ≤ 1,800 (base 1,357) | S–M |
| 1.10 | S13 | "has a Whatever" computed at parse time and kept on the `ChainExpr`; operands not copied | `InterpreterCore.cpp:30647-30747` | `chain-compare` 3,055 → ≤ 2,000, 0 mallocs | S |
| 1.11 | S11, S10 | a leading `^` makes one attempt (and `^^` only line starts); the required-literal "absent from p on" is remembered for one global loop | `Regex.cpp:285-304, 5043-5098` | `strbytes ~~ /^ \w+ $/` 239 → ≤ 60; `cliffs/regex-anchored-miss` 482 Mi → ≤ 60; `scaling comb-alt-rare` 27.4 → ≤ 12 | S |
| 1.12 | S12 | `.` on an ASCII byte followed by an ASCII byte is one byte; `Any` joins the run fast path | `Regex.cpp:4063-4068, 4563-4590` | `cliffs/regex-dot` 1,148 Mi → ≤ 200 | S |
| 1.13 | S16 | literal `.subst(Str, Str, :g)` as a find/append loop | `MethodCallPart3.cpp:6953-6968` | `str-subst-lit` 26,472 → ≤ 6,000, ≤ 2 mallocs | S |
| 1.14 | S14 | `eqv`: typed arms for Int, Num, Str, Bool ahead of the string compare | `Interpreter.cpp:566-664` | `eqv-int` 3,894 → ≤ 2,000; `cliffs/eqv-nums` 6,939 Mi → ≤ 1,500 | S |
| 1.15 | S15 | `.unique`/`.repeated`: a value-keyed hash set for Int and Str | `SeqViews.cpp:189-204` | `unique-100` 112,020 → ≤ 40,000 | S |
| 1.16 | S17 | `.reduce` with a built-in operator object runs the operator's loop | `MethodCallTail.cpp:3783-3830` | `reduce-op-100` 201,908 → ≤ 55,000 (`reduce-100`, the `[+]` form, is 50,444) | S |
| 1.17 | S8 | `$s = "$s…"` and `$s = $s ~ …` append in place when the first piece is the target | the assignment lane, `InterpreterCore.cpp` `evalAssignInner` | `scaling interp-growing` 74.9 → ≤ 12 | S–M |
| 1.18 | S9 | case mapping in bulk over ASCII runs; `x` on a non-ASCII string repeats bytes and multiplies the grapheme count | `Builtins.cpp:3135-3190` | `strbytes .uc` non-ASCII 1,410 → ≤ 40; build 255 → ≤ 1 | S–M |
| 1.19 | S19 | the names a module can supply, computed once per compilation | `DeclCheck.cpp:704-726`, `CallCheck.cpp:1928-1966` | 200 distinct imported names 624 ms → ≤ 60 | S |
| 1.20 | S21 | the small ones, each its own commit: private-method site cache; `~~` sets `$_` only for right sides that can read it; user-operator name cached on the node; `evalAssign`'s thread-local; interpolated-regex cache evicts one entry, not all; a failing parse keeps its high-water mark in the first pass; single-batch `.hyper` runs inline | see the review | `method-private` 6,631 → ≤ 4,500; `type-user` → ≤ 4,200; `user-infix` 13,873 → ≤ 9,000 | S each |
| 1.21 | S20 | `isOp`/`isIdent`/`matchOp` take `std::string_view`; the lexer's two pre-passes run only when the source contains what they look for | `Parser.cpp:237-242`, `Lexer.cpp:2332-2426` | `-c` on `t/run.raku`: 190 Mi → ≤ 150 | S |
| 1.22 | S21 | Num → Str through `std::to_chars` where the toolchain has it | `Value.cpp:929-964`, `CNumeric.h:66-83` | `num-to-str` 4,316 → ≤ 2,000 | S (portability check first) |
| 1.23 | S21 | whole-file reads by size and one `read`; a module's source read once per load | `Interpreter.cpp:8943-8967, 9349-9367` | warm load of a 4.4 MB module 280 ms → ≤ 230 | S |

**1.24, new, done 2026-12-17: `.sort` by a block asks it no more than it has
to.** The sort was `std::stable_sort`, which insertion-sorts runs of up to 128
items before it merges. That suits a compare of two machine words and not a
call of a block: 500 items took 16,687 calls where Rakudo makes 3,899, 20,000
items 577,465 against 270,235. It is now the merge Rakudo does
(`src/MergeSort.h`), pair for pair, and the orders that run no code of the
program's use it too. `work/pipeline` 8,539 Mi → 4,889 Mi (0.35 s → 0.21 s);
30,000 items by a block −63%, 30,000 Nums −56%, a block over 5 items +31% and
over a list already in order +52%, where Rakudo asks as often.

Stage 1 exits when all 13 `:known` entries of task 0.2 are gone, `tokenizer`
is faster than Rakudo, and the ops comparison of rule 3 is clean.

Expected effect on the plan's four numbers: non-linear shapes 13 → 1
(`hash-keys-head` is X6); probes over 2× from 36 to about 30; whole-program
losses 3 → 2.

---

## Stage 2: systematic

Each task here replaces a habit, so each begins with a short design note in
its own section of this file (what is cached, on what, invalidated by what)
before code. They are ordered by how much of the 36 they remove.

### 2.1 A bind plan per signature (Y2) — the largest single item

**Removes:** `sub-named`, `sub-default`, `method-named`, `sub-class-type`,
`sub-str`, `sub-array-arg`, `closure`, `closure-capture`, `state-var`,
`block-topic`, `whatever-code`, `class-method` (12 of the 36 and their
neighbours), and `subcalln`, one of the three whole-program losses.

**What:** when a signature is declared, build once what `bindParams` derives
per call today: for each parameter its pad slot, its kind (positional, named,
slurpy), its type test as an id or a `ClassInfo*`, whether it has a default
and the default's node, `is copy`/`is rw`/`is raw`; a perfect-hash or sorted
table of named parameters; whether `%_` is needed. The slow path executes
the plan: arguments are moved, not copied, into slots; no `std::map`, no
`std::set`, no `define` by name.

**Done 2026-12-13 (`d8063789`), steps 1, 2 and, for subs, 5:** the plan is
`src/BindPlan.h` and the lean lane `callPlainSub` binds by it;
`RAKUPP_BIND_PLAN=1` dumps it. On the walk: `sub-default` 7,717 → 4,099,
`sub-class-type` 5,393 → 3,570, `sub-smiley` 5,459 → 3,625, `sub-is-copy`
5,718 → 4,351 (51 over its gate: what is left is the body). What was learnt:
the cost was not in `bindParams` but in leaving the lean lane, which costs
1,600 to 4,000 instructions a call; so each step below is "this shape takes
the lane", and `bindParams` stays the lane's fallback and the one place that
words a refusal.

**Done 2026-12-13 (`805583d6`), step 3:** the plan describes named `$`
parameters (optional, literal default, required, typed, `is copy`, aliased),
and `callPlainMethod` has a fourth shape that binds by the plan. On the walk:
`sub-named` 10,449 → 4,992 with no allocation (it made six a call),
`method-named` 9,026 → 4,576. A plain method call is 42 instructions dearer
(4,030 → 4,072). What was learnt: `planTakes` and `bindByPlan` must be inline
in the sub lane (as calls they cost 90 instructions a call), and the named
argument itself, the Pair the caller builds, is now most of what is left
(about 900 instructions over the positional call).

**Done 2026-12-13 (`05350938`), step 4 for blocks with a signature:** a
pointy block takes `callPlainSub` on a sub's terms, minus what makes a
routine one (`return`, `$_`, `$/`, `&?ROUTINE`, the redispatch floor, the
decontainerized last value). On the walk: `closure` 5,104 → 3,782,
`closure-capture` 5,468 → 4,146; a plain sub call is 21 instructions dearer
(3,795 → 3,816).

**Done 2026-12-13 (`0aa59a9b`), step 4 for bare blocks:** a bare `{ … }`
that reads no `@_` or `%_` has a plan that says so (`BindPlan::topic`): one
positional is its `$_` as it came, none leaves the `$_` around it. On the
walk: `block-topic` 4,671 → 3,995, which misses the 3,600 gate. What is left
over a pointy block (`closure` 3,797) is the topic itself: no pad slot holds
`$_`, so it goes into the frame's name map on every call and is found by
name on every read (about 100 instructions dearer than a slot read). That is
task 3.2's "`$_` as a slot". A sub call is 12 instructions dearer (3,816 →
3,828). A WhateverCode is a builtin closure and never takes this lane
(`whatever-code` 3,673). A call that sets a topic write-back (a list
method's block over containers) still takes the general path.

**Done 2026-12-14 (`a1519b78`), the topic is the argument:** a bare block's
`$_` is what the caller passed, as Rakudo's `$_ is raw` makes it
(`my $f = { $_ = 5 }; $f($x)` sets `$x`; `$f(3)` refuses). The topic stays
a copy and is stored back when the call ends. The plan knows once, from the
body, whether the block can write `$_` (`BindPlan::topicWrites`); one that
cannot pays nothing: `block-topic` 3,995 → 4,005, `sub-1` 3,828 → 3,833,
`closure` 3,797 → 3,804. A body the check cannot clear pays about 270 a
call, 300 with an element as the argument, 650 when the element's subscript
is a variable. The check was widened the same day: statements (`if`, the
loops, `given`/`when`, `return`), blocks inside, and calls of a sub or a
builtin that takes nothing by reference are cleared, so what still pays is
a body that writes `$_`, calls a routine held in a variable, or uses `try`,
`do` or `gather`. A live alias (`$_` as a slot bound to the caller's
container, task 3.2) would remove the rest.

Open: a method called on a type object (`class-method`, 7,795:
`callPlainMethod` takes instances only), defaults that are not literals,
native optionals, roles and subsets as types, `@` and `%` parameters, and
the Pair a named argument is passed in.

**Steps:**
1. The plan structure and its builder, with no caller. A debug switch dumps
   it.
2. `bindParams`' slow path reads the plan for positionals with defaults,
   `is copy`, `Int:D`-style smileys, class-typed parameters. Gate:
   `sub-default` 7,699 → ≤ 4,500; `sub-class-type` 5,369 → ≤ 4,200;
   `sub-is-copy` (walk) 5,693 → ≤ 4,300; `sub-smiley` (walk) 5,435 → ≤ 4,200.
3. Named arguments. Gate: `sub-named` 10,428 → ≤ 5,500, 0 mallocs;
   `method-named` 9,094 → ≤ 5,000.
4. Closures, pointy blocks and WhateverCode enter through the same lane as
   subs. Gate: `closure` 5,081 → ≤ 3,800; `block-topic` 4,639 → ≤ 3,600.
5. The lean lane's whitelist (`PlainMethod.cpp:26-99`, `CallLanes.h:77-100`)
   is restated as "a plan with only untyped or checked positionals", so the
   two lanes cannot drift. `setupRwLinks` runs only for a plan that has an
   rw parameter (row 20).

**Where:** `InterpreterCore.cpp:4924-5707` shrinks; the plan lives in a new
`BindPlan.cpp`/`.h`. **Risk:** binding is where signatures' corner cases
live (sub-signatures, `where`, coercion types, captures, `|c`). Step 2 keeps
the old path for every parameter kind the plan does not describe yet, and a
debug build runs both and compares. **Size:** L.

### 2.2 Redispatch frames only where a body can redispatch (Y3)

**Removes:** `multi`, `multi-method`, `multi-literal`, and the 1,800
instructions an overriding method pays; `multiwhere-steady`, the second
whole-program loss.

1. At parse time mark a routine whose body (or a nested block's) names
   `nextsame`, `callsame`, `nextwith`, `callwith`, `samewith`, `lastcall`,
   `nextcallee`, or uses `EVAL`. Unmarked candidates are entered without a
   `RedispatchCtx`. Gate: `multi` 7,206 → ≤ 4,400, 0 mallocs;
   `method-override` (walk) 4,958 → ≤ 4,200.
2. Marked ones use the one-pointer `RestartTo` record the method dispatcher
   already has (`InterpreterCore.cpp:10759-10761`).
3. Widen the multi cache key, one refused shape at a time, each with its
   probe: a literal-parameter candidate (`multi fib(0)`); Bool and enum
   arguments; `@`/`%` parameters with Array/Hash arguments; a call with
   named arguments. Gate: `multi-literal` 9,898 → ≤ 5,000.

**Where:** `InterpreterCore.cpp:8894-8921, 10347-10470`;
`InterpreterCalls.cpp:5722-5855`. **Risk:** a `nextsame` reached through a
string `EVAL` or a mixin that the marker did not see; the marker therefore
errs toward "marked". **Size:** M.

**Done 2026-12-17**, by another way than step 1's. The marker would have been
wrong, not only unsafe: a block or a helper sub that a candidate calls may ask
for the redispatch, and the candidate's own text says nothing about it. So
every candidate keeps its record, and the record became cheap: an object on
the C++ stack (`MultiFrame`, src/MultiDispatch.cpp) that works the next
candidate out when it is asked. Step 2 is the same record, for methods,
wrappers and the ancestry. Of step 3, literal parameters and Bool arguments are in the
cache; enum arguments, `@`/`%` parameters and named arguments are not.

| gate | before | target | now |
|---|--:|--:|--:|
| `multi` | 7,114 | 4,400 | 4,301, no malloc |
| `multi-literal` | 9,895 | 5,000 | 4,425 |
| `method-override` (walk) | 4,958 | 4,200 | 3,756 |

`multi-method` had a lane before this and moved 3% (5,269), and
`multiwhere-steady`, which is made of those, 2%. That whole-program loss is
still open: what is left there is the method call and the loop, not the
dispatch.

### 2.3 The class is a pointer (Y4)

**Removes:** `obj-WHAT`, `obj-defined`, `type-name`, `type-user`, `obj-isa`,
`new-custom`, `enum`, `pair`.

1. A type object and an instance both reach their `ClassInfo*` without a
   name lookup. `~~ Type`, `.isa`, `.WHAT ===`, `.defined`, `.^name`,
   `.DEFINITE` on a user object get entry shortcuts that compare pointers
   and read a memoized MRO membership bit. Gate: `type-user` 5,326 → ≤
   2,500; `obj-defined` 6,094 → ≤ 2,200; `obj-WHAT` 9,652 → ≤ 3,000;
   `obj-isa` 7,850 → ≤ 3,500.
2. A construction plan per class: the attribute order, defaults, `BUILD`
   and `TWEAK` presence, computed once; `self.bless(…)` from a user `new`
   goes straight to it. Gate: `new-custom` 27,063 → ≤ 10,000; `new-typed`
   10,609 → ≤ 7,500.
3. Enum values and Pairs: `.value`/`.key` as entry shortcuts. Gate: `enum`
   3,433 → ≤ 1,900; `pair` 7,780 → ≤ 4,000.

**Where:** `InterpreterBinding.cpp:9656-9680`, `InterpreterCore.cpp:6208-6246`,
`SiteCache.cpp:100-128`, `Builtins.cpp:6398-6946`. **Risk:** classes
redefined or augmented at run time, mixins (`but`, `does`) that make a new
type for one object; the memo is keyed on the class's version. **Size:** M–L.
Continues DISPATCH-PERF-PLAN phase 4.

**Done 2026-12-17**, in src/ClassLanes.cpp. A type object still holds its name
and not its class; the answers are kept per class and type name instead, each
asked once of the general code. Five of the eight gates are met, and three
are missed by 4 to 9%:

| gate | before | target | now |
|---|--:|--:|--:|
| `obj-WHAT` | 9,681 | 3,000 | 2,860 |
| `obj-isa` | 7,861 | 3,500 | 2,657 |
| `obj-defined` | 6,096 | 2,200 | 2,145 |
| `type-user` | 5,296 | 2,500 | **2,711** |
| `new-typed` | 10,156 | 7,500 | 125 (6,603 on the walk) |
| `new-custom` | 26,847 | 10,000 | **10,868** |
| `enum` | 3,466 | 1,900 | **1,967** |
| `pair` | 7,250 | 4,000 | 3,933 |
| `type-name` | 5,354 | none set | 2,173 |

`new-custom` is now two ordinary method calls. The first is made on a type
object, which the per-site lane (SiteCache.cpp) does not take yet; that would
help `class-method` (7,703) as well.

What these lanes cost the calls that do not take them was found afterwards,
by measuring all 186 probes against the build before: a lane written inside
`siteMethodCall`, `evalBinary` or `methodCall` cost every call of that
function 48 to 72 instructions, because the compiler stopped inlining the
copies of a `Value` there. Each lane is now a function of its own, entered
only from the call sites whose syntax can use it. Two costs are left:
`new-2` (a class with untyped attributes) is 6,708 where it was 6,629, and
`date` 15,380 where it was 15,300.

### 2.4 No text key on a run-time path (Y1)

The rule and its lint are task 0.4. The work is to bring the lint's count
down in the files where the profiles put time, in this order: operator
dispatch (`applyArithGeneral` and `evalBinary`'s string compares, which is
row 19: operators as integers), then method-name ladders (row 6, task 2.5),
then type names in typed stores (`InterpreterCore.cpp:17215-17295`), then
the parser's tokens (S20's structural half: token ids in place of text).

Gate: `_platform_memcmp` under 2% of each workload profile (5–7% now);
`junction` 7,923 → ≤ 3,000; `int-sqrt` 5,460 → ≤ 3,000. **Size:** L, but
incremental: every site is its own small commit.

**First step (2026-12-20).** `int-sqrt` was at 1,901 before it started
(earlier work). `junction` (`$s++ if $i == 1|2|3`, ops.zsh, the walk):
7,894 → 1,851 instructions (Rakudo 1,357). On the way:

- `IStr::intern` keeps, per thread, the ids it found last: a tag assigned
  from text (`hashKind = "Failure"`, a junction's `any`) took a shared lock
  and made a `std::string` each time. `str-concat` gained 8.8% by it.
- A store into a bare `my $x` of a value that is no plain scalar (a
  junction, a list, a Pair) walked the scope chain four times by name for a
  `where`, a smiley, a coercion and a type; the pad layout already says
  there are none. The immutable-`List` check before it used the slot too.
- A junction of plain scalars against a plain scalar threads at the top of
  `applyArith`, not after its 370 lines of other tests; the junction
  constructor allocates once.
- `X == a|b|c` as a condition, the junction written out of literals, is
  compared in turn (`tryCondBool`), as Rakudo's optimizer rewrites it.

Left on this item: the method-name ladders and typed stores, and the
parser's tokens.

### 2.5 Built-in methods: the ones programs call (Y5, row 6)

Row 6's design (a table keyed by type and interned name) is still owed, and
this plan does not replace it. Until it lands, extend the entry shortcuts to
the methods the workloads spend their ladder time in, each as a function in
`StrLanes.cpp`/`ListReaders.cpp` that the entry calls after a type test:

- Str: `contains`, `starts-with`, `ends-with`, `substr`, `index`, `trim`,
  `lc`, `uc`, `split` with a Str, `words`, `lines`, `Int`, `Numeric`.
- Array/List: `end`, `tail`, `head`, `join`, `push` with one argument,
  `shift`, `pop`, `elems` (done), `sum`, `keys`.
- Hash: `keys`, `values`, `kv`, `pairs`, `elems`, `EXISTS-KEY`,
  `AT-KEY`.
- Int/Num: `sqrt`, `abs`, `Int`, `Str`, `floor`, `ceiling`, `round`.

Gate: `str-contains-s` 5,454 → ≤ 2,400; `str-starts` 5,108 → ≤ 2,200;
`arr-end-list` 4,715 → ≤ 2,000; `arr-shift-push` 7,919 → ≤ 3,500;
`hash-keys-small` 11,627 → ≤ 6,000; `records` method-dispatch bucket 20% →
≤ 10%. **Size:** M.

**Done so far (2026-12-18):** the bucket in `records` was not the built-in
methods. The program's class is `Order`, which is also a core type's name,
and the accessor and construction shortcuts refused every class whose name
the setting knows. A class under a core type's bare name now takes both:
`$p.x` 4,741 → 1,664 (the same as any class), `Order.new(x => $i)` 19,055 →
6,915, `records` 7,799 → 5,840 Mi, and its dispatch bucket about 13%. What
still reaches the chain there is `.split(',')`, `.Num` and `join`.

Then the methods themselves, not as more entry shortcuts but as lanes of
their own (`CoreLanes.cpp`): which lane a call may take is decided once at
the call site, from the name and the argument as written, and the same
answers are reached by name from `methodCallEntry` for every other caller.
Instructions, on the walk:

| probe | before | now | gate |
|---|--:|--:|--:|
| `str-contains-s` | 5,467 | 2,044 | 2,400 |
| `str-starts` | 5,118 | 1,978 | 2,200 |
| `arr-end-list` | 4,714 | 1,543 | 2,000 |
| `arr-shift-push` | 8,048 | 3,367 | 3,500 |
| `hash-keys-small` | 11,537 | 5,026 | 6,000 |
| `str-index` | 4,928 | 1,755 | |
| `str-split` | 38,540 | 21,045 | |
| `arr-push-pop` | 7,313 | 2,695 | |
| `arr-push` | 3,008 | 2,175 | |
| `records`, Mi | 5,848 | 5,335 | 5,500 |

Every gate is met ("now" is after the three rounds below). `.push`,
`.append`, `.unshift` and `.prepend` went through `evalMethodCallExpr`
whatever they were called on, because it has arms for a push onto an
undefined invocant; they take the short call path now and only such an
invocant is handed to those arms.

The first round of lanes: `contains`, `starts-with`, `ends-with`, `index` and
`split` with one Str; `Num`, `chars`; `elems`, `end`, `shift`, `pop`; `keys`.

**The second round (2026-12-18)** takes most of the rest of the list above,
each lane a family's own function in `CoreLanes.cpp` (in one function the
size of them all the compiler stopped inlining the loops, and `.split` cost
9% more):

- Str: `substr` with one or two Ints (by bytes, or by the string's own table
  of characters), `trim`, `trim-leading`, `trim-trailing`, `words`, `lines`,
  `Int`, `Numeric`.
- Num, Int, Rat: `sqrt`, `floor`, `ceiling`, `round` (a Num or a machine
  Int), `Int` (a Rat too).
- Array, List: `head`, `tail`, `first` with no argument; `sum`, `min`, `max`
  (a packed native array's too: methodCall's own arm moved here); `join`
  with or without a separator, of Strs and machine Ints (methodCall's arm for
  Strs moved here).
- Array: `push`, `append`, `unshift`, `prepend` of one value, from the call
  site.
- Hash: `kv`, `pairs`.

`trim`, `words`, `lines` and the numeric fold are the general arms' own
routines, which both now call (`trimBounds`, `strWords`, `strLines`,
`borrowedNumericFold`). Instructions, on the walk:

| statement in the loop | before | now |
|---|--:|--:|
| `$s += @a.head` (`.tail`, `.first`) | 5,171 | 1,750 |
| `$s += @a.sum` (`.min`, `.max`), 3 elements | 5,185 | 1,790 |
| `$s += @a.join(',').chars`, 3 Ints | 8,502 | 3,119 |
| `@b.append: $i; $s += 1` | 6,575 | 2,312 |
| `@b.unshift: $i; $s += @b.shift` | 7,640 | 3,154 |
| `@b.push: $i; $s += 1` | 2,703 | 2,344 |
| `$s += $x.floor` (`.ceiling`, `.round`) | 3,797 | 1,637 |
| `$s += $i.sqrt` | 3,735 | 1,846 |
| `$s += $x.Int` | 3,147 | 1,633 |
| `$s += (2.5).Int` | 3,469 | 2,054 |
| `$s += '12345'.Int` | 4,217 | 2,448 |
| `$s += $t.trim.chars` | 5,437 | 2,423 |
| `$s += $t.substr(6).chars` | 5,689 | 2,502 |
| `$s += $t.substr($i % 100, 3).chars` | 5,995 | 3,178 |
| the same, text with `é` in it | 8,404 | 5,622 |
| `$s += %h.kv.elems`, 2 keys | 8,688 | 5,200 |
| `$s += %h.pairs.elems`, 2 keys | 9,341 | 5,686 |
| `$s += $t.words.elems`, 40 words | 28,923 | 19,036 |
| `$s += $t.lines.elems`, 15 lines | 16,842 | 12,932 |

The first round's own probes pay 15 to 22 instructions more for the larger
table (`str-contains-s` 2,441, `arr-end-list` 1,646, `arr-shift-push` 3,483).
Whole programs: `records` 5,345 Mi, `wordfreq` 6,362 Mi, `tokenizer` 811 Mi.

Not taken, and still the chain's: `head` and `tail` with a count, `reverse`
(9,100), an Array's `keys` (9,700), `values`, `AT-KEY` and `EXISTS-KEY`
called as methods (5,200), a Num's `Str` (6,000), `ord`, `chr`, `flip`,
`comb`, a Rat's `floor` and `round`. What a `.kv`, `.keys` or `.words` still
costs is no longer finding the method: it is the Seq and its values, built
one allocation each, and the `.elems` of a Seq that is read once (taken
2026-12-19, below).

`RAKUPP_CORELANE_CHECK=FILE` runs the general path beside every lane answer
(not the mutators') and writes the differences to FILE: none over Roast and
the sibling families, in either round.

**The third round (2026-12-18)** is what the first two left a `.contains`
paying, which was no longer the method: reading `$t` was 230 instructions
and the `if` around the statement 250, against 130 for the search.

- A lane's call site reads the invocant where it stands (`coreLaneSite`):
  the pad slot itself, when the general read would have copied that value
  and nothing else. A variable argument is read the same way and a string
  literal's value is the one its node keeps. Not while another thread runs
  or `--race` watches, which need the general read's stripe and report; not
  a slot holding a Proxy or a List of containers. A site that meets an
  object (`$p.sum` of a class with a `sum` of its own) stops asking.
- `STMT if COND` runs its statement directly when the modifier's block is
  one statement with no entry or exit work. It shares the enclosing scope
  already, so execPlainBlock did nothing for it but run the statement.

| statement in the loop | before | now |
|---|--:|--:|
| `$s++ if $t.contains('wor')` | 2,445 | 2,044 |
| `$s++ if $t.contains($u)` | 2,591 | 2,088 |
| `$s++ if $i < 5000000` | 1,688 | 1,454 |
| `$s++ if $c` | 1,876 | 1,642 |
| `$s += $t.chars` | 1,593 | 1,490 |
| `$s += @a.elems` | 1,648 | 1,543 |
| `@b.push: $i; $s += 1` | 2,347 | 2,172 |
| `if $i < 5000000 { $s++ }` | 1,900 | 1,898 |

The last line was an `if` with a block: 440 more than the modifier, for the
block's scope (a frame from the pool, a pad to attach, the exit work),
whether or not the block declared anything.

**A branch that needs no scope gets none (2026-12-18).** A branch of an
`if`, `elsif`, `else` or `unless` runs in the enclosing scope, as a
modifier's statement does, when it could not tell the difference
(`scopelessBlock`, decided once per block): no pad of its own, nothing
declared where the scope is shared (flatLoopBody's scan), and nothing at
any depth that asks a scope for what only its own gives: `temp`, `let`, a
phaser, a CATCH, a `when`, `OUTER::` and the other pseudo-packages, a
placeholder, a `?` name, `leave`, callframe, an EVAL (runsInPlace's walk).
`if $i < 5000000 { $s++ }` 1,898 → 1,472; `if-else` 2,221 → 1,805;
`sub-body` 5,583 → 5,158. A branch that declares a `my` keeps its scope and
its 440. The workloads move by under 1.5%: their branches mostly declare.

Two things the walks did not know, found on the way: `OUTER::<$x>` is a
call of `__sym-lookup` to them, not a pseudo-package name; and `$_ := 43`
defines the block's own `$_`, which a flat `while` body then kept for its
later iterations (`while $i++ < 2 { print $_; $_ := 'b' }` printed `ob`).

**A Seq costs its values, and little more (2026-12-19).** Every method that
answers a Seq mints its read-once mark, and the mark sat among a container's
fields, so each `.keys`, `.words` or `.map` allocated and freed a block of
those for it alone. It is a handle in the value's own block now, in what was
padding. Then the methods called on the result:

- `.elems`, `.end`, `.sum`, `.min`, `.max`, `.join`, `.head`, `.tail` and
  `.first` of a Seq take their lanes from the call site, which leave the
  mark the general path leaves (`seqLaneMark`); a consumed Seq is still the
  general path's to refuse.
- `.words`, `.lines`, `.split`, `.substr` and `.trim` cut their pieces from
  the text without a string in between, and a word is scanned with one test
  per ASCII character.
- A hash is asked once whether its keys need recovering, not once per key.
- An Array's or a List's `.keys` has a lane.

| statement in the loop | before | now |
|---|--:|--:|
| `$s += %h.keys.elems`, 2 keys | 4,881 | 2,958 |
| the same, 10 keys | 7,666 | 4,699 |
| `$s += %h.kv.elems`, 2 keys | 5,112 | 3,028 |
| `$s += %h.pairs.elems`, 2 keys | 5,616 | 3,521 |
| `$s += @a.keys.elems`, 3 elements | 9,698 | 2,762 |
| `$s += @a.kv.elems`, 3 elements | 6,029 | 4,101 |
| `$s += @a.reverse.elems`, 3 elements | 9,128 | 7,217 |
| `$s += $t.words.elems`, 3 words | 5,566 | 3,455 |
| `$s += $t.words.elems`, 40 words | 18,919 | 14,282 |
| `$s += $t.lines.elems`, 15 lines | 11,391 | 8,348 |
| `$s += $t.split(',').elems`, 40 pieces | 21,055 | 16,070 |

The plan's probes follow: `hash-keys-small` 5,000 → 2,967, `str-words`
19,421 → 14,522, `str-split` 21,098 → 16,376. `.map` and `.grep` do not
move, their cost is the block's, and the workloads stay within 1.2%:
`records` -1.2%, `wordfreq` -0.7%. A `for` over a Seq pays about 2,300 an
iteration, which is the loop.

### 2.6 A prepared regex site and a lazy Match (Y6)

1. A record on the `RegexLit` node: adverbs decoded, the cache key built
   once, whether any hook is needed. Gate: `re-literal` 8,079 → ≤ 5,000.
2. A boolean context (`if`, `while`, `&&`, `.grep`, `so`) asks for a yes or
   no; `$/` is set to a Match that knows its bounds and builds captures on
   first read. Gate: `re-literal` → ≤ 3,000, ≤ 1 malloc; `re-grep-100`
   375,041 → ≤ 150,000, ≤ 100 mallocs.
3. `.match(:g)`, `.subst(:g)`, `.comb(/re/)`, `.split(/re/)` build each
   Match once (T3.5). Gate: `re-match-g` 105,021 → ≤ 60,000; `strbytes
   .match(:g)` 676 → ≤ 300.

**Where:** `InterpreterCore.cpp:20748-21664`, `InterpreterRegex.cpp`.
**Risk:** code that reads `$/` after a later match, `$0` in a `where`,
action methods. **Size:** L. Shared with TEXT-PLAN T3.4; do it there, with
these gates.

**Done 2026-12-20,** all three steps, in src/RegexPlan.cpp, and by a shorter
way than the table's. The record is not on the `RegexLit` node: a pattern
that runs no code and reads nothing of its scope means the same wherever it
stands, so its plan is kept under its text and its declarator's kind, per
thread. A literal, an `rx//` in a variable, a `.grep` argument, `.match` and
compiled code all find the same one, and nothing has to be invalidated.
Whatever `textStandsAlone` does not recognise takes the full path as before.

There is no separate yes-or-no answer either, except where no `$/` is set
(`.grep`, `.first`, a junction), which asks for the span alone. `if $t ~~
/foo/` lets go of its Match at once, so by the next turn the old `$/` has one
owner, and the new match is written into its blocks. A Match without captures
builds its empty lists when somebody asks for them.

| probe | instructions | now | mallocs | now |
|---|--:|--:|--:|--:|
| `re-literal` | 6,356 | 2,973 | 3 | 0 |
| `re-miss` | 6,136 | 2,142 | 4 | 0 |
| `re-anchored` | 10,028 | 3,774 | 3 | 0 |
| `re-var` (`$t ~~ $re`) | 9,372 | 4,936 | 3 | 0 |
| `re-capture` | 16,602 | 11,074 | 7 | 1 |
| `re-named` | 21,552 | 12,979 | 12 | 4 |
| `re-subst-g` | 29,148 | 21,464 | 16 | 4 |
| `re-match-g` | 105,559 | 56,191 | 47 | 3 |
| `re-grep-100` | 383,706 | 88,318 | 232 | 12 |
| `re-comb` | 55,895 | 46,507 | 4 | 4 |
| `re-split` | 52,024 | 44,054 | 4 | 4 |

`strbytes .match(/\w+/, :g)` is 481 → 272 a byte on ASCII, inside its 300,
and 617 → 416 on other text, which is not: `.comb` with the same regex makes
no Match and costs 298 there, so what is left is `\w` on non-ASCII text, the
engine's. A pattern with a `$p` to interpolate (`re-interp`) or a code block
(`re-code-assert`, `re-block`) is where it was; the blocks are 2.7's.

### 2.7 Code in a regex is parsed once (Y7)

Parse `{ … }`, `<?{ … }>`, `<!{ … }>`, `<{ … }>` and `:my` declarations when
the regex is compiled, keep the AST on the regex node, and run it against
the match's scope. For other `evalString` callers, a small cache keyed on
the source text and the shape of the declaring scope.

Gate: `re-code-assert` 61,786 → ≤ 20,000 (the same match without the
assertion is 10,900); `eval-str` 41,264 → ≤ 15,000 for a repeated string.
**Where:** `InterpreterModules.cpp:2759-2880`, `InterpreterRegex.cpp:1553-1566`
and the 20 other callers. **Risk:** a block that declares; variables that
resolve differently per call site. **Size:** M.

**Done 2026-12-20,** with the tree kept under the code's text rather than on
the regex node (src/KeptCode.cpp): one table serves code in a regex, an
`EVAL` and a grammar's blocks. A text does not say by itself how it parses,
so beside the tree stand the questions the parse asked of the scope (which
of its words are subs there, which user operators it spells, whether there is
a `self`), and the tree runs again only where each has the answer it had. A
text that declares a sub, a class or a phaser is parsed each time, as before
(`eval-sub`). Each tree was also kept until the program ended, so a match
with code in it leaked; a kept one is made once.

A prepared regex (2.6) may now hold code. And `~~`, `.match`, `.subst`,
`.comb`, `.split` and `.contains` run it through one runner
(src/RegexCode.cpp), where each had its own and only that of `~~` gave the
code its match so far.

| probe | instructions | now | bytes kept | now |
|---|--:|--:|--:|--:|
| `re-code-assert` | 58,140 | 18,008 | 655 | 0 |
| `re-block` | 36,005 | 11,470 | 405 | 0 |
| `<{ … }>` | 43,537 | 12,095 | 434 | 0 |
| `** { … }` | 111,019 | 16,442 | 1,933 | 0 |
| `{ make … }` | 100,723 | 27,303 | 802 | 0 |
| `:my …;` | 305,709 | 53,486 | 5,947 | 0 |
| `.subst` with an assertion | 148,996 | 48,675 | 1,277 | 0 |
| `.comb` with an assertion | 76,768 | 20,592 | 778 | 0 |
| a grammar's block | 70,296 | 46,146 | 655 | 0 |
| `eval-str` | 39,857 | 4,774 | 557 | 0 |
| an `EVAL` that reads a variable | 49,944 | 5,863 | 688 | 0 |
| an `EVAL` that declares a sub | 91,126 | 92,496 | 2,801 | 2,703 |

Stage 2 exits when no probe is more than 2× slower than Rakudo except those
Stage 3 owns (`try-die`, `map-next-100`, `say-int`, `str-substr-uni`), and
the workload targets at the top are met for `records`, `wordfreq` and
`pipeline`.

---

### 2.8 Two application scripts: a trie and a clustering (done 2026-12-20)

Trie-creation and Find-clusters of the Raku-Application-Benchmarks were the two
scripts Rakudo ran faster. Neither has one dear step: a trie merge and a
distance call each touch a dozen forms that were off the short ways. Billions
of instructions, before and after:

| script | before | after |
|---|---:|---:|
| Trie-creation, the whole script (100,000 words) | 207.1 | 142.4 |
| a trie of 10,000 words | 15.8 | 11.3 |
| clustering 1,000 points, 6 steps | 10.6 | 7.8 |

The forms, for which the short ways now serve:

- a method called on the class itself (`C.m`, `self.m` in a class method),
  found at the call site, run in the light frame and cached by a multi;
- a method with a return type, a `Bool` parameter, a multi's named arguments;
- `my T $x = …`, `T %h` and `T @a` where T is a class; `str` and `num`
  attributes; `%h = %other`; `$obj.name{$k} = …`;
- `so`, `not`, `%h{$k}:exists`, `@a.all ~~ Str`, `Int:D`, `CArray[num64]`.

Left, by price: `CArray[…].new` (10,000–12,000 instructions), a slice by a
WhateverCode (15,000), `for @c[^(*-1)].reverse` (37,000).

Find-clusters starts from random centres with no seed, so its time differs
several-fold from run to run; compare it by a fixed start.

## Stage 3: serious

Each of these changes a design. Each gets its own plan file before code;
this section fixes the goal, the gate, and the order.

### 3.1 Exceptions (X1; row 55)

**Goal:** an exception costs under 20,000 instructions per frame crossed
(667,000 now; Rakudo 2,100), and loop control does not throw.

1. **Loop control without a throw** (do this first; it is the part users
   meet). **Done 2026-12-13 for `.map`, `.flatmap`, `.grep`, `.first` (eager,
   lazy, sub forms) and `%h.values.map`:** `map-next-100` 34.1 Mi → 0.40 Mi,
   `cliffs/next-in-map` 6,826 Mi → 109 Mi (Rakudo 1,312). The flag is on the
   call (`ExecContext::blockLoopCtl`, `BlockLoopCtl` in Interpreter.h), set
   only for a block that says `next` or `last` among its own statements.
   Open: `.classify`, `.categorize`, `.sort` and the other callers of a
   block; `redo` (thrown, and now handled by `.map`); the still-thrown forms
   listed below. The drivers of `.map`, `.grep`, `.first`, `.flatmap`, `.classify`,
   `.categorize`, `.sort` blocks and `for` over a Seq set a one-shot
   "accepts loop control" flag as `loopPhaserCtl` does; `next`, `last`,
   `redo` with no label and no value return through it. Still thrown, until
   each is taught: a labelled `next`, `next VALUE`, a block with
   `NEXT`/`LAST`/`LEAVE` phasers, a `next` inside a nested routine. Gate: `map-next-100` 34.1 Mi →
   ≤ 0.4 Mi; `cliffs/next-in-map` 6,827 Mi → ≤ 700. **Size:** M.
2. **Short call-site tables.** Move the `try`/`catch` regions of `eval`,
   `exec`, `callCallableRaw`, `methodCallInner` into small out-of-line
   functions, so the big functions have no landing pads for the personality
   routine to scan (row 55's analysis). Gate: `cliffs/die-depth` 13,391 Mi →
   ≤ 1,000; `try-die` 267,628 → ≤ 80,000. **Size:** L; it touches the
   hottest functions, so every step runs the whole ops comparison.
3. **`fail` and `try` without C++ unwinding**, if step 2 leaves `try-die`
   above Rakudo: a Failure returned up the walk as a status, thrown only at
   a C++ boundary. Decide after step 2's numbers.

### 3.2 The walk's call and its `$_` (X3; row 1, INTERP-SPEED-PLAN)

INTERP-SPEED-PLAN owns the tree walk. This plan gives it targets taken from
ordinary code, to be reached after tasks 2.1–2.5 have removed the binding
and dispatch share:

| probe (walk) | now | Rakudo | target |
|---|--:|--:|--:|
| `base` | 1,357 | 1,764 | 900 |
| `sub-1` | 3,756 | 2,068 | 2,200 |
| `method` | 4,029 | 1,471 | 2,200 |
| `accessor` | 1,639 | 1,219 | 1,100 |
| `closure` | 5,081 | 2,187 | 2,600 |
| `hash-read` | 3,363 | 3,378 | 2,200 |
| `str-concat` | 7,536 | 2,743 | 3,000 |

The known tasks that move them: `$_` as a slot (task 7), the callee resolved
on the node (B.6), the thread context passed down (row 5), `evalAssign`
quickened (`evalAssignInner` is 14% of `nbody`).

**Started 2026-12-14, at the list methods.** Measured first: a pad slot for
`$_` is worth 200 instructions on a bare block called directly (`block-topic`
4,005 over `closure` 3,804) and was worth nothing on a mapped one, which cost
the same with `$_` as with `-> $x`. The reason was the larger find. A list
method offers its element as the way back for `$_`, and `@a.map(…)` leaves
its invocant for a callee that binds one; a call with either pending took
the general path, so no block that `.map`, `.grep`, `.first` or `.sort` runs,
and no sub called from one, reached the lean lane of task 2.1. A callee
whose bind plan shows it can use neither now declines them (`declinesLent`),
and a sub that is only ever handed over (`.map(&f)`) has its arity decided
when the lane asks, where only a call the program writes used to:

| per element (default lane) | before | after |
|---|--:|--:|
| `@a.map({ $_ * 2 })` | 3,256 | 2,619 |
| `@a.map(-> $x { $x * 2 })` | 3,270 | 2,364 |
| `@a.map({ f($_) })` | 7,246 | 4,038 |
| `@a.map(&f)` | 3,363 | 1,318 |
| `@a.sort(&by)` | 3,227 | 1,310 |

**The `$_` slot, 2026-12-14.** A bare block that only reads its topic
(`BindPlan::topicWrites` clear, which is most of them) binds it in a pad
slot, and a `$_` with no topic binder between it and the block is read from
the slot. A binder is found lexically, and anything the pass does not know
counts as one: a loop or `given` body, the right side of `~~` and
`andthen`, a CATCH, a phaser, an operator outside a list of plain ones.
Under those the read is by name, as before, and a binder's own `$_` sits in
a scope inside the frame or in the frame's name map over the slot.

| per element or call (walk) | before | after |
|---|--:|--:|
| `block-topic` (`$f($i)`, `{ $_ + 1 }`) | 4,012 | 3,728 |
| `closure` (`-> $a { $a + 1 }`), for scale | 3,811 | 3,813 |
| `@a.map({ $_ * 2 })` | 2,816 | 2,529 |
| `@a.grep({ $_ %% 2 })` | 2,674 | 2,389 |
| `@r.sort({ -$_ })` | 2,730 | 2,446 |

A bare block is now cheaper to call than a pointy one, which binds through
its plan. t/siblings/families/a-bare-block-s-topic-is-the-one-in-force.txt.

**The loop variable's slot, 2026-12-15.** What a plain `for` binds once an
iteration, each `-> $x` and the `$_` of a loop that names no variable, has a
slot in the body's own pad, next to the body's `my`s. The loop puts the pad
on the iteration's scope before it binds, and a read in the body is an
index. The topic keeps the slot when the body writes it: the way back to the
element asks the scope with `local()`, which sees the map and the pad. Not
slotted: a loop that binds by a signature, by reference, by unpacking, on a
worker, or as a statement modifier.

| per iteration (walk) | before | after |
|---|--:|--:|
| `for @a { $s += $_ }` | 1,882 | 1,806 |
| `for @a -> $x { $s += $x }` | 1,716 | 1,593 |
| `for 1..N { $s += $_ }` | 1,351 | 1,235 |
| `for @a { my $y = $_ + 1; $s += $y }` | 3,560 | 3,149 |
| `for @a -> $x { my $y = $x + 1; $s += $y }` | 3,385 | 2,926 |
| `for @a.kv -> $i, $v { $s += $i + $v }` | 3,184 | 2,766 |
| `for @a -> $x, $y { $s += $x + $y }` | 1,487 | 1,280 |

A scope with a pad is asked for a name it does not hold at the cost of one
more hash, which `~~` paid three times a match for `$_`; the layout records
where its `$_` is (`PadLayout::topicAt`) and `type-user` is 5,294 where it
was 5,341. t/siblings/families/a-loop-s-variable-is-this-iteration-s-element.txt.

**What a statement costs, 2026-12-15 (measured, nothing changed).** Each
figure is one statement in the body of `for @a -> $x { … }`, on the walk,
counted by single-stepping it (`steps.zsh`, new in the kit); a figure that
ends in 00 is the loop with the statement less the loop without, to the
nearest hundred. The default lane gives the same figures in such a loop. A `for` over an integer Range or a
`while` whose body a kernel takes runs the same stores at 60 to 370.

| statement | instructions | where they go |
|---|--:|---|
| `3` | 277 | `exec` 119, `eval` 59, the block's statement loop 50, `sinkValue` 33 |
| `$y` | 405 | |
| `$y = 3` | 559 | `evalAssign` itself 238, `exec` 79, the literal 64, the block's loop 50, the lock test 38, the store 36, the answer 36 |
| `$y = $x + 1` | 600 | |
| `$s += 1`, `$s++` | 616, 607 | |
| `my $w = 3` | 743 | two hashes of the name 218 |
| `my $z` | 1,110 | `evalVarExpr` 315, two hashes of the name 218 |
| `@q[0] = 3`, `@q` packed Ints | 615 | the packed lane |
| `@q[0] = 3`, any other array | 3,376 | `evalAssignInner` 1,223, `lvalue` four times 717, `evalAssign` 332 |
| `%h<a> = 3` | 3,372 | the same |
| `%h<a> += 1` | 2,900 | (`%h<a>++` is 1,200) |
| `my Int $t` … `$t = 3`, `$t = $x` | 4,924 | `evalAssignInner` 1,356, nine look-ups by name 1,000, `evalAssign` 502 |
| `my Str $t` … `$t = 'b'` | 5,000 | the same; `typed-store-str` in `ops.tsv` |
| `$o.v = 3` (`is rw`) | 4,600 | |
| `@q[1][0] = 3` | 4,700 | |
| `%y = a => 1` | 5,500 | |
| `@y = 1, 2` | 7,900 | |
| `($p, $q) = 1, 2` | 8,000 | `list-assign` in `ops.tsv` |

What the table says:

- **A plain store to a plain scalar has no hot spot.** Its 559 are spread
  over 60 source lines. `evalAssign` spends 54 entering and leaving (it is a
  large function), 60 on three shapes it is not (`&name =`, a List on the
  right, the lane's class), 43 finding the slot, 45 on the lane's guards. A
  handler set once on the node (`Expr::handler`, as a Binary has) would skip
  the first two: about 110 of 559.
- **Every statement pays 129 before its expression runs**: `exec` 79 and the
  block's statement loop 50, of which 30 move a result nobody reads.
- **A store that misses the lane pays 1,200 to 1,400 in `evalAssignInner`
  before it stores.** The function is 3,460 lines, one shape of assignment
  after another, each opening with `opEq(a->op, "=") && a->target->kind == …`:
  98 such tests, a compare of the operator's text each, and an element store
  passes 50 of them on the way down. It also calls `lvalue` three times to
  look before the call that stores.
- **Three everyday stores miss the lane.** An element of an array that is
  not packed Ints, or of any hash: 3,376 against 615. A `my Int $t` given
  anything but an Int op of two Ints (`$t = 3`, `$t = $x`, `$t = f()`), and
  every `my Str`, `my Num`, `my Bool`: 4,924 against 559 (`intTypedStore`
  answers `=` only through the fused Int store).
- **A declaration hashes its name twice** (`Env::local`, `Env::define`: 109
  each), and the loop variable once an iteration, with the slot known to the
  node.

In the order of what a fix would return: the typed scalar store (4,300 of
4,924; done the same day, below), the element store (2,500 of 3,376; done the same day, below), `%h<k> op= v` (1,700 of 2,900; done 2026-12-16, below),
the declaration by slot (200 of 743 and of 1,110), the scalar store's
handler (110 of 559), the unread result (30 a statement). List assignment
and `@y = …` are larger than any of these and were not looked into.

**The typed scalar's store, 2026-12-15.** A plain `=` to a `my Int`, `my
Str`, `my Num`, `my Rat` or `my Bool` scalar now stores on the assignment
lane. The lane evaluates the right side once; a value that is plainly of
the declared type (no mixin, no enum, no allomorph, no subclass) is stored
there. Anything else is held (`ExecContext::heldRhs`) and the full path is
entered with it, so the full path alone still decides what a typed scalar
takes and what it says when it refuses: `rhsOf` hands the held value to
whichever of its 46 evaluations of the right side comes first. The pad's
layout carries the declared type as a code (`PadLayout::typed`), and the
declaration's own lane (`my Str $y = 'a'`) reads the same code.
`RAKUPP_TYPEDSTORE_CHECK=1` (or a file's path) reports a plain verdict the
value's own type name contradicts, and a held value the full path never
asked for; both logs are empty over the gates.

Instructions an iteration of `for @a -> $x { … }` on the walk, the loop's
827 included:

| statement | before | after |
|---|--:|--:|
| `$y = 3`, `$y` untyped | 1,387 | 1,386 |
| `my Int $y` … `$y = 3` | 5,820 | 1,478 |
| `$y = $x` | 5,968 | 1,627 |
| `$y = $x.abs` | 6,595 | 2,253 |
| `$y = $x + 1` (the fused store, as before) | 1,507 | 1,514 |
| `$y += 1` | 1,450 | 1,455 |
| `$y = Nil` (held, then the full path) | 4,593 | 5,143 |
| `my Str $y` … `$y = 'b'` | 5,754 | 1,490 |
| `$y = "v$x"` | 7,325 | 3,062 |
| `my Num $y` … `$y = 2e0` | 5,755 | 1,478 |
| `my Bool $y` … `$y = $x %% 2` | 5,822 | 1,683 |
| `my Rat $y` … `$y = $x / 3` | 6,879 | 2,615 |
| `my Str $y = 'a'` | 7,607 | 2,180 |
| `my Num $y = 1e0` | 7,601 | 2,144 |
| `my Bool $y = $x > 2` | 7,641 | 2,412 |
| `my Int $y = $x` (on its lane already) | 2,199 | 2,209 |

A `my Str $s` that grows by `$s = $s ~ $x` appends in place as an untyped
one does: 80,000 rounds over an array were 28.2 G instructions and are
0.19 G (the full path copied the string each round).

Not done: a value that is not plain pays the hold, 550 more than before
(`$y = Nil`); a typed declaration whose right side is a call, an
interpolation, or a Bool or Rat literal is still on the full path
(`my Str $y = "v$x"` 9,179, `my Bool $y = True` 7,442, `my Rat $y = 1.5`
7,671); a bare `my Int $y;` is 3,780 against 1,914 for `my $z;`.

**The element store, 2026-12-15.** A plain `=` into one element of an array
or a hash now has a lane of its own (`elemStoreLane`): `@a[$i] = v`,
`%h{$k} = v`, `$h<k> = v`, `@!a[$i] = v`, and an element of an element,
`@m[$i][$j] = v`. It takes a container with nothing about it that a store
asks (no default, shape, lazy source or key type; no element type but the
five of the typed store) and a key that is a Str or an Int. Each side is
evaluated once, in the order the full path has: a call's key first, since it
may name a slice, any other key after the right side. The container is looked
up when both have run. What turns out not to be plain by then goes to the
full path with the value held (`heldRhs`) and the key parked.

Instructions an iteration of `for @a -> $x { … }` on the walk, the loop's
827 included (`$y = 3` is 1,385):

| statement | before | after |
|---|--:|--:|
| `@q[0] = 3` | 4,211 | 1,710 |
| `@q[$i] = $x` | 4,530 | 2,072 |
| `@q[$n++] = "a"` (an append) | 4,597 | 2,308 |
| `@q[0] = f($x)`, `@q` packed | 6,776 | 4,343 |
| `%h<a> = 3` | 4,209 | 1,707 |
| `%h{$k} = $x` | 4,527 | 2,085 |
| `%h{"k$x"} = 1` | 6,201 | 3,982 |
| `%h{$k.uc} = 1` | 5,508 | 3,002 |
| `%h<a> = [1, 2]` | 5,383 | 2,977 |
| `my Int @q` … `@q[0] = $x` | 5,562 | 2,082 |
| `my Int %h` … `%h<a> = $x` | 5,429 | 2,085 |
| `$h<a> = 3` | 4,207 | 1,707 |
| `@q[1][0] = 3` | 5,515 | 1,654 |
| `%h<a><b> = 3` | 7,863 | 1,956 |
| `$o.m($x)`, which does `%!h<a> = $x` | 8,847 | 5,752 |
| `@q[0] = Nil` | 4,672 | 1,959 |
| `@q[0] = 3`, `@q` packed Ints (on its lane already) | 1,417 | 1,420 |
| `my int8 @q` … `@q[0] = 3` (refused) | 5,687 | 5,889 |
| `$h<a> = True` on a SetHash (refused) | 3,312 | 3,507 |
| `@q[0] = 3`, `@q is default(5)` (refused) | 5,248 | 5,629 |

A container the lane does not take pays 200 to 380 for having been asked.

Not done: a store past the end that leaves a gap, a container that has to
be vivified first (`%h<new><b> = 3`) and any store while worker threads run
go the full way.

**`%h<k> op= v` (done 2026-12-16).** The same lane for an `op=`
(`Interpreter::elemOpLane`): `+ - * / % ~ ** +& +| +^ +< +> min max div mod`
and `// || &&`, on what the store's lane takes as a container and a key.
Instructions an iteration of `for 1..N { … }` in a routine, the loop's own
690 included, on the tree walk (the first row's loop is a kernel otherwise):

| body | before | after |
| --- | ---: | ---: |
| `%h<a> += 1` | 4,728 | 2,197 |
| `%h<a> += 1e0` | 4,769 | 2,421 |
| `%h<a> ~= "x"` | 4,627 | 2,356 |
| `%h<a> //= 1` | 3,982 | 2,004 |
| `%h<a> max= 1` | 4,745 | 2,799 |
| `%h<a> /= 1` | 5,616 | 3,159 |
| `$h<a> += 1` | 4,724 | 2,195 |
| `%h<a><b> += 1` | 6,137 | 2,443 |
| `my Int %h` … `%h<a> += 1` | 5,829 | 2,252 |
| `my Int @a` … `@a[1] += 1` | 6,053 | 2,582 |
| `$b<a> += 1`, a BagHash | 4,113 | 2,963 |

An object on either side, an enum, a Duration, a bound element, a result the
container's type refuses, an index past the end and any `op=` while worker
threads run go the full way.

A compiled `op=` held the element's place while its right side ran, which
may grow or clear the container. It now runs the right side first and looks
the element up after (`RtElemOp`), unless that side is plain arithmetic over
variables, which keeps the old shape and its speed. `%h<a> += f($i)` with an
`f` that answers its argument costs about 360 instructions more an iteration;
`%h{$k} //= v` on a key that is there costs 250 less.

What is left of this task, in the order the numbers give: a bare block
that writes its topic keeps the name map and the general path, and so do a
block that says `next` and a WhateverCode; the loop still binds through
`Env::define`, one hash of the name an iteration in a body that declares
(a store straight into the slot needs lines `execForStmt` does not have:
it is one under its ceiling); the `$_` of a `given` body is still a name;
`sub-1`, `closure` and `method`
have not moved (3,839, 3,811 and 4,070 on the walk), and their profile is
flat: `callPlainSub` 13%, `eval` 8%, `evalAssign` 6%, the thread-local read
4%, no line above 3%. The walk lane also pays 65 instructions a call for a
kernel trial that `RAKUPP_NO_KERNELS=1` makes fail (`closure` is 3,744
without the switch), which the targets above should be read with.

(The first cut compared a mapped bare block's topic with its element, 60
instructions, because the way back for `$_` was also what itemized an Array
held in an Array's slot. The same day the store took that over: what goes
into an element is stored as the item it is, `elementItem`, and the compare
is gone. t/siblings/families/an-array-s-element-is-an-item.txt.)

And one question for KERNEL-PLAN and OBJECT-KERNEL-PLAN, with task 0.5's
report as its instrument: the kernels refuse all seven workloads. Either the
kernel vocabulary grows toward them (an array of objects, a call to a
non-kernel sub, `~~`), or the effort goes to the walk. The numbers in §2.1
of the review argue for the walk first: it is what every program runs.

### 3.3 Output (X4; TEXT-PLAN T1)

1. The buffered branch appends to a byte buffer instead of rebuilding a Str
   (`Builtins.cpp:5313`). Gate: `fh-say` 34,332 → ≤ 12,000.
2. `say`/`put`/`print` to a handle format into the handle's buffer with no
   intermediate Value. Gate: `say-int` 26,667 → ≤ 10,000.
3. The maintainer's decision below on standard output to a regular file.

### 3.4 Threads (X2's remainder; PARALLEL-PLAN P4)

`start`, `.hyper`, `.race` and timers run on the pool that continuations
already use; timers on one heap with one waiting thread. Gate: `start` 134k
instructions a task → ≤ 40k; 1,000 pending `Promise.in` use one thread.

### 3.5 Hash keys and key lists (X6; row 50)

Keys held as shared Str bodies; `.keys`, `.kv`, `.pairs`, `for %h` as views
that walk the table. Gate: `scaling hash-keys-head` → ≤ 12;
`hash-keys-100` 180,003 → ≤ 60,000; `hash-kv-100` 329,197 → ≤ 120,000, ≤ 2
mallocs. **Risk:** iteration while the hash is modified; today's snapshot
makes that safe by accident. Needs its own plan.

### 3.6 Object size (X7; OBJECT-SLOTS-PLAN)

Gate: `mem.zsh object-2attr` 353 → ≤ 200 bytes, `object-5attr` 612 → ≤ 300.

### 3.7 Grammar set-up and gather (X5)

GRAMMAR-SPEED-PLAN: `.parse` fixed cost 34,000 → ≤ 10,000 instructions
(pooled matcher state, hooks built once per grammar). `take`: `ExecContext`
behind a pointer, 7,800 → ≤ 3,000. Both are headroom, not losses; last.

### 3.8 Recursion to a million levels (review §6.2)

**The target is 1,000,000 levels** of plain recursion, for a sub, a method, a
multi and a closure, on the default lane and on the walk, with no flag.
Rakudo runs a million of each in 2.2–2.8 s and 1.05–1.26 GB. Today
(`./stack.zsh`, [results/stack.tsv](../findings/perf-review-2026-12/results/stack.tsv)):

| shape | stack a level, walk | stops between | what stops it |
|---|--:|--:|---|
| `sub d($n) { $n == 0 ?? 0 !! 1 + d($n - 1) }` | 10,358 B | 99,000 and 100,000 | the counter |
| the same sub on the default lane (a kernel) | 80 B | 99,000 and 100,000 | the counter |
| a sub with a block body and a `my` | 11,561 B | 80,000 and 99,000 | the stack |
| a closure in `&d` | 12,330 B | 80,000 and 99,000 | the stack |
| a multi | 16,285 B | 49,000 and 60,000 | the counter: it counts two guarded frames a level |
| a method | 22,838 B | 40,000 and 49,000 | the stack |

Two things hold the depth, and they happen to meet at the same place:

- **A constant**, `d > 100000`, at `InterpreterCore.cpp:7772`, repeated as
  `depthLeft = 100000 - …` at `IntKernel.cpp:4479` and `:4910` and as
  `depth = 100000` in the code `--exe` emits (`Codegen.cpp:6491`).
- **The stack.** The program thread has 1 GiB (`Runtime.cpp:178`), the guard
  keeps 2 MiB of it, and a level of the walk takes 10–23 KB of C++ stack. So
  the stack alone ends a sub at about 103,000 levels and a method at 46,900.
  A million levels in 1 GiB would need 1,070 bytes a level.

Where a level's bytes are (`./frames.zsh`,
[results/frames.txt](../findings/perf-review-2026-12/results/frames.txt)):

| function | bytes | in a sub level | in a method level |
|---|--:|:-:|:-:|
| `methodCallInner` | 11,280 | | × |
| `evalBinary` | 3,344 | × | × |
| `evalCall` | 2,160 | × | |
| `invokeMethod` | 1,744 | | × |
| `methodCall` | 1,552 | | × |
| `exec` | 1,520 | × | × |
| `eval` | 944 | × twice | × |
| the rest | | 1,008 | 1,952 |
| **a level** | | **9,920** | **22,336** |

A few very large functions keep every local of every case in one frame. That
is the same shape task 3.1 step 2 works on from the other side (their
call-site tables), so the two share their first move.

Steps:

1. **The constant stops being the limit.** The stack test becomes the guard;
   the counter stays as a backstop far past the target, and counts so that a
   multi level is not two (or sits at 4,000,000 guarded frames). The four
   sites move together. This alone gives the kernel-taken recursion its
   million (80 MB of stack). Gate: `stack.zsh` `sub`/`interp` reaches
   1,000,000. **Size:** S.
   **Done 2026-12-14:** the count is `kCallDepthBackstop`, 4,000,000
   guarded frames, in the frame guard, the two kernel entries and the
   kernels `--exe` emits (which had no stack test and now have the
   interpreter's). On the default lane `sub` and `sub-block` reach
   1,000,000 (23 ms and 86 MB; 70 ms and 437 MB); a multi goes from 49,000
   to 60,000, where the stack ends; the rest are where the stack already
   stopped them. `results/stack.tsv` holds the table after this step. Found
   on the way: a routine compiled by `--exe` has no recursion guard outside
   its kernel, and a runaway one ends in SIGBUS (so before this step too).
   Fixed the same day: a compiled routine tests the stack on entry
   (`rtStackGuard`), at 15 instructions a boxed call on Darwin, 2 a level
   of a native routine, and one fewer than this step had left on a kernel's.
2. **Small frames on the recursive path.** The cold cases of `evalBinary`,
   `evalCall`, `exec`, `methodCallInner`, `invokeMethod` and `methodCall` move
   into out-of-line functions, so the part that recurses holds only what it
   uses. Targets, which are estimates until the first function is done:
   `methodCallInner` 11,280 → ≤ 600; `evalBinary` 3,344 → ≤ 500; `evalCall`
   2,160 → ≤ 700; `exec` 1,520 → ≤ 500. Gate: `stack.zsh` bytes a level on
   the walk, `sub` 10,358 → ≤ 3,000, `closure` 12,330 → ≤ 3,500, `multi`
   16,285 → ≤ 4,000, `method` 22,838 → ≤ 4,000; no probe of `ops.zsh` rises
   (a smaller frame should lower a few). With 1 GiB that is already 260,000
   to 350,000 levels. **Size:** M–L, with 3.1 step 2.
3. **Room for the rest.** At 3–4 KB a level a million levels are 3–4 GiB of
   stack, and the walk will not get near Rakudo's 1.1 KB a level while it
   recurses through `eval`. Two ways, the choice is the maintainer's
   (decision 2 below):
   - the program thread reserves 4 GiB on 64-bit hosts instead of 1. The
     reservation is virtual and pages are committed as they are touched;
     `--stack-size` and the fallback for a refused reservation exist. To
     check first: Linux with strict overcommit or a `ulimit -v`, Windows'
     reserve, and that nothing sizes a table from the stack size;
   - or the walk continues on a fresh stack segment when the test fires.
     The stack-swapping that continuations use is there
     (`InterpreterOperators.cpp:1581-1622`). Depth is then bounded by memory
     and not by one reservation, and a worker thread (256 MiB,
     `Interpreter.h:4743`) and an embedded interpreter get the same depth.
     Needs its own plan.
   Gate: `stack.zsh` reaches 1,000,000 in all five shapes on both lanes, in
   no more than Rakudo's time (the walk does 99,000 levels in 0.15 s today).
   Peak RSS at a million levels is reported, not gated: ≤ 4 GB expected
   against Rakudo's 1.1–1.3.
4. **A runaway recursion still reports quickly.** `sub f { f() }; f()` is
   the common deep recursion, and the guard is something we have over
   Rakudo: we report after 2.5 s and 50 Gi, Rakudo runs the same program
   for 20 s into a 74 GB footprint before it stops. Nearly all of our 2.5 s
   is the exception unwinding 100,000 levels (X1), so ten times the depth
   would be ten times the wait. Gate: the report within 3 s at the new
   depth. This makes **3.1 step 2 a precondition of steps 2–3 here**. Step 1
   may land alone: a runaway recursion in a kernel is handed to the walk,
   which still ends where its stack ends today.
5. A test in `t/` for a million levels of each shape, and the `:known`
   entries of 0.2 extended with a depth shape.

Not covered by the target: the small targets (wasm, Arduino) and a thread
whose stack the host chose keep following the stack they are given, as the
guard does now.

---

## The order

If one session at a time works on this:

1. Stage 0 whole (a day's work; 0.1 first).
2. 1.1 (the tokenizer), 1.2 (hash churn), 1.3–1.4 (readers), 1.5 (Channel):
   the five that are 4–13× behind Rakudo on a whole program.
3. 3.1 step 1 (`next`/`last` in blocks): the 79×.
4. 2.1 (bind plan): the most probes for one design.
5. The rest of Stage 1, by the table.
6. 2.2, 2.3, 2.5, then 2.4 as a steady background.
7. 2.6, 2.7 with TEXT-PLAN.
8. Stage 3's remainder, each behind its own plan. 3.8 step 1 (the recursion
   constant) can go at any time; its steps 2–3 follow 3.1 step 2.

Tasks that can run in parallel sessions without sharing a file: 1.1 with
1.2 with 1.5 with 1.11–1.12 (`Regex.cpp`) with 1.19 with 1.21.

## Decisions that are the maintainer's

1. **Standard output to a regular file**: block-buffered again, or one
   `write` per `say` as now (X4)? The pipe and the terminal are not in
   question.
2. **How the recursion target is paid for.** The target is decided
   (2026-12-12): a million levels, task 3.8. Open is its step 3: a 4 GiB
   reservation for the program thread, or stack segments.
3. **Where the next kernel effort goes** (3.2): wider kernels or a cheaper
   walk.
4. **Module precompilation off by default** (row 22): the review measured a
   warm load at half a cold one; unchanged by this plan.

## Not in this plan

- Native-typed numeric kernels and `--exe`: the 2026-11 review and its
  plans.
- Refcounting, the size of `Value` (VALUE32-PLAN; the 32-byte floor stands).
- Read during the review and plausible, but not measured well enough to set
  a target, so left for a later pass: `.trans` with many keys, the
  string-keyed internals of Supply (5,600 instructions per emitted value),
  the AST torn down node by node at exit (4.7% of `-c`), `META6.json`
  re-read on every `use`.
