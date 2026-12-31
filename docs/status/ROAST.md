# Raku++ against Roast

[Roast](https://github.com/Raku/roast) is the official Raku specification test
suite. Raku++ measures itself against it:

> **Any compiler that can run Roast can be officially called a Raku compiler.**

Every figure below is defined in [COUNTING.md](COUNTING.md), which wins if the
two ever disagree.

## Current standing

**Headline: 100.00% of Roast's tests pass** — 219,402 of 219,402 with the tests Roast marks skip or todo left out, and all declared tests (221,040 / 221,040) with those counted as passes, as TAP counts them. **Every one of the 1,425 files passes.**

Measured 2027-01-01 for v6.0.0, on `0a948e82` (the tag less the release's
own documents), on an Apple M4, against Roast `f0516eb8a` (2026-11-27) and
the 1,425 files its `spectest.data` lists: one run, with the same file list as
v5.13.0's. It gave each file 30 seconds. At the usual 10, `S17-procasync/stress.t`
ran out of time after 23 of its 24 tests, in six runs of six, on a machine that
was slow to start processes that night; v5.13.0 did the same beside it, and two
of the runs, on a loaded machine, lost one or two other process tests too.

v5.13.0 was measured on 2026-12-24, on `c71445f3`, at the same Roast revision
and with the same figures. Roast had moved since v5.12.0, from `cf28a323c`
(2026-10-13), and declares six more tests in all. v5.12.0 was measured on 2026-12-09, on `6a1dd90f`: it
passes all 1,425 files and 219,395 / 219,395 tests at `cf28a323c`, and 1,421
files and 219,396 of 219,402 tests at `f0516eb8a`. The other four files fail
there on tests added since `cf28a323c`, and pass in v5.13.0:
`S06-operator-overloading/infix.t`, `S09-multidim/XX-POS-on-undimensioned.t`,
`S12-attributes/clone.t` and `S32-io/io-path-unix.t`.

v5.11.0 was measured on 2026-11-23, on `07905d50`, and v5.10.0 was measured the same way on 2026-11-19, on `8ee0378b`,
with the same figures. v5.9.0 was measured on 2026-11-17, on `2dfa37bf`, in three runs
alike in every file and every count, with the same figures; v5.8.0 passed the
same files and did not re-count the tests. On a loaded machine,
`S17-channel/stress.t` — marked `stress slow` in `spectest.data`, 7–12 s
alone against the 10-second ceiling — can time out with its tests passing,
and `S17-promise/nonblocking-await.t` crashes now and then (see [the note
below](#the-one-file-that-flaps)).

v5.7.0 was measured on 2026-11-11, on `3ea02ec5`, in one run with the same
figures. Roast is three commits past v5.6.0's `da425eb92` and declares one
test more, in `S13-overloading/operators.t` behind a `#?rakudo skip`, so the
count with skip and todo left out did not move (1,639 tests are left out,
was 1,638).

**v5.5.0's 1,425 files were 1,424.** Against v5.5.0 the declared tests rose by
188 (219,207 → 219,395 without skip/todo), all of them `S32-str/indices.t`'s.
v5.5.0 dies at that file's line 29, and the harness of the time scored a file
that died before its `done-testing`, every test so far passing, as a pass:
`[PASS] 18/18`. The harness counts that as no pass since v5.6.0, and scores
v5.5.0 `part` on the file. v5.6.0 runs 206 tests there; Rakudo runs 294,
because the file tries its `:ignoremark` cases only on MoarVM.

Full suite — **1,425 files** (Roast's `spectest.data`):

| Files | Count | Share of suite |
|---|---:|---:|
| **Fully passing** | **1,425** | **100.00%** |
| Partially passing | 0 | 0% |
| No TAP output | 0 | 0% |
| Timeouts | 0 | 0% |

**Between v5.2.1 and v5.3.0, Roast moved to Unicode 18.0.** Roast `da425eb92` carries
roast#923: the generated normalization, grapheme-break and collation tests are
18.0's, and `S15-nfg/GraphemeBreakTest-4.t` is a new file. That is 790 more
declared tests (787 without skip/todo), all in S15 and S32. The v5.2.1 release
binary, run on the same Roast, passes 1,405 files and 218,715 / 219,207; the 20
files it fails are those Unicode 18.0 tables, which v5.3.0's regenerated UCD
and UCA data pass. The other Roast commits mark the `sprintf` files and
`S29-os/system.t` `slow`, which the default run does not skip, and move todos
in and out; net, three more tests are left out of the skip/todo-free count
(1,638, was 1,635).

**What changed from v5.0.0 to v5.1.0 was Roast, not the engine.** v5.0.0's one failing
test was test 3 of `S16-io/eof.t`, `.eof on TTY STDIN works right`: it runs the
child under `script(1)`, macOS `script` breaks it, and Roast marked it todo on
macOS by release *name*, a list that did not include macOS 27. Roast
`1f749e338` ("Fudge tests for MacOS generally") marks it todo on every macOS,
and gives `S32-io/out-buffering.t` a todo on macOS as well, which is why the
skip/todo-free count is one test smaller than v5.0.0's. Against v5.0.0's Roast,
`1f521d798`, v5.1.0 gives v5.0.0's figures exactly — 1,423 / 1,424 files,
218,421 / 218,422 — with the same file list, in three runs of three.

### The one file that flaps

`S17-promise/nonblocking-await.t` crashes now and then, part-way through: once
in the three full runs of v5.6.0. Run alone, one copy at a time beside twelve
busy cores, it crashed 1 time in 25 on the v5.6.0 tag and 5 times in 40 on
v5.5.0 (SIGSEGV, SIGABRT or SIGTRAP), each time after its sixth test, where a
hundred workers' awaits break at once. It is not new: 150 runs each,
interleaved, gave 3 crashes on v5.1.0 and 2 on the v5.0.1 release binary.
Every run that finishes passes all 28 tests. The likely cause is in
[TODO.md](../dev/plans/TODO.md): the hundred workers die together, each mixing
into its exception and writing the interpreter's class table with no lock;
`t/race/evalcall.raku` reproduces a crash of the same kind (6 in 1,000 runs) in
a smaller program.

### How a file is classified

Each `.t` file emits [TAP](https://testanything.org/). The harness runs every
file with a per-file ceiling (10 s for Raku++, longer for the files that sleep
by specification) and buckets it:

| Class | Meaning |
|---|---|
| **fully passing** | every planned assertion passed, or the file legitimately `plan skip-all`s |
| **partial** | the file ran and produced TAP, but some assertions failed |
| **no TAP** | the file produced no plan and no assertions — usually a parse error |
| **timeout** | killed at the ceiling; what it printed counts, the rest of its plan counts against it |

## By synopsis

Files fully passing, and tests passing: of every declared test, and with skip
and todo left out, from the by-synopsis table the harness prints.

| Section | Theme | Files | All declared | Without skip/todo |
|---|---|---:|---:|---:|
| S01 | Overview | 14 / 14 | 89 / 89 | 2 / 2 |
| S02 | Literals, types, magicals | 146 / 146 | 10,970 / 10,970 | 10,585 / 10,585 |
| S03 | Operators | 125 / 125 | 26,333 / 26,333 | 26,215 / 26,215 |
| S04 | Blocks, statements, phasers | 75 / 75 | 1,711 / 1,711 | 1,627 / 1,627 |
| S05 | Regexes & grammars | 85 / 85 | 5,629 / 5,629 | 5,521 / 5,521 |
| S06 | Subroutines & signatures | 90 / 90 | 2,368 / 2,368 | 2,276 / 2,276 |
| S07 | Iterators | 6 / 6 | 268 / 268 | 263 / 263 |
| S09 | Data structures | 22 / 22 | 4,820 / 4,820 | 4,716 / 4,716 |
| S10 | Packages | 8 / 8 | 191 / 191 | 190 / 190 |
| S11 | Modules | 21 / 21 | 320 / 320 | 306 / 306 |
| S12 | Objects & classes | 97 / 97 | 1,990 / 1,990 | 1,844 / 1,844 |
| S13 | Overloading | 5 / 5 | 82 / 82 | 76 / 76 |
| S14 | Roles | 24 / 24 | 413 / 413 | 407 / 407 |
| S15 | Unicode / strings / NFG | 82 / 82 | 92,521 / 92,521 | 92,452 / 92,452 |
| S16 | I/O | 37 / 37 | 766 / 766 | 747 / 747 |
| S17 | Concurrency (supply/promise/async) | 95 / 95 | 1,567 / 1,567 | 1,538 / 1,538 |
| S19 | Command-line | 7 / 7 | 24 / 24 | 18 / 18 |
| S22 | Package format | 1 / 1 | 19 / 19 | 19 / 19 |
| S24 | Testing | 16 / 16 | 116 / 116 | 86 / 86 |
| S26 | Documentation (POD) | 27 / 27 | 832 / 832 | 771 / 771 |
| S28 | Special variables | 3 / 3 | 8 / 8 | 8 / 8 |
| S29 | Builtins & context | 14 / 14 | 465 / 465 | 462 / 462 |
| S32 | Standard types (str/list/num/…) | 261 / 261 | 46,720 / 46,720 | 46,555 / 46,555 |
| integration | Cross-feature programs | 119 / 119 | 1,401 / 1,401 | 1,382 / 1,382 |
| 6.c | v6.c language snapshot | 18 / 18 | 1,041 / 1,041 | 964 / 964 |
| 6.d | v6.d language snapshot | 18 / 18 | 20,310 / 20,310 | 20,310 / 20,310 |
| APPENDICES | — | 6 / 6 | 57 / 57 | 53 / 53 |
| MISC / t | — | 3 / 3 | 9 / 9 | 9 / 9 |
| Total | — | 1,425 / 1,425 | 221,040 / 221,040 | 219,402 / 219,402 |

S15 (Unicode, grapheme and normalization tables) holds 92,521 of the 221,040
declared tests, and the `sprintf` conversion files hold most of 6.d's 20,310,
so the whole-suite percentage is dominated by those two; every other row is
now at 100% as well.

## Where this stands among implementations

The harness scores whatever binary runs it, so other engines can be measured on
the same bar (see [COUNTING.md](COUNTING.md#measuring-another-engine)).

**Rakudo** 2026.08, run through the same harness on the same machine against the
same 1,424 files at Roast `1f521d798` — with Roast's own `fudge` applied, as Rakudo's spectest does —
passes **1,414** files and 218,933 of 219,096 tests without skip/todo (99.93%).
Raku++ passes all ten files Rakudo does not, six of them S05 regex tests Roast
gained after Rakudo 2026.08 was released; Rakudo passes one that Raku++ does not,
`S16-io/eof.t`. Its list is
[roast-lists/rakudo-2026.08-1f521d798.list](roast-lists/rakudo-2026.08-1f521d798.list).

**[mutsu](https://github.com/tokuhirom/mutsu)**, the Rust implementation, scored
1,428 of 1,464 files and 219,526 of 220,916 declared tests (99.4%) under this
harness on 2026-09-21, on the whole checkout of the earlier Roast `b2cbe8a42`
with its own fudging switched on (`MUTSU_FUDGE=1`) and a 60-second ceiling.

How the three implementations are built, and why their coverage and speed
differ, is in [faq/implementations.md](../guide/faq/implementations.md).

## Reproducing these numbers

```sh
ROAST=~/roast build/rakupp tools/run-roast.raku           # the files spectest.data lists
ROAST=~/roast build/rakupp tools/run-roast.raku --all     # every .t in the checkout
ROAST=~/roast build/rakupp tools/run-roast.raku S05       # a path substring
ROAST=~/roast build/rakupp tools/run-roast.raku --list=pass.list --failed
```

`--list=FILE` writes the fully-passing paths (the release gate diffs these, see
[roast-lists/](roast-lists/)); `--failed` prints every file that did not fully
pass, with the source lines of its failing tests. `-j=N` sets how many cores it
uses; the default is all of them, and the full list takes about 40 seconds on
the 8-core machine of record, most of it `S17-supply/batch.t` and
`S32-io/lock.t` waiting by specification.

The run ends with the summary: the file buckets, the assertion ratios, a table
of Roast's skip and todo directives by source, and the by-synopsis table above.

### Running an unmerged Roast change

A Roast pull request can be measured before it merges, without touching the
`~/roast` checkout: clone its branch into a scratch directory and point `ROAST`
at the clone. Name the files the pull request changes as path substrings.

```sh
gh pr view 923 --repo Raku/roast --json headRefName,headRepositoryOwner,files
git clone --depth 1 -b unicode-18.0 https://github.com/Raku/roast /tmp/roast-pr
ROAST=/tmp/roast-pr build/rakupp tools/run-roast.raku S15- S32-str
```

A branch in a fork is cloned from the fork's URL (`headRepositoryOwner`). A
full sweep of the clone does not compare with the numbers above: the branch
forks from an older Roast, so it lacks whatever main has gained since. Keep
`--list=` pointed at a scratch file there, never at [roast-lists/](roast-lists/).

The dated per-sitting notes that used to follow this section are in
[findings/ROAST-SNAPSHOTS.md](../dev/findings/ROAST-SNAPSHOTS.md); what each
release measured is in the [CHANGELOG](../../CHANGELOG.md).
