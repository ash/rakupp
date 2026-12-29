# Numeric kernels: the measurements, December 2026

The scripts and results behind
[NUMERIC-KERNELS-PLAN.md](../../plans/NUMERIC-KERNELS-PLAN.md), taken
2026-12-29 on an Apple M4 at v5.13.0-89-g552fb63b against Rakudo 2026.12. The
plan says what the machine was doing and how far to trust the numbers.

| file | what it times |
|---|---|
| `kernels.raku` * | 45 kernels then, one per process, each with a checksum |
| `bigint-and-lists.raku` * | division, multiplication and gcd by size; bases; list forms |
| `scalars.raku` * | Complex, `rand` and small `is-prime` in loops |
| `array-shapes.raku` * | the same loop over pushed, assigned and native arrays |
| `list-forms.raku` * | sorting, reductions, hypers and maps over a million elements |
| `compiled.raku` | four kernels to build with `--exe -O` |
| `cpython.py`, `ceiling.c` | CPython, and C with GMP |
| `prototypes.cpp` | Montgomery `expmod`, `is-prime`, radix sort, sums in lanes |
| `division.cpp` | flat long division and Newton's method, on the engine's `BigInt` |
| `base-conversion.cpp` | base 10⁹ against binary, with GMP beside it |

`results/` holds what each printed; `after-n1.tsv` and `after-n2.tsv` are the
kernels again when those phases were done. `division.cpp` calls `BigInt::divmod`
"now", so since N2 that column is division by halves. In `scalars.tsv` the times carry their
unit; the other tables are milliseconds.

The files marked * moved to
[tools/bench/numeric/](../../../../tools/bench/numeric/) with phase N0, where
`run.raku` runs the kernels on several engines in turn and compares their
answers. From the repository's root:

```bash
rakupp tools/bench/numeric/run.raku rakupp rakudo --only=base16,expmod2048
```

```bash
clang++ -std=c++17 -O3 -I../../../../src division.cpp ../../../../src/BigInt.cpp -o /tmp/division
```

The two GMP programs need `-I` and the library from wherever GMP is installed.
