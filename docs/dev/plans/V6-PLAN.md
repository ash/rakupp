# Plan: v6.0.0 — Raku that is even faster

*Written 2026-09-26, before any code, alongside [V5-PLAN.md](V5-PLAN.md): v5 is
about errors, v6 is about speed. "Speed" here has four parts: time on the
workloads where Rakudo still leads, memory per value, time to compile and load,
and how much of Raku the native compiler handles without falling back. Beside
the four, one feature: `use` in the web editions (issue #83, P7). Work starts
after v5.0.0 is tagged.*

*The interpreter-speed items of P2, P3 and P6 are put in order, with the
2026-09-30 findings, in [INTERP-SPEED-PLAN.md](INTERP-SPEED-PLAN.md).*

*Every figure below comes from the 2026-09-26 survey
([../findings/survey-2026-09-26/](../findings/survey-2026-09-26/)). The box was
carrying a load average of about 3 while it was taken, so the times are ratios
of minimum-of-five runs and the profiles are sample shares. Memory figures are
peak RSS and do not depend on load. P0 re-takes the time ratios on a quiet
machine before any batch is judged against them.*

---

## What v6.0.0 waited for (decided 2026-12-24)

*v6.0.0 is this plan with its first three numbers met. The rest is still open.*

**Only the first number below, speed parity with Rakudo, holds the release.**
The second and third are met. The others, native coverage under `--exe`,
compile and load time (a warm Cro among them) and `use` in the web editions,
are postponed to a release after v6.0.0 or to v7. Their phases stay here as
written.

**The first number is met on the development machine.** Measured on
2026-12-24 on the M4 against Rakudo 2026.11, with main at 5fe70876 built as
the release is: `tools/pgo-profile.sh`, then the release flags, for arm64
only. All 27 perf-guard kernels are here, the short ones with four to ten
times the iterations. An empty program's time is taken off both sides. Each
figure is a ratio of medians, of twelve runs for the first five kernels and
of six for the rest, the two engines taking turns:

| kernel | v5.13.0 ÷ Rakudo | now ÷ Rakudo |
|---|---:|---:|
| `sharedappend` | 0.83 | 0.80 |
| `exprnext` | — | 0.72 |
| `substrloop` | — | 0.67 |
| `junction` | 0.62 | 0.62 |
| `junctionwide` | 0.36 | 0.36 |
| `multimeth` | 5.20 | 0.19 |
| `subcall` | 7.20 | 0.16 |
| `userplus` | — | 0.16 |
| `method` | 0.16 | 0.15 |
| `rats` | — | 0.14 |
| `attrread` | 2.55 | 0.13 |
| `multidecline` | 2.52 | 0.11 |
| `privmeth` | 4.22 | 0.11 |
| `regexloop` | — | 0.11 |
| `hash` | — | 0.08 |
| `strpass` | 2.54 | 0.08 |
| `strscan` | — | 0.08 |
| `mainnext` | — | 0.06 |
| `objnew` | 1.03 | 0.06 |
| `prepend` | — | 0.05 |
| `asg` | — | 0.04 |
| `fib` | — | 0.04 |
| `multiwhere` | 0.96 | 0.04 |
| `loopsum` | — | 0.01 |
| `mainwhen` | — | 0.01 |
| `intcat`, `loadtime` | — | under 0.01 |

The nearest one, `sharedappend`, took 0.085 to 0.096 s against 0.105 to
0.127 s, so the two do not overlap in any row. The load was 2 to 3, except
for `hash`, `intcat`, `loadtime`, `rats`, `regexloop` and `userplus`, timed
at 3 to 6. `multiwhere-steady`, which run-bench has and perf-guard has not,
is 0.04. The first column is the earlier measurement of the same day; a dash
is a kernel that was timed then at its shipped size only.

**Measured again on 2026-12-31**, against Rakudo 2026.12, with the release build
of 33bf4669, six rounds, a load of 3 to 6. perf-guard has 30 kernels now. 29 were
ahead, `exprnext` (0.76) and `junction` (0.70) the nearest; one of the three new
ones, `expmod`, was not, at 1.04 to 1.10. With its products summed four to a turn
([NUMERIC-KERNELS-PLAN.md](NUMERIC-KERNELS-PLAN.md)) it is at 0.90 to 0.92, and
all 30 are ahead. The other new ones are `primes` 0.38 and `bigdiv` 0.36. The
second and third numbers hold too: the #47 driver 0.49, and every row of the
memory table below Rakudo's, objects the highest at 0.76.

The six that stood above 2 had one cause: the loop kernels declined the loop,
so each call ran on the walk. The kernels now take a private method, a multi
whose candidate the argument types decide, a sub with `Str`, native or `is rw`
parameters, and a read of `@!a[…]`, all compiled in place. `objnew` compiles
because a loop whose variable was unset asks again after one iteration.

**The walk itself is no faster.** A loop the kernels still decline runs as
before. Ten small loops in the same style showed what was left; eight compile
now. Timed on 2026-12-24 with builds without a profile, ten times the
iterations, the median of three before and six after (÷ Rakudo):

| loop | before | now |
|---|---:|---:|
| a sub that calls another sub on a `Str` | 3.74 | 0.04 |
| a sub given an array | 2.14 | 0.05 |
| a sub with a named argument | 1.92 | 0.04 |
| a multi with a literal parameter, recursive | 1.51 | 0.07 |
| a sub that reads an outer variable | 1.45 | 0.02 |
| `@!a.push` and `.pop` in a method | 1.41 | 0.06 |
| `multiwhere-steady` | 1.08 | 0.04 |
| a multi on two classes, called on list elements | 1.04 | 1.06 |
| a method on each object of a list | 0.42 | 0.42 |
| methods that write an attribute, public and private | 0.02 | 0.01 |

The multi on two classes is the one still on the walk and no faster than
Rakudo: a kernel holds no list of objects.

Also still on the walk, and not timed: a call whose value is taken while it
writes a variable of the program, a parameter with an alias (`:width($w)`), an
optional one left out, `for` over an array parameter, and a multi of `Str`s
that calls itself.

---

## The numbers a stranger can re-measure

1. **Every perf-guard kernel at or below Rakudo's time, at steady state.** The
   shipped kernels include Rakudo's ~80 ms of startup and warm-up. That is why
   BENCHMARKS.md reads `objects` at 1.4× and `multiwhere` at 2.5×; at ten times
   the work they read **2.93×** and **4.8×**.
2. **Issue #47 at parity.** A Math::NumberTheory driver (11 functions, n ≤
   3000) reads **2.35×** Rakudo's time, and Graph is still to be measured.
3. **Memory per element at or below Rakudo's,** on every row of the table
   below. Seven rows are above it today, one of them by 26×.
4. **`--exe` compiles ≥ 90% of the fully passing Roast files natively,** on
   Roast's `spectest.data` list, as in V5-PLAN. On 2026-09-26 it compiled
   **773 of the 1,189 listed files** that fully passed in the last full run
   (65%) ([exe-fallback-roast.tsv](../findings/survey-2026-09-26/exe-fallback-roast.tsv)).
   The last such count was 389 of 416, at v1.0.
5. **Compile and load time, halved:**
   - an `--exe` hello's translation unit: 0.93 s
   - a warm `use Cro::HTTP::Router`: about 58 ms
   - `-c` on large sources: 76–190k lines/s
6. **Issue #83 closed.** `use` works in the playground, in embeds and under
   `--target=js`. The raku.online module collection lists every distribution
   whose tests pass on Raku.js, and nothing it lists fails there.

### Where the numbers stand, 2026-11-18

Re-measured on the M4 at v5.9.0 + 0444d23b, load about 2.3 (times are best of
three; memory does not depend on load):

1. **Not met.** `objects-steady` 1.41 s against Rakudo 2026.09's 0.94 (1.51×),
   `multiwhere-steady` 1.38 against 0.84 (1.64×). Only these two kernels have
   steady-state variants; the quiet-machine table P0 owes is still owed.
   *Later the same day, met for these two:* `objects-steady` 0.77 s against
   0.91 (0.84×, 33.07G → 19.29G instructions retired) and `multiwhere-steady`
   0.81 against 0.82 (1.00×, 33.45G → 20.89G), interleaved best of six at a
   load of 9–12, against the tree before built beside it (1.42 s and 1.33 s).
   Seven changes (fb3f9db0 to 3b004277), each with its file under `t/regression/`: `my $x = <method
   call>` on the declaration lane (`decl-call-lane`), a hash's entry chunks
   from the slab pool (`hash-chunk-slab`), a plain class's default
   construction planned once (`plain-class-new-fill`), `$!x` and `$.x` read by
   what the node knows of the class (`attr-read-site`), the same for a method
   call's lookup (`method-call-site`), a lean lane for a plain method
   (`plain-method-lane`), and `where * > 0` of an Int compared without a call
   (`where-int-compare`). perf-guard on the two trees: `method` −32%,
   `attrread` −24%, `privmeth` −26%, `multimeth` −25%, `multiwhere` −43%,
   `objnew` −22%, every other kernel within the run's spread. `multiwhere`
   has no margin: the redispatch frame a candidate is run under (two
   `std::function`s and a copy of the arguments, ~6% of the kernel) is still
   built for a body that cannot redispatch, and the loop around the call is
   38% of it.
2. **Met** (P0, 2026-11-05): the #47 driver 0.66× interpreted and 0.39× under
   `--exe`, Graph's diameter 0.81×.
3. **Met.** `tools/run-memory.raku`: every row below Rakudo's, the highest
   objects at 386 against 498 bytes an element (0.78×), Rats 0.54×, hashes
   0.56×.
4. **38%, and further from 90% than in September.** 545 of the 1,425 files
   v5.9.0 passes compile natively (`rakupp --cpp` from the Roast checkout,
   exit 0), against 773 of 1,189 (65%) on 2026-09-26. Of the 1,178 files both
   runs measured, 266 that compiled then bundle now and none went the other
   way before 0444d23b: the `--exe` parity round's refusals keep a program
   interpreted where native code answered wrongly, EVAL (be3038db) and a class
   declared in a routine the largest of them. 0444d23b narrowed the EVAL one
   (525 → 545). The first blocker of each file is in
   [exe-census-2026-11-18/](../findings/exe-census-2026-11-18/exe-fallback-roast.tsv);
   P5 lists them.
   *2026-11-19:* 577 (40%): allomorph literals and classes declared in a
   routine or block compile (19 and 13 files), each newly native file giving
   the interpreter's TAP but for three that run or read `$*EXECUTABLE` and
   `$*PROGRAM`, which are the binary.
   *2026-11-20:* 607 (43%): the first round of mechanical constructs (core
   parents, declarations as values and conditions, `@` binding, captures,
   sigilless names) adds 31 files, each giving the interpreter's TAP; one,
   advent2012-day03.t, bundles now, refused for a subset in a class body,
   which native classes never registered (a valid value was refused).
5. **Not met.** An `--exe` hello builds in 0.65 s (the plan's whole-build
   figure was 1.10 s, 0.77 after the precompiled header); a warm
   `use Cro::HTTP::Router` takes about 130 ms, against the survey's 58 ms on
   the M3. `precompRead` is as the survey found it (below, P1).
6. **Not met.** `--target=js` compiles a `use`d module in, and refuses one it
   cannot find or that uses something outside its core (`use JSON::Fast`:
   `is repr`). The engine surface, the page side and the collection of P7 are
   not started.

---

## What the survey measured

### Time (ratio = rakupp ÷ Rakudo; above 1 means rakupp is slower)

| workload | ratio | where the time goes |
|---|---:|---|
| `objects` ×10 | 2.93 | the "does it do `Rational`" check on every default `.new` (11.8%); class-name resolution at each use (~6%); a 4,032-byte hash block per object (~6%); string compares of operator names (10%) |
| `multiwhere` ×7.5 | 4.8 | `where` evaluation: 33%. Every call builds an Env, defines `$x` and `$_` in a hash map and re-curries `* > 0` |
| multi method without `where` | 2.8 | the dispatch lambda: 64%, ~650 ns per call |
| 1M `.new` + accessor | 3.1 | `strlen`/`memcmp` through the dylib stub: 26% of self time |
| Math::NumberTheory driver | 2.35 | `scoreCandidate`: 44% |
| — `euler-phi` alone | 4.4 | ~1.1M calls to the module's `multi infix:<gcd>`. All six candidates fail every time, then the builtin answers |
| builtin `gcd` loop, module loaded | 2.3 | 0.26 s without the module, 0.81 s with it; Rakudo 0.31 → 0.35 |
| sort with a comparator and a key | 1.22 | `Value::orderVal` interns twice per compare under a `shared_mutex` (6.9% + 2.5% locks); `exprYieldsContainer` walks the AST per statement (~5%); `Env::define` of placeholders (4.8%) |
| split / map / uc / join | 1.10 | ~1,300 `m == "…"` checks before a builtin Str method is found: ~175 ns per call against Rakudo's 15–25 |
| return / next / last / CATCH | 1.08 | control-flow exceptions: ≤0.5% |
| grammar `jg.raku` api / deep | 0.57 / 0.79 | a 4,032-byte hash block: 11.5%; the memo hash: ~15%; the replay `std::set<tuple>`: 4.6% |
| lazy Seq pipelines, hash-of-arrays, word frequency | 0.74, 0.73, 0.31 | — |
| JSON::Fast `from-json` | 0.13 | — |

Present in every profile: `tctx_` thread-local access (3–5%), shared_ptr
release (4–12%), and malloc/free (4–24%). The last two fall mostly as P2 and
P3 land.

### Memory (bytes per element; empty-program RSS is 7 MB for rakupp, 147 MB for Rakudo)

*Re-measured 2026-10-01* (peak RSS above an empty program, after the 80-byte
`Value`, the small ValueHash chunk and realloc growth): 200k objects 796,
200k two-key hashes 886, 1M `my int @a` 83, 1M Ints 83, 1M Rats 485, 1M short
Strs 163, 1M Int-keyed Pairs 582, 1M Str-keyed Pairs 276, 1M `[$_, $_+1]` 373,
a 1M Int → Str hash 340. The table below is the 2026-09-26 survey.

*Re-measured 2026-11-05* with [tools/run-memory.raku](../../../tools/run-memory.raku)
(rakupp / Rakudo, empty programs 7.5 MB / 102 MB): 200k objects 608 / 493,
200k two-key hashes 767 / 745, 1M `my int @a` grown by push 83 / 64 and built
as `my int @a = ^N` 9 / 33, 1M Int-keyed Pairs 195 / 205, 1M Rats 436 / 211,
1M Ints 83 / 163, 1M Nums 82 / 150, 1M short Strs 83 / 196, 1M Str-keyed
Pairs 195 / 307, 1M `[$_, $_+1]` 292 / 480, a 1M Int → Str hash 266 / 300.
Four rows are above Rakudo's: Rats 2.06×, the pushed `my int @a` 1.29×,
objects 1.23× and hashes 1.03×. Of the two `my int @a` rows only the one
built from a list is packed: an empty `my int @a` grown by `push` or by index
stays an array of Values (91 MB peak for 1M either way, 17 MB for `= ^N`).
*The same day:* an empty `my int @a` is packed from its declaration
(SPEED-BACKLOG 49), and the pushed row is 17 bytes an element against
Rakudo's 63 (0.28×); and a Rat's parts are a payload of their own (P3.3), so
1M Rats are 163 bytes an element against 211 (0.77×); and an object's body
and every hash are leaner (P3.11): objects 609 → 512 (1.04×), hashes 769 →
663 (0.89×). One row is above Rakudo's: objects.

| workload | rakupp | Rakudo | ratio |
|---|---:|---:|---:|
| 200k two-attribute objects | 4,780 | 312–526 | **11×** |
| 200k two-key hashes `%(a => …, b => …)` | 4,510–4,620 | 547–734 | **7×** |
| 1M-element `my int @a` | 262 | ~10 | **26×** |
| 1M Int-keyed Pairs | 779 | 206–241 | 3.5× |
| 1M Rats | 617 | 157–222 | 3.2× |
| 1M Ints in an array | 263 | 122–157 | 1.9× |
| 1M Nums in an array | 262 | 110–167 | 1.9× |
| 1M short Strs | 262 | 140–209 | 1.5× |
| 1M Str-keyed Pairs | 424 | 269–289 | 1.5× |
| 1M `[$_, $_+1]` | 584 | 438–467 | 1.3× |
| hash, 1M Int → Str | 188 | 272–283 | 0.7× |
| a 50k-line program under `-c` | 3.3 KB/line | 25 KB/line | 0.13× |

- About 128 bytes of each array row is garbage from growing the array: macOS
  keeps the old blocks resident.
- `objects.raku` makes 10 mallocs per object and churns 996 MB. A 4,032-byte
  `std::deque` block for the attributes is 81% of those bytes.
- `%h.elems` builds every Pair: 613 MB peak, against 194 MB for `+%h`.

**Type sizes (libc++):**

| type | bytes |
|---|---:|
| `Value` | 128; its `CowStr` alone is 40 |
| `ObjectData` | 280, 128 of them an inline `Value boxed` |
| `ValueHash` entry | 168 |
| `Callable` | 664 |
| `VarExpr` | 360 |

### Compile and load

| where | measured | mechanism |
|---|---|---|
| lexer | 24.5% of `-c` on a 188k-line file | `kLexOps` scan builds a `std::string` per table entry, per operator token (Lexer.cpp ~3725) |
| warm module load | `precompRead` 34% of a warm Cro load | files are copied through `ss << rdbuf()` (22%); every dependency of every entry is re-hashed (455 reads for 68 modules); `buildInstalledDistribution` re-parses a dist's META for each of its modules (10%) |
| `$*DISTRO` | +10 ms per process (3.3 → 13 ms) | any method spawns `sw_vers` and reads a licence file (MethodCallPart2.cpp ~890); 89 battery files use it, 252 of the uses are `.is-win`; 16% of a warm Cro load |
| operator pre-scan | `-c` on `use Cro::HTTP::Router` 14.1 ms, JSON::Fast 3.6 ms | Parser.cpp ~936–953 follows every transitive `use` |
| precomp cache | 23,823 entries, 77 MB; 1,037 copies of Test::Util | `precompPath` absolutizes `.` and `lib` into the key, so each working directory is a cold load |
| `--exe` build | hello TU 0.93 s, 0.61 s of it headers; `range-int.t` 52 s at -O2, 18 s at -O1, 1.2 s at -O0 | the whole mainline is one C++ function; optimisation time on it grows faster than its size |

### What `--exe` falls back on (first blocker per program)

| construct | Roast (`spectest.data`) | `t/` | total |
|---|---:|---:|---:|
| multi dispatch: nested multi, parent-class candidate, `:D`/`:U`, `where` | 61 | 28 | 89 |
| role / package | 28 | 51 | 79 |
| allomorph literal `<42>`, `<1 2 3>` (reported as "NK 24") | 52 | 18 | 70 |
| regex / `s///` with a code block or a variable | 37 | 22 | 59 |
| phasers, CATCH | 14 | 44 | 58 |
| assignment to an unsupported target | 40 | 18 | 58 |
| a declaration as a sub-expression (`if (my $x = …)`) | 32 | 10 | 42 |
| misc: do-loop values, `xx *`, `redo`, `subset`, non-literal enum | 20 | 20 | 40 |
| parameterized types: `Buf[uint8]`, `array[int]` | 24 | 10 | 34 |
| `\( )` Capture literal | 20 | 10 | 30 |
| other prefix operators | 18 | 11 | 29 |
| `::("…")` symbolic reference | 11 | 16 | 27 |
| `$=pod` / `$=finish` | 18 | 1 | 19 |
| other | 53 | 34 | 87 |

`--cnp` covers 7 of the 34 loops in `examples/` and `tools/bench`
([cnp-refusals.tsv](../findings/survey-2026-09-26/cnp-refusals.tsv)). The
refusals:

| reason | loops |
|---|---:|
| calls | 13 |
| array index | 6 |
| hash element | 4 |
| given/when or a nested `for` | 2 |
| regex | 1 |

None of the 9 loops in the real workloads was eligible.

---

## Phases

### P0 — measurement first

- **Steady-state variants of `objects` and `multiwhere`,** and the #47 driver,
  as kernels. A new kernel has to be named in four lists; three of them fail
  silently. *Done 2026-11-05 for the first two:* `objects-steady` (×10) and
  `multiwhere-steady` (×7.5) in `tools/bench/` and run-bench's list, and the
  second named in `t/run.raku`'s list of known `--exe` fallbacks. Interleaved
  best of six at a load of 3.4–3.7, rakupp ÷ Rakudo: `objects-steady` 1.56×
  interpreted and 1.81× under `--exe`, `multiwhere-steady` 1.70× interpreted,
  where the shipped sizes read 0.78× and 0.87×. Under `--cnp` the multi row
  is slower still: `multiwhere` 0.18 → 0.28 s, and a two-candidate multi
  without a `where` 0.15 → 0.19 s, against the interpreter alone.
  *The #47 driver, 2026-11-05:* `tools/bench/issue47/numbertheory.raku`,
  eleven of Math::NumberTheory 0.1.4's functions over 1 .. 3000, in
  run-bench as `issue47`, which skips the row where the module does not load.
  Interleaved best of six: 4.11 s interpreted, 3.23 s under `--exe`, 3.40 s on
  Rakudo — 1.21× and 0.95×, where the survey read 2.35×. Ten of the eleven
  functions are faster here, three to fifteen times at this size, and
  euler-phi is the whole distance (3.16 s against 1.38 alone; see P2's
  dispatch cache). *After the dispatch cache's "no candidate" entry, the same
  day:* 2.21 s interpreted, 1.29 s under `--exe`, 3.33 s on Rakudo — 0.66× and
  0.39×. With Graph's diameter at 0.81×, issue #47 is at parity on both of
  its workloads. carmichael-lambda is left out, so the row stays the one
  measured here: rakupp's `[lcm]` skipped the module's Rat candidate, which
  Rakudo uses (fixed the same day: a metaop's step meets the program's own
  operator as the operator written out does).
- **Install Graph's dependencies** (BinaryHeap, Data::TypeSystem) under both
  engines and measure it. *Done 2026-11-05:* Graph 0.1.3 depends on
  LeftistHeap and Data::TypeSystem, not BinaryHeap, and all three were already
  in the module store the two engines share. `Graph::Grid.new(20, 20).diameter`
  takes 15.05 s here and 18.52 s on Rakudo (0.81×), best of three interleaved
  runs at a load of about 2.
- **`tools/bench/memory.raku`:** the bytes-per-element table for both engines,
  so row 3 of the numbers can be re-measured. *Done 2026-11-05* as
  [tools/run-memory.raku](../../../tools/run-memory.raku), outside
  `tools/bench/`, whose programs `t/run.raku` requires to compile natively.
  Its first reading is under "Memory" above: four rows are above Rakudo's.
- **The malloc census as a tool:** allocations per operation for `objects` and
  a hash loop. *Done 2026-11-05*
  ([tools/malloc-census.raku](../../../tools/malloc-census.raku)): mallocs and
  requested bytes per operation, from runs at N and 2N. One `objects`
  iteration makes 2 mallocs (480 bytes, one per object), a `K.new` 1, and a
  method call, a call into a `where` multi and `%c{$_ % 1000}++` none. A
  closure made and called makes 1.94 (1.4 KB). `for %h.kv -> $k, $v` and
  `$t += $_ for (^N).map({ … })` make almost none, but request about 650 and
  500 bytes an element through `realloc`: each builds its whole list before
  the loop runs (the `.map` one peaks at 164 MB for 1M elements and 316 MB
  for 2M).
- **Profile a `die`/CATCH round trip** (~70 µs here, ~4.5 µs on Rakudo).
  *Done* (9cc30857, a CATCH takes its error by hand). *Re-timed 2026-11-05:*
  `try { die }` 200k times, 16.5 µs a round trip interpreted, 3.1 µs under
  `--exe`, 3.2 µs on Rakudo. A sub with a `CATCH` that dies on half of 200k
  calls, 25 µs a `die` in both lanes (`--exe` bundles the program) and 105 µs
  on Rakudo; each of those `die`s throws twice.
- **Measure `--exe`'s exception share.** The claim that exceptions dominate
  `--exe`'s distance from hand-written native code was measured on the WASM
  build only ([rakujs/INTERNALS.md](../../../rakujs/INTERNALS.md)).
  *Done 2026-11-05*
  ([tools/throw-census.raku](../../../tools/throw-census.raku), which times
  each C++ throw to its catch): no exception is thrown by any program in
  `tools/bench/`, interpreted or native, nor by `return` from a loop, a
  nested `last`, `when` in a sub, or perf-guard's mainnext, mainwhen and
  exprnext. Only `die` throws, and a program that dies in a loop spends all
  but a few percent of its time between the throw and the catch. The WASM
  finding was the `-fexceptions` trampolines, a cost native code does not
  have: exceptions explain none of `--exe`'s distance on the kernels.
- **Re-take the time table** on a quiet machine. *Not done 2026-11-05:* the
  load average stayed between 2 and 3.7 all session.

### P1 — small and independent

Each item is gated alone, so its effect has a number:

- **`Value::orderVal`:** three prebuilt statics instead of two interns per
  compare. *Done 2026-10-14.*
- **The lexer:** a switch on the first byte, with precomputed lengths. Reserve
  the token vector. *Done 2026-10-14:* `kLexOps` indexed by first byte, the
  token vector reserved at a token per 4 bytes (7.2 measured over 700 files),
  and the parser's `classifyInfix` — ~150 string compares per token, 13% of
  `-c` — asked once per spelling. `-c` on a 150k-line program 826 → 632 ms,
  peak RSS 1,100 → 854 MB.
- **`$*DISTRO`:** load it lazily, only for `version`, `release`, `desc` and
  `gist`, and read the version with `sysctlbyname("kern.osproductversion")`
  instead of spawning. *Done 2026-10-14:* `kern.osproductversion` and
  `kern.osversion`, `sw_vers` only as a fallback, the licence page only for
  `.desc`; `rakupp -e '$*DISTRO.is-win'` 40 → under 10 ms.
- **`precompRead`:**
  - read each file in one call
  - remember each file's hash for the life of the process, so content still
    validates and timestamps are never trusted
  - parse each distribution's META once
- **Stop building temporary lists:**
  - `%h.elems`
  - `EXPR for ^$n` (Interpreter.cpp ~15205), which flattens the Range where the
    block form does not
  - reducers that call no user code — `elems`, `sum`, `min`, `max`, `join` —
    which should borrow as `hashDirect` does (MethodCallTail.cpp ~1778) instead
    of snapshotting through `toList`

  *Done 2026-10-14*, except `join`: `%h.elems` was already answered without
  Pairs; `STMT for ^$n` walks the Range by its ends (`f($_) for ^5_000_000`
  peak 410 → 9 MB); `.sum`/`.min`/`.max` with no arguments over a plain Int
  array (`.sum` over Nums too) fold the live array (borrowedNumericFold), any
  other element taking the old arms — 20 calls over 1M Ints: `.sum` 0.29 →
  0.07 s, `.max` 0.43 → 0.05, `.min` 0.26 → 0.05. `.elems` is answered at the
  method's entry.
- **Grow arrays by `realloc`** when `bitwiseRelocOk()` holds (ValueVec.h
  ~172–197; `growAndBuild` builds the new element first). A C probe halves
  large arrays on macOS. Linux is not measured. *Done 2026-10-01:* blocks past
  the pooled sizes come from malloc and grow by realloc; peak RSS per element
  1M Ints 165 → 83, 1M short Strs 246 → 163, 1M Rats 568 → 485, 200k objects
  894 → 796, 1M `[$_, $_+1]` 455 → 373; perf-guard level.
- **Cache the "does it do Rational" answer** as a tri-state on `ClassInfo`
  (MethodCallPart2.cpp ~6174). *Done* (`ClassInfo::rationalNew`), and a plain
  class's `.new` skips the question altogether since 944fda3b.
- **Cache a class name's resolution** on its node, keyed by the symbol
  generation. *Not done, 2026-10-14:* a NameTerm resolves lexically too (a
  `::T` capture, a `my class`), so a cache needs to know the name is bound in
  no scope, which nothing records; the NameTerm arm (evalRareExpr) is at most
  7% inclusive of a 10× `objects` run.
- **Store `exprYieldsContainer`** on the node instead of walking the AST per
  statement. *Done:* ExprStmt::yieldsContainer, and ReturnStmt's since
  2026-10-14.
- **Precompute placeholder names** and bind them to pad slots; build `@_` only
  when the block reads it. *Done 2026-10-14* (`@_` earlier): a block's
  placeholders are slots of its pad under the bare name, and a `$^a` read is
  annotated with that slot (resolvePads). `.sort({ $^a.abs <=> $^b.abs || … })`
  over 100k −12%, `.map({ $^x + $^y })` −24%, a two-placeholder block called
  300k times −18%.
- **Grammar replay:** flag tree membership on the node instead of building a
  `std::set<tuple<string,long,long>>`. *Done 2026-10-14* as a hash set of
  (name view, from, to): the log entries are not tree nodes, so a flag on the
  node could not answer for them. `jg.raku parse api.json` 106–109 → 99–102 ms.
- **`execBlock` and `runLoopBody`** take `shared_ptr<Env>` by `const&`
  (Interpreter.h ~1146). *Done 2026-10-14 for runLoopBody* (and
  runNextPhasers). execBlock and its halves MOVE the parameter into
  `tctx_.cur`, so by value costs one count already, and a `const&` aliasing a
  caller's `tctx_.cur` would be emptied by that move.
- **`providedArgs.reserve`** (MethodCallPart2.cpp ~626). *Done:* eight on the
  stack, spilling past them.
- **Free the parser's token vector** after the parse: 48 MB of the 136 MB live
  heap on a 50k-line file. *Done 2026-10-14* (Parser::releaseTokens, on the
  run path): a 150k-line program resident at 1,108 → 873 MB while it runs.
- **Stop `Array.shift` being O(n).**

### P2 — dispatch

- **A multi-dispatch cache.**
  - Key: the dispatcher, the argument count, each argument's type, `ClassInfo*`
    and definedness, and the named-argument names.
  - Value: the winning candidate, or "the builtin answers".
  - Used only when every candidate is purely nominal; invalidated through
    `noteSymbolMutation`.
  - The redispatch context (the `visited` set, a heap `std::function` with 5–9
    captures, `RedispatchCtx`) is built lazily, only for a body that uses
    `callsame`/`nextsame`.
  - `scoreCandidate`'s per-candidate vectors go.
  - This is most of issue #47. [DISPATCH-PERF-PLAN.md](DISPATCH-PERF-PLAN.md)
    left `scoreCandidate` "to its own plan", and this is that plan.

  *Done 2026-10-01* (4b537aa9), monomorphic: one entry per dispatcher
  (`Callable::dispatchCache`), keyed by each argument's kind, native width
  and class, and invalidated by the candidate count and the symbol
  generation `noteSymbolMutation` bumps. The dispatch is a lambda on the
  frame, `visited` and the parameter vector are inline, and the score vectors
  come from a per-thread pool, so a multi-method call allocates nothing.
  `multimeth` 308 → 148 ms, `multiwhere` 586 → 315 ms. *2026-10-04*
  (944fda3b): candidates with a positional `where` are cached too, through a
  table from the `where`s' outcomes to the winner; `multiwhere` −38% more.
  Only a winning candidate is stored, so a dispatch the builtin answers is
  not cached, and a candidate with a named parameter makes its dispatcher
  uncacheable. The first of those was all of the #47 driver's distance (P0):
  euler-phi's `$_ gcd $n` scored Math::NumberTheory's six `infix:<gcd>`
  candidates, none for two Ints, at every call, ~11,000 instructions, and the
  dispatcher was not even cacheable, its candidates naming `Rat` and
  `Complex`. *Done 2026-11-05:* a sub's entry may say that no candidate takes
  the shape, so the dispatch goes straight to its built-in fallback, and
  `Rat`, `FatRat`, `Complex` and `Bool` count as nominal parameter types. A
  module-free twin 7.47G → 3.31G instructions (1.94G with no candidates);
  euler-phi over 1 .. 3000 3.37 → 1.39 s, Rakudo 1.54.
- **`where` constraints:** cache the constraint's Code on the `Param` when it
  reads no earlier parameter and no `self`, as `SubsetInfo::whereBlock` already
  does, and call it directly. *Done 2026-10-01* (4b537aa9): a `where` that
  reads nothing per call (`Param::whereStatic`) is built once in the
  candidate's declaration scope (staticWhereCode). A WhateverCode over a
  variable, `* > $lim`, is still built per check.
- **Operator names as integers in hot paths.**
  - `applyArith` has 172 `op ==` sites, and `typeMatchesArg`, `coreEnumValue`
    and `isKnownTypeName` compare strings the same way. Wrap the name in an
    `MName`-style view at function entry, as MethodName.h does for methods.
  - Extend the Int fast path past two-character operators, to `<=>`, `cmp`,
    `%%`, `div`, `mod`, `gcd` and `**`. *Done 2026-10-21* (`<=>` and `cmp`
    earlier), with `lcm`, `min` and `max`: REVIEW-PARALLEL-2026-10 O16.
- **A dispatch table for builtin methods,** replacing the chain of about 1,300
  string compares. [DISPATCH-PERF-PLAN.md](DISPATCH-PERF-PLAN.md) §5 named it
  as a precondition.
- **Inline caches keyed on type:** dispatch on the invocant type first, then
  on the name within that type. This is the conclusion of
  [METHOD-DISPATCH-EXPERIMENT.md](../experiments/METHOD-DISPATCH-EXPERIMENT.md):
  the 198 type-guard arms are what make the chain long.
- **The thread-local execution context** (DISPATCH-PERF-PLAN phase 2): about
  1,200 direct `tctx_.` sites.
- **The cost of a `die`,** from P0's profile.

### P3 — representation and memory

In order of evidence per cost:

1. **[VALUEHASH-SMALL-PLAN.md](VALUEHASH-SMALL-PLAN.md).** *Done* (8aa4be66):
   a small first chunk instead of the 4,032-byte `std::deque` block. A program
   that keeps 100k objects and 50k small hashes: peak RSS 531 → 175 MB.
2. **Inline storage for `Env::vars`.** Four stable slots with spill, and the
   86 `make_shared<Env>` sites moved onto the slab. It accounts for 99% of the
   mallocs in `for %h.kv -> $k, $v` and 30% of those in `objects`.
   *Done 2026-10-16* (dca29704), without the inline slots. INTERP-SPEED task 7
   had already pooled the frames, so a re-measure over 24 shapes found only
   three that allocated per iteration. A bare block's `$_` map node now comes
   from the slab (`VarMap` takes `SlabAlloc`), and so does every `Env` (114
   sites). A body that cannot reach its `state` frame (a whitelist scan,
   decided once) no longer gets one. `.map({ $_ * 2 })` 1 -> 0 mallocs and
   −8.9% instructions per element; `try { }` 1 -> 0 and −12.5%.
3. **Small Rats inline.** The numerator lives in `i` and the denominator in the
   `n` word, promoted to BigInt on overflow; there are 154 `ratN`/`ratD` sites.
   A first step is two inline BigInt limbs, allocated from the slab, which
   takes four mallocs per Rat operation to none.
   *2026-10-15:* re-measured, Rat arithmetic already makes no malloc per
   operation (the slab work since); the inline form is a memory question now,
   not an allocation one.
   *Phase 1 done 2026-11-05:* a kept Rat was its 80-byte Value, the 208-byte
   cold block (of which it used two shared_ptrs and a flag) and two
   `make_shared<BigInt>` of 64, three allocations. Its parts are now a payload
   of their own, `PK::Rat`: a RatBody of two BigInts by value, the FatRat flag
   in the body's `pflags_`, one 80-byte slab block shared by every copy and no
   cold block. `ratN()`/`ratD()` answer a pointer into it, so 181 sites read it
   unchanged. 1M kept Rats 437 → 163 bytes an element (Rakudo 211), one
   allocation each; the cold block 200 → 168 bytes for every other value. The
   inline form (no body at all, ~100 bytes) stays open: it needs a second word
   in `Value`, which VALUE32's 64-byte step competes for.
4. **Pairs with an inline Int/Bool key,** and `pairVal` allocated through
   `makePayload`. There are 83 `make_shared<Value>` sites that bypass the slab.
   *Done 2026-10-15* (9b3ed082) for Int keys: a plain Int key sits in the
   Pair's own word (keyInt); `pairVal` was already a payload. 100k Int-keyed
   Pairs 303k -> 104k mallocs, `(^100_000).pairs` -45% instructions. Bool keys
   still take the cold block.
5. **`ObjectData::boxed` behind a pointer.** It is 128 of the 280 bytes and is
   used only for mixins over non-objects.
   *Done 2026-10-01:* a lazily allocated slot behind `ObjectData::boxed()`;
   200k two-attribute objects 796 → 666 bytes each, perf-guard level.
6. **Packed native arrays:** a payload of contiguous `int64`/`double` that boxes
   on read. It resolves the 26× row and SPEC-DIVERGENCES #14.
7. **Split `Callable`** (664 bytes, plus a per-closure copy of the `declFile`
   path) into an immutable per-AST CodeInfo and a closure of about 64 bytes.
   A closure costs ~1.6 KB here and ~0.6 KB on Rakudo.
   *Step 1, 2026-10-15* (f7d4dc67): the fields most routines never set
   (candidates, native-call state, wrappers, pod, `is DEPRECATED`, the return
   type, `.assuming`'s signature) moved to CallableCold behind one pointer;
   Callable 704 -> 424 bytes, 100k kept closures 125.6 -> 94.4 MB peak.
   *Step 2, done* (6d67f0cd): everything about the code in a copy-on-write
   CodeInfo, built once per block and shared by its closures; Callable 88
   bytes, 100k kept closures 61.6 MB, closure creation -5% instructions.
8. **Slim `VarExpr`** (384 bytes on the heap; 23% of a large program's AST) by
   moving its declaration-only fields behind a pointer. *Done 2026-10-15*
   (28989c10): VarDeclInfo, reached through `d()`/`dm()`; 400 -> 136 bytes,
   `-c` on a 52k-line program 151.4 -> 135.5 MB peak, instructions equal,
   the AST cache format unchanged.
9. **Native math phases 2–3** ([NATIVE-MATH-PLAN.md](NATIVE-MATH-PLAN.md)):
   unboxed typed slots in the pads. Re-price them first; the UNBOX lanes landed
   on 2026-09-19 and took phase 4.
10. **The endgame** ([VALUE32-PLAN.md](VALUE32-PLAN.md)):
    - design A: *landed at 80 bytes* (22605246), −2.6% mean and a third less
      memory; the step to 72 measured +1.8% and was not kept, so A ends there
    - B or C for the string: *measured 2026-10-15*, C (tools/str-census.md).
      B adds 7–17% allocations across bench and Roast, and up to several
      times that on string programs. C adds 0.5%. C's 16-byte string takes
      `Value` from 80 to 64 bytes. Its step 1, the readers on `string_view`
      with the storage unchanged, landed 2026-11-06, level on time and
      allocations. Step 2, the storage, landed 2026-11-07: `Value` is 64
      bytes, perf-guard −0.49%, peak RSS −6% to −32% (a million Rats
      242 → 164 MB)
    - then the question the plan leaves open, whether values stop being
      refcounted; that is also the answer to reference cycles

    Together with the `realloc` growth, arrays would come to about 60 B per
    element and hash entries 168 → 96.
11. **Objects** (measured 2026-11-05: 200k two-attribute objects 609 bytes
    each, Rakudo 494). Each was its 80-byte Value, a 208-byte body — of
    ObjectData's 184 bytes, 136 a full ValueHash and 40 the boxed slot and a
    monitor's lock, which almost no object uses — and its attributes' first
    chunk, 120 bytes an entry with the name copied into each, rounded up to a
    power of two (five attributes held eight, 1,444 bytes an object).
    - *Phase 0, done 2026-11-05:* a hash's generation and object keys behind
      one pointer (ValueHash 136 → 96 bytes), an entry's dead flag in its
      hash's top bit (120 → 112), a first chunk of exactly the reserved size
      (VALUEHASH-SMALL-PLAN), and an object's boxed value and monitor lock
      behind one pointer (ObjectData 184 → 128, its body 200 → 144). Objects
      609 → 512 bytes (1.04×), hashes 769 → 663 (0.89×); five attributes
      1,444 → 1,009, three 866 → 679, none 323 → 258.
    - *Phase 1, planned:* attribute values in a slot array laid out by the
      class, the names kept once per class — about 350 bytes for two
      attributes (0.71×). [OBJECT-SLOTS-PLAN.md](OBJECT-SLOTS-PLAN.md): 397
      uses of the table, found by the compiler, keep ValueHash's interface
      through a stand-in type; keys a layout lacks go to an overflow table.
      Batch 1, done 2026-11-06: the layout per class, built by the key rule
      the constructor stores by, matches every object built in Roast, the
      suite and the installed modules, except for a custom metaclass's hidden
      `__type`, which is stored first. Batch 2, done 2026-11-06: the table
      is an AttrTable with ValueHash's interface, the hash kept in the
      object's own block (a block of its own cost RakuAST 5.7%); RakuAST,
      exceptions and perf-guard within 0.4% of main, memory unchanged.

### P4 — compile and load

- **The operator pre-scan** follows only modules that re-export, or stores
  each module's scan summary in its precomp entry.
- **The precomp cache and the working directory: a decision, not a fix.**
  An entry is keyed by *(source, search path)* on purpose
  ([CACHING.md](../../guide/CACHING.md)). A different `-I` can select a
  different file for a `use`, and recording dependency contents cannot catch
  that. But `.` and `lib` are made absolute before they enter the key, so every
  new working directory is a cold load (JSON::Fast 11 ms against 6; Cro 125
  against 70) and writes another entry. That is how Test::Util came to have
  1,037 copies.
  - The candidate: record the file each `use` resolved to, and re-resolve at
    load. That catches a different `-I` selecting a different file, and drops
    the working directory from the key.
  - It changes a documented design, so it waits for the user's call.
  - The narrower alternative keeps the key, and makes only the path entries
    that actually decided a resolution part of it.

### P5 — the native compiler

- **Build time:**
  - Ship a precompiled runtime header. With `-fpch-instantiate-templates` the
    hello TU drops from 0.93 s to 0.36 s. *Done 2026-10-05* (6d957605,
    0bd60fb7), built on the machine rather than shipped, and without
    `-fpch-instantiate-templates`: the first `--exe` compile saves the
    header's parse in the cache, later ones load it, and the three most
    recently used are kept. `say 42` 1.10 → 0.77 s with clang, 1.78 → 1.22 s
    with GCC.
  - Split the mainline into non-inlined chunks, or compile straight-line code
    without optimisation.
- **Coverage, by the fallback table:**
  - allomorph literals: 5 lines in the interpreter; the JS backend already has
    `R.allo`
  - CATCH, `\( )` and a declaration inside a condition: 140 programs together
  - multi dispatch: the guard learns required nameds, `where`, `:D`/`:U` and
    ancestor candidates
  - roles and packages
  - parameterized types
  - symbolic references
  - `$=pod`
  - regex with code blocks
- **Diagnostics:** the fallback note names the construct (no more "NK 24") and
  gives its line. *2026-11-18:* an EVAL's note gives both (0444d23b); the
  allomorph literal is still "NK 24", and Js.cpp has a node-kind name table
  the note could share.
- **The census of 2026-11-18** ([exe-fallback-roast.tsv](../findings/exe-census-2026-11-18/exe-fallback-roast.tsv)),
  the first construct to bundle in each of the 880 files of the 1,425 that do
  not compile natively. A file names only its first, so lifting one frees
  fewer files than its count: 0444d23b cleared EVAL from 132 files and made 20
  native. A census of every refusal per file would say what each is worth.

  | first blocker | files |
  |---|---:|
  | `EVAL`: reads the program's names 72, code built at run time 44, its operators 10, other 7 | 133 |
  | a class declared inside a routine or block | 92 |
  | an allomorph literal (reported as "NK 24") | 42 |
  | `.^methods`, `.^attributes`, `.^lookup` and the rest of the metamodel | 42 |
  | a sigilless variable inside a routine | 30 |
  | a prefix operator, mostly `\( )` | 29 |
  | a declaration used as a sub-expression | 22 |
  | an EVAL in a routine or loop (Refusals.cpp: the topic) | 21 |
  | assignment to an unsupported target | 20 |
  | a role or package | 19 |
  | `$=pod` and other special variables | 16 |
  | a parent the program does not declare (`is Cool`), `state`, `.HOW`, a closure writing a captured local, CATCH and phasers | 11–13 each |
- **Size:** the `--slim` hello went from 4.9 MB to 10.24 MB between v3.14 and
  2026-09-26, and `Interpreter.o` grew by 1.84 MB in six days. P3's type splits
  and a carve-out census are where it comes back ([SLIM-PLAN.md](SLIM-PLAN.md)).

### P6 — tier-up and the other backends

- **`--cnp` becomes the default and `--jit` goes** ([CNP-PLAN.md](CNP-PLAN.md);
  `--jit` went on 2026-12-10, the default is open):
  - stencils that call a runtime helper that cannot throw, covering index
    reads and writes, hash elements and calls — *landed 2026-09-29*
    (0fec0ac2, 2374b5c0, 2c85fb9c, 07508052)
  - correct answers on x86-64
  - threaded programs

  Taken last because the real workloads spend their time inside calls. It
  moves numeric kernels, not them.
- **`--target=js` refusals.** Port `Test` to the JS runtime (44 refusals), then
  `LtmNfa`, `:nth`/`:x`/`:P5`/`:m`, and `sleep` in a Worker. `use`d modules
  are P7's. The gate `t/js/run.raku` is also blind to `MAIN` arguments.
- **The worker tax.** A worker's loop runs ~15% slower than the main thread's,
  and the P4 thread pool is deferred ([PARALLEL-PLAN.md](PARALLEL-PLAN.md)).

### P7 — modules in the web editions (issue #83)

A feature rather than a speed item, planned here so that it ships with v6.

**What was probed on 2026-09-28:**

- **Raku.js already loads modules. The files just have to be there.**
  - The engine runs on Emscripten's in-memory filesystem, with `/` as the
    working directory, and `lib`, `.` and `rakulib` are on its search path.
  - One run wrote `lib/Greet/Hi.rakumod` with `spurt`, and `use Greet::Hi`
    in the next run loaded it.
  - Probed on the Node build of Raku.js from 2026-07-22.
- **A host page cannot write a file.** `Module.FS` is `undefined`:
  [build.sh](../../../rakujs/build.sh) does not export it.
- **A page cannot read zef.** 360.zef.pm sends no CORS header, so neither its
  index nor its tarballs are readable. raku.online (GitHub Pages) and
  raw.githubusercontent.com send `Access-Control-Allow-Origin: *`.
- **Threads do not run.** `start { 42 }; await $p` spins at 100% CPU on the
  July build, so a module that starts threads cannot work there. Re-check
  this at HEAD.
- **`--target=js` compiles a `use`d module into the program** since
  2026-10-11 ([main.cpp](../../../src/main.cpp), `jsModuleUnits`; each module
  a function scope of its own, see docs/guide/JS-TUTORIAL.md). The
  `--fallback=wasm` wrapper still carries only the main program's source, so
  a module is missing there.

**Re-probed on 2026-10-14, after `--auto` shipped ([DEPS-PLAN.md](DEPS-PLAN.md)):**

- **zef still sends no CORS header.** Neither `index.json` nor an archive
  (JSON::Fast's tarball) carries `Access-Control-Allow-Origin`.
  - 360.zef.pm is S3 behind CloudFront, so allowing it would take one CORS
    rule on their side. That is the zef maintainers' decision.
  - The index is 10 MB and is served uncompressed.
- **`--auto` cannot be reused in Raku.js.** It runs `rakupp install` as a
  child process, and the installer runs `curl` and `tar` as subprocesses
  (`tools/install.raku`). A browser has no processes, so the page does the
  fetching itself: `fetch`, gunzip through `DecompressionStream`, a small
  tar reader in JS, then a write into the engine's filesystem.
- **Nothing persists across instances yet.** The files live in one
  instance's in-memory filesystem. They are gone after a reload, after Stop
  or a recursion overflow (the worker is replaced), and in Safari's
  main-thread fallback. To survive a reload, the page keeps the bundles in
  IndexedDB or the Cache API, keyed by distribution identity, and writes them
  into every instance it makes. GitHub Pages does not allow long cache
  headers, so the HTTP cache is not enough.
- **The collection stays the first source.** It is reachable today, its
  index is small, and it leaves out what installs but cannot run in a
  browser. Fetching straight from zef could follow if zef allows CORS.
- **Threads were not re-checked:** there was no Raku.js build on the machine.

**The engine surface.** Every item is small.

- **Export `FS`,** or a C function that writes a file.
- **`rakupp_missing_modules(src)`:** the names a program would load that are
  not on the search path.
  - [collectModuleGraph](../../../src/Interpreter.cpp) already reports
    "not found on the module search path". It also knows the pragmas, the
    modules the compiler answers (JSON::Native and the rest of Data::Native)
    and `use lib`, so the page does not keep a second list.
  - The first round must be a token-level `use` scan, not a parse. A program
    using an operator a module exports does not parse until that module is
    present.
- **`rk_add_lib(rk, dir)` in [rakupp.h](../../../include/rakupp/rakupp.h):**
  one search-path entry per distribution.
  - [rakupp_web.cpp](../../../rakujs/rakupp_web.cpp) holds that anything the
    API cannot express is a hole in the API. Native embedders shipping
    scripts in an asset pack need the same call.
  - It is an ABI addition, so [ABI-PLAN.md](ABI-PLAN.md)'s rules apply.

**The page side** (the playground, `raku.js` embeds):

- **The page owns the file set, not the engine.** Each filesystem belongs to
  one engine instance, and instances are replaced: the worker after Stop or a
  recursion overflow, and Safari's main-thread fallback, which is a separate
  instance with its own filesystem. The page writes the set into every
  instance it makes.
- **Fetch, then run.** `rakupp_run` is synchronous, so modules are fetched
  first:
  1. ask for the missing names;
  2. fetch them;
  3. ask again, until nothing new is missing.

  While this runs, the status line names the module being fetched.
- **`require ::($name)` escapes the scan.** The later option is a synchronous
  XHR from the worker behind a missing-module hook (workers allow one).

**Where modules come from:**

1. **The user's own modules.** No hosting is needed.
   - The playground gets file tabs: `main.raku` plus `lib/…`.
   - Share links carry the file map, in the same deflate encoding as `#code=`.
   - `?gist=` loads every file in the gist and places each `.rakumod` by its
     `unit module`/`unit class` name.
   - Embeds get `<pre data-raku-module="Name">` blocks: a book or course page
     defines a module once and uses it from its other editors.
2. **A module collection on raku.online.** It is static, like the rest of the
   site.
   - `mods/index.json` maps each module to its distribution, version and
     auth. Each distribution has one bundle (META6.json, `lib/`,
     `resources/`).
   - A bundle is unpacked into `/dists/<id>/`, so `%?RESOURCES` finds the
     distribution root by walking up to META6.json, as it does on disk.
   - Selection:
     1. start from the distributions that pass on native rakupp;
     2. drop NativeCall, `run`/`shell`, sockets and threads;
     3. run each remaining distribution's tests on the Node build of Raku.js.

     Only what passes is published.
   - A Raku script builds the collection from the release's own engine and
     stamps it with the engine's `?v=` tag.
   - Its size is not measured yet. A GitHub Pages site is limited to 1 GB.
3. **Not planned: a proxy in front of zef.** It would need a server, and
   raku.online has none by design.

**`--target=js`:**

- **`--fallback=wasm`:** the wrapper embeds the module sources
  `collectModuleGraph` already finds (`compileJs` calls it) and writes them
  into the filesystem before `rakupp_run`.
- **In-core:** each `use`d module is transpiled with the program, and its
  imports resolve through the `moduleExports` set that `compileJs` already
  collects. `--standalone` inlines the modules.

**Load time** (the v6 part):

- Pre-parsed ASTs go through the embedded-module registry
  (`rakuppRegisterModule`). A blob belongs to one engine build, so the blobs
  are served beside the engine under the same `?v=` tag.
- Within one instance, the precomp cache already lands in the in-memory
  `$HOME`, so a repeat run skips the parse.

**Order:**

1. the engine surface, and the user's own modules;
2. the fetch loop and the collection;
3. `--target=js`;
4. pre-parsed ASTs, and `require ::($name)`.

**Gates:**

- [smoke.cjs](../../../rakujs/smoke.cjs) gains four cases:
  - a module the host wrote;
  - a module exporting an operator;
  - a module reading `%?RESOURCES`;
  - a distribution from the collection.
- The collection build is its own gate: every distribution it publishes
  passes its tests on Raku.js.
- `t/js/run.raku` gains programs that `use` a module, both in-core and under
  `--fallback=wasm`.

---

## Gates, every batch

- **`perf-guard --check`,** with the ratio method against the previous release
  built locally and interleaved. Never eyeball it.
- **Zero Roast regressions:** after v5, that means 100% stays 100%.
- **The local suite.**
- **v5's battery scan and use smoke.**
- **The memory table** from P0 on: no row gets worse.
- **The native compiler:** the `--cpp` build check, and the fallback census
  never loses a program.

## Measured, and not pursued

Measured and not worth doing; not to be re-proposed without numbers that
overturn these:

| idea | why not |
|---|---|
| control flow without C++ exceptions, in the interpreter | ≤0.5% even in a return/next/last/CATCH workload (`--exe` and WASM are P0's question) |
| a non-atomic refcount | 1.35× on a probe, before the usual ~3× probe discount |
| widening `--cnp` to move real workloads | their time is inside calls |
| compiling grammars to low-level code | caps at about 2× |
| a register IR or flat threaded loop | ~4% ceiling |
| hashing the method-dispatch chain | slower than the chain |
| repacking `Value`'s fields | 2.5% slower |
| constant folding | 0.7 foldable sites per 1k nodes |
| `Value`'s cold block out of the struct (80 → 72 bytes) | +1.8% mean for 4–10% less memory; the cost is the mechanism, not the size (VALUE32-PLAN batch 5) |
| native storage for variables in the interpreter | 1.00× over guarded typed evaluation (TYPES-PLAN N0) |
| a small front for `evalBinary`'s fast shape | `fib` +4–5%: two calls where there was one (INTERP-SPEED-PLAN task 5) |
| a handler for a Binary with no fast shape | `fib` +1.1%, mean +0.4% (INTERP-SPEED-PLAN task 8) |

The last five are from earlier sittings, with their files under
[../experiments/](../experiments/).
