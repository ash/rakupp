# `--cnp` — compiling while the program runs

> **The flag is work in progress, and its spelling is provisional.** The
> expectation is that **`--cnp` becomes the default** — at which point tiering
> up stops being something you ask for. Until then, treat the flag name, the
> spec words and the defaults as unsettled: use them to measure and to
> experiment, not as something a script or a build depends on.

Off by default. With the flag, a running program compiles its own hot loops to
native code and starts using them partway through the loop, without you asking
for a build and without a separate binary. It needs no compiler on the machine
and writes nothing to the disk: the machine code it builds from is already
inside `rakupp`.

```bash
rakupp --cnp prog.raku
```

There was a second backend, `--jit`. It emitted the loop as C++ through the
code generator `--exe` uses, ran the machine's C++ compiler in the background,
loaded the result and kept it in a cache under `~/.cache/rakupp/jit`. It was
removed before v6.0.0, with `--jit-info` and `--jit-clean`. Each of the three
now prints `--jit was removed: --cnp compiles hot loops, with no C++ compiler
and no cache. What --jit kept under ~/.cache/rakupp/jit can be deleted` (under
its own name) and exits with status 4. This page keeps its file name from then.

## What happens

1. **Counting.** Every `while`, `until`, C-style `loop`, `for` over a **Range
   of integers** and `for` over a plain `@array` counts its iterations. Nothing
   else does — a `for` over anything else, a `.map` and a `repeat` have no
   counter, so they are never candidates however hot they get. How much that
   leaves out is measured in
   [How much of a program it reaches](#how-much-of-a-program-it-reaches) below.
   The default threshold is 100.
2. **Checking.** A loop that goes hot is checked against a whitelist (below).
   A loop that fails it is marked and never looked at again.
3. **Building.** The loop is built by **copy and patch**. Snippets of machine
   code — one per operation a kernel can perform — were compiled when rakupp
   itself was built and are carried inside the binary. rakupp copies the
   snippets the loop needs into a page of memory, one after another, and fills
   in the blanks: which register, which constant, where to go next. This takes
   about 15 µs (measured over 4,000 kernels) and happens on the interpreter's
   own thread, before the next iteration starts.
4. **Entering.** The loop enters the kernel at its next iteration boundary and
   runs the rest natively.

Step 4 works because a `while` or `loop` keeps its whole state in variables, so
entering partway through is the same as entering at the top. Nothing has to be
guessed or replayed.

A kernel does its own arithmetic on small integers and on floating-point
numbers. Everything else — an overflow into a big integer, a Rat division, a
coercion, a type error — is decided by the routine the interpreter itself
calls for that operator, so a tiered loop and an interpreted one answer the
same.

The interpreter has loop kernels of its own, which are on in every run and
are asked first. `--cnp` sees only the loops they decline.
`RAKUPP_NO_KERNELS=1` turns them off, which is how to see what `--cnp` does
with a loop they would have taken.

## What it is worth

Measured on 2026-09-19 on an arm64 Mac, Release build, against the same
programs run plainly. The machine was busy, so read these as factors. The
interpreter did not yet have its own loop kernels on that date, so the first
column is the interpreter without them:

| | interpreted | `--cnp` | `--exe -O` |
|---|---:|---:|---:|
| 5M-iteration integer `while` | 0.96 s | **0.05 s** | 0.03 s |
| `examples/mandel.raku` | 0.12 s | **0.08 s** | 0.07 s |

(The Mandelbrot row is mostly startup and output: `--exe -O` compiles the whole
program and still takes 0.07 s of it. The loop itself goes from about 50 ms to
about 7 ms.)

`--exe -O` compiles the whole program ahead of time, and a tiered loop lands
just above it; the difference is the iterations interpreted before the kernel
is entered. What `--cnp` buys is that you did not have to build anything.

**The gain is in the loop's own arithmetic and control flow.** A routine call,
a method call or a string interpolation inside a kernel goes through the
interpreter and costs what it did, with the loop's variables written back to
their containers before it and reloaded after it. Object construction, regexes
and everything outside a counted loop are untouched.

## How much of a program it reaches

The factors above are what a tiered loop is worth. This is how often a program
has one. `--cnp=stats` over the 40 programs in `examples/` and `tools/bench/`
that run without an argument:

| | before `for` was counted | with `for` over a Range counted |
|---|---:|---:|
| programs with no countable loop at all | 33 of 40 | **20 of 40** |
| loops examined | 12 | 33 |
| loops that passed the whitelist | 3 | 7 |
| programs that entered a kernel | 2 | **6** |

The left column is what this looked like when only `while`, `until` and the
C-style `loop` were counted, and it is why `for` over a Range was the first
widening taken: a `for` was not *refused*, it was never examined, and refusing
things better would not have moved a single row of it. After `for` over an
array and the wider loop bodies (2026-10-01), 15 of the then 42 runnable
programs entered a kernel.

What is still never counted is the rest of how Raku iterates. Counting the
keywords across the Raku in this repo — `examples/`, `tools/`, `rakulib/`,
`lib/` and `t/`, 904 files — by grep over source text, so proportions rather
than exact loop counts:

| form | | counted? |
|---|---:|---|
| `for` | 2256 | **only over a Range of integers or a plain `@array`** |
| `.map` / `.grep` | 966 | no |
| `while` | 378 | yes, unless it is a statement modifier |
| `until` | 72 | yes |
| `loop (…)` | 43 | yes |
| `repeat` | 26 | no |

A `for` over a plain `@array` is a candidate when its body does not use the
array itself. A `for` over `.kv`, over a lazy sequence, over an expression or
written as a statement modifier (`$f *= $_ for 1 .. 10000`) is not a
candidate, and neither is any `.map`. So the honest summary is that the most
common *shape* is now reachable and the most common *sources* are not.

Both spellings of a counted `for` tier up, the pointy form `-> $i` and the
topic form with `$_`, and the same arithmetic written three ways lands in the
same place:

| a 5M-iteration sum, same answer | plain | `--cnp` |
|---|---:|---:|
| `for 1 .. 5_000_000 -> $i { … }` | 0.95 s | **0.03 s** |
| `for 1 .. 5_000_000 { … $_ … }` | 0.95 s | **0.03 s** |
| `while $i <= 5_000_000 { … }` | 1.33 s | **0.03 s** |

Where a kernel is built it is worth the factors in the table above, and on
`tools/optbench/nummath.raku` — a `Num` kernel, which the `-O` lanes do not
reach — `--cnp` runs the whole program in 57 ms against `--exe -O`'s 178 ms.

`tools/run-engines.raku` prints the per-kernel version of this across every
engine, with a column saying whether each kernel was refused, never counted, or
built.

## What tiers up

A `while`, `until` or C-style `loop`, unlabelled, not in expression position —
or a `for` over a Range of integers or over a plain `@array` whose body does
not use that array, unlabelled, not in expression position, not a statement
modifier, with one loop variable and no destructuring — whose body contains
only:

- integer, number and plain string literals, and interpolated strings
  (`"$x-{$y + 1}"`), which go through the interpreter's own interpolation;
- plain `$` scalars with no twigil (not `$*dyn`, not `$!attr`), and `$_` only
  as the topic of a `for` the kernel itself compiles;
- `my $x` declarations without a type, trait, coercion or default, `my int $i`
  and `my num $x`, and `my @x` (a fresh empty Array each time the declaration
  runs);
- arithmetic, comparison, string and logical operators, `++`/`--`, ternaries,
  assignment and its compound forms, and chained comparisons (`0 <= $x < $n`),
  each link by the chain's own rule;
- `if`/`elsif`/`else`, bare blocks, nested `while`, `until` and C-style loops,
  a nested `for` over a numeric range (`for ^$n -> $j`, `for 1 ..^ $n`),
  unlabelled `last` and `next`;
- calls of routines and methods with positional arguments (the loop's
  variables are written back to their containers around each call and reloaded
  after it); a small sub is compiled in place instead of being called;
- single elements of plain arrays and hashes, read or stored, and `@a.elems`.

In a `for` over an array the loop variable may also be `-> @row`.

Anything else refuses the loop: a labelled loop, a postfix `while`, a slice, a
whole-array assignment, a call through a code value, a call with a named
argument, a closure (`.map({ … })` in the body), `[+]`, `given`, `return`, a
phaser or `CATCH`, `state`. `--cnp=verbose` names the construct that refused
each loop, and the node kind when a body holds something the list does not
cover. That output is also the work queue for widening the list.

A `for` **around** an eligible loop, where the outer `for` is not itself a
candidate, costs nothing: it is not refused, so the inner loop still tiers up
and is re-entered once per outer iteration.

A counted `for` has one extra rule of its own. Its loop variable is a
**read-only** binding, and a kernel assigns its slots directly, so a body that
writes the loop variable refuses the loop. That is not tidiness: the
interpreter rebinds the variable from the counter on every iteration, so a write
to it is forgotten at the next one, while a kernel holds one slot for the whole
loop and would carry the write into the counter and change the trip count.

There is a second gate at the moment of entry. A variable the kernel would
**write** is refused if its container has behaviour a direct assignment would
skip: a sized native (`my int8`), a readonly binding, a coercion, a default, a
`where` constraint, an `is rw` write-through, `is dynamic`. A variable the
kernel only **reads** is exempt, which is what lets a loop in a routine use its
own parameters. An array the kernel indexes has to be a plain Array or a
full-width `int`/`num` array (not otherwise typed, shaped, lazy or a List), and
a hash a plain Hash. A routine the kernel calls may not bind a parameter
`is rw` or `is raw`.

A third rule is about the program rather than the loop. If the program declares
a routine that **overloads an operator the loop uses** — `multi sub infix:<+>`,
`sub prefix:<->` — then no loop using that operator tiers up. A kernel emits
the built-in operator in line, so there is nowhere to put the call to your
routine. The loop stays interpreted and answers exactly what it always did.
`--cnp=verbose` names the routine when this happens.

This is per operator *spelling*, not per operand: overloading `+` for one class
stops every loop in the program that uses `+` from tiering up, even one adding
two Ints. Deciding otherwise would mean knowing at compile time what the
operands will be at run time.

`--exe` has no such limit — it can emit the call, so a compiled binary consults
your operator exactly as the interpreter does.

## Threads

A kernel keeps the loop's variables in machine registers for the whole loop
and writes them back when it leaves, and around each call it makes. That is
where its speed comes from, and it is invisible — *unless something outside
the loop writes one of those variables while it runs*:

```raku
my $stop = False;
start { until $stop { ... } }     # would never see the write
$stop = True;
```

So while another Raku thread is live or waiting to start, a kernel is entered
only if no other thread can reach its variables, it indexes no array and it
makes no call. Any other loop stays interpreted and behaves exactly as it
always did, and gets its kernel back at the next entry once the other threads
are gone. `--cnp=verbose` says so once per loop. Single-threaded programs —
which is most programs, and all of the ones above — are unaffected.

A kernel that makes a call is held to the first of those rules even in a
single-threaded program, because the routine it calls may start a thread: if
one of its variables may be shared, the loop stays interpreted.

## The spec words

| | |
|---|---|
| `--cnp` | on, threshold 100 |
| `--cnp=off` | explicitly off (the default) |
| `--cnp=on` | on, the same as the bare flag |
| `--cnp=verbose` | narrate every decision to stderr |
| `--cnp=stats` | one summary line at exit |
| `--cnp=threshold=N` | iterations before a loop counts as hot |

They combine: `--cnp=verbose,threshold=0` builds every eligible loop on its
first iteration and says so. `--cnp=threshold=0` is how the test gate runs.

## One thing that reads differently

A kernel does not track which statement it is on — not tracking it per
statement is most of why it is fast. So an **uncaught** error raised inside a
tiered loop is reported at the loop's own line rather than at the exact
statement inside it:

```
# interpreted
  in block <unit> at prog.raku line 5      # the statement that failed
# --cnp
  in block <unit> at prog.raku line 3      # the loop containing it
```

Everything else is the same, including the message, the exception type and the
exit status. A **caught** exception is unaffected: it leaves the kernel and
reaches its `CATCH` exactly as it would have, with every variable reading
what it should. `--exe` prints no line at all for the same program, so this is
the compiled backends' shared limit, answered a little more usefully here.

## Which snippets your binary has

```bash
rakupp -V
```

reports the instruction set the snippets were built for, or says there are none
and why. A binary with no snippets says so once under `--cnp` and runs
interpreted, so the flag is safe everywhere. It just does nothing there.

The snippets are compiled when rakupp itself is built, for the instruction set
it is built for, so whether a binary has them depends on how it was built:

| | `--cnp` |
|---|---|
| macOS, built from source (arm64 or x86-64) | runs |
| macOS release download | runs: the universal binary carries one set of snippets for each of its two architectures |
| Linux aarch64, release download or built from source with Clang | runs |
| Linux x86-64, release download or built from source with Clang | carries snippets, and refuses to use them until the gate has passed on Linux; `RAKUPP_CNP_X86=1` uses them anyway |
| Linux, built with GCC before 15 | no snippets: they need `musttail` (Clang, or GCC 15 and later) |
| riscv64 | no snippets |
| Windows (MSVC and MinGW) | no snippets |
| OpenBSD | no snippets |
| the JS and WASM backends | not applicable: there is no machine code to patch |

[CNP-PLAN.md](../dev/plans/CNP-PLAN.md) P5 is the work that fills in the rest of
the table.

## In a bundled binary

`--bundle` can carry it. A bundled binary has no options of its own, so the
choice is made when you build it:

```bash
rakupp --bundle --cnp prog.raku -o prog
```

`RAKUPP_CNP=1` turns it on for one run of a bundle built without it, and
`RAKUPP_CNP=0` turns it off again. Anything else in that variable is read as a
spec, so `RAKUPP_CNP=verbose,stats` works too. The machine running the bundle
needs neither a compiler nor rakupp.

## Requirements and limits

- **The binary has to carry snippets** for the machine it runs on
  ([above](#which-snippets-your-binary-has)). Nothing else is needed: no
  compiler, no cache, no file on disk.
- **A kernel takes at least one page of memory** (16 KB on an arm64 Mac), so
  forty kernels are about 640 KB of address space.
- **`--detect-races` and `--cnp` do not combine.** The race detector cannot see
  inside a compiled loop, so rakupp refuses the pair and exits.
- Only a *run* acts on the flag. The compile modes and the source tools accept
  it and ignore it.

## Seeing what it did

```bash
RAKUPP_NO_KERNELS=1 rakupp --cnp=verbose,stats prog.raku
```

```
[cnp] on — copy-and-patch for arm64, threshold 100
[cnp] loop at line 2 is eligible, 3 slot(s)
[cnp] loop at line 2 lowered to 24 ops, 12 registers, 16384 bytes
[cnp] loop at line 9 not eligible: operator '~~'
[cnp] examined 2, eligible 1, compiled 1, failed 0, kernels entered 1
```

A loop that the interpreter's own loop kernels took does not appear here at
all. Without `RAKUPP_NO_KERNELS=1` they take the loop at line 2 of this
program, and the last line reads `examined 1, eligible 0, compiled 0, failed 0,
kernels entered 0`.

## See also

- [CNP-PLAN.md](../dev/plans/CNP-PLAN.md) — the design: how a snippet is
  patched, the measurements, and the platform work that is left.
- [CNP.md](../internals/CNP.md) — `--cnp` as a reference: every stencil, helper
  and operator index, and five worked examples from Raku source to the machine
  code that runs.
- [JIT-PLAN.md](../dev/plans/JIT-PLAN.md) — the plan the feature began with,
  and the removed `--jit` backend.
- [CLI.md](CLI.md) — the flag among the rest of the command line.
