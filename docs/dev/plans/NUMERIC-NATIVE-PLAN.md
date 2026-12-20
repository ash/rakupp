# Plan: `Math::Native` — the `Data::Native` pattern, generalised to numbers

*Written 2026-12-21, before any code. It generalises
[DATA-PLAN.md](DATA-PLAN.md) and [NATIVE-MODULES-PLAN.md](NATIVE-MODULES-PLAN.md):
one portable `use` line, engine primitives on Raku++, reference modules
everywhere else. It extends them past the scope line DATA-PLAN drew ("bytes
and structures under closed specs … not dates, not templates, not HTTP"). The
engine side, making numeric code itself fast, is already planned and mostly
built: [NATIVE-MATH-PLAN.md](NATIVE-MATH-PLAN.md),
[NUMERIC-PARALLEL-PLAN.md](NUMERIC-PARALLEL-PLAN.md),
[PACKED-ARRAY-PLAN.md](PACKED-ARRAY-PLAN.md), [UNBOX-PLAN.md](UNBOX-PLAN.md)
and [KERNEL-PLAN.md](KERNEL-PLAN.md). **This plan is the other half: the
numeric *library* a user reaches for, which Raku does not have, and which
Python users take for granted.** Sources: the IRC logs 2023–2026; probes run
2026-12-21 against `Raku++ 5.12.0-133` and Rakudo v2026.09.*

## What the logs ask for

| wish | who, when |
|---|---|
| Special functions, "at least the ones in Python's SciPy" | antononcube 2024-07-23. His own Gamma is "precise enough, but not that precise" |
| Something between machine and infinite precision | antononcube 2025-12-14: "Raku has machine precision and infinite precision arithmetics, but nothing in between"; arkiuat the same day wants precision carried through I/O |
| A Money / decimal type with banker's rounding | librasteve 2024-02-09: FatRat for money "will work … but I wonder if that is enough"; a Money type would need banker's rounding |
| Rounding modes, rounding to a step | guifa 2023-02-23 ("could have sworn we had implemented different rounding modes in core"); timo 2025-01-06 (rounding to something other than 1 is a divide, round and multiply, even in Python) |
| Reproducible random data | antononcube 2026-10-11: Data::Generators' tests fail now and then "since Rakudo does not have reproducible random number generation" |
| Statistical distributions | antononcube 2023-12-25 (added Bernoulli and Binomial to Data::Generators), 2026-10-10 (`random-variate(BenfordDistribution.new(…), 1000)` is the main use) |
| Sparse matrices as fast as Python's | antononcube 2025-12-12 (comparing sparse multiplication timings), 2024-09-25 (`Math::SparseMatrix`) |
| Hashes as fast as Python dicts | antononcube 2025-12-12; Voldenet 2025-12-23 ("does that mean that typed int hash is slower than regular hash?") |
| Data frames | antononcube 2023-09-01 (bringing R's data frame to Raku); librasteve 2023-12-14 (`Dan::Polars` needs Rust and cargo, so "the setup overhead is high") |
| A good symbolics package / CAS | grondilu 2023-10-21, 2025-01-01 |
| Graphs as in Python | korvo, antononcube 2025-12-24 |

## What already works, probed 2026-12-21

`Math::Matrix`, `Math::SparseMatrix`, `Data::Generators`, `Data::Reshapers`,
`Data::Summarizers`, `Math::NumberTheory`, `ML::Clustering`, `Graph` and
`Math::DistanceFunctions` all load on Raku++. `Math::Wavelet` from
`~/raku-modules` passes 2,726 assertions taken from PyWavelets on both
engines. Packed `int`/`num` arrays and packed shaped-array rows are built
(PACKED-ARRAY batches 1–2). Hyper operators and reductions over native arrays
are NUMERIC-PARALLEL's.

**So the gap is neither speed nor loading. It is breadth and precision:** a
complete set of special functions, a decimal type, distributions that give
the same stream on every engine, and kernels for the operations every
data-science script ends in (quantiles, matrix products, sparse products).
Each one exists in the ecosystem only partly, or slowly, or behind Rust or
GSL.

What the reference modules export today (probed):

- `Math::SpecialFunctions` (zef:antononcube): `gamma`/`Γ`, `binomial`,
  `factorial`, `bernoulli-b`, `euler-gamma`. Nothing more.
- `Data::Generators`: `random-variate`, `random-real`, and the tabular and
  word generators.
- `Data::Summarizers`: `records-summary`, `tally`,
  `pareto-principle-statistic`.
- `Math::SparseMatrix` and `Math::Matrix`: operator-shaped, so they act on
  their own classes.

---

## The generalisation: what changes from `Data::Native`, and what does not

### What carries over unchanged

- **Three layers.**
  - L1: engine primitives `rakupp-<name>`, probed functionally.
  - L2: a `**::Native` distribution only where there is evidence for one.
  - L3: one module with tags, answered by the compiler on Raku++ and
    delegating to reference modules elsewhere.
- **The invariant:** a program that runs on Raku++ runs on Rakudo after
  `zef install Math::Native`, with the same results. `*-backend()` subs say
  which layer answered.
- **Compiler-answered `use`:** `use Math::Native <special stats>` needs
  nothing installed on Raku++.
- **The lessons DATA-PLAN paid for:**
  - `sub EXPORT` at file scope;
  - `:tag` works on Raku++ only, so tags are spelled `<…>`;
  - `need` plus a core package without an export protocol, for families
    where our module is the reference (Data-Native.md, "Departure 1");
  - the `probe-symbol` sub instead of a module-scope `try`.
- **Conformance vectors** sit inside the distribution's `t/vectors/`,
  together with the generator that produced them from an independent
  oracle. They are shared with the engine's own tests.

### What changes, and why

1. **"Same results" means a tolerance, not equal bytes.** Floating-point
   kernels can legitimately differ in the last bits (fused multiply-add,
   summation order in a parallel reduction). The gate for every float
   function is **≤ N ulps from the oracle** (N per function, written in the
   tag's table), and the same bound between the engine and the fallback.
   Integer, Rat and decimal results stay exact, compared by `===`.
2. **The admission test changes from "closed spec" to "oracle-checkable".**
   A family belongs in `Math::Native` when all three hold:
   - **(a)** there is an independent oracle to generate vectors from: mpmath
     at 50 digits for special functions, R for quantile types and
     distributions, IBM's `dectest` suite for decimal arithmetic, SciPy for
     sparse algebra;
   - **(b)** the ecosystem has a reference interface to mirror, or has none
     usable, in which case ours becomes the reference, as `CSV::Native` did;
   - **(c)** there is a measured gap on Raku++: missing, imprecise, or slow
     enough that a script notices.
3. **Inputs are arrays, and packed arrays in and out are the fast path.**
   Every vector function accepts any `Positional` of `Real`, and returns a
   `num` array when given one. On Raku++ a packed `num` array goes straight
   to the kernel with no boxing (NUMERIC-PARALLEL P1, "packed in, packed
   out"). Elsewhere the fallback iterates. This is where the library and the
   engine plans meet.
4. **One generator, specified.** Reproducibility across engines needs the
   PRNG algorithm itself to be part of the contract, not each engine's
   `rand`. This is the one place the plan adds a capability neither engine
   has.

### Why a sibling module and not more `Data::Native` tags

DATA-PLAN's scope line is a good line, and moving it would blur both
contracts. `Data::Native` stays the module for byte-exact codecs, and
`Math::Native` is the numeric one with toleranced results. They share the
claim registry and the probe code, which moves into one internal package the
two `need`.

---

## The tags

| tag | functions (draft) | oracle | reference interface on other engines | L2 dist? |
|---|---|---|---|---|
| `special` | `gamma` `lgamma` `digamma` `beta` `lbeta` `erf` `erfc` `erfinv` `gamma-inc` `gamma-inc-upper` `beta-inc` `zeta` `bessel-j` `bessel-y` `bessel-i` `bessel-k` `airy-ai` `expm1` `log1p` | mpmath, 50 digits | `Math::SpecialFunctions` for the five it has; our pure Raku for the rest, so ours becomes the reference | **yes**, `Math::SpecialFunctions::Native` or a contribution upstream (open decision 1) |
| `stats` | `mean` `median` `quantile(:type(1..9))` `variance` `sd` `covariance` `correlation(:method<pearson spearman kendall>)` `five-num` `histogram(:bins)` `tally` | R (`quantile` types 1–9, Hyndman–Fan) | `Statistics` (zef:sumankhanal) where it has the function; `Data::Summarizers`' `tally` | no: the core primitives are enough |
| `variates` | `random-variate(Dist, n)` with `Uniform` `Normal` `Exponential` `Gamma` `Beta` `Binomial` `Poisson` `Bernoulli` `Benford` …; `seed-variates($n)` | R's moments and quantiles, checked statistically; **exact streams** checked against the generator's published vectors | `Data::Generators`' `random-variate` spelling and distribution classes | no |
| `decimal` | `Decimal` (does `Real`): `+ - * /` with a context precision, `.round(:mode<half-even half-up down up ceiling floor>, :step)`, `.Str` without exponent drift, `Decimal(Str)` | IBM General Decimal Arithmetic `dectest` | **none in the index** (`Decimal`, `Math::Decimal`, `FixedDecimal` are all free names), so ours is the reference | **yes**, `Decimal::Native`, because the type is the product |
| `linalg` | `mat-mul` `solve` `det` `inverse` `transpose` `lu` `qr` `cholesky` over shaped `num` arrays | NumPy/LAPACK | `Math::Matrix` (wrapping its class at the boundary) | no |
| `sparse` | CSR/CSC from triplets, `sparse-mat-mul`, `sparse-mat-vec`, transpose, row and column sums | SciPy `scipy.sparse` | `Math::SparseMatrix` (zef:antononcube) | no. The kernels go under his class as fast paths, the `wrapJsonFastExports` pattern |

### Detail on the four that carry the weight

**`special`.** The C++ standard library is not the answer. libstdc++ has the
C++17 special functions (`std::cyl_bessel_j`, `std::riemann_zeta`), but
**libc++, which macOS and Android use, does not**, and the WASM build follows
libc++. The kernels are ported from Cephes (netlib, permissive) or vendored
from Boost.Math (BSL-1.0, header-only), and the choice is open decision 2.
The functions in `<cmath>` (`tgamma`, `lgamma`, `erf`, `erfc`, `expm1`,
`log1p`) are used directly where every target libm has them. The gate is
ulps against mpmath across each function's whole domain, poles and
asymptotic regions included. The precision complaint is exactly about the
regions the logs complain of.

**`decimal`.** A real `Real`, not a formatting trick:

```raku
use Math::Native <decimal>;
my $price = Decimal('19.99');
say ($price * 3).round(:step(0.05), :mode<half-even>);   # 59.95
say Decimal('1') / Decimal('3');                         # 0.3333333333333333333333333333 (precision 28)
```

- Representation: a scaled arbitrary-precision integer plus an exponent,
  so precision is a context setting (`$*DECIMAL-PRECISION`, default 28
  digits, as Python's `decimal`), not a hardware limit.
- Arithmetic with Int and Rat stays exact. Mixing with Num gives Num, as
  Rat does. This puts it in the numeric tower where antononcube's "in
  between" asks.
- `round` with modes and a step is part of the type. That covers
  librasteve's banker's rounding and timo's rounding to a step.
- On Raku++ the arithmetic is in C on the engine's bigint. On Rakudo,
  `Decimal::Native`'s pure Raku over `Int` is correct and slower.
- **Not in this tag:** IEEE decimal64/decimal128 hardware formats, and
  currency tables. A `Money` type built on `Decimal` is a separate module,
  and a good one for someone else to write.

**`variates`, and the one generator.** The contract names a generator:
**PCG64 (XSL-RR 128/64)** or **xoshiro256\*\***, each with a specified
seeding from one integer through SplitMix64 (open decision 3). Then:

- `seed-variates(42); random-variate(Normal.new(0, 1), 5)` gives **the same
  five numbers on Raku++ and Rakudo**, on every platform, in every thread
  layout. The normal sampler is ziggurat, specified to the table, because
  Box–Muller with `sin`/`cos` could differ in the last ulp between libms.
- The streams are per-thread and derived from the seed by jump-ahead, so
  `hyper` and `race` code is reproducible too. Neither engine's `rand`
  promises that today.
- `rand` and `srand` are **not** changed. Their behaviour belongs to each
  engine. The specified stream is opt-in, through this tag.
- On Rakudo the fallback is the same algorithm in pure Raku on `uint64`
  arithmetic: slow and exact.

**`stats` and `linalg` on native arrays.** These are mostly reductions and
kernels that NUMERIC-PARALLEL already plans: `mean` is `[+]`, `variance`
is one fused pass (Welford, so the result is stable), and `quantile` is a
selection, not a sort. The tag gives them names and fixes the semantics,
which R has already defined: quantile types 1–9, and NaN handling through
`:na-rm`. For `linalg`, the kernel is blocked loops by default. On macOS,
`Accelerate` is opened at run time, and elsewhere an OpenBLAS is used when
one is present, the way libssl is opened today (`InterpreterBinding.cpp`).
The answer is the same either way, within the tag's ulp bound.

---

## The engine items that are not tags

These come out of the same log threads, but they are engine work. They are
listed so they are not forgotten, and each points at the plan it belongs to.

- **Building a hash is slower than building a Python dict** (antononcube
  2025-12-12), and **`my %h{Int}` may be slower than a string-keyed hash**
  (Voldenet 2025-12-23). First a measurement:
  1. Build and look up a hash of 10⁶ entries, Str-keyed and Int-keyed,
     against CPython.
  2. If Int keys go through `.WHICH` strings, an integer-keyed hash fast
     path follows.
  This belongs to [VALUEHASH-SMALL-PLAN.md](VALUEHASH-SMALL-PLAN.md)'s
  family.
- **Columns from text** (data frames, the R/Polars wish). TEXT-PLAN's T6
  turns fields cut from text into native arrays. Joined to `Data::Native`'s
  `from-csv`, that gives `from-csv($file, :columns)`, which returns
  `Str => num/int/Str array` pairs: a columnar table that `stats` and
  `linalg` consume packed. That is most of what a data frame is for in a
  script, and it needs no new type. A real `DataFrame` class stays the
  business of `Dan` and `Data::Reshapers`.

## Order of work

| step | what | why this order | effort |
|---|---|---|---|
| M0 | Move the claim registry and probe code out of `Data::Native` into the shared internal package | Both modules need it, and it is cheaper to do before the second module exists | days |
| M1 | `variates`: the specified generator, `seed-variates`, the uniform/normal/exponential samplers, in Raku++ and in pure Raku | The only capability **neither** engine has. Fixes Data::Generators' flaky tests at the root | a week |
| M2 | `special`, the first batch: `gamma` `lgamma` `erf` `erfc` `erfinv` `beta` `digamma` `expm1` `log1p` with the mpmath vectors | Asked for by name; small kernels; the vector generator is reused for everything after | a week |
| M3 | `decimal`: the type, context precision, rounding modes, `dectest` subset | The "in between" gap. Larger: a new `Real` needs care with coercions and `===` | two weeks |
| M4 | `stats` over packed arrays | Mostly naming kernels NUMERIC-PARALLEL builds | a week |
| M5 | `sparse` fast paths under `Math::SparseMatrix` | One heavy user, and measurable against SciPy | a week |
| M6 | `special`, the rest (Bessel, incomplete gamma and beta, zeta, Airy) | Long tail; the gate infrastructure is in place by now | two weeks |
| M7 | `linalg` with the run-time BLAS | Largest. Last, because `Math::Matrix` already works | open |
| E1 | The hash measurement above, then whatever it shows | Independent of the tags; can run any time | a day, then open |

## Gates, every step

- Each function's ulp bound against its oracle, over the whole domain table,
  on both engines. Exact functions are compared by `===`.
- `*-backend()` reports `core` on Raku++, and the reference or `native`
  elsewhere.
- The distribution passes on Rakudo **and** Raku++ (`~/raku-modules/test.sh`).
- The variates' stream test: 10⁶ draws from a fixed seed hash to the same
  SHA-256 on Raku++, on Rakudo, under `hyper` with 1, 4 and 8 workers, and
  on Linux x86-64, macOS arm64 and the WASM build.
- The engine gates (`t/run.raku`, Roast) unchanged. Binary size growth is
  reported per step, and `special` is expected to be the largest.

## Not in this plan

- Making numeric code fast in general: the NATIVE-MATH, NUMERIC-PARALLEL,
  PACKED-ARRAY, UNBOX and KERNEL plans.
- Plotting. MODULE-WISHLIST B18. `Text::Plot` and `JavaScript::D3` exist, and
  the Jupyter rendering problems antononcube describes are KERNEL/IDE work.
- Symbolic algebra. The wish is real (grondilu), but it is not a library of
  kernels, and no oracle-checkable spec bounds it.
- Units (`Physics::Measure`), graphs (`Graph` loads), FFT (low demand in the
  logs; `Math::Wavelet` covers the transforms people asked about).
- Changing `rand`/`srand`, `(1, 1.0).Set`, or any other existing numeric
  semantics. These are language decisions, not library ones.

## Open decisions

1. **`special`: our own `Math::SpecialFunctions::Native`, or contributing to
   antononcube's `Math::SpecialFunctions`?** Contributing keeps one interface
   in the ecosystem, and he is responsive and the main user. Ours gives a
   reference we control. The default is to propose upstream first, and to
   build ours only if the interface cannot take the long tail.
2. **Cephes port, or vendored Boost.Math?** Boost.Math is more complete and
   better tested, but it is heavy C++ templates (compile time, binary
   size). Cephes is plain C, small and old. The measure is binary size and
   ulps on the M2 batch.
3. **PCG64 or xoshiro256\*\*?** Both are fast with good statistics. NumPy
   chose PCG64, so its published vectors double as test vectors and
   NumPy-generated data can be reproduced exactly, which is a real draw for
   people coming from Python. The proposal is PCG64.
4. **The `decimal` default precision.** 28, as Python's `decimal`, or 34, as
   decimal128. The proposal is 28, for Python parity in examples and tests.
