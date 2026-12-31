# t/ — the example + showcase regression suite

One command runs every program in [`examples/`](../examples) and every
[`showcase/`](../showcase), with the **same `rakupp` binary that runs the
suite**, and checks their output:

```sh
build/rakupp t/run.raku
```

It prints TAP (`ok 1 …` through `ok 35`), ends with `# all N checks passed`, and
exits non-zero if anything drifts — so it drops straight into CI next to
`tools/smoke.raku`. Nothing to set up: the pastebin and chat servers are started
and stopped by the suite itself.

## Layout

| Path | What it is |
|---|---|
| `run.raku` | the whole suite — helpers + every check, in one self-contained file |
| `expected/` | golden output, one file per deterministic program |
| `expected/lisp/` | golden output for the Lisp example programs |
| `fixtures/lisp-features.scm` | a Scheme program that exercises the interpreter's breadth in one run |
| `fixtures/chat-client.raku` | a two-client checker the suite runs as its own process against the chat server |

## The other gates in here, each run on its own

| Command | What it compares |
|---|---|
| `rakupp t/jit/run.raku` | every program in `t/regression/` and `examples/`, run twice by the same binary — plain against `--cnp=threshold=0` — byte for byte. The interpreter is the oracle. Plus `t/jit/cases/` and `t/cnp/cases/`, whose programs exist to tier up, and which the gate checks actually did |
| `rakupp t/exe/run.raku` | every program the native backend accepts, compiled **with `-O` and without**, the two BINARIES against each other. That axis isolates the optimizer: everything a compiled program legitimately answers differently from an interpreted one (`$*EXECUTABLE`, `$*PROGRAM`, a spawned child) is in both lanes and cancels |
| `rakupp t/exe/test-status.raku` | `use Test` programs that die, run short, fail or `exit`, each compiled with `--exe` and `--exe -O` and held STRICTLY to the same rakupp interpreting it: exit status, stdout, and Test's `#` diagnostics on stderr ("# Failed test … line N", the closing summary). [t/regression/test-exit-status.raku](regression/test-exit-status.raku) holds the interpreter to Rakudo on the same programs. Fails if fewer than half the binaries are native. ~2 min |
| `rakupp t/aot/run.raku` | `--exe`'s native bodies for embedded modules' routines (src/AotModules.h): one case per mechanism in `t/aot/cases/` — a module and a program, compiled once and run with the native bodies, with `RAKUPP_NO_AOT=1` and interpreted, each against output recorded from Rakudo (`--record`). The modules say in `#aot:` comments which routines are native, which stay interpreted and which statements are handed to the interpreter; the runner holds them to the compiler's report (`RAKUPP_AOT_REPORT`) and the binary's run log (`RAKUPP_AOT_RUNLOG`), both ways. Three cases inject faults (`RAKUPP_AOT_FAULT_*`): a body whose C++ does not compile, a body that declines at entry, a routine table that does not fit its module. ~30 s |
| `rakupp t/exe/fuzz.raku` | 232 GENERATED programs — every operator against every Int/Num pairing, and every loop kind against every body shape, each also nested twice: once with distinct loop-variable names and once with the SAME name in both headers. Interpreted against `-O`. The ordinary corpus cannot test the unboxed loop lanes (one of its 701 programs carries one), and the same-name variant is what caught the backend miscompiling shadowed declarations |
| `rakupp t/scaling/run.raku` | load and run time stay LINEAR: 180 shapes — n statements of one kind (every statement modifier and word infix, block forms, declarations, many members in one class or one scope), or a program doing n of one thing (push, insert, append, split, match, call) — each timed at n and 8n in fresh processes, n calibrated to the machine, process startup subtracted. A shape fails when 8x the size costs more than 24x the time; a few known superlinear ones are TAP TODOs with the reason beside them. Ratios do not depend on the machine's speed, so CI runs it as part of `t/run.raku`. `-v` prints every size and time, `--only=`/`--domain=load\|run` narrow it, `--engine=PATH` judges another binary (a release, to bisect), `--once --engine=rakudo` checks each shape is valid Raku. On v5.3.0 it fails 48 load shapes; issue #141 is why it exists. ~70 s |
| `rakupp t/oracle/zlib.raku` | our DEFLATE, zlib and gzip against real libz (python3's `zlib`) and GNU `gzip`, on inputs [t/oracle/zlib-oracle.py](oracle/zlib-oracle.py) generates to reach the paths a fixed corpus does not: log-scale sizes to 2 MB, the window and stored-block boundaries, Fibonacci-weighted literals and match classes, runs, mixtures. Their streams at random levels and strategies must inflate here; ours at random levels in all three wrappers must inflate there; mutants must get libz's verdict. Budgeted (`--seconds=60`); every round prints a seed and `--seed=N --rounds=1` replays it; a failing round keeps its files. Fails without python3 unless `--allow-missing`. Seed 1000's first round finds #159 on the commit before its fix. [ORACLE-PLAN](../docs/dev/plans/ORACLE-PLAN.md) P1 |
| `rakupp t/oracle/int.raku` | Int against Python's `int`: 400 cases a round, operands drawn in limbs around every threshold src/BigInt.cpp has (the 64- and 128-bit fast paths, the schoolbook kernel's 18-row carry, Karatsuba at 96 limbs, the transform at 1,500, addition in blocks of 64, division by halves from 12) and in the shapes long division gets wrong (all-nine limbs, a top limb either side of 1e9/2, dividends one off a multiple), plus the int64 edges the integer kernels bail at; arithmetic, `div`/`%`, `gcd`/`lcm`, `**`, `expmod` (one-word, odd, even and power-of-two moduli), `is-prime` (numbers shaped to pass the prime bases among them), a Rat's `.Int`, shifts, bitwise ops, `.base`/`.parse-base`, `.msb`/`.lsb`, Str round trip. Run it again under `RAKUPP_NO_KERNELS=1`, and on a build with `-DCMAKE_CXX_FLAGS=-U__SIZEOF_INT128__` for the 32-bit words MSVC gets. Same options and seeds as the zlib gate. ORACLE-PLAN P2 |
| `rakupp t/oracle/rat.raku` | FatRat against Python's `Fraction` (compared as `.nude`), `.floor`/`.ceiling`/`.round`, `.base-repeating` with cycles past 10,000 digits, and `.Num` of an Int or a FatRat against Python's correctly rounded `float()`, with values exactly halfway between two doubles. ORACLE-PLAN P2 |
| `rakupp t/oracle/hyper-bits.raku` | hyper expressions over numbers give the same bits with the kernels, without them (`RAKUPP_NO_KERNELS=1`), on one thread, and worked out element by element with the scalar operators: random trees of operators and methods over native arrays, plain lists, ranges and single numbers, kept as a list, put into an `int` or `num` array, or folded by a reduction or `[\+]`. The numbers include NaN, ±Inf, -0e0, subnormals and Ints beside 2⁵³ and 2⁶³; the lengths lie on both sides of where a kernel uses threads; and two cases answer 0e0 only when a product and a sum round separately. Options and seeds as the zlib gate, plus `--cases=N` and `--keep`. NUMERIC-PARALLEL-PLAN P0 |
| `rakupp t/installed/run.raku` | the binary COPIED into an install-shaped prefix with no `rakulib/`, HOME empty, run from outside the checkout: the NativeHelpers shims it carries must answer ahead of a decoy dist on `-I` (output against Rakudo's with the real dist), `rakupp install` must skip that dist, and `--exe` must carry the shims. `--dbiish` adds the real DBIish installed into the empty HOME and its SQLite suite (network, libsqlite3). Issue #118 |
| `rakupp t/arduino/run.raku` | `--target=arduino` ([ARDUINO.md](../docs/guide/ARDUINO.md)): each program in `t/arduino/cases/` runs on the interpreter's simulated board in virtual time (its `# stop:` and `# pins:` lines) and is held to its golden in `t/arduino/expected/` — Serial on stdout, the pin log on stderr; then its sketch, built for this computer with `--sim`, is held to the interpreter byte for byte (stderr without the location lines under a `die`) and to its exit status. Then fourteen programs the board refuses, each with its message, and a frame picture that dies while building. `--arduino15=DIR` also compiles every sketch for an Arduino Due with the SAM core installed under DIR, `-Wall -Werror` (the LED-matrix case is an Uno R4 WiFi sketch, and is skipped). `--record` rewrites the goldens. `t/run.raku` runs it as one check. ~5 s |
| `rakupp t/sandbox/run.raku` | `--sandbox` ([SANDBOX.md](../docs/guide/SANDBOX.md)): each of ~60 probes (a file read or write, a process, a socket, a native call) runs as a child in four lanes. Without `--sandbox` it must work and leave its trace. Under `--sandbox` (both layers) and `--sandbox=language` (the interpreter's checks) it must be refused with `X::SecurityPolicy::Sandbox` naming its capability, and leave no trace (no file made or removed, no process run, no connection reached). Under the kernel alone (`RAKUPP_SANDBOX_SELFTEST=os-only`, honoured only with the OS layer in force) it must leave no trace and read nothing; file metadata is the documented exception. Then what stays allowed (standard handles, threads, `EVAL`, a module from `-I`), the empty `%*ENV`, no precompilation cache written, and the command line, including that plain `--sandbox` refuses to run where `rakupp -V` names no OS layer. ~5 s. `--only=read\|write\|run\|net\|ffi` runs one capability |
| `rakupp t/race/evalcall.raku` | the `evalCall` race repro (four promise threads calling one sub), run 1,000 times in fresh processes: a run that ends by a signal is a death, and one that does not print `deaths: 200` is a wrong answer. Opt-in and red until V5-PLAN B2 fixes the race; `--runs=N` to shorten it |
| `rakupp t/race/varcell.raku` | the cell-promotion race: eight fresh `start` workers take one outer variable's container at once (`f(:$v)`, `a => $v`, `($v, 1)`), 200 fresh processes, ~2 s. A death or any output but `bad: 0` fails it. Red at 5.2.1 (about two runs in five: `""`, `Any`, SIGSEGV), green since `varCell` stopped promoting while workers are live; `--runs=N` to change the count |
| `rakupp t/race/topic-alias-shared.raku` | the topic write-back race: four `start` producers each do `with $channel { .send(…) }` while a reader thread drains it with `.list`, 200 fresh processes, ~4 s. A death or any output but `seen: 400` fails it. Red before 2026-10-04 (SIGSEGV about one run in two: ending the `with` deep-compared the Channel's queue under the reader), green since the same object counts as an unchanged topic; `--runs=N` to change the count |
| `rakupp t/race/string-buffer-claims.raku` | eight `start` workers grow copies of ONE shared string at once — `~=` after it, `x ~ $s` in front of it — so they race for the same end and front of one buffer (docs/dev/plans/APPEND-PLAN.md); each checks its whole string, 200 fresh processes, ~2 s. A death or any output but `bad: 0` fails it. `--runs=N` to change the count |
| `rakupp t/race/array-refill-shared.raku` | the shared-array refill race: eight `start` workers each `@shared = ^20` the same array 1,500 times, 200 fresh processes, ~4 s. A death or any output but `bad: 0` fails it. Red at 8a23004a (every run: SIGTRAP or SIGABRT, the second thread freeing the buffer the first had freed), green since the in-place refill (arrayStore) takes the storage's stripe. A read racing a refill is not covered: TODO-FOLLOW-UPS.md has it; `--runs=N` to change the count |
| `rakupp t/race/shared-hash-pairs.raku` | the shared-hash Pairs race (issue #193): one `start` worker takes `%*ENV`'s first Pairs while three `run` a process, then eight workers walk one shared hash with `.pairs`, a fresh hash for each of 20 rounds; 200 fresh processes, ~4 s. A death or any output but `bad: 0` fails it. Red at 5.2.1 (36 runs in 50: SIGSEGV, or a hash read as emptied), green since a hash's first Pair no longer moves its entries; `--runs=N` to change the count |
| `rakupp t/race/match-var-threads.raku` | each thread's `$/` in a compiled binary: a `start` worker and the main thread match 10,000 times each at once; the file builds the repro with `--exe` and with `--exe -O` and runs each binary 50 times in fresh processes, ~3 s. A death or any output but `ok 10000` fails it. Red at d03d7a19 (every run of either binary: SIGSEGV, both threads writing the program scope's `$/`), green since a worker starts in a routine frame of its own (workerOwnScope); `--runs=N` to change the count |
| `rakupp t/siblings/run.raku` | the sibling gate ([FIXING.md](../docs/dev/FIXING.md)): 2,049 small programs in 43 families — a behaviour that was fixed or probed once, and the same behaviour reached another way (another spelling, method of the family, declarator, type, argument shape) — each against what Rakudo answers for it, committed in `t/siblings/expected/`: stdout, exit status and the type of the exception. `t/siblings/known.txt` lists the 827 that diverge today; a divergence not on it fails, and so does a listed probe that now agrees (`--prune`). ~13 s. `--reference=/path/to/rakudo` rewrites the references |
| `rakupp t/siblings/run.raku --tier=exe` (and `--tier=exe-O`) | the same probes compiled, against the interpreter ([GENERALISE-PLAN.md](../docs/dev/plans/GENERALISE-PLAN.md), phase 5): each probe is built with `--exe` (`--exe -O`) and its binary compared with the interpreted run. A probe the compiler hands to the interpreter is counted as bundled and not run; one it compiles has to agree or be on `t/siblings/known-exe.txt` (`known-exe-O.txt`). About 16 minutes a tier; not part of `t/run.raku` |

It is deliberately one file rather than many `.t` files: rakupp's module
`is export` is still unreliable for many-sub helper modules, so the helpers live
inline in `run.raku`.

## What each part checks

- **examples/** — every deterministic example is compared **byte-for-byte**
  against `expected/<name>.out`. `life.raku` seeds from random, so it is only
  smoke-checked (runs, exits 0, draws something).
- **lisp** — the `fact.scm` and `closures.scm` examples against their goldens, a
  feature fixture (lists, higher-order fns, quote/quasiquote, `cond`/`let`, exact
  bignums), and a spot check that `(fact 100)` is exact to all 158 digits.
- **markdown** — `sample.md` against a golden page, plus an assertion that every
  block and inline construct is present in the output.
- **pastebin** — the server is launched on a fixed port; the suite makes real
  HTTP requests (GET the form, POST a paste, view it, fetch it raw).
- **chat** — the server is launched and a separate client process connects two
  users to check nick, join notice, broadcast, and `/who`.

## Updating a golden

When a program's output changes **on purpose**, regenerate its golden and commit
the new file alongside the code change:

```sh
build/rakupp examples/NAME.raku            > t/expected/NAME.out
build/rakupp showcase/lisp/lisp.raku FILE  > t/expected/lisp/NAME.out
build/rakupp showcase/markdown/md2html.raku showcase/markdown/sample.md > t/expected/markdown-sample.out
```

## Notes on the server tests

The servers are long-lived accept loops. rakupp's `Proc::Async` deadlocks when
the same process then does blocking socket I/O, so the suite backgrounds each
server through the shell, polls until it accepts, drives it over real sockets,
then `pkill`s it by script name. They run on fixed, uncommon ports (pastebin
8391, chat 6691) to avoid colliding with a server you might have running.
