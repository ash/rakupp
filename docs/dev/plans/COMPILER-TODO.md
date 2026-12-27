# The native compiler: what is open

*Written 2026-11-29. Nothing here was measured that day. Every figure names
the note it comes from and its date, and the older ones may have moved.*

`--exe` is not finished: a good share of programs do not compile natively, and
some that do run slower than the interpreter. This is the one ordered list of
what that leaves, gathered from the plans and notes that own the details. It
owns none of them: when an item is done, fix it in its owner and remove the
line here.

The order is the argument. A wrong answer comes before a slow one, "never
slower than the interpreter" comes before "faster than C", and coverage comes
before both speed items, because their gains are invisible while one
unsupported construct sends a program back to the bundle.

---

## 0. Measure first

- [ ] **A census of every refusal in each file, not the first.** The census of
  2026-11-18 ([exe-fallback-roast.tsv](../findings/exe-census-2026-11-18/exe-fallback-roast.tsv))
  names one blocker a file, so lifting a construct frees fewer files than its
  count: 0444d23b cleared `EVAL` from 132 files and made 20 native. Owner:
  [V6-PLAN.md](V6-PLAN.md) P5. Last count: 607 of 1,425 Roast files native
  (43%) on 2026-11-20; the target is 90%.
- [ ] **One table of interpreted, `--exe` and `--exe -O` times for each
  benchmark.** "Slower than the interpreter" is five anecdotes today (section
  2). `tools/run-optbench.raku` times `--exe` against `--exe -O` and checks
  the output four ways, and does not time the interpreter beside them. Swap
  the order between rounds: the first command of a round wins by 0.6–2%.
- [ ] **What a bundled program still gets.** A fallback is the AOT bundle, the
  interpreter with native bodies for the routines that qualify. Nobody has
  measured how much of a bundled program's time those bodies cover, so it is
  not known whether a fallback costs all of the gain or part of it.

## 1. Wrong answers

Owner: [TODO.md](TODO.md) section 3, which has the cases in full.

- [ ] **`--exe -O` answers two regressions wrongly** (2026-10-15): the
  "e + acute" join of `nfc-join-window.raku` counts 2 codes for 1, and a
  `uint8` 255 against an `int8` -1 loses `nativeMixedSignNe`'s False.
- [ ] **The `--exe` / AOT findings list** (t/aot): `&?ROUTINE.name` empty,
  `my Int @b` losing its constraint, a read-only parameter that can be
  assigned, an `@` parameter that binds Nil as a one-element list, 18 AOT
  differences in the corpus, and the rest.
- [ ] **An `EVAL` that names a local of the native code around it** dies
  "Variable '$x' is not declared" on the whole-program path (2026-10-16).

The rule that keeps this list short stays: a construct native code cannot
answer correctly is refused and bundled, not compiled.

## 2. Never slower than the interpreter

No owner yet.

The round of 2026-12-22 measured every `tools/bench` program and mutsu's
benchmarks, compiled against interpreted, by instructions retired (wall
time moves with other work on the machine). The losses had three causes,
each a fast tier the interpreter has and compiled code did not:

- **The loop and chain kernels.** A compiled loop (`for` over a Range,
  `while`, `loop`, `repeat`, a statement-modifier `for`) or a `.map`/`.grep`
  chain over a Range now asks the interpreter's kernel first:
  src/codegen/KernelBridge.cpp serializes the statement into the binary and
  rtKernelLoop/rtKernelChain hand it over with the native locals it reads.
  A method or sub the loop calls goes along as an interpreted twin the
  kernel compiles in place (rtMethodTwin, rtSubTwin), with the top-level
  `constant`s it reads. A loop that names an operator or sub the program
  declares, one declared twice, or a name of another kind keeps its native
  code only.
- **A compiled class had no `decl`,** which is how the engine tells a
  program's class from the setting's: `.new` took the general build (2.6x
  the interpreter) and an accessor the general dispatch (7.5x). It has one
  now (rtClassDecl), and a method call on an object goes through the
  interpreter's site cache (rtSiteMethod; src/codegen/CallSites.cpp).
- **Startup.** The `--exe` link exported every C++ symbol, and dyld
  resolved the weak definitions on each launch: 9.2M of the 31.4M
  instructions `say 1` retired before `main`. rakupp's own link already
  hid them (CMakeLists.txt); the `--exe` link does too now.

| Program (instructions, compiled / interpreted) | before | after |
|---|--:|--:|
| tools/bench/objects-steady.raku | 68x | 0.97x |
| tools/bench/objects.raku | 39x | 0.83x |
| mutsu method-call.raku | 19x | 0.85x |
| mutsu time-parts.raku | 5.3x | 0.98x |
| mutsu debug-guard.raku | 4.6x | 0.97x |
| mutsu bench-class.raku | 3.3x | 0.72x |
| mutsu bench-startup.raku (`say` once) | 1.21x | 0.88x |
| tools/bench/intcat.raku | 1.09x | 0.98x |

After it, every one of the 72 programs is at or under the interpreter but
bench-multi-dispatch (1.02x), which bundles, and the compiled output is the
interpreted one in all (lines that print a time aside).

The bridge took too much at first: an outer loop went to the kernel whole
even when the loop inside it had a faster native form. Since 2026-12-24 a
loop keeps its native code when its time goes to lanes on machine words
(codegenBridgeUnlessFast), and a lane that refuses its values hands the loop
to the kernel, not to the boxed form:

| Program (instructions) | bridge first | now |
|---|--:|--:|
| tools/optbench/sieve.raku, `-O` | 1220M | 629M |
| tools/optbench/nummath.raku | 419M | 258M |
| tools/optbench/nummath.raku, `-O` | 418M | 109M |
| tools/optbench/arrayidx.raku | 2821M | 941M |
| tools/optbench/arrayidx.raku, `-O` | 1671M | 941M |

What is left:

- [ ] How often an inner loop turns is a guess (FastLoop::loop takes four
  turns to pay for the boxed work around it). An outer loop kept native round
  an inner one whose lane then refuses its values (a Num passed to an untyped
  parameter) cost 1.3x the bridged form under `-O` on 2026-12-24. A numeric
  method beside the inner loop counts as eight operations: three calls round
  an inner loop of two statements go to the kernel, which is right up to
  about 11 turns and 2x slower at 40 (2026-12-27).
- [ ] A loop inside a closure (a block, a pointy block, a `{ … }()`) is not
  bridged: bridgeOff() keeps the kernel to routine and mainline loops.
- [ ] A sub twin calls no other program sub (its calls resolve in the
  global scope, where compiled code registers none), so a recursive helper
  keeps the native loop; a method twin reads no constant.
- [ ] Programs that bundle (`Compiled (AOT)`) run the interpreter on the
  carried AST, so they cost what it does plus the load: bench-multi-dispatch
  1.02x on 2026-12-22.

The older cases on record:

| Case | Compiled | Interpreted | Source |
|---|--:|--:|---|
| `intcat`, 2M Ints appended to two strings | 52.8 ms | 40.9 ms | [BENCHMARKS.md](../../status/BENCHMARKS.md) |
| the object-kernel program, `--exe -O` | 2.0 s | faster | [OBJECT-KERNEL-PLAN.md](OBJECT-KERNEL-PLAN.md) |
| an accessor call, `$p.x` | 127 ns | 72 ns | [PERF-REVIEW-2026-11-02.md](../findings/PERF-REVIEW-2026-11-02.md) §1.3 |

And two where the compiled form loses to itself:

- A `num` sub is 2.8× slower compiled than an untyped one, and `numloop` is
  49× C in its native form against 1.0× untyped (PERF-REVIEW-2026-11-02).
- Three kernels written with native types run 1.1–1.6× slower under
  `--exe -O` than untyped, and `-O` makes a native-array program 2× slower
  through a bug ([FORTRAN-GAP-2026-10-24.md](../findings/FORTRAN-GAP-2026-10-24.md) §5.1).

One cause is named for two of them: compiled code takes the general path where
the interpreter has a fast one at its call site (`plainAccessorSlot` for the
accessor, the method call for the object kernel).

- [ ] **A gate:** for each benchmark, `--exe` and `--exe -O` take no longer
  than the interpreter, beyond the run's noise. It needs the table of section
  0 first.
- [ ] **Fast paths the two engines share.** Where the interpreter skips the
  general path, compiled code calls the same routine. Start with the accessor
  and the method call.
- [ ] **Re-measure the five cases** on today's build before fixing any; the
  oldest is from 2026-10-24.

## 3. Coverage

Owner: [V6-PLAN.md](V6-PLAN.md) P5, with the table of first blockers.

Lifted since the census: allomorph literals and a class declared in a routine
or block (2026-11-19), then core parents, declarations as values and
conditions, `@` binding, captures and sigilless names (2026-11-20).

- [ ] **`EVAL`**, the largest blocker: 133 files by the census, 72 of them
  reading the program's names and 44 running code built at run time.
- [ ] **The metamodel:** `.^methods`, `.^attributes`, `.^lookup`, `.HOW`. 42
  files; the native class table is no metaobject.
- [ ] **Roles and packages**, parameterized types, symbolic references.
- [ ] **Multi dispatch guards:** required nameds, `where`, `:D`/`:U` and
  ancestor candidates.
- [ ] **`state` variables and assignment to a slice**, refused since
  2026-10-03 because they compiled wrongly.
- [ ] **CATCH and phasers, `$=pod`, a regex with code blocks,** a closure that
  writes a captured local.
- [ ] **A subset in a class body:** native classes never registered it, so a
  valid value was refused (advent2012-day03.t bundles for it, 2026-11-20).

## 4. Compiled code without the box

Owner: [NUM-UNBOX-PLAN.md](NUM-UNBOX-PLAN.md), with [INFER-PLAN.md](INFER-PLAN.md)
for the types nobody declared.

Where `-O` leaves the box it is at C's speed already: a chain of float adds
runs at 0.47 ns an iteration, clang's figure. Elsewhere it is 6–190× slower,
and the time is boxes built, checked and freed, not arithmetic.

- [ ] **A refusal census** of where a lane ends (the plan's next step).
- [ ] **Num twins of routines**, so a lane survives a call.
- [ ] **Native arrays under `--exe`** (P2) and **elements read as words** (P3).
- [ ] **Small arrays that never leave their routine.**
- [ ] **A routine declared native throughout compiles to a plain function**,
  with no guard and no bail: its only exit is division by zero, which the
  boxed code takes too. This is the step FORTRAN-GAP-2026-10-24 adds to the
  plan, and the one its 16× engine factor waits on.
- [ ] **One fact layer for inferred types**, read by the `--exe` loop lanes,
  the routine lanes and NATIVE-MATH phase 4 alike (INFER-PLAN).

## 5. Fortran-class kernels

Source: [FORTRAN-PACKING-2026-11-07.md](../findings/FORTRAN-PACKING-2026-11-07.md).
Untyped Raku under `--exe -O` is level with gfortran on sum and dot. What is
left, in ms a pass against gfortran `-O3`:

| | Raku | gfortran |
|---|--:|--:|
| axpy, `c = 2a + b` over ten million doubles | 13.76 | 2.55 |
| matmul, 200×200, loops | 6.18 | 1.86 |
| matmul, gfortran's intrinsic | 6.18 | 0.34 |

- [ ] **Hoist the bounds checks out of the loop.** The lane checks three
  subscripts and notes each store for a bail on every iteration, so axpy does
  not vectorize. The range and the lengths are known at entry. This is the
  note's own next step.
- [ ] **matmul's 3.3×** was measured and not explained.
- [ ] **Whole-array operations:** the intrinsic's 5.5× over its own loop is a
  blocked library routine, not a better loop. Matching it means recognising
  the pattern and calling one.
- [ ] **Native types interpreted** are slower than untyped packed arrays, 37–86
  ms against 25–71, and nobody has looked at why.

The other 3× of the Fortran gap is not the compiler's: it is the program's data
layout, and the Rust and C++ versions with the Raku layout pay it too
(FORTRAN-GAP-2026-10-24).
