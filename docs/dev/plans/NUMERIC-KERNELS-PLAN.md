# Plan: numeric kernels — the algorithms and shapes still missing

*Written 2026-12-29 at v5.13.0-89-g552fb63b, before any engine code. It asks
one question: which numeric methods could still be built into Raku++ so that
its arithmetic is the fastest of any Raku engine, and near C where that is
possible? The answers come from about 80 small programs, timed the same day,
and from C++ prototypes of the main candidates. Both are kept in
[findings/numeric-kernels-2026-12/](../findings/numeric-kernels-2026-12/).*

**Status: N0 to N2 are done (2026-12-29), and N3 and N4 (2026-12-30); N5 and N6
are not started.** What they measured is under each phase: [N1](#n1-as-built),
[N2](#n2-as-built), [N3](#n3-as-built), [N4](#n4-as-built). The tables and "now" columns elsewhere
are from before them.

---

## The short answer

- **Raku++ is ahead of Rakudo on most numeric work,** often by 5 to 100
  times. It is behind in a few places, and those are what this plan is for.
- **The largest losses are missing algorithms** around big integers.
  Multiplication, factorials and gcd are fast already. Division, `.base`,
  `expmod` and `is-prime` were still schoolbook; N1 and N2 replaced them.
- **The widest losses are common shapes that miss a fast path that exists.**
  An array of Nums filled by `.push` looped 26 times slower than the same array
  assigned at once; since N3 it is within 1.5 times.
- **The first two phases are small** and remove the worst of it.

### What this plan does not own

| subject | plan |
|---|---|
| fused hyper operators, packed results, parallel reductions, native arrays in workers | [NUMERIC-PARALLEL-PLAN.md](NUMERIC-PARALLEL-PLAN.md) |
| special functions, statistics, decimals, seeded random streams, a matrix library | [NUMERIC-NATIVE-PLAN.md](NUMERIC-NATIVE-PLAN.md) |
| native values in compiled code | [NUM-UNBOX-PLAN.md](NUM-UNBOX-PLAN.md), [UNBOX-PLAN.md](UNBOX-PLAN.md) |
| the order of all speed work | [SPEED-PLAN.md](SPEED-PLAN.md) |

---

## How it was measured

- **Machine:** Apple M4, macOS, load average 2.4 to 4. Read the ratios, not the
  milliseconds. Times are the best of 3 or 5 in one process, and the engines
  ran one after another, not interleaved.
- **Engines:** Raku++ as above, interpreted, no flags; Rakudo 2026.12; a local
  mutsu; CPython 3.9; C with clang `-O3`; GMP.
- **Rakudo has no JIT on arm64 macOS.** Its loop times would be better on
  x86-64, so the loop rows flatter Raku++. The big-integer rows are
  Rakudo's C library either way. Re-take the loop rows on Linux x86-64 before
  quoting them.
- **Answers:** the 45 programs of `kernels.raku` print a checksum, and Raku++
  and Rakudo agree on all of them. The other scripts print times only.

## Where Raku++ is behind Rakudo

| | Raku++ ms | Rakudo ms | slower by | phase |
|---|--:|--:|--:|---|
| `.base(16)`, 38,000 digits | 3,190 | 15 | 213× | N1 |
| `expmod`, 2048-bit | 133 | 1.9 | 70× | N1 |
| `expmod`, 512-bit, 10 calls | 40 | 0.83 | 49× | N1 |
| `is-prime`, 2¹²⁷⁹ − 1 | 484 | 22 | 22× | N1 |
| `div`, 40,000 by 20,000 digits | 36 | 2.7 | 13× | N2 |
| `$c++ if .is-prime` over 1..200,000 | 69 | 8.2 | 8.4× | N1 |
| `.base(7)`, 38,000 digits | 4,561 | 816 | 5.6× | N2 |
| 200,000 `$z += Complex.new(…)` | 116 | 29 | 4.0× | N4 |
| 1,000,000 `$s += rand` | 143 | 46 | 3.1× | N3 |
| digits of pi by the spigot, 600 | 44 | 18 | 2.4× | N2 |
| `.parse-base(16)`, 32,000 digits | 111 | 46 | 2.4× | N2 |
| Mandelbrot with `Complex` | 53 | 23 | 2.3× | N4 |
| `grep(*.is-prime)` over 1..200,000 | 69 | 41 | 1.7× | N1 |
| the 20,000th Fibonacci number | 16 | 9.2 | 1.7× | N2 |
| a binomial by `* … div`, 3,000 steps | 23 | 16 | 1.5× | N2 |
| `expmod`, 61-bit, 20,000 calls | 62 | 46 | 1.4× | N1 |

`2**1_000_000` (6 ms) and `1 +< 100000` (0.4 ms) are also behind. Rakudo keeps
big integers in binary, where a power of two costs nothing. N6 is about that.

CPython is ahead on some rows where Rakudo is not: sorting a million floats
(126 ms against 330), the sieve (65 against 254) and a 120×120 matrix product
on nested lists (87 against 467).

---

## Phases

| phase | what | effort | depends on |
|---|---|---|---|
| **N0** ✓ | benchmarks, an oracle and scaling rows | S | — |
| **N1** ✓ | `.base` for powers of two, Montgomery `expmod`, `is-prime` | S–M | N0 |
| **N2** ✓ | division, addition, and every base | M | N0 |
| **N3** ✓ | shapes that miss a kernel | S–M each | — |
| **N4** ✓ | sorting Nums, and `Complex` | M | — |
| **N5** | fused hypers and packed results | M–L | owned by NUMERIC-PARALLEL P0–P2 |
| **N6** | binary big integers: a decision | L–XL | N1, N2 |

N1 and N3 touch different files and can run side by side.

### N0: measure first

- **Benchmarks:** move the kept scripts into `tools/bench/numeric/`, with a
  driver that interleaves the engines and compares checksums.
- **An oracle for integers:** random operands at every size boundary, checked
  by identities that need no second engine: `$q * $b + $r == $a` with
  `0 <= $r < $b`, and `$n.base($b).parse-base($b) == $n`. `expmod` and
  `is-prime` are compared with Rakudo's answers, stored as a fixture.
- **Scaling rows** in `t/scaling/run.raku` for `div`, `.base` and
  `.parse-base`. All three are quadratic today, and the gate does not see it.
- **`perf-guard` rows** for `expmod`, `div` and small `is-prime`.

**As built.** `tools/bench/numeric/run.raku` interleaves the engines. The
oracle that existed, `t/oracle/int.raku`, was extended instead of writing one:
it compares with Python, which is a second engine but needs no stored fixture.
The scaling rows for `div`, `.base(7)` and `.parse-base` were marked known until
N2. The three new `perf-guard` rows have no baseline until the next `--record`.

### N1: number theory on machine words

Everything here runs on 64-bit words from `BigInt::toBinary`, which is already
subquadratic. MSVC and wasm32 have no 128-bit integer, so the same code needs a
32-bit word there, as the gcd code in `BigInt.cpp` already does.

**`.base` for powers of two.** Two loops do one long division per digit:
`.base` in `MethodCallPart3.cpp`, which also prepends each digit to the string,
and `bigRadixDigits` in `Builtins.cpp`, behind `%x`, `%o` and `%b`. Both should
read digits straight off the words. The conversion takes 0.8 ms for 38,000
digits, so about 1 ms in place of 3,190. This is the best return in the plan.

**`expmod`.**

- **One word (modulus under 2⁶³):** stay in registers. Today even
  `expmod(3, 1000003, 101)` builds BigInts.
- **Longer, odd modulus:** Montgomery multiplication with a fixed window.
- **Even modulus:** Montgomery does not apply. Keep division, on N2's kernel.
- **Unchanged:** a negative exponent (the modular inverse), and the error for a
  modulus of zero or less.

| | now | prototype | Rakudo | GMP |
|---|--:|--:|--:|--:|
| 2048-bit | 133 ms | 3.1 ms | 1.9 ms | 1.3 ms |
| 512-bit, one call | 4.0 ms | 0.05 ms | 0.08 ms | 0.03 ms |
| 61-bit, 20,000 calls | 62 ms | 1.2 ms | 46 ms | — |

At 2048 bits the plain prototype still loses to Rakudo. It has no separate
squaring, which does about half the word products, and most of an `expmod` is
squarings. Phase N1 is not done until that row is at or below Rakudo's.

**`is-prime`.**

- **One word:** Montgomery products and fewer bases: 2, 7 and 61 settle
  everything below 4,759,123,141, and seven known bases settle the rest of 64
  bits. Prototype: 4.6 ms over 1..200,000, against 69 now. That figure is the
  arithmetic alone. What the call adds has to be measured, and `.is-prime`
  should become an operation of the loop kernels.
- **Longer:** the same Montgomery code. The prototype puts one round at 0.96 ms
  for 2¹²⁷⁹ − 1, so twelve rounds take about 11.5 ms, against 484 now and
  Rakudo's 22.
- **A correctness gain on the way:** past 3.3·10²⁴ the test uses twelve fixed
  bases, and composites that pass a fixed set can be constructed. Baillie–PSW
  (one base-2 round and a Lucas test) has no known counterexample and needs
  fewer products.

*Done when* every N1 row in the table above is at or below Rakudo.

#### N1 as built

In `src/NumTheory.cpp`. Best of 15 (3 turns of 5), interleaved, load about 3;
"before" is a build of the commit N1 started from:

| | before | now | Rakudo |
|---|--:|--:|--:|
| `.base(16)`, 38,000 digits | 3,239 ms | 0.80 | 14.7 |
| `expmod`, 2048-bit | 130 | 1.4 | 1.8 |
| `expmod`, 512-bit, 10 calls | 38 | 0.35 | 0.79 |
| `expmod`, 61-bit, 20,000 calls | 60 | 9.8 | 44 |
| `is-prime`, 2¹²⁷⁹ − 1 | 480 | 0.61 | 21.5 |
| `$c++ if .is-prime` over 1..200,000 | 69 | 4.2 | 8.4 |
| `grep(*.is-prime)` over 1..200,000 | 69 | 17 | 39 |
| `.base(7)`, 38,000 digits (an N2 row) | 4,584 | 39 | 813 |

**What differs from the design above:**

- **An even modulus needs no division.** It is split into its odd part and its
  power of two, and the two answers are combined.
- **Baillie–PSW** is what `is-prime` uses past 3.3·10²⁴. Below that, thirteen
  prime bases are a proof.
- **Other bases** take as many digits per division as fit in a limb. That is
  the last item of N2's "every other base", early. They are still quadratic.
- **The falsifier was real:** a call of `.is-prime` cost about 180 ns and the
  test 18. So it became an operation of the loop kernels, and a kernel now
  accepts a bare `.method` on the loop's topic, `.abs` and `.sqrt` included.
- **`--target=js`** has the same bases and the Lucas test now.

**`expmod` again, 2026-12-31.** How far ahead 2048 bits were depended on the
modulus: 0.88 of Rakudo's time on two random ones, 1.07 on `2**2048 - 1942289`,
which is `perf-guard`'s. A word product took 1.3 cycles where the M4's
multiplier allows 1.0: its three carry instructions and the loop's counter want
the flags, which fits a core with three units that set them. The products of a column now go four to a
turn. That is 1.2 ms a call, 0.67 to 0.69 on six random moduli and 0.90 to 0.92
on the kernel. Products in fixed blocks of 4 and 8 words were tried first and were
12 to 14% slower at 2048 bits.

**Still behind Rakudo:** `is-prime($i)`, called as a function in a loop: 26 ms
over 1..200,000 against 14 (83 before). What is left there is the call.

**Wrong answers found on the way, fixed:** two composites of 24 and 25 digits
were called prime; a big prime held as a Str or a Rat was not prime; `expmod`,
`sprintf('%d')` and `.UInt` misread a long number in a Str; `.Int` of a Rat
stopped at 2⁶³.

### N2: division, addition, every base

**Division.** `BigInt::divmod` allocates several BigInts per quotient limb.
Two replacements, both prototyped, both agreeing with it on quotient and
remainder:

| digits | now | flat long division | Newton | Rakudo |
|---|--:|--:|--:|--:|
| 2,000 / 1,000 | 0.21 ms | 0.09 | 0.13 | — |
| 8,000 / 4,000 | 1.9 ms | 0.96 | 0.56 | 0.12 |
| 16,000 / 8,000 | 7.9 ms | 2.9 | 1.1 | 0.49 |
| 40,000 / 20,000 | 41 ms | 14 | 2.5 | 2.7 |
| 128,000 / 64,000 | 342 ms | 146 | 7.0 | 29 |

*(The prototypes ran together, on a busier machine than the first table, so
their "now" is up to a third higher.)*

- **Flat long division** is the same algorithm over plain arrays. It wins up to
  about 1,000 digits and allocates nothing per limb.
- **Newton's method** gets the quotient from a few multiplications, so it
  inherits the fast multiply. It wins from about 2,000 digits.
- **The middle stays open.** Between roughly 2,000 and 20,000 digits Rakudo is
  ahead of both. The candidates are long division on 64-bit words (the gcd code
  has one that keeps only the remainder, `modWords`) and the Burnikel–Ziegler
  recursion. Prototype both before choosing.

**Addition.** `addMag` carries through one serial chain, at about 1.3 ns a
limb. `mulRun` in the same file already splits a magnitude into independent
chains and settles the carries afterwards. Do the same for `addMag` and
`subMag`. The Fibonacci row is the test.

**Every other base.** `.base(7)`, `.parse-base` and Rat fractions should split
at a power of the base near the middle, recursively, on the new division. Below
a few limbs, take as many digits per division as fit in a word, not one.

*Done when* every N2 row is at or below Rakudo, and `div`, `.base` and
`.parse-base` pass the scaling gate.

#### N2 as built

In `src/BigInt.cpp` and `src/NumTheory.cpp`. Best of 20 (4 turns of 5),
interleaved, load about 4; "before" is the build N1 started from:

| | before | now | Rakudo |
|---|--:|--:|--:|
| `div`, 40,000 by 20,000 digits | 36 ms | 0.62 | 2.6 |
| the 20,000th Fibonacci number | 15.6 | 5.4 | 8.9 |
| digits of pi by the spigot, 600 | 43 | 9.6 | 11.9 |
| a binomial by `* … div`, 3,000 steps | 23 | 2.8 | 15.4 |
| `.base(7)`, 38,000 digits | 4,597 | 2.6 | 811 |
| `.parse-base(16)`, 32,000 digits | 109 | 1.3 | 45 |

`div`, `.base`, `.parse-base`, `:7("…")` and a fraction's `.base` pass the
scaling gate. The whole run is in
[after-n2.tsv](../findings/numeric-kernels-2026-12/results/after-n2.tsv).

**Division goes by halves** (Burnikel and Ziegler), down to long division at
12 limbs. One algorithm covers every length, so the open middle is closed and
Newton's method is not needed:

| digits | before | Newton | by halves | Rakudo |
|---|--:|--:|--:|--:|
| 2,000 / 1,000 | 0.094 ms | 0.036 | 0.007 | 0.008 |
| 8,000 / 4,000 | 1.5 | 0.22 | 0.057 | 0.11 |
| 16,000 / 8,000 | 5.8 | 0.66 | 0.16 | 0.45 |
| 40,000 / 20,000 | 40 | 2.3 | 0.59 | 2.8 |
| 128,000 / 64,000 | 438 | 6.7 | 3.0 | 28 |

**What differs from the design above:**

- **Addition** works in blocks of 64 limbs and settles the carries after each:
  0.13 ns a limb, from 1.3.
- **Assignment counted too.** `$a = $b` and `my $t = $a + $b` left the fast path
  as soon as the value was a big Int. They stay on it now, and the Fibonacci row
  needed both that and the addition.
- **`div` alone skips the remainder** when the leading limbs settle the
  quotient. The spigot, whose quotients are one digit, gains from it.
- **A right shift** divides from 80 bits up, where that is faster than going
  through binary: up to 3 times faster at 100,000 bits.

**Wrong answers found on the way, fixed:** `polymod` with an endless list of
divisors past 64 bits; a radix literal with a point and more digits than a word
holds (`:2<111…1.1>` was −0.5); the default number of digits in `.base` of a Rat
or a Num; a base over 36 named inside a string (`:10(":40<11>")`).

**Not fixed:** `--target=js` writes a fraction's `.base` from a double, always
with ten digits, and its `.parse-base` takes no radix point.

### N3: shapes that miss a kernel

`RAKUPP_KERNEL_TRACE=1` named the refusal in each case. None needs a new
algorithm.

| shape | now | what the same work costs on a fast path |
|---|--:|--:|
| `$s += @a[$i] * @a[$i]`, `@a` filled by `.push` | 126 ms | 4.9 ms, assigned |
| matrix product, `@a[$i][$k]`, 120×120 | 406 ms | 12.6 ms, flat array |
| `[+] @a` | 22 ms | 0.5 ms, `.sum` |
| `@a.max`, Nums | 19 ms | 0.45 ms, C |
| `@a».log` | 122 ms | 5.8 ms, `».sin` |
| sieve storing `False` | 245 ms | 0.26 ms, C over odd numbers only |

1. **Boxed Nums in a loop kernel.** The kernel takes an array of Nums only when
   it is packed, and `.push` does not pack. Let it read and store a boxed Num
   as it does a boxed Int (`IntKernel.cpp`, "holds neither a plain Int nor a
   plain Str"), and push one (".push of this type"). Packing on `.push` is the
   alternative. It would also save memory, but it changes an array's form while
   it grows, which is where PACKED-ARRAY had its races. Take the kernel route
   first.
2. **Rows of Nums.** `@g[i][j]` is a grid kernel for rows of Ints and Bools.
   Add rows of Nums, packed and boxed.
3. **`[+]`, `[min]`, `[max]` as `.sum`, `.min`, `.max`,** when no user operator
   shadows them. One difference to keep: `(-0e0, -0e0).sum` is `0e0`, because
   it starts from 0, and `[+] (-0e0, -0e0)` is `-0e0`, on both engines.
4. **`.min` and `.max` over Nums.** `foldLane` and `borrowedNumericFold` take
   Ints only. NaN, and which of two equal zeros is kept, must match the general
   path.
5. **More hyper methods.** `log`, `log2`, `log10`, `floor`, `ceiling`, `round`
   and `sign` join `hyperMethCode`. Decline a negative `log`, as `sqrt` does.
   This is part of NUMERIC-PARALLEL P8, taken early because it is a few lines.
6. **`Bool` stores.** The classic sieve is refused because a container of Bools
   is read-only to a kernel. The undo log has to put back a `Bool`, not an Int.
7. **`rand` in a kernel.** The generator costs about 1.2 ns and the loop 143.
   **The hazard:** a kernel that gives up starts its loop again, which would
   draw twice. It must save the generator's state on entry and restore it, or
   `srand` stops being reproducible.
8. **Shaped arrays,** `@m[$i;$j]` over `my num @m[n;n]`, and typed declarations
   inside a kernel's body. Last, because fewer programs use them.

*Done when* each shape is within 2× of its fast form, C rows excepted, and
`RAKUPP_NO_KERNELS=1` gives the same output on every test.

#### N3 as built

All eight, in `src/IntKernel.cpp`, `src/CoreLanes.cpp` and
`src/InterpreterRegex.cpp`. Milliseconds, 300,000 elements unless the row says
otherwise, best of 15 (3 turns of 5), interleaved, load 2 to 4. "Fast form" is
the same work in the shape that was fast already. "Before" is the build after
N2:

| shape | before | now | fast form | Rakudo |
|---|--:|--:|--:|--:|
| `$s += @p[$i] * @p[$i]`, `@p` filled by `.push` | 39 | 2.0 | 1.4 | 66 |
| `@p[$i] = …`, the same array | 34 | 5.0 | | 73 |
| `@p[$i] += …`, the same array | 32 | 4.7 | | 159 |
| `@p[$i] += …`, the array assigned at once | 17.6 | 1.1 | | 162 |
| `%h{$k} += …`, Nums | 36 | 6.6 | 6.9, Ints | 241 |
| matrix product, `@a[$i][$k]` | 132 | 5.5 | 4.2 | 376 |
| sieve storing `False` | 69 | 24 | 18, Ints | 185 |
| `$s += rand` | 40 | 0.74 | | 28 |
| `[+] @a`, Nums | 6.7 | 0.16 | 0.16 | 21 |
| `[max] @a`, Nums | 20 | 0.09 | 0.09 | 43 |
| `@a.max`, Nums | 5.7 | 0.09 | | 25 |
| `@a».log` | 34 | 0.50 | 0.54, `».sin` | 62 |
| `@a».round` | 6.8 | 0.47 | 0.54, `».sin` | 109 |
| `@m[$i;$j]`, a `my num @m[R;C]` | 0.40 | 0.03 | | 2.8 |
| `my Num $x = …` in the body | 70 | 3.0 | | 107 |

Every shape is within 2× of its fast form. The 22 other kernels of
`kernels.raku` retire the same number of instructions as before, to 0.4%. The
shapes are in `tools/bench/numeric/shapes.raku`.

**What differs from the design above:**

- **A grid may be read in a loop that stores.** It was refused outright, which
  is what kept a matrix product on rows interpreted. Each read now asks whether
  its row has been written.
- **`rand` keeps its order.** A subscript that draws is worked out before the
  value stored there, as the statements do it. Where the ordinary path works
  out the value first (`%h{9.rand.Int ~ "k"} = rand`), the kernel declines.
- **The rounding methods** (`.Int`, `.floor` and the others) run in a kernel
  too: `6.rand.Int` needs one.
- **A sub with typed variables** can be a kernel whole, where only its loop
  was: accepting `my int $k` in a body did that too.
- **The new hypers have a function of their own.** In the same switch as
  `».sin` they made the old ones 25% slower.

**Wrong answers found on the way, fixed:** which of several equal numbers
`min`, `max` and their reductions answer (`[max] 0, 0e0, 0.0` was `0.0`);
`[+] (-0e0,)`, which was `0e0`; `.max` of a `my num @a` holding a NaN, which was
NaN.

**Kernels on against kernels off** was also checked on 15,000 generated loops
over mixed containers, of which about a third gave up part of the way. One
differed, and the kernel was right: with kernels off, `@a[5] += die` left the
array longer after a `.pop`. That was a class of its own, fixed the same day:
the element of `op=` is made after the right side (`LateElem`,
`src/HeldPlaces.cpp`). It costs the full path 7 to 33% more instructions; the
lanes and the kernels, which take the common shapes, cost what they did.

**Not fixed, each different from Rakudo before N3 as well:** a chain of three
(`0 max 0e0 max -0e0`) answers the last of equals; so does `Zmax` on a tie;
`[+]` of a `my int @a` past 64 bits is a big Int, where Rakudo wraps; a hyper
over a native array answers an Array; compiled code spreads the one item of `[max] $[1, 2]`.

### N4: sorting Nums, and Complex

**Sorting.** Ints have a native path (`sortByNativeInt`, 88 ms a million).
Nums go through a general comparison: 208 to 450 ms in these runs. A radix
sort over the bits, carrying each element's index, took 7.3 ms in the
prototype. That excludes building the answer. Three rules keep the result the
same: equal elements stay in order, `-0e0` and `0e0` compare the Same, and NaN
goes last. The same sort should serve `.sort(-*)` and a block that answers a
Num, and Int keys as well if it beats the path they have.

**`Complex`.** An addition costs about 190 ns, against 3 for a Num, because it
falls through to `applyArithGeneral`. In steps:

1. An early arm for two plain Complex operands and `+ - * /`.
2. A lean `Complex.new` (364 ns now, Rakudo 123).
3. A kernel type that holds a Complex in two slots, as the exact numbers
   already do, with `.re`, `.im`, `.abs` and `.conj`.

Every tier must give one answer. (This plan first said that answer was
`std::complex`'s, whose product treats infinities specially. It is not:
Rakudo uses the plain formulas, and so does N4.)

*Done when* both Complex rows are at or below Rakudo and a million Nums sort in
under 40 ms.

#### N4 as built

Both halves, and both conditions are met. The arithmetic is in
`src/ComplexOps.cpp`, the kernel type (`KT::Cx`) in `src/IntKernel.cpp`, the
sort in `src/NumSort.cpp`. Milliseconds, best of 15 (3 turns of 5),
interleaved, load 4 to 7. "Before" is the build after N3:

| 200,000 of, unless it says | before | now | Rakudo |
|---|--:|--:|--:|
| `$z = $z + $c` | 39.9 | 0.92 | 15.9 |
| `$z = $z * $c` | 40.3 | 1.1 | 19.2 |
| `$z = $z / $c` | 43.1 | 1.5 | 20.9 |
| `$z += Complex.new(…)` | 112 | 0.75 | 43.0 |
| `$s += $z.abs` | 32.8 | 0.41 | 24.6 |
| `$z += $i + 2i` | 48.8 | 0.75 | 55.0 |
| `$z += @c[$i] * @c[999-$i]` | 65.9 | 2.2 | 45.7 |
| `$z += cis(…)` | 49.8 | 1.5 | 58.6 |
| `@c.sum` | 12.4 | 1.1 | 6.6 |
| Mandelbrot, 60×60 | 49.3 | 0.88 | 22.5 |
| FFT in place, 4,096 points | 23.5 | 2.4 | 36.7 |
| `@a.sort`, a million Nums | 317 | 34.8 | 1,978 |
| `@a.sort`, a million Ints | 86.7 | 33.8 | 1,576 |
| `.sort({ $^a <=> $^b })`, 300,000 Nums | 254 | 8.8 | 751 |
| `.sort(-*)`, 300,000 Nums | 87.2 | 23.2 | 550 |
| `.sort({ $_[0] })`, 300,000 rows | 110 | 43.5 | 560 |

The cases are in `tools/bench/numeric/complex-and-sort.raku`. Outside a kernel
(`RAKUPP_NO_KERNELS=1`) a Complex addition is still 33 ms, twice Rakudo's: what
is left there is the interpreter's own cost of the loop and of making a value.

**What was added to the design:**

- **The built-in subs of one number** (`sqrt`, `sin`, `exp`, `log`, `cis`,
  `abs`, `floor` and others) and the terms `pi`, `e`, `tau` and `i` run in a
  kernel, for Nums too. A loop that calls a wrapped one (`&cos.wrap`) is left
  to the interpreter, which is asked at every entry.
- **Arrays and hashes of Complexes** are read, stored, stepped by `op=`,
  pushed and popped in a kernel.
- **Ints use the same radix sort,** which beat the path they had 2.6 times, and
  so do Ints among Nums, as far as 2⁵³. Below 1,500 elements the keys are
  compared instead: the counts cost more than they save.

**Wrong answers found on the way, fixed.** Functions of a Complex went through
`std::complex` and differed from Rakudo in the last digits, or in the sign of a
zero; they use Rakudo's formulas now. `1i + "abc"` counted the string as 0.
`Complex.new` took anything, and a zero Real divisor gave infinities. A subclass of
Num with a method of its own lost its value (`N.new(3e0)` was 0). In a
program compiled with `-O`, `log10` and `log2` of a Complex were NaN.

**Kernels on against kernels off** was checked on 14,000 generated loops over
Complexes, and `.sort` on 2,100 generated lists against the old binary: no
difference in either.

**Not done:** a grid whose rows hold Complexes, a write to a Complex attribute
of an object made outside the loop, and a Real to a Complex power decline.
**Not fixed,** and older than N4: the first `+= -0e0` into a missing element is
`-0e0` in Rakudo and `0e0` here.

### N5: whole-array expressions

`[+] (@a »*« @b)` builds a list of a million boxed values to throw away: 26 ms
over plain arrays, 48 over `num` arrays, 0.5 in C. This is NUMERIC-PARALLEL P0
to P2, and that plan has the design. P0 is done (2026-12-30); today the dot
product over 10⁷ elements is 26 ms against 5.5 in C. **Two things are new
here:**

- N3's items 3 to 5 do a small part of its P1 and P8.
- Summing in eight fixed lanes ran 6 times faster than in order (0.08 ms
  against 0.49 a million), with plain loops and the same bits on every machine.
  It changes the last bits against Rakudo, so it fits only the `race`/`hyper`
  spelling, which is that plan's option (a) in P3.

A matrix product needs a name before it needs a kernel. That is `mat-mul` in
NUMERIC-NATIVE M7. A plain reordered loop did 120×120 in 0.16 ms against 0.45
for the naive order, with no BLAS and no hand-written SIMD.

### N6: binary big integers, a decision

Magnitudes are stored in base 10⁹. That makes printing linear and everything
else slower. Binary limbs were measured and rejected before
([HASHFILL-AND-BIGINT.md](../findings/HASHFILL-AND-BIGINT.md#the-road-not-taken)),
because printing got much slower. Measured again with today's transform
multiply:

| digits | print, base 10⁹ | print from binary | add now | add, GMP | multiply now | multiply, GMP |
|---|--:|--:|--:|--:|--:|--:|
| 40 | 0.18 µs | 0.3 µs | 0.02 µs | under 0.01 | 0.05 µs | 0.01 |
| 1,000 | 4.3 µs | 9.2 µs | 0.15 µs | 0.01 | 2.9 µs | 0.6 |
| 16,326 | 0.07 ms | 0.41 ms | 2.4 µs | 0.2 | 0.15 ms | 0.05 |
| 261,211 | 1.1 ms | 13 ms | 38 µs | 3 | 1.6 ms | 1.2 |

*("Print from binary" is the conversion to base 10⁹ plus printing that. GMP is
hand-tuned assembly: a bound, not a forecast.)*

- **For:** addition and small products could be several times faster, shifts
  and powers of two nearly free, and N1's conversions would go.
- **Against:** printing is still 2 to 12 times slower. The rejection holds for
  a program that prints what it computes. Rats, whose parts are small, print
  often. And it is a rewrite of the class every Rat stands on.

**What N2 says about it.** The recommendation was to decide after N2, and to
prototype binary limbs only if additions and mid-size division still lost to
Rakudo. Division no longer does, from 200 digits up. Addition is ahead from
about 8,000 digits:

| 1,000 × `$x = $x + $b` | before | now | Rakudo |
|---|--:|--:|--:|
| 100 digits | 0.36 ms | 0.36 | 0.06 |
| 1,000 | 0.47 | 0.40 | 0.12 |
| 8,000 | 1.45 | 0.51 | 0.61 |
| 32,000 | 4.8 | 0.83 | 1.6 |

Below that, about 0.35 µs of each step does not depend on the length. It is the
interpreter and the new object, not the limbs, so binary limbs would not remove
it. What binary would still buy is powers of two (`2**1_000_000`: 5.9 ms against
nothing) and `+>`, which at 200 to 300 bits takes 0.35 to 0.6 µs against 0.11.

**Recommendation: do not start N6.** Its best case is now a short list of
shift-heavy programs, and its price is still the printing of every number.

---

## Decisions for the maintainer

1. **N6:** not worth starting on what N2 measured (recommended), or a prototype
   for shifts and powers of two.
2. **N3 item 1:** kernels that read boxed Nums (recommended), or arrays that
   pack as they grow. Built as recommended.
3. **Baillie–PSW for big `is-prime`:** built as recommended.
4. **Where N1 lives:** built as `src/NumTheory.cpp`, as recommended.

## Hazards

- **Aliased operands:** `divmod` must not be given one object as both input and
  output, and the code says so. The new kernels should read all input first.
- **The work budget:** `g_bigIntBudget` is paid in the schoolbook multiply.
  `**` must stay interruptible when its products go another way.
- **MSVC and wasm32:** no 128-bit integers, and no `__builtin_*_overflow`: use
  `IntOps.h`.
- **Contraction:** compile Num kernels with it off, as the existing ones are.
- **The other back ends:** `--exe` shares the runtime. `--target=js` has its
  own `is-prime`, kept in step by hand.
- **Kernels give up and start again,** so nothing they do may be visible twice.

## Gates, every phase

- `t/run.raku` and Roast, no regressions; the sibling gate of
  [FIXING.md](../FIXING.md) for each routine changed.
- The N0 oracle, with 32-bit words forced as well.
- Each kernel against `RAKUPP_NO_KERNELS=1`: same output, bit for bit.
- `perf-guard --check`: no other row slower.
- The phase's rows of the table above, re-timed interleaved with Rakudo.

## What would falsify this plan

- **N1:** the call to `.is-prime` costs more than the test, so a faster test
  does not show. Then the work is in dispatch, not here.
- **N2:** mid-size division cannot reach Rakudo in base 10⁹. That would have
  been the case for N6. It did reach it.
- **N3:** the extra element types slow the Int kernels. `loopsum` and `hash` in
  `perf-guard` would show it. They did not slow.
