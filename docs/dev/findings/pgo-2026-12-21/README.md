# PGO: does a profile-guided build make Raku++ faster?

*2026-12-21, at db11c6a9, on an Apple M4 with Apple clang 21. SPEED-PLAN 0.1.*

**Yes.** The seven workloads take 20.5% less wall time, and none is slower.
The macOS release now uses it: see
[What was adopted](#what-was-adopted-the-same-day). The sections before that are
the experiment, done in a scratch worktree.

## What was built

Three builds of one commit, all `Release` (`-O3`):

| build | extra flags | build time | `rakupp` |
|---|---|--:|--:|
| plain | none | 79 s | 30.0 MB |
| instrumented | `-fprofile-generate` (compile and link) | 95 s | 68.2 MB |
| PGO | `-fprofile-use=train2.profdata` | 103 s | 38.9 MB, code +4.2% |

Training takes about two and a half minutes more. The profiles are written with
`LLVM_PROFILE_FILE=DIR/r-%8m.profraw` and joined with `xcrun llvm-profdata merge`.

## What it was trained on

1,674 programs, none of them measured here. A program is in when the SHA-256 of
its path, taken as a number, divides by the figure given, so adding a file
does not reshuffle the rest:

| source | rule (key) | files |
|---|---|--:|
| Roast, `spectest.data` | by 4 (`roast/PATH`) | 369 |
| raku-corpus, programs Rakudo runs with exit 0 | by 2 (`corpus/PATH`) | 846 |
| `t/regression` | by 4 (`t/FILE`) | 459 |

Left out: copies of the `examples/`, and three regression tests that share code
with `tools/bench` (`cat-assign-shapes`, `append-shapes-linear`,
`object-kernel`). No training file contains a measured program.

A first try with half as many programs gave −19.2% on the workloads and
−14.4% on the probes. The wider set is better on both.

## The seven workloads

Best of three runs, the order of the two builds alternating
([ab.py](ab.py)). Output is identical.

| workload | plain, ms | PGO, ms | wall | instructions |
|---|--:|--:|--:|--:|
| `tokenizer` | 38.8 | 27.2 | −29.9% | −13.0% |
| `nbody` | 505.0 | 357.6 | −29.2% | −9.1% |
| `wordfreq` | 298.2 | 222.8 | −25.3% | −13.2% |
| `pipeline` | 172.6 | 138.5 | −19.7% | −10.7% |
| `records` | 260.8 | 214.9 | −17.6% | −8.2% |
| `grammar-ini` | 235.0 | 208.3 | −11.4% | −9.1% |
| `testfile` | 31.2 | 28.7 | −7.9% | −5.3% |
| **geometric mean** | | | **−20.5%** | **−9.8%** |

Instructions show only half of the gain, so PGO has to be judged on wall time
or cycles. Under `--cnp` (measured with the first profile) the mean is −14.3%:
`nbody`, which runs as stencils there, does not move.

## Small programs and single operations

- `tools/bench`, 27 programs: −7.1% wall. Slower by over 2%: `bigint`
  (+12%, 6.1 → 6.9 ms) and `intcat` (+3%). `precomp-table` was left out of the
  final run: it times builds, and was level with the first profile.
- `ops.spec`, 186 probes, cycles an operation ([opsab.py](opsab.py),
  [results](ops-pgo2.txt)): −16.2%, with 155 faster by over 2% and 19 slower.
- The plain build against itself ([results](ops-null.txt)) also shows
  28 probes "slower" by over 5%: a probe of a few cycles cannot be judged
  this way. Two slowdowns came back in every run and are well beyond that:
  **`str-uc`** (2.5 times the cycles) and **`str-words`** (+34%). Training
  hardly reaches their loops, so the compiler treats them as cold. `str-uc`
  is level again when IntKernel.cpp alone is built without the profile, but
  that build is no better overall (−19.1% and −14.0%).

## Is it still correct?

On the PGO build: Roast 1,425 of 1,425 under `ulimit -n 256`; the sibling gate
with nothing new; the law suite (seed 20261221) with the same broken laws as
the plain build. `t/run.raku` was not run on it.

## What was adopted, the same day

`tools/pgo-profile.sh` makes the profile, `-DRAKUPP_PGO_PROFILE=FILE` builds with
it, and the macOS leg of `release.yml` does both for a tag or a manual run.

- **Training is `t/regression` alone:** 1,598 files, without those that compile
  a program and the three named above. It does as well as the 1,674 files of
  the experiment (−19.8% against −20.5% on the workloads, −8.4% against −7.1%
  on the small programs), and every checkout has it. Build and training
  together take 146 s here, about 16 minutes of processor time.
- **`str-uc` and `str-words` were fixed in the source.** Both are faster than
  before with or without a profile: `.uc` of 200 characters took 228 cycles, and
  takes 135 in a normal build and 145 in a PGO one. `.words` is 17% faster in a
  PGO build than in a normal one.
- **The universal binary**, against a normal build of db11c6a9: the workloads
  −19.2% on arm64, the small programs −6.4%; an empty program starts 0.2 ms
  later. The Intel half uses the arm64 profile and gains 18.5% over a normal
  Intel build, both under Rosetta; it was not run on an Intel Mac.
- `fail-orelse`, a probe that throws, is 6% slower.

Still open: Linux, whose release builds with Clang in a container and could use
the same script, and Windows (MSVC has its own way of doing this).
