# Plan: Foresight, walking the tree less and computing less

*Written 2026-12-20 at 5.12.0-133-g4c0eb8aa (a modified tree), before any
engine code. It joins two questions: how to get hot code off the tree walk, and
whether a program's output can be known without running all of it, as a language
model continues a text. Figures marked **today** were taken on an Apple M4 with
a load average of 5 to 8, so instruction counts are firm and times are not.*

**Status: R0 has been run and says go** (2026-12-20): `nbody` fell from 12,708 Mi
to 2,615. The code is on the branch `claude/register-tier-trial`, not on main.
Nothing else is built, and R or Echo is not decided. In short:

- **The register tier is the main work.** It can reach what ordinary programs
  spend their time on. Its trial on `nbody` passed.
- **Knowing the answer reaches much less than it promises.** Of 694 loops in the
  corpus, 3 have a closed form. Of 1,391 programs that take no input, 22 use
  more than 50 ms. Two small opt-in pieces are worth building, and the rest is
  not.
- **They share one thing**, a set of facts about each routine: what it can touch,
  what types it sees and which variables escape.

---

## What is proposed

| part | what | size | for whom |
|---|---|---|---|
| **R** | a register tier for loops, blocks and routines | XL | every program with hot code |
| **A1** | a cheap key for `is cached`, and a lint hint that suggests the trait | S–M | recursive pure subs |
| **A2** | `--exe` that stores a closed program's output | M | generators, tables, demos |
| not built | closed forms for loops, automatic caching, guessed output | | |

## What was measured

### The tree is not the cost, the values are

`tools/ir-boundary.cpp` and `tools/dispatch-probe.cpp`, rebuilt **today**:

| | August | today |
|---|--:|--:|
| size of `Value` | 376 bytes | 32 |
| choosing the next instruction | 0.28 ns | 0.57 ns |
| handing one node back to the walk | 11.2 ns | 0.7–3.7 ns |
| nodes that must be lowered to break even | 42% | 3–14% |

| the probe's loop `k1` | ns an iteration |
|---|--:|
| a lean tree walk | 51.7 |
| the same, each node a small handler | 36.6 |
| the same, integer operations fused | 14.7 |

- Flat instructions are still not a reason by themselves.
  [IR-EXPERIMENT.md](../experiments/IR-EXPERIMENT.md) stands: dispatch is about
  1% of a node visit. What it named as the one reason to come back is **typed
  registers**, and that is what this plan builds.
- A partly lowered program was the obstacle in August. It no longer is.
- The break-even figure flatters the tier, because the probe still charges the
  walk for two name look-ups that pads removed.
- Probes promise more than the engine gives. Handlers promised 24–37%, and their
  first version gave 1.1%
  ([INTERP-SPEED-PLAN.md](INTERP-SPEED-PLAN.md), task 8).

### Why the fast tiers miss ordinary programs

The seven workloads of the
[December review](../findings/PERF-REVIEW-2026-12-12.md), asked **today** with
`tools/kernel-report.raku` and `--cnp=verbose,stats`:

| workload | loop kernels | `--cnp` |
|---|---|---|
| `nbody` | `@b` holds neither Ints nor Strs | a nested `for`; assignment to a non-variable |
| `wordfreq` | prefix `^` | prefix `^` |
| `tokenizer` | `~~`; a call to `peek` | `~~`, `\|` |
| `testfile` | a call to `is` | an array literal |
| `records` | nothing to decide | one loop compiled, never entered |
| `pipeline`, `grammar-ini` | nothing to decide | no loop examined |

Two causes. **One unknown construct refuses a whole loop**, and **work done in
the blocks of `.map`, `.grep` and `.sort` is never looked at**. The corpus has
415 calls of such methods and 582 `for` loops, so the second matters as much as
the first.

### The most the tier could give

If the tree walk and the call protocol cost nothing at all, by the review's
profiles of 12 December (some of that cost has gone since):

| | walk + calls | at most |
|---|--:|--:|
| `nbody` | 56.4% | 2.3× |
| `pipeline` | 46.0% | 1.9× |
| `wordfreq` | 32.3% | 1.5× |
| `records` | 25.3% | 1.3× |

Value copies and arithmetic come on top where they become unboxed. Strings,
hashes, the allocator and method look-up stay with
[BOTTLENECK-PLAN.md](BOTTLENECK-PLAN.md).

### How often an answer could be known

Counted **today** from the parse trees of raku-corpus and `examples/`: 1,918
programs, 2 of which did not parse
([the scripts](../findings/foresight-2026-12/)).

| | count |
|---|--:|
| loops | 694 |
| … over a Range, only adding to or stepping scalars | **3** |
| named subs, a multi counted once | 555 |
| … pure by a rough syntactic rule | 129 |
| … pure and recursive | 17 |
| … pure and calling themselves from two places or more | **1** |
| programs that take no input (no files, arguments, clock, random numbers, threads or modules) | 1,391 |
| … of those that ended within 3 s, using over 50 ms of CPU | **22** of 1,388 |

The median program that takes no input uses 6.6 ms of CPU, and an empty one took
5.0 ms of wall time in the review. The corpus is one author's, and much of it is
teaching material. Application code will have more loops and fewer programs
without input.

### What remembering costs

Instructions, **today**:

| | kernels on | kernels off |
|---|--:|--:|
| `fib(32)` | 691 Mi | 21,125 Mi |
| `fib(32)`, `is cached` | 35 Mi | 35 Mi |
| one call of a small sub | 100 | 2,790 |
| one call of it answered from the cache | 7,370 | 6,160 |

`is cached` turns an exponential program into a linear one. For a small sub it
more than doubles the cost of a call, because `callCached` builds the `.gist` of
the arguments as its key. **Caching pure subs automatically would slow most of
them down.**

---

## Part R: the register tier

`--cnp` already has most of what this needs: registers that hold a raw integer,
a double, a Bool, a small Rat or a boxed `Value`, each with a tag; a linear
instruction list; and calls that go out to the interpreter and come back. The
tier is that, extended. It is not a third engine.

### The design

1. **An unknown construct costs itself, not its loop.** Every `fail(…)` in the
   lowering that concerns one expression becomes an instruction that writes the
   variables back, evaluates the node on the walk and reloads them. Calls
   already work this way. A construct that takes over control (a phaser, a
   `gather`) still refuses.
2. **A wrong guess costs one operation.** Types are predicted from what the
   registers hold on entry. If a tag does not match, that operation takes its
   boxed half and carries on. Nothing is undone or run twice, so a type that
   changes halfway through a loop needs no recovery.
   *This is the sound form of "predict the continuation": guess, check, and pay
   little when wrong.*
3. **Only variables that nobody else can see live in registers.** One that a
   closure captures, `:=` binds, an `is rw` parameter takes or `EVAL` can name
   stays in its container and is read there.
4. **The entry is a loop, a block or a routine.** Arguments go from the caller's
   registers to the callee's, with no list and no scope in between.
5. **One lowering, two ways to run it:** stencils where there is a table for the
   platform, and a portable interpreter of the same instructions elsewhere
   (Windows, OpenBSD, the browser).

### Phases

**R0: the trial.** On a branch. Lower the inner loops of `nbody`: the nested
`for`, an element of an array of objects, reading and writing `$bi.x`. Use
instruction 1 for what is left.

- *Go on if* `nbody` falls from 12,688 Mi to 4,000 or less with identical output.
- *Stop if* it stays above 8,000. That is BOTTLENECK-PLAN's target for the walk
  alone, so a tier would not be worth having.
- *In between*, the maintainer decides.

**The result: go.** Run 2026-12-20 on `claude/register-tier-trial`, cut from
c17c4b21. The new lane is still behind `--cnp`.

| `nbody` | instructions | CPU |
|---|--:|--:|
| the walk, and `--cnp` before | 12,708 Mi | 0.96 s |
| `--cnp` with R0 | **2,615 Mi** | 0.18 s |
| Rakudo 2026.11, start-up included | | 1.46–1.51 s |

| instructions an operation | walk | R0 |
|---|--:|--:|
| `$o.x` read | 1,432 | 300 |
| `$o.x += 1e0` | 4,805 | 705 |
| `@a[1]`, an object | 4,293 | 479 |
| `sqrt(2e0)` | 2,074 | 53 |

- **About 1,200 of the 2,615 Mi is `.advance(…) for @b`**, which runs on the walk
  by instruction 1. R3 is what would lower it.
- **Most of the rest is finding an attribute by the hash of its name**, at every
  access. A slot index kept at the site would remove it. It was not tried.
- **Part of the gain is the walk's own slowness.** Without its four attribute
  stores `nbody` costs the walk 7,195 Mi and the tier 1,749. A faster store on
  the walk would narrow the gap, and would reach every program.
- **No other workload moved.** `records`, `wordfreq`, `pipeline`, `grammar-ini` and
  `tokenizer` are within 1% of the walk: their hot code is no loop the tier
  takes. R1 and R2 have to earn that; R0 says nothing about it.

Two refusals at entry hid the lowering until they were made exact: a sub's own
parameter counted as a mention of an outer variable of that name (`src/Pads.cpp`,
which the default lane uses too), and a `for` kernel's loop variable counted as
shared, so **no counted `for` with a call in its body had ever entered a kernel**.
Lifting the second exposed a wrong answer in the old call path, which the gate
caught (`concurrent-output.raku`); it is fixed, with cases.

Gates: the tier-up gate 1,834 programs agreeing, 0 differing, 16 skipped by name;
`t/run.raku` 2,532 of 2,532; Roast 1,424 files, its one failure
(`S17-procasync/stress.t`) passing when run alone. Only arm64 on macOS was built,
and the lane with the stencils off does not exist yet.

**R1: no construct refuses a loop by itself.** Instruction 1 in general, behind
`--cnp`. *Done when* the reasons in the table above are gone, the cost of a
hand-back is measured inside the engine, and no program of the kit retires more
than 3% more instructions than on the walk. A loop made mostly of hand-backs is
left on the walk.

**R2: blocks of list methods.** `.map`, `.grep`, `.first`, `.sort`, then
`.classify`. A block is entered once an element, so entering has to be cheap: its
checks are made once for the whole list where nothing can change them. *Done when*
`pipeline` retires 3,500 Mi or less (4,876 today).

**R3: calls.** Subs and methods with a register frame, for callees with plain
positional parameters; every other call goes out as it does now. *Done when*
`fib(32)` with the kernels off retires 4,000 Mi or less (21,125 today) and the
`method` probe is level with Rakudo.

**R4: everywhere, and on by default.** The portable interpreter, x86-64, and the
conditions [CNP-PLAN.md](CNP-PLAN.md) sets for P4. Then see which loop kernels in
`IntKernel.cpp` the tier has made unnecessary.

The figures in R0, R2 and R3 are targets, not predictions.

### Beside Echo

[ECHO-PLAN.md](ECHO-PLAN.md) goes for the same hot loops by recording the
interpreter's own machine code. **Only one of the two should be built.**

| | register tier | Echo |
|---|---|---|
| a second copy of Raku's rules | yes, one for each instruction | no |
| warm-up | about 15 µs a kernel (measured for `--cnp`) | seconds in the prototype, 5 ms aimed at |
| `nbody` | 130,000 instructions a step, against 634,000 (R0) | 252 instructions a step, against 612,941 |
| Windows, the browser | yes, through the portable interpreter | the browser never |
| a mistake shows as | a wrong answer, which a gate can see | possibly damaged memory |

R0 and Echo's phase 0 both end in a number for ordinary loops. Do both, then
choose.

## Part A: knowing the answer

### A1. `is cached` at a fair price

1. **A key without text.** A call with one or two plain Ints looks in a table
   keyed by the numbers. Anything else keeps the gist: an enum, a mixin, a
   native, an allomorph, a Str. What the cache tells apart must not change.
   *Done when* a hit costs less than the plain call of 2,790.
2. **A lint hint.** `--lint` says when a pure sub calls itself from two places or
   more: "`fib` repeats its own work; `is cached` would remember it". It
   advises and changes nothing.

Automatic caching is not proposed. One sub of 555 has the shape that gains, a
cache keeps its values for the whole run, and most subs would get slower.

### A2. A program whose output is already known

`rakupp --exe --known prog.raku -o prog` (the name is provisional) runs the
program while it is being compiled, and stores its standard output, its standard
error and its exit status. The binary prints them. For most programs that saves
nothing. For the few that compute for a second and print a page, it takes away
all of the waiting.

- **Purity is checked by running, not by reading.** The build refuses, and says
  why, if the run touches a file, the environment, the arguments, standard input,
  the clock, random numbers, a process, a socket, native code or a thread.
  `src/Sandbox.h` already checks the places that reach outside; input, the
  clock, random numbers and threads need a check of their own.
- **What else can differ is refused too:** object addresses (`.WHERE`, a default
  `.WHICH`), and `$*VM`, `$*KERNEL` and their like. The order of an unsorted hash
  is the one to settle first.
- **Limits:** 10 s and 16 MB of output by default. A program that does not end
  within them is refused, not guessed at.
- **Never automatic.** The build runs the program, and that has to be asked for.

*Done when* 100 closed corpus programs print the same bytes and give the same
exit status as under plain `--exe`, and one probe for each forbidden touch is
refused.

## The facts both parts need

One pass over a routine records, on the tree, what several engines work out for
themselves today ([INFER-PLAN.md](INFER-PLAN.md) has the wider design):

| fact | R | A1 | A2 |
|---|---|---|---|
| which variables escape | registers or containers | | |
| what it can touch: nothing, its arguments, the outside | what must be written back before a call | the lint hint | an early refusal |
| the types seen or declared | the predicted tag | the key | |

`isPureMethod` in `Cnp.cpp` and `sideEffect` in `IntKernel.cpp` are two partial
answers to the second row. They move here first. Purity is lost when an operator
is redefined, a routine is wrapped or a class is augmented, so a fact carries the
guards that the kernels already use.

## Order

1. R0, and A1 step 1 beside it: they share no file.
2. Echo's phase 0, if it is wanted, then the choice between R and Echo.
3. The facts pass, R1, then A1 step 2.
4. R2, R3, R4.
5. A2 at any time. Nothing depends on it.

BOTTLENECK-PLAN stays the main line. It helps programs of every length, and a
cheaper runtime makes every hand-back cheaper too.

## Gates

The rules of BOTTLENECK-PLAN apply (a task starts with its number, instructions
decide, no probe worse by 3%). Besides them:

- **Three lanes, one output:** the walk, the tier at threshold 0, and the tier
  with its stencils off, over `t/jit/run.raku`, then Roast and the corpus.
- **Something must really run in the tier.** The suite names loops, blocks and
  subs that have to be compiled, so a new refusal fails a test.
- **Programs that change their mind:** Echo's six (an Int that outgrows 64 bits,
  an Int that becomes a Str, a late key, a subclass that overrides the method).
- **Sibling probes** for each lowered construct, by [FIXING.md](../FIXING.md),
  user classes and redefined operators included.
- **The tier off costs nothing:** `tools/walk-guard.raku` unchanged.

## Risks

- **A second copy of the rules drifts from the first.** This is the price of
  choosing R. The boxed half of every instruction calls the interpreter's own
  routine, so only the fast half is new, and the gates compare the two.
- **The write-back eats the gain.** A loop that hands back every other node
  writes its variables out each time. R1 measures it, and writes only those the
  node can see once the facts exist.
- **A variable seen by somebody else is kept in a register.** The answer is then
  silently wrong. When the pass is not sure, the variable escapes.
- **Benchmarks stop meaning anything.** A stored or remembered answer measures
  nothing, so A2 and `is cached` stay out of every published table.

## Considered and not proposed

| idea | why not |
|---|---|
| closed forms for loops | 3 loops of 694, and `[+] 1..10**15` already answers at once |
| a model that guesses the output | it can be wrong, and checking it costs a run |
| proving in advance what a program prints | impossible in general; A2 runs it instead |
| plain bytecode for its own sake | dispatch is about 1% of a node visit |
| the compiler, or the walk, in assembler | the cost is the amount of work: 1,357 instructions an iteration on the walk against 31 in a kernel, both from the same C++ compiler |
| graphics cards | Metal has no 64-bit float, and a round trip costs about 0.2–0.5 ms |

## Decisions that are the maintainer's

1. **What follows R0**, which passed: R1 at once, or Echo's phase 0 first.
2. **R or Echo**, after both trials.
3. **Whether A2 is wanted at all.** It is cheap and pleasant to have, and few
   programs gain.
4. **The name of A2's flag.**

## Repeating the counts

```bash
K=docs/dev/findings/foresight-2026-12; mkdir -p /tmp/empty
python3 -I $K/census.py build/rakupp /tmp/empty /tmp/closed.txt ~/raku-corpus examples
python3 -I $K/cputime.py build/rakupp /tmp/closed.txt /tmp/empty     # runs them
```

The cost of remembering: `/usr/bin/time -l` on 200,000 calls of
`sub f(Int $n) { ($n * 31 + 7) % 1000 }` with `$i % 50`, with and without
`is cached`, less the same loop without the call. `fib(32)` is the whole program.
