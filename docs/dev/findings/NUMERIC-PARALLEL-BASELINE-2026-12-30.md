# Whole-array numbers: the baseline of 2026-12-30

Phase P0 of [NUMERIC-PARALLEL-PLAN.md](../plans/NUMERIC-PARALLEL-PLAN.md),
which says what the numbers mean. This is the whole table.

- **Machine:** Apple M4 (4 performance and 6 efficiency cores), load average
  2 to 3, so not quiet. A row repeated later came within 2%.
- **Binary:** `5.13.0-97-g2f48db25` with step N4 of
  [NUMERIC-KERNELS-PLAN.md](../plans/NUMERIC-KERNELS-PLAN.md) not yet
  committed. Rakudo is 2026.12.
- **Data:** arrays of 10⁷ elements, best of 5 processes, taking turns. The last
  two columns are 10⁶ elements, best of 3.
- **C:** `numeric-ceiling.c`, one thread. A form that makes a new array is
  held to C writing into memory it has just asked for.
- **"One kernel thread"** is `RAKUPP_HYPER_THREADS=1`. It limits the hyper
  kernels only, not `start`, `race` or `hyper`.
- **CPU and peak** are of the whole process. Making the arrays is 0.3 s and
  473 MB of that (0.6 s and 625 MB with `int` or untyped arrays too). A form
  can reuse the 305 MB of Values that making them left free, so a peak near
  473 does not prove that it made none. (`dot-hyper` does make them: over arrays
  filled by index it takes the process from 295 to 600 MB.)
- **"Arrays unpacked"** counts arrays of 10⁷ elements that went from machine
  words to Values, in the whole process.

| form | ms | one kernel thread | C | process CPU, s | arrays unpacked | peak, MB | 10⁶: ms | 10⁶: Rakudo, ms |
|---|--:|--:|--:|--:|--:|--:|--:|--:|
| `mul-untyped` | 54.3 | 86.6 | 5.5 | 0.48 | 0 | 549 | 5.71 | 345 |
| `mul-num` | 80.5 | 113 | 5.5 | 0.51 | 0 | 549 | 8.09 | 304 |
| `mul-into` | 78.3 | 113 | 2.5 | 0.50 | 0 | 549 | 8.17 | 301 |
| `int-mul-into` | 227 | 264 | 3.0 | 0.96 | 0 | 702 | 22.6 | 485 |
| `plain-mul` | 53.2 | 85.0 | 5.5 | 0.67 | 0 | 702 | 5.37 | 263 |
| `sum` | 6.07 | 6.02 | 5.3 | 0.33 | 0 | 473 | 0.60 | 13.5 |
| `reduce-sum` | 6.09 | 5.85 | 5.3 | 0.33 | 0 | 473 | 0.65 | 1,156 |
| `max` | 5.85 | 5.78 | 5.0 | 0.33 | 0 | 473 | 0.56 | 49.6 |
| `reduce-max` | 3.72 | 3.70 | 5.0 | 0.32 | 0 | 473 | 0.37 | 509 |
| `minmax` | 327 | 324 |  | 0.66 | 1 | 1,086 | 32.7 | 56.8 |
| `int-sum` | 3.73 | 3.65 | 1.1 | 0.63 | 0 | 626 | 0.40 | 77.2 |
| `int-max` | 2.36 | 2.29 |  | 0.63 | 0 | 625 | 0.21 | 51.8 |
| `plain-sum` | 5.40 | 5.22 | 5.3 | 0.53 | 0 | 625 | 0.59 | 34.4 |
| `mul-num-after` | 334 | 335 | 5.5 | 0.83 | 2 | 1,773 | 43.2 | 343 |
| `sum-after` | 147 | 149 | 5.3 | 0.63 | 2 | 1,084 | 17.0 | 15.4 |
| `dot-after` | 285 | 283 | 5.5 | 0.80 | 2 | 1,697 | 32.6 | 459 |
| `loop-after` | 1,254 | 1,254 | 5.5 | 1.83 | 2 | 1,084 | 149 | 239 |
| `fill-index` | 653 | 646 |  | 1.00 | 0 | 677 | 66.4 | 174 |
| `fill-minus` | 2,555 | 2,544 |  | 2.91 | 1, while empty | 780 | 257 | 172 |
| `fill-sum` | 155 | 155 | 5.3 | 3.05 | 1, while empty | 781 | 15.3 | 12.8 |
| `axpy` | 100 | 182 | 5.5 | 0.61 | 0 | 854 | 11.2 | 773 |
| `sqrt-chain` | 101 | 184 | 2.5 | 0.63 | 0 | 854 | 11.3 | 449 |
| `poly` | 153 | 354 | 1.9 | 0.92 | 0 | 1,160 | 17.2 | 1,996 |
| `dot-hyper` | 25.7 | 58.9 | 5.5 | 0.44 | 0 | 473 | 2.63 | 427 |
| `dot-sum` | 25.7 | 59.9 | 5.5 | 0.43 | 0 | 473 | 2.79 | 301 |
| `dist` | 46.2 | 110 | 5.5 | 0.56 | 0 | 778 | 5.65 | 430 |
| `int-dot` | 263 | 299 |  | 0.99 | 0 | 1,238 | 26.0 | 993 |
| `plain-dot` | 26.0 | 56.6 | 5.5 | 0.67 | 0 | 625 | 2.77 | 238 |
| `race-sum` | 176 | 176 | 5.3 | 0.52 | 1 | 779 | 17.6 | 263 |
| `race-map-sum` | 330 | 321 |  | 1.72 | 1 | 1,398 | 31.7 | 307 |
| `hyper-map-max` | 303 | 304 |  | 1.71 | 0 | 1,399 | 30.1 | 378 |
| `race-for-sum` | 297 | 316 |  | 2.66 | 0 | 1,092 | 28.7 | 415 |
| `map` | 1,352 | 1,344 |  | 1.68 | 1 | 1,468 | 135 | 189 |
| `hyper-map` | 1,274 | 1,289 |  | 10.24 | 1 | 1,475 | 127 | 439 |
| `hyper-map3` | 969 | 938 |  | 2.81 | 1 | 1,474 | 99.6 | 399 |
| `hyper-for` | 427 | 423 |  | 3.02 | 1 | 1,474 | 40.0 | 478 |
| `short-map` | 76.9 | 76.8 |  | 0.40 | 1 | 474 | 65.9 | 54.8 |
| `short-hyper` | 126 | 128 |  | 0.71 | 1 | 476 | 115 | 634 |
| `dot-loop` | 46.4 | 46.5 | 5.5 | 0.36 | 0 | 473 | 4.60 | 210 |
| `store-loop` | 59.5 | 59.5 |  | 0.37 | 0 | 651 | 5.77 | 151 |
| `store-hyper` | 1,006 | 1,033 |  | 8.90 | 1 | 1,169 | 94.0 | 249 |
| `call-loop` | 86.1 | 85.2 |  | 0.42 | 0 | 651 | 8.46 | 157 |
| `call-hyper` | 2,014 | 1,901 |  | 18.22 | 1 | 1,169 | 204 | 241 |
| `dot-start4` | 875 | 864 | 2.2 on 4 | 3.88 | 0 | 475 | 86.4 | 84.4 |
| `dot-start10` | 593 | 573 | 1.5 on 10 | 5.64 | 0 | 476 | 56.9 | 76.8 |
| `dot-Z` | 357 | 327 | 5.5 | 0.71 | 2 | 1,696 | 32.0 | 508 |
| `hyper-min` | 870 | 851 |  | 1.23 | 2 | 1,772 | 86.8 | 289 |
| `hyper-pow` | 392 | 395 |  | 0.74 | 1 | 1,162 | 39.1 | 325 |
| `hyper-neg` | 299 | 301 |  | 0.63 | 1 | 856 | 30.1 | 219 |
| `hyper-log` | 105 | 187 |  | 0.63 | 0 | 854 | 11.2 | 456 |
| `hyper-floor` | 53.2 | 82.6 |  | 0.45 | 0 | 549 | 5.61 | 283 |
| `int-mod` | 450 | 451 |  | 1.09 | 1 | 1,314 | 46.3 | 414 |
| `scan` | 302 | 302 |  | 0.63 | 1 | 1,161 | 30.5 | 1,376 |

Every form gives the same answer on Raku++ and Rakudo (compared at 50,000
elements).

## Again

```bash
rakupp tools/bench/parallel/sweep.raku --set=numeric --n=10000000 --rounds=5 --vs-env=RAKUPP_HYPER_THREADS=1
```

```bash
rakupp tools/bench/parallel/numeric-census.raku
```

```bash
cc -O2 -ffp-contract=off -o /tmp/numeric-ceiling tools/bench/parallel/numeric-ceiling.c -lpthread -lm && /tmp/numeric-ceiling
```
