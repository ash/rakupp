# The measurement kit of the 2026-12-12 review

Everything [PERF-REVIEW-2026-12-12.md](../PERF-REVIEW-2026-12-12.md) quotes was
measured with the scripts here, and
[BOTTLENECK-PLAN.md](../../plans/BOTTLENECK-PLAN.md) names one of them as the
gate of each task. They are zsh, they spawn `build/rakupp` and Rakudo as fresh
processes, and they write nothing outside `$TMPDIR` and the file given to
`-o`.

Two environment variables choose the engines:

```bash
export RAKUPP=/Users/ash/rakupp/build/rakupp      # the default: this checkout's build/rakupp
export RAKUDO=$HOME/.rakubrew/versions/moar-2026.11/install/bin/rakudo   # the default
```

## What each script answers

| script | question | input | unit |
|---|---|---|---|
| `ops.zsh` | what does one operation cost? | `ops.spec`, 186 shapes | ns and instructions per iteration |
| `ops-table.zsh` | …as one line a probe, all lanes side by side | `results/ops.tsv`, `results/mallocs.tsv` | a table, `-m` for Markdown |
| `mallocs.zsh` | how many allocations does it make? | `ops.spec` | mallocs and bytes per iteration |
| `progs.zsh` | how long does a whole program take? | any `.raku` files | ms, instructions, peak RSS |
| `scaling.zsh` | does the work grow linearly? | `scaling.spec`, 56 shapes | growth from n to 8n |
| `strbytes.zsh` | does a Str method read the whole string, and at what price? | built in, 42 methods | instructions per byte and call |
| `mem.zsh` | what does one kept element cost? | built in, 16 shapes | bytes per element |
| `stack.zsh` | how much stack is a call level, and how deep does a recursion go? | built in, 5 shapes | bytes per level; deepest rung reached |
| `frames.zsh` | which C++ functions hold that stack? | one program that sleeps at the point of interest | bytes per frame, from lldb on the `-g` build |
| `prof.zsh` | where is the time, by function or line? | one program | self-time share, from `sample` |
| `steps.zsh` | what does one statement execute? | one program with a loop | instructions per function and per source line, exact, from lldb single-stepping the `-g` build |
| `buckets.py` | …and by kind of work? | `prof.zsh` output | share per bucket |

The lanes, where a script takes `-l`:

| lane | what runs |
|---|---|
| `interp` | `rakupp FILE`, as a user runs it |
| `walk` | the same with `RAKUPP_NO_KERNELS=1`: the tree walk, no int/num kernels |
| `cnp` | `rakupp --cnp FILE` |
| `rakudo` | `$RAKUDO FILE` |

## The programs

- `ops.spec`: one line a probe, `name @@ N @@ setup @@ body`. The runner makes
  `SETUP; my $s = 0; for ^N -> $i { BODY }; say $s` at N and at 2N and reports
  the difference over N, so start-up, parsing and the set-up cancel. The row
  `base` is the loop with the cheapest body.
- `scaling.spec`: `name @@ n @@ program with @N@`. Only shapes whose work
  should be linear.
- `work/`: seven programs of a few dozen lines, each the shape of an ordinary
  script: records into objects, word counts, a functional pipeline, a
  hand-written tokenizer, a test file, a grammar with actions, an n-body step
  with a class.
- `cliffs/`: 31 programs of two to five lines, one per finding that a small
  program can show. Each names its finding in its first line.

## Reading the numbers

- **Instructions retired** are the figure to compare between two builds. They
  do not move with machine load or with code placement
  (see the memory note "perf: layout vs work"); the same run repeats to within
  0.1%. Wall time is the best of three runs and still moved by 2-5% in the
  sitting these results come from (load average 3-5).
- **Rakudo on arm64 macOS has no JIT** (MoarVM compiles `src/jit/stub.o`
  there). On x86-64 its lane would be faster than these results show; ours
  would not change much. Read a ratio to Rakudo on this machine as an upper
  bound of how well we do.
- A probe's cost is per iteration of the loop, the loop included. Subtract the
  `base` row to get the body alone.
- Every script checks that a program exits with 0, and `ops.zsh` and
  `progs.zsh` record an md5 of the output so the lanes can be compared.

## Re-measuring

```bash
cd docs/dev/findings/perf-review-2026-12
./ops.zsh -r 3 -l interp,walk,cnp,rakudo -o results/ops.tsv        # ~35 min, Rakudo is most of it
./ops.zsh -l interp,walk '^(sub-|multi|closure)'                   # a subset, by name
./mallocs.zsh -o results/mallocs.tsv                               # ~2 min
./scaling.zsh -o results/scaling.tsv                               # ~2 min
./strbytes.zsh -o results/strbytes.tsv                             # ~1 min
./mem.zsh -o results/mem.tsv                                       # ~1 min
./stack.zsh -o results/stack.tsv                                   # ~2 min
./progs.zsh -l interp,rakudo -o results/cliffs.tsv cliffs/*.raku   # ~1 min
./progs.zsh -o results/work.tsv work/*.raku                        # ~1 min
./progs.zsh -o results/bench.tsv ../../../../tools/bench/*.raku    # ~5 min
```

A profile needs the build with debug information, in a second directory:

```bash
cmake -S . -B build-g -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-g
cmake --build build-g --target rakupp -j10
./prof.zsh -w -e 'sub f(:$a) { $a }; my $s = 0; for ^30000000 -> $i { $s += f(a => $i) }; say $s'
./prof.zsh -n 3000 big-program.raku | python3 -I buckets.py -v
```

The program has to run for longer than a second plus the sampling time (`-s`,
3 s by default), so a workload is profiled at a larger size than it is timed
at. `-w` profiles the tree walk (`RAKUPP_NO_KERNELS=1`), `-m line` gives
source lines instead of functions.

## To compare two builds

Instructions per operation, before and after, for the shapes a change is
meant to move and for the `base` row:

```bash
RAKUPP=/path/to/before ./ops.zsh -r 1 -l interp,walk '^(base|sub-named|sub-default)$' > before.tsv
RAKUPP=/path/to/after  ./ops.zsh -r 1 -l interp,walk '^(base|sub-named|sub-default)$' > after.tsv
paste before.tsv after.tsv | cut -f1,3,5,15
```

`results/` holds the tables of the sitting of 2026-12-12 at 630ec947.
