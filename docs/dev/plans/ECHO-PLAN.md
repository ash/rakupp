# Plan: Echo, compiling a hot loop from a recording of the interpreter

*Written 2026-12-17 at v5.12.0-113-g2052f6bd, before any engine code. It follows
from [PERF-REVIEW-2026-12-12.md](../findings/PERF-REVIEW-2026-12-12.md) and
offers a third answer to decision 3 of [BOTTLENECK-PLAN.md](BOTTLENECK-PLAN.md),
"wider kernels or a cheaper walk". The measurements come from a throwaway
prototype attached from outside to a release build of v5.12.0-106 on an Apple M4
(macOS 26.6.2). "The walk" is the interpreter without its kernels;
"instructions" are instructions retired; Rakudo is 2026.11, which has no JIT on
arm64 macOS.*

*Updated 2026-12-21, for `pipeline` and `records` only. Both have become much
cheaper since, so their rows were measured again at v5.12.0-138-gc17c4b21.
`pipeline` lost 43% of its instructions when `.sort` learned to ask its block as
rarely as Rakudo's does (`2cd1812b`). `records` lost 33%, most of it when a
class named like a core type, its `Order`, became as fast as any other
(`d8caeb4a`). The other workloads were not measured again; none of them has
moved by more than 11%. The eight loops are as they were measured.*

**Status: an idea with a working prototype. Nothing is in the engine, and
nothing is decided.** Three things to know before reading on:

- **The running speed is proven on small loops.** On eight loops that no kernel
  takes, the compiled code ran 9 to 266 times fewer instructions than the walk,
  with identical output.
- **The warm-up is not proven.** The prototype needs seconds to record and
  compile a loop. An engine would have to do it in milliseconds.
- **Ordinary programs are harder than small loops.** With every target below
  met, the prototype's method would clearly speed up two of the review's seven
  workloads, `nbody` and `pipeline` ([the
  arithmetic](#what-the-targets-would-give)). The loops of `records` and
  `wordfreq` take a new path through the interpreter too often. Recordings point
  to [a way round that](#real-loops-have-many-paths), but it is not built.

So this plan first finds out more and builds later, and it does not replace the
cheaper walk of BOTTLENECK-PLAN. Phase 0 answers the open questions without
touching the engine, and the plan ends there if the answers are bad.

---

## The idea

In a hot loop the interpreter does nearly the same thing every time round. It
finds the same method, checks the same flags and takes the same blocks from the
same free lists. Echo records the machine instructions the interpreter runs
during a few iterations, treats whatever was the same each time as a constant,
and compiles what is left. The result is called a **trace** below. It does the
work of one iteration, after checking that the iteration is like the recorded
ones. If it is not, the trace has changed nothing yet, and the interpreter runs
that iteration as it always did.

```raku
my $k = 5; my &f = -> $x { $x + $k };
for ^20_000_000 -> $i { $t += f($i) }     # the walk:  3,961 instructions a time
                                          # the trace:    21
```

Nobody tells Echo what a closure, a multi or a Rat is. It sees instructions and
memory, so there is no second copy of Raku's rules to write and to keep in step
with the first. A kernel or a `--cnp` stencil needs code of its own for each
shape of loop. Echo needs code of its own for each kind of machine instruction.

## Why this, and not more kernels

- **The fast tiers do not reach ordinary code.** On the review's seven workloads
  the default run, the run without kernels and the run with `--cnp` retire the
  same number of instructions to within 0.1%.
- **The profile of the walk is flat.** The review found no single big task, only
  many small ones.
- **Most of what the walk executes does not depend on the data.** A count over
  recorded iterations shows how many instructions have an input that changes
  from one iteration to the next:

| loop body | instructions | with a changing input |
|---|--:|--:|
| a closure call | 3,960 | 66 (1.7%) |
| `$y = $x + 1` | 1,086 | 28 (2.6%) |
| a call with named arguments | 5,708 | 431 (7.6%) |
| a multi call | 7,699 | 591 (7.7%) |
| a method on 1,000 objects | 4,367 | 451 (10.3%) |
| adding up orders per customer | 15,100 | 2,973 (19.7%) |

The rest is the interpreter finding out again what it found out last time.

## What the prototype showed

The prototype is 1,850 lines of C and Python, kept outside the repository
(decision 3). It stops the interpreter after every instruction to record it,
turns the recording into C, compiles that with clang, loads it and jumps in.
The output of every program that ran in traces was compared with the plain
interpreter's, and all of them matched.

### Eight loops that no kernel takes

20 million iterations each; the programs are in the
[appendix](#appendix-the-eight-loops). A *path* is one sequence of instructions
through the loop body, and each path gets a trace of its own.

| loop | walk, instructions (ns) | Rakudo | trace | fewer than the walk | paths |
|---|--:|--:|--:|--:|--:|
| named arguments | 5,709 (251) | 2,706 (149) | 21.5 (0.7) | 266× | 1 |
| closure call | 3,961 (170) | 2,280 (112) | 21.0 (0.9) | 189× | 1 |
| multi call | 7,280 (313) | 2,039 (103) | 166 (5.0) | 44× | 1 |
| n-body, one pair | 51,198 (2,578) | 36,400 (2,267) | 1,386 (52) | 37× | 1 |
| hash fields and an `if` | 9,377 (560) | 4,988 (447) | 544 (22) | 17× | 2 |
| `.subst`, then `%count{$word}++` | 8,644 (667) | 7,679 (880) | 723 (28) | 12× | 13 |
| `%total{$o.customer} += $o.amount` | 16,264 (1,420) | 8,705 (953) | 1,406 (54) | 11.6× | 8 |
| a method on 1,000 objects | 4,858 (200) | 3,435 (193) | 520 (22) | 9.3× | 1 |

The instruction counts are the firm figures. The times come from a machine that
was not idle, and they leave out recording and compiling.

### The review's 186 one-operation probes

The kernels take 49 of them. Of the other 137:

| | probes |
|---|--:|
| ran in traces for most of the loop | 91 |
| left the traces early | 9 |
| refused | 23 |
| over 200,000 instructions an iteration, so not recorded | 14 |

The 91 execute a median of 286 times fewer instructions than the walk, and every
one of them fewer than Rakudo. 73 of the 137 cost more than Rakudo today, and
the 91 include 57 of those. A probe repeats identical work, which real loops do
not, so these ratios flatter the idea. Pattern matching gains least: 1.3 to 7.7
times on eight of the ten regex probes that ran.

The refusals: five compare addresses in a block that has been freed, five use an
instruction the prototype does not know (among them both plain sorts), four free
a block at a fixed address (three of them grammars), four make a system call,
two keep a block whose size varies, and three hit limits or bugs of the
prototype.

### Two whole programs, unmodified

- **`nbody`**: 18,454 of its 20,000 steps ran in one trace, in 0.45 ms. A step
  took 252 instructions against 612,941 on the walk; the same simulation in C
  takes 326 at `-O2`. Recording took 5.6 million instructions, and Python and
  clang then needed 26 s, so this run as a whole was far slower than the walk's
  591 ms.
- **`testfile`**: it makes a system call in every iteration, so there is no
  trace, and the program simply ran on the walk.

### Programs that change their mind

Six programs change behaviour while their loop runs: an Int outgrows 64 bits, an
Int becomes a Str, attributes turn into a Rat and a Str, a hash gets a late key,
a total gains 1,000 new keys, and one object in 5,000 is of a subclass that
overrides the method. All six print what the walk prints.

### How much has to be recorded

The smallest recording that gave the working trace:

| loop | paths | iterations recorded | instructions recorded | at 50 ns each |
|---|--:|--:|--:|--:|
| closure call | 1 | 4 | 17,824 | 0.9 ms |
| a method on 1,000 objects | 1 | 4 | 21,861 | 1.1 ms |
| multi call | 1 | 4 | 32,760 | 1.6 ms |
| named arguments | 1 | 8 | 51,381 | 2.6 ms |
| n-body, one pair | 1 | 5 | 230,391 | 12 ms |
| hash fields and an `if` | 2 | 13 | 117,212 | 5.9 ms |
| `.subst`, then `%count{$word}++` | 13 | 46 | 419,234 | 21 ms |
| `%total{$o.customer} += $o.amount` | 8 | 205 | 3,400,000 | 170 ms |

Four iterations are enough for a loop with one path: three to learn from and one
held back as a test. Recording 17 to 82 gave traces of the same length to within
2%. Loops with many paths are expensive because the rare ones take long to turn
up. In the last loop 94 recorded iterations were not enough, but the commonest
path alone covers 74% of the iterations and the first four cover 93%, so an
engine can start with those and add the others when it meets them.

### Real loops have many paths

The eight loops do one thing each. The hot loops of the review's workloads were
recorded too, at the places where Echo would hook in. Their code was unchanged,
and they got more data so that they would last long enough. The second half of
each recording was then compared with the first. *New* is the share of its
instructions that lie on a path the first half had not shown, so a trace learned
from the first half could not have run them. A library call counts as one step.

| hot loop | iterations recorded | paths | new, if a trace is a whole iteration | if it ends at every statement | if it ends at every expression | different pieces then |
|---|--:|--:|--:|--:|--:|--:|
| `records`, building the lines | 128 | 63 | 40% | 39% | 2.4% | 58 |
| `records`, parsing them into objects | 102 | 19 | 12% | 7.6% | 1.5% | 40 |
| `records`, totals per customer | 333 | 19 | 6.1% | 0.5% | 0.3% | 48 |
| `wordfreq`, building the text | 38 | 26 | 37% | 7.9% | 3.1% | 155 |
| `wordfreq`, counting the words of a line | 41 | 25 | 20% | 5.0% | 0.2% | 166 |
| `pipeline`, the sort block | 328 | 2 | 0.6% | 0.4% | 0.2% | 14 |

An iteration that makes five choices with three outcomes each has 243 paths. If
a trace ends after every choice, there are 15 pieces to learn. The recordings
behave like that: with traces that end at every expression, the new share falls
to between 0 and 3%. What such short traces lose in speed has not been measured,
and that is the first question of phase 0.

Each `records` row is the middle one of five recordings, taken at different
places in the loop. The place matters most for the lines. Three of their
recordings had 24%, 33% and 40% of new instructions with whole iterations. In
the other two the second half took paths the first half had not shown and
stayed on them: 85% and 91% new, and in one of the two still 27% with traces
that end at every expression. The objects stayed between 8% and 14% with whole
iterations, and the totals between 5% and 11%.

The sort block's row is a stretch of 328 calls late in the merge, where a sorted
run seldom ends. A whole sort has more paths. For `pipeline`'s 24,000 items the
block is called 323,692 times, and the merge takes one of 19 paths from one call
to the next. One path carries 92.6% of the calls, three carry 98.8% and five
99.9%. These are counts from a model of the merge. The model was checked against
a recording of a whole sort of 99 items: 13 paths in the recording, and the same
13 in the model.

### Loops that run more than once

A trace contains absolute addresses, so it is not obvious that it still fits
when the same loop runs again. The prototype enters a loop only once, so this
was checked on recordings: take the addresses and values that were constant
during the first runs, and count the later runs in which they are still the
same.

| the loop that runs again and again | learned from 1 run | from 2 runs |
|---|--:|--:|
| in a sub called in a loop | 47 of 47 | 46 of 46 |
| the same, with an array growing between the calls | 42 of 42 | 41 of 41 |
| an inner `for` whose body uses the outer variable | 0 of 47 | 46 of 46 |
| in a method called on 100 objects in turn | 0 of 60 | 59 of 59 |
| in a sub reached from two call depths | 22 of 44 | 43 of 43 |
| `wordfreq`: the words of one line | not measured | 22 of 22 |

One run is not enough, because the outer loop's variables look constant. Two
were enough everywhere: the engine's free lists hand the same blocks back. A
loop reached from two depths wants one trace for each, since learning from both
together left only 625 of its 1,768 memory accesses with a known address.

### Going back in has a price

A trace may be entered only if its constants still hold, so every word it relies
on is compared with memory first. That took the prototype 1.3 µs for 315 words
and 19 µs for the 3,441 words of the order loop, the last of the eight. An
iteration of that loop takes 1.4 µs on the walk, so leaving its traces once
costs as much as 13 iterations. A tight loop in C compares 3,441 scattered words
in 1.5 to 2.6 µs on the same machine. Most of the price can be saved, then, but
not all of it, and traces have to be left rarely.

### How far it can reach

Where the instructions of the seven workloads go today, in millions (Mi),
measured by cutting each program off after every top-level statement:

| workload | Mi | in `for` and `while` | in blocks of list methods | out of reach |
|---|--:|--:|--:|---|
| `nbody` | 12,309 | 99.6% | | |
| `wordfreq` | 6,609 | 99.2% | (a `.map` of ten inside the first loop) | |
| `pipeline` | 4,879 | | 99.3%, and 54.4% in one `.sort` block | |
| `records` | 5,272 | 16.6% | 82.8% | |
| `tokenizer` | 898 | 45.5%, with regex matches inside | | 48.7% is recursion |
| `testfile` | 442 | | | 92.4%: each check prints a line |
| `grammar-ini` | 4,209 | | | 96.4%: one grammar parse |

List methods matter as much as loops, so they get a phase of their own.

### What all this does not show

- **Warm-up.** Recording costs the prototype 12 to 40 µs an instruction, and
  compiling one path about a second.
- **Gains on whole programs.** Only `nbody` ran in a trace nearly from start to
  end. The closest project, yk, reports a little under 2 times on average for
  its Lua benchmarks and expects less of real programs.
- **Stability.** The multi loop compiled to about 165 instructions in nine
  recordings and to 283 in one. The probe `sub-slurpy` was refused in about one
  run of six. Neither cause has been looked into.
- **Other machines.** One processor, one operating system.

## Design

### Where it hooks in

Every `for`, `while`, `loop` and `repeat` that no kernel has taken, and every
statement with a `for` or `while` after it, runs its body through
`Interpreter::runLoopBody`, once an iteration. The hook goes at its top:
one global flag and one never-taken branch, as `jit::on()` does for `--cnp`
([Jit.h](../../../src/Jit.h)). It must not touch a `thread_local`; one at that
place once cost 3% on `loopsum`. The kernels keep their turn, since they need no
warm-up, and a loop they take never gets here.

With the flag on, a loop has a counter, kept for its body and its stack depth.
When it is hot, its next iteration calls `echo_point`, a short assembly routine
that saves every register. The recording starts there and ends when the loop
arrives there again at the same depth, so it contains the loop's own counting as
well as the body. The trace is later entered at the same point with the same
registers. One such routine is needed for each architecture.

### Where a trace ends

In the prototype a trace is one whole iteration. That suits `nbody` and the sort
block of `pipeline`, and phase 2 starts with it. For a loop with many paths a
trace must be able to end sooner, where the interpreter enters `exec` (a
statement) or `eval` (an expression).

This needs no hook in those two functions, which are among the busiest of the
walk: the recorder knows their addresses. A trace that ends there has written
everything the interpreter would have written by then, stack frames included.
Either it jumps straight to the next trace, or it loads the registers and jumps
into the function itself. The interpreter then finishes the iteration, and the
loop's head is the next place to go back in.

### Recording

| way | cost of one instruction | what it takes |
|---|---|---|
| stop after every instruction (the prototype) | 12–40 µs, measured | a debugger's interface |
| **run the interpreter's own code in a small emulator inside the process (proposed)** | target 50 ns | decoding about 110 kinds of instruction |
| copy the code with recording added, as DynamoRIO does | less, not measured | a code cache; the way out if the emulator is too slow |
| build a second, recording interpreter, as yk does | not measured | a compiler of our own |

The emulator reads and writes the program's real memory and runs on a stack of
its own, so the program makes progress while it is being recorded. Its state is
the program's state, so it can stop after any instruction by loading the
registers and jumping. Whatever it does not know (an instruction, a system call,
a library function that is not on its list) ends the recording and not the
program. Known library functions (the allocator, `memcpy`, `memcmp`, `memchr`
and a few more) are called natively and recorded as one step.

The eight loops use 111 kinds of instruction, 11 of them only inside the
system's libraries, at 3,200 to 8,800 distinct addresses each. That is a bounded
piece of work, and decoded instructions can be cached.

### Learning what is constant

1. Compare recorded iterations that took the same path. A word that had the same
   value at the start of each becomes a constant, and goes on the trace's
   **entry list** with its address and value.
2. A pointer is made constant only when an address or a jump depends on it.
   Counters and indexes stay variable even if they happened not to change.
3. Learn from two runs of a loop when it runs repeatedly, and keep one trace per
   stack depth.
4. If the free lists hand out blocks alternately, take two iterations as one
   (named arguments need this).

Recording too little cannot give a wrong result. It gives a trace that is
entered less often or left sooner, because every constant is compared with
memory on the way in and protected while the trace runs.

### Compiling

Work out everything whose inputs are constant; hand stored values straight to
the loads that read them; cancel reference counts that go up and down again;
remove blocks that are allocated and freed in the same iteration; drop what
nobody uses. What remains is straight-line code with a **check** for each jump
or address that depends on changing data.

How good does the last step have to be? The same loops, recorded afresh and
compiled by clang at three levels, in instructions an iteration (`-O2` is the
first table again):

| loop | walk | `-O0` | `-O1` | `-O2` |
|---|--:|--:|--:|--:|
| closure call | 3,961 | 140 | 25 | 21 |
| named arguments | 5,709 | 120 | 20 | 22 |
| multi call | 7,280 | 774 | 160 | 166 |
| a method on 1,000 objects | 4,858 | 3,160 | 595 | 520 |
| n-body, one pair | 51,198 | 8,511 | 1,459 | 1,386 |
| hash fields and an `if` | 9,377 | 3,857 | 622 | 544 |
| `.subst`, then `%count{$word}++` | 8,644 | 5,810 | 831 | 723 |
| `%total{$o.customer} += $o.amount` | 16,264 | 9,417 | 1,531 | 1,406 |

`-O0` keeps every value in memory. That costs 5 to 7 times the instructions of
`-O1`, and on three of the loops less than half of the walk's work is then
saved. `-O1` is nearly as good as `-O2`. So the emitter needs a register
allocator and little else. For straight-line code one pass from the last
instruction to the first does it, which is how LuaJIT and yk work. Finished
traces are 3 to 132 KB. The memory for them comes from the routines `--cnp`
already has (`mapRW`, `makeExecutable` in
[CnpEmit.cpp](../../../src/cnp/CnpEmit.cpp)).

### The rules that keep a trace safe

1. **A trace happens completely or not at all.** All checks come first. Until
   the last one has passed, nothing is written. A failed check leaves the
   program where the trace began. Another trace may try from there, and
   otherwise the interpreter goes on.
2. **Constants are checked and then protected.** The entry list is compared with
   memory each time the loop is entered. No write by the trace may touch a word
   on it: fixed addresses are ruled out when compiling, changing ones are looked
   up every time.
3. **Memory is really allocated and freed.** A block that outlives its iteration
   comes from `malloc` when the iteration is committed. A trace that would free
   a block at a fixed address is refused, and every address that is freed is
   looked up in the entry list first.
4. **Nothing that can throw, wait, print or call back into the engine is called
   from a trace.** Generated code has no unwind tables. Only the allocator and
   library functions that just read or copy memory are allowed.
5. **No other Raku thread is alive**, the rule the kernels follow.
6. **A trace must predict iterations it was not made from before it may run.**
   The comparison covers registers, every byte written, and every block
   allocated or freed.

Rule 6 has a history. The prototype first compared registers only, and a trace
that wrote to a freed block passed the test and damaged the heap.

### The warm-up budget

These are targets, not measurements:

| step | prototype | target |
|---|--:|--:|
| recording one instruction | 12–40 µs | 50 ns |
| compiling a path of 8,000 instructions | about 1 s | 3 ms |
| of which per instruction, and fixed | | 100 ns, and 2 ms |
| entering a trace that relies on 3,441 words | 19 µs | 3 µs |

At these speeds a one-path loop of 8,000 instructions is ready in under 5 ms.
Recording at 50 ns is roughly 1,000 times slower than running, so four recorded
iterations cost as much as 4,000 to 5,000 on the walk, whatever the loop does.

A loop is recorded only after it has run for as long as its warm-up is expected
to take. A loop that ends at the worst moment then costs at most twice its plain
time. A loop that was refused twice is left alone for the rest of the run.

### What the targets would give

Arithmetic, not a measurement. It takes the review's wall times, traces of whole
iterations, the new paths of the table above, every target met, and traces ten
times faster than the walk.

| workload | today | with Echo | ten times the data, today | with Echo |
|---|--:|--:|--:|--:|
| `nbody` | 591 ms | 414 ms, 1.4× | 5.9 s | 1.0 s, 6.1× |
| `pipeline` | about 220 ms | 146 ms, 1.5× | 2.2 s | 1.2 s, 1.9× |
| `records` | about 260 ms | no change | 2.6 s | 2.2 s, 1.2× |
| `wordfreq` | 351 ms | no change | 3.5 s | 3.1 s, 1.1× |
| the other three | | no change | | no change |

- A recorder five times faster (10 ns) would take `nbody` to 2.6× at today's
  size.
- `pipeline` counts only its `.sort` block, with the five traces that carry
  99.9% of its calls. The block is 54% of the program, so it cannot give 2× by
  itself (1.96× with no warm-up at all). The 2× that phase 4 asks for needs the
  program's other blocks too.
- The `pipeline` and `records` rows are of 2026-12-20 and 21. Their wall times
  were taken on a busy machine and scaled by two workloads that have hardly
  changed since the review, so they may be a few per cent off. Before
  `2cd1812b` the method called the sort block more than twice as often as
  Rakudo's does, and the `pipeline` row read 369 ms, 2.5× and 2.9×. The
  `records` row read 450 ms and 1.3×.
- `records` and `wordfreq` depend on traces that end inside an iteration. What
  those would give cannot be worked out before phase 0. With whole iterations
  the five recordings of each `records` loop put its gain between 1.13× and
  1.21×.

## Phases

New code goes into files of its own under `src/echo/`;
`InterpreterCore.cpp` is 61 lines under its ceiling. The flag is called `--echo`
here, and the name is provisional (decision 4).

**Phase 0: the numbers that decide.** Nothing in the engine. The first task
comes first because it can end the plan at the lowest cost.

1. *Short traces.* Teach the prototype to end traces at every expression, and
   run `records` and `wordfreq` unmodified. How much of the gain is left, and
   how often is a trace left?
2. *The recorder.* Write the emulator for the eight loops' instructions and time
   it.
3. *The compiler.* Port the learning pass to C++ and time it on recorded files.
4. *Entering.* Compare the words in a tight loop.

Then fill in the table above again, with measured figures. *Go on if* a one-path
loop of 8,000 instructions is ready in 20 ms, at least four of the seven
workloads gain 1.5× with ten times the data, and none loses more than 10% at its
present size. *Otherwise stop here.*

**Phase 1: the recorder, in the engine, compiling nothing.** `--echo=record`
runs hot loops in the emulator and reports for each one its instructions, its
paths, the share that never changes and in which functions that share sits, or
why it cannot be recorded. *Done when* Roast and `t/run.raku` pass with every
loop recorded from its first iteration. *Worth having by itself:* it is an exact
list of what BOTTLENECK-PLAN could take off the walk by hand.

**Phase 2: loops with one path.** The compiler, the emitter, entering and
leaving, and `--echo=check`, which runs trace and interpreter side by side and
compares every write, allocation and free (rule 6, for every iteration).
*Done when* the five one-path loops come within 1.5× of the instruction counts
above and check mode is clean over Roast and `t/run.raku`. *Stop if* the
20 ms of phase 0 cannot be held.

**Phase 3: what ordinary loops need.** Traces that end inside an iteration; more
of them, added when a trace is left; blocks that outlive an iteration; coming
back into a loop. *Done when* all eight loops hold and `wordfreq` with ten times
its data gains 1.5×.

**Phase 4: blocks of list methods.** A second hook in `callCallable`, for the
blocks that `.map`, `.grep`, `.sort` and `.first` run. The C++ loop around the
block is recorded with it, so no method needs code of its own.
*Done when* `pipeline` gains 2× and `records` 1.5× with ten times their data.

**Phase 5: x86-64.** A second decoder, emitter and entry routine, and the
library functions of Linux and Windows. It comes after phase 4 because only then
is it known what it buys.

**Phase 6: on by default.** Not before a release cycle behind the flag, the
conditions in [CNP-PLAN.md](CNP-PLAN.md#what-p4-needs-before-the-flags-go), and
two weeks of check mode in CI without a difference.

## Gates

On top of the rules of BOTTLENECK-PLAN (a task starts with its number,
instructions decide and time confirms, no probe worse by more than 3%):

- **Two lanes, one output.** A suite like `t/jit/run.raku`: every program once
  without and once with `--echo=threshold=0`; output, errors and exit status
  must match to the byte.
- **Something must really run in a trace.** The suite names loops that have to
  hold. Without that list, a change elsewhere in the engine (a new system call,
  an unlisted library function) could switch Echo off and every test would still
  pass.
- **Check mode** over the six programs that change their mind, and over Roast
  before a release.
- **The flag off costs nothing**: `tools/walk-guard.raku` unchanged.
- **Refusals are counted by reason** and compared with the last run.

## What it will not do

- Loops that make a system call in every iteration. `say` is one today (X4 of
  the review).
- Grammars. Regexes gain little.
- Programs with a second Raku thread alive: `start`, a timer, a tapped signal.
- Recursion, start-up, parsing, and loops of a few thousand iterations.
- WebAssembly, or any system that forbids generated code.
- Make the walk cheaper. Everything above still runs on it, and a cheaper walk
  also means shorter recordings.

## Risks

- **The warm-up stays too slow, or ordinary loops stay out of reach.** Then
  phase 0 ends the plan.
- **A wrong trace damages memory and says nothing.** This is the worst one, and
  it has happened once. Rule 6 and check mode are the answer to it, and no phase
  is done while check mode finds a difference.
- **Speed that varies from run to run**, as in the multi loop above. The gates
  count instructions over several runs and look at the worst.
- **A crash inside a trace has no source line.** The recording has to be kept on
  request, so the trace can be rebuilt and compared offline.
- **Two architectures** double the decoder and the emitter. Until phase 5, Echo
  makes Raku++ fast on arm64 only.

## Decisions that are the maintainer's

1. **Whether to do phase 0 at all.** Recommended: yes, beginning with short
   traces. It changes nothing in the engine, and it settles the questions that
   matter. BOTTLENECK-PLAN stays the main line of work, because it helps
   programs of every length and kind.
2. **Go or stop after phase 0**, by the conditions written there.
3. **Whether the prototype goes into the repository**, for example as
   `findings/echo-prototype-2026-12/`, the way the review's scripts did. It
   needs Python with capstone and numpy, and arm64 macOS. Without it the
   measurements above cannot be repeated.
4. **The flag's name.** In the source "echo" already means the terminal's echo
   (`BuiltinsSupply.cpp`).
5. **Whether a speed-up on arm64 alone may ship** before phase 5.

## Considered and not proposed

| instead | why not |
|---|---|
| more kernels, or wider `--cnp` | each shape is a second copy of Raku's rules; [V6-PLAN.md](V6-PLAN.md) dropped widening `--cnp` for real programs because "their time is inside calls" |
| a register machine in place of the tree walk | V6-PLAN measured a ceiling of about 4% |
| yk | the same idea at the level of the C compiler: it needs its own fork of LLVM to build the interpreter, and notes in the source where values stay constant |
| weval | specializes an interpreter ahead of time, as a WebAssembly module, from notes in its source |
| processor tracing (Intel PT, Apple's Processor Trace) | gives the path and not the values |

## Prior art

- [yk](https://tratt.net/laurie/blog/2026/retrofitting_jit_compilers_into_c_interpreters.html):
  a compiler derived from a C interpreter by recording it. About 400 lines added
  to Lua.
- [Dynamic Native Optimization of
  Interpreters](https://groups.csail.mit.edu/cag/rio/IVME03.pdf) (2003):
  DynamoRIO recording an unmodified binary at machine level, with hints from the
  interpreter. The closest to this plan.
- [weval](https://cfallin.org/pubs/pldi2025_weval.pdf) (2025): partial
  evaluation of an interpreter over its bytecode.
- RPython, the basis of PyPy, where recording an interpreter was made practical
  for interpreters written for it.

What none of the three linked works does, as far as a reading of them showed, is
learn the constants by comparing iterations, with no hint from the source, and
commit an iteration as a whole. That is not proof that nobody has.

## Appendix: the eight loops

```raku
# closure call
my $k = 5; my &f = -> $x { $x + $k };
my $t = 0;
for ^20_000_000 -> $i { $t += f($i); }
say $t;

# named arguments
sub area(:$w, :$h) { $w * $h }
my $t = 0;
for ^20_000_000 -> $i { $t += area(w => $i, h => 3); }
say $t;

# multi call
multi f(Int $x) { $x + 1 }
multi f(Str $x) { $x.chars }
my $t = 0;
for ^20_000_000 -> $i { $t += f($i); }
say $t;

# a method on 1,000 objects
class P { has $.x; has $.y; method sum { $!x + $!y } }
my @p = (^1000).map({ P.new(x => $_, y => $_ + 1) });
my $t = 0;
for ^20_000_000 -> $i { $t += @p[$i % 1000].sum; }
say $t;

# hash fields and an `if`
my @people = (^1000).map: -> $i { %( name => "p$i", age => 18 + ($i * 7) % 60,
                                     score => ($i * 104729) % 1000 ) };
my $s = 0;
for ^20_000_000 -> $i { my $p = @people[$i % 1000]; $s += $p<score> if $p<age> >= 30; }
say $s;

# .subst, then %count{$word}++
my @w = <the. fog comes. on little. cat feet it. sits looking. over harbour and. city>;
my %count;
for ^20_000_000 -> $i { my $word = @w[$i % 14].subst('.', ''); %count{$word}++; }
say %count<fog>, ' ', %count<harbour>, ' ', %count.values.sum;

# %total{$o.customer} += $o.amount
class Order { has Str $.customer; has Num $.amount; }
my @orders = (^1000).map: { Order.new(customer => "cust{100 + $_ % 97}",
                                      amount => (($_ * 7919) % 1000).Num) };
my %total;
for ^20_000_000 -> $i { my $o = @orders[$i % 1000]; %total{$o.customer} += $o.amount; }
say %total<cust100>, ' ', %total<cust196>, ' ', %total.values.sum;

# n-body, one pair
class Body { has $.x is rw; has $.y is rw; has $.vx is rw; has $.vy is rw; has $.m; }
my @b = (^5).map({ Body.new(x => $_ * 1e0, y => $_ * 0.5e0, vx => 0e0, vy => 0e0, m => 1e0 + $_) });
my $bi = Body.new(x => 9e0, y => 7e0, vx => 0e0, vy => 0e0, m => 3e0);
for ^20_000_000 -> $i {
    my $bj = @b[$i % 5];
    my $dx = $bi.x - $bj.x; my $dy = $bi.y - $bj.y;
    my $d2 = $dx * $dx + $dy * $dy + 0.01e0;
    my $mag = 0.001e0 / ($d2 * sqrt($d2));
    $bi.vx -= $dx * $bj.m * $mag; $bi.vy -= $dy * $bj.m * $mag;
    $bj.vx += $dx * $bi.m * $mag; $bj.vy += $dy * $bi.m * $mag;
}
say $bi.vx, ' ', $bi.vy, ' ', @b.map(*.vx).sum;
```
