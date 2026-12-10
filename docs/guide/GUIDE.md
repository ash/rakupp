# Raku++ — Guide

*The full guide. For a 30-second overview and quick start, see [README.md](../../README.md).*

A from-scratch implementation of the [Raku](https://raku.org) programming
language in **C++17, with no third-party dependencies**. Raku++ is a
tree-walking interpreter today, designed to grow a compiler backend later.

## What this is

Raku++ (`rakupp`) is an independent Raku language engine: a hand-written
lexer, parser, and evaluator that runs real Raku programs — classes, roles,
grammars, regexes, multi-dispatch, junctions, lazy sequences, an
arbitrary-precision number tower, and Unicode-correct strings. It is not a
fork of Rakudo and shares no code with it; it targets the *language*, not any
particular runtime.

## Why & the goal

Raku is a large, expressive language, and its only mature implementation is
Rakudo (on the MoarVM/JVM backends). Raku++ exists to answer a simple
question: **how far can a clean, dependency-free C++ implementation get on its
own?** — and, in doing so, to provide a small, readable, embeddable Raku engine
that starts fast and is easy to build anywhere a C++17 compiler runs.

The correctness target is [**Roast**](https://github.com/Raku/roast), the
official Raku test suite. The guiding motto:

> **Any compiler that can run Roast can be officially called a Raku compiler.**

So the goal is not to reimplement Rakudo's internals or its private helpers,
but to implement the Raku *specification* well enough that Roast passes. Every
feature is driven by a failing Roast test, and progress is measured in Roast
files fully passing and Roast assertions passing — not in lines of code.

The long-term goal, in order:

1. **Correctness** — pass as much of Roast as an interpreter reasonably can.
2. **Self-hosting tooling** — the test harness itself is written in Raku and
   run *by Raku++* (see below).
3. **A compiler backend** — once the language is correct, compile the
   statically-compilable subset.

## Status

Against the 1,425 files of Roast's `spectest.data` (Rakudo's own run list, at
Roast `cf28a323c`), as of v5.12.0:

| Files | Count | Share of suite |
|---|---:|---:|
| **Fully passing** | **1,425** | **100.00%** |
| Partially passing | 0 | 0% |
| No TAP output (parse error / unimplemented) | 0 | 0% |
| Timeouts | 0 | 0% |

- **Tests — 100.00% pass (219,395 / 219,395)** with the tests Roast marks skip
  or todo left out. Counting those as passes, as TAP does, it is 221,034 of
  221,034, and that figure includes the tests of any file that aborts before
  running (read from its source), so a parse error cannot hide them.
- **Files — 1,425 / 1,425 fully pass.** v5.0.0's one partial file,
  `S16-io/eof.t`, passes since Roast `1f749e338` marks its TTY test todo on
  every macOS rather than on macOS 14–26 by name.

Run the harness (below) for live numbers as features land. See
[ROADMAP.md](../status/ROADMAP.md) for what's done and what's next,
[ROAST.md](../status/ROAST.md) for a per-section breakdown, and
[COUNTING.md](../status/COUNTING.md) for exactly how every figure is defined and computed.

## Beyond Roast: running a real application

Passing spec tests is one bar; running a real, multi-module program is another.
The standing goal is to run [**covid.observer**](https://github.com/ash/covid.observer)
— a substantial Raku web-stats generator (a dozen `CovidObserver::*` modules, a
MySQL-backed data layer via `DBIish`, HTML/JS chart generation) — unmodified on
Raku++.

Current results:

- **The whole codebase compiles and loads** — every module, including `DBIish`.
- **`MAIN` multi-dispatch works** — the command-line usage and subcommand
  routing behave correctly.
- **The database layer works** — the `generate` subcommand runs through all the
  `DBIish` + MySQL queries (`get-countries`, `get-per-day-stats`,
  `get-vaccinations`, …) without error.
- **It reaches HTML/chart generation.** Getting there exercised `now`, `qw//`
  word lists, `flatmap`, and cross-module symbol resolution across a large
  codebase. (This list is a v1.x-era snapshot and the run has not been repeated
  since: the method it named as the stopping point, `.trans`, has worked in both
  its spellings for many releases, so where it stops today is unmeasured.)

This is a moving target tracked as features land — it is not passing end-to-end
yet, but it drives real-world hardening that Roast alone doesn't.

## Unicode

Raku defines strings as sequences of *graphemes*, and getting that right is one
of Raku++'s strongest areas — the Unicode synopsis (S15) is its highest
assertion coverage, and it passes 100% of the assertions that run (91,805 of
91,807; see [ROAST.md](../status/ROAST.md)). Everything here is driven by tables
generated from **Unicode 18.0**:

- **Normalization** — NFC / NFD / NFKC / NFKD (canonical and compatibility,
  including algorithmic Hangul composition), plus the `Uni` type.
- **Grapheme-correct `.chars`** — UAX #29 grapheme clustering, so emoji,
  regional-indicator flags (🇦🇺), ZWJ sequences, and combining marks each count
  as a single character.
- **Properties in regex and code** — general category and script:
  `/<:Nd>/`, `/<:L>/`, `/<:Latin>/`, negation `/<:!Nd>/`, and
  `"a".uniprop('Script')`.
- **Names and numeric values** — `"\c[LATIN SMALL LETTER A]"`, `.uniname`,
  `.unival` / `.univals`.

**Gaps:** binary properties, exact per-codepoint Script data (scripts are
currently approximated by Unicode block), and the full NFG grapheme-break test
battery.

## Documentation

- **[OVERVIEW.md](OVERVIEW.md)** — a one-page tour: what Raku++ is, goals, capabilities, comparison to Rakudo.
- **[FEATURES.md](FEATURES.md)** — inventory of supported language features, by theme.
- **[RECIPES.md](RECIPES.md)** — recipes: short, runnable snippets, each verified against `rakupp`.
- **[examples/](../../examples)** — complete example programs (see [examples/README.md](../../examples/README.md)).
- **[showcase/](../../showcase)** — mid-size showcase programs (see [showcase/README.md](../../showcase/README.md)).
- **[ASYNC.md](ASYNC.md)** — concurrency & async cookbook: promises, supplies, channels, threads, and the two execution modes (true CPU parallelism by default since v3; `RAKUPP_GIL=1` selects the cooperative GIL).
- **[PARALLEL-SPEEDUP.md](PARALLEL-SPEEDUP.md)** — measuring whether `start` actually made a program faster: the method, and two runnable benchmarks in [tools/bench/parallel/](../../tools/bench/parallel).
- **[ARCHITECTURE.md](../internals/ARCHITECTURE.md)** — how it's built, and what happens to a program in each run mode.
- **[ROADMAP.md](../status/ROADMAP.md)** — done / in-progress / next.
- **[ROAST.md](../status/ROAST.md)** — Roast suite overview and per-section statistics.
- **[COUNTING.md](../status/COUNTING.md)** — authoritative definition of the pass-rate figures.
- **[BENCHMARKS.md](../status/BENCHMARKS.md)** — a fair speed comparison with Rakudo on the shared subset.
- **[OPTIMIZATION.md](../internals/OPTIMIZATION.md)** — the `--exe -O` optimizer: passes, C++ level forwarding, numbers.
- **[dev/JOURNEY.md](../dev/JOURNEY.md)** — a memoir of how this was built: the Roast / real-project / docs loops, the clean-room stance on Rakudo, and reaching `--exe`.

## Building

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
```

This produces `build/rakupp`. (Re-run the `cmake -S . -B build` configure step
after adding new source files.)

## Running

```sh
build/rakupp path/to/program.raku     # run a file
build/rakupp -e 'say "hello"'         # run a one-liner
echo 'say 42' | build/rakupp          # run from stdin
build/rakupp -I lib program.raku      # add lib dirs to the module search path
```

### Command-line options

`rakupp --help` prints the full list; the summary:

| Option | Meaning |
|---|---|
| `FILE [ARGS…]` | Run a program from a file (extra args become `@*ARGS`) |
| `-e 'CODE' [ARGS…]` | Run a one-liner |
| *(no file, at a terminal)* | Start an interactive session (REPL) |
| *(no file, stdin redirected)* | Read the program from standard input; `rakupp -` is the explicit spelling, and it passes any further arguments to `@*ARGS` |
| `-I <path>`, `-I<path>` | Add a directory to the module search path (repeatable) |
| `--bundle SRC -o OUT` | Compile to a standalone binary: embed source + interpreter |
| `--aot SRC -o OUT` | Compile: parse ahead of time, embed the AST |
| `--exe SRC -o OUT` | Native-compile to C++ (fastest; falls back to bundling) |
| `--ast SRC` | Print the parsed AST as an indented tree |
| `--ast-roundtrip SRC` | Check that file's AST survives the cache format — see [below](#checking-the-ast-serializer) |
| `--cpp SRC [-O]` | Print the C++ that `--exe` transpiles to; with `-O`, the *optimized* codegen. `-o` writes it to a file; `--target=cpp` is the same flag |
| `--precomp-modules=on\|off` | Cache the parse of `use`d modules (**off** by default) |
| `--precomp-files=on\|off` | Cache the main program's own parse (**off** by default) |
| `--precomp-info` | What is cached, where, and what it holds — see [CACHING.md](CACHING.md) |
| `--precomp-clean` | Empty that cache (entries are derived data — always safe) |
| `--rat-roundtrip=on\|off` | `Num.Rat` with no epsilon gives the simplest fraction that converts back to the same Num, rather than Rakudo's absolute 1e-6 (**off** by default) — see [the FAQ](faq/differences.md#numrat-and-small-numbers-opt-in) |
| `--highlight [SRC]` | Syntax-highlight Raku — `--html` (default) or `--ansi`; a `pygmentize` drop-in |
| `--doc-links [SRC]` | Every construct linked to its docs.raku.org page — a list, `--html`, `--ansi` or `--json` ([CLI.md](CLI.md#linking-a-program-to-its-documentation---doc-links)) |
| `--help`, `-h` | Show help |
| `--version`, `-v` | The release, the build it came from, and the platform — one line |
| `-V`, `--info`, `--version-full` | The full report: also the Raku version, compiler, FFI backend and binary path |

The compile modes (`--bundle` / `--aot` / `--exe`) each accept `FILE` or `-e CODE`
plus `-o OUT` — see [Four ways to run a program](#four-ways-to-run-a-program) below.
They also take `-I`, and it matters at *compile* time: it is how the modules the
program `use`s are found and embedded, so the binary needs nothing at run time.

| Environment variable | Meaning |
|---|---|
| `RAKULIB=dir1,dir2` | Extra module search dirs (like `-I`); separate with `,` or `:` |
| `RAKUPP_GIL=1` | The cooperative GIL for `start`/worker threads; true CPU parallelism is the default — see [ASYNC.md](ASYNC.md#the-two-modes-true-parallelism-default-and-the-gil) |
| `RAKUPP_DUMPTOKENS=1` | Dump the lexer token stream before running |
| `RAKUPP_NO_PRECOMP=1` | Force both caches off for this run — see [CACHING.md](CACHING.md) |
| `RAKUPP_PRECOMP_MODULES=1`, `RAKUPP_PRECOMP_FILES=1` | Turn a half on for this run only, without saving it |
| `RAKUPP_PRECOMP_DIR=…` | Put the cache somewhere other than `~/.cache/rakupp/precomp` |
| `RAKUPP_RAT_ROUNDTRIP=1` (or `0`) | Turn `--rat-roundtrip` on (or off) for this run only, over the saved setting |
| `RAKUPP_CONFIG=…` | Use a different settings file than `~/.config/rakupp/rakupp.config` |
| `RAKUPP_TRACE=1` | Report every module as it loads: where it came from, and whether it parsed or came from the cache |
| `RAKUPP_NO_DECLCHECK=1` | Skip the check that refuses a program naming an undeclared variable before it starts — see [CLI.md](CLI.md) |
| `RAKUPP_GRAMMAR_FAST=0` | Parse grammars with the interpreter's matcher alone, not the compiled one; `check` runs both on every parse and reports where they differ |
| `RAKUPP_HINTS=1` | Performance hints on stderr, as `--hints` — see [HINTS.md](HINTS.md) |
| `RAKUPP_RAT=num` | Decimal literals and divisions give Nums, as `--rat=num`; `fat` keeps a Rat that outgrows 64 bits exact, as a FatRat; `check` reports where a program's Rats come from — see [CLI.md](CLI.md#rats-as-nums---rat) |
| `RAKUPP_VM_NAME=moar` | Make `$*VM.name` answer that instead of `cpp`, for modules that branch on it and die on the `else` — see [the FAQ](faq/unknown-vm.md) |

`-I <path>` (or `-I<path>`, repeatable) prepends directories to the module
search path, so `use Foo` finds `<path>/Foo.rakumod` — the same as Rakudo's
`-I`. `RAKULIB` does the same via the environment, separating paths with `,`
or `:` — both are accepted.

**Three directories are already on that path**, relative to the directory you
run from: `lib`, `.`, and `rakulib`. So a checkout with its modules in `lib/`
needs no `-I lib`, and a flat project whose modules sit beside the program needs
no `-I .`. **Rakudo has neither** — there `-I.` is the explicit opt-in — so a
program that relies on the implicit entries will not run under Rakudo unaltered.
Pass `-I` explicitly in anything you intend to be portable.

A name resolves to `Foo.rakumod`, `Foo.pm6` or `Foo.pm` (`.pm` goes away under
`use v6.e.PREVIEW`), exactly as Rakudo resolves it. **`Foo.raku` is not a
module** on either engine: `.raku` is the extension a program wears, and a
distribution that does keep a module in one names that path in its META6
`provides`, which is honoured. This matters more here than on Rakudo precisely
because `.` is implicit — otherwise every script in your working directory
would be a candidate module, and a scratch file could displace an installed
distribution of the same name.

Raku++ can cache the parsed form of what it runs, so a later run skips
re-parsing anything unchanged. It is **off by default**, with two switches:

```sh
rakupp --precomp-modules=on   # `use XML` 16.0 ms -> 5.7 ms
rakupp --precomp-files=on     # only pays for LARGE single files
```

If you enable one, enable `modules`: it is worth it as soon as a program `use`s
anything, whereas the main program's own parse only matters for big files — a
script-sized one parses in under a millisecond. [CACHING.md](CACHING.md) has the
measurements and exactly what invalidates an entry.

To inspect how a program parses, dump its AST as an indented text tree:

```sh
build/rakupp --ast program.raku
build/rakupp --ast -e 'say 2 + 2 * 3'
```

(`RAKUPP_DUMPTOKENS=1` similarly dumps the lexer's token stream.)

### Checking the AST serializer

The parsed AST is what the [precompiled-parse cache](CACHING.md) stores and what
`--aot`/`--exe` embed in a binary, so a field that fails to survive being written
and read back is a program that behaves subtly differently. `--ast-roundtrip`
parses a file, serializes it, rebuilds it, and proves nothing was lost:

```sh
rakupp --ast-roundtrip t/fixtures/native-parity.raku
```

```
ok t/fixtures/native-parity.raku  (2151 bytes)
```

It asserts two things, which fail differently and are both needed: re-serializing
the rebuilt tree must be **byte-identical** (catching a reader that skips a
field), and the two trees' `--ast` dumps must **match** (catching a writer that
never writes one). Run it over a corpus after changing `src/Ast.h`; exit status
is 0 for a clean round trip, 1 for a failure, and 3 when the file does not parse
at all (not a serializer problem).

To inspect the C++ that `--exe` would compile, print it with `--cpp` instead of
building a binary. `--cpp` accepts the same `-O` flag as `--exe`, so running it
both ways shows exactly what the optimizer rewrites — diff the two to watch it
work:

```sh
build/rakupp --cpp    program.raku    # generic codegen (every value boxed)
build/rakupp --cpp -O program.raku    # optimized codegen
build/rakupp --cpp program.raku -o program.cpp   # …to a file rather than stdout
```

For `sub fib($n) { $n < 2 ?? $n !! fib($n-1) + fib($n-2) }`, the default emits a
single `u_fib(ValueList)` whose body routes every operator through the runtime's
string-keyed dispatcher (`applyArith("+", …)`, `applyArith("-", …)`). With `-O`
the same sub gains a scalar `u_fib(Value)` specialization with an inlined
integer fast-path and direct `rtAdd`/`rtSub` calls, plus a thin `ValueList`
trampoline for generic call sites. See [OPTIMIZATION.md](../internals/OPTIMIZATION.md) for the
full catalogue of what `-O` does.

By default `start`/worker threads run interpreter code on all cores;
`RAKUPP_GIL=1` selects the cooperative GIL, where one thread runs Raku at a
time. See [ASYNC.md](ASYNC.md#the-two-modes-true-parallelism-default-and-the-gil)
for the trade-offs (chiefly: guard your own shared mutable data with a `Lock`),
and [PARALLEL-SPEEDUP.md](PARALLEL-SPEEDUP.md) for what a fan-out measures and
how to measure your own.

```sh
build/rakupp program.raku              # parallel mode (the default)
RAKUPP_GIL=1 build/rakupp program.raku # the cooperative GIL
```

## Four ways to run a program

Because Raku++ doesn't implement the grammar-mutating parts of Raku (custom
slangs, parse-time operator definitions, runtime grammar edits), the language it
*does* handle is static enough to compile ahead of time. So beyond interpreting,
it offers three ways to produce a standalone native executable:

```sh
build/rakupp program.raku                     # 1. interpret (default)
build/rakupp --bundle program.raku -o program # 2. bundle: embed source + interpreter
build/rakupp --aot    program.raku -o program # 3. AOT: parse ahead, embed the AST
build/rakupp --exe    program.raku -o program # 4. native compile: transpile to C++
./program arg1 arg2                            # (2)-(4) run on their own — no rakupp needed
```

Every mode also accepts `-e 'CODE'` in place of a file — e.g.
`build/rakupp --exe -e 'say [+] 1..100'` (compile modes default to `a.out`).

**2. Bundle (`--bundle`)** — embeds the program's **source** and links it against
the runtime static library (`librakupp_rt.a`). The binary re-lexes, parses and
tree-walks that source at every startup — it *is* the interpreter in a box. Works
for the **entire language**; the win is distribution (no `rakupp` needed), not
speed. (First launch of any fresh binary costs a one-time ~0.4 s of OS validation
on macOS; later runs start in ~10 ms.)

**3. AOT (`--aot`)** — genuinely ahead-of-time: it **parses the program at build
time** and emits C++ that rebuilds that exact AST at startup, then interprets the
embedded tree — so the binary does **no lexing or parsing** at run time, and
**parse errors are caught at build time**. Also works for the **whole language**
(grammars included), since the interpreter runs the embedded tree. It still
tree-walks, so it runs at the same speed as `--bundle`. It emits one C++ builder
per AST node, so **build time and the generated file grow with program size**
(a few hundred lines of Raku → tens of thousands of lines of C++); for anything
large, prefer `--bundle`. `--aot`'s only edge over `--bundle` is build-time parse
checking — pick `--bundle` for fast builds, `--exe` for fast execution.

**4. Native compile (`--exe`)** — transpiles the program's AST to C++ that
implements it directly (calling the runtime only for `Value` semantics), then
compiles that to native code. **No interpreter inside** — real ahead-of-time
compilation, so hot code (loops, recursion, arithmetic) runs faster: `fib(29)`
takes 5.8 ms compiled, 13.9 ms interpreted and 303 ms on Rakudo
([BENCHMARKS.md](../status/BENCHMARKS.md)).

`--exe` handles the **whole supported language**: it native-compiles nearly
everything and, for the few remaining constructs, transparently falls back to
bundling that program with the interpreter (mode 2) so it always produces a
correct binary. Compiled natively:

- scalars, `@`-arrays and `%`-hashes, indexing and autovivification;
- arithmetic / string / comparison / logical / chained-comparison operators,
  ranges, reductions (`[+]`), postfix `++`/`--`, ternary, string interpolation;
- `if`/`unless`/`while`/`until`/`loop`/`repeat`, `for` over ranges and lists
  (incl. multiple loop vars `-> $x, $y`), `given`/`when`/`default`,
  `with`/`without`, `if EXPR -> $x`, list-destructuring `my ($a, $b) = …`,
  `:=` binding, `enum`s;
- subroutines and calls with **full signatures** — positional, named `:$x`,
  optional/default, slurpy `*@`/`*%` — **`multi` dispatch** (by type & arity),
  `&sub` references, closures / pointy blocks, `WhateverCode` (`* + 1`,
  `*.method`, `~*`, `@a[*-1]`), user operators (`sub postfix:<!>` → `5!`);
- **classes** — attributes (`$.`/`$!`, incl. `@`/`%` attributes), defaults,
  methods, `self`, accessors, single inheritance;
- method calls (so the whole method library — `.map`, `.grep`, `.sort`,
  `.subst`, `.comb`, string/Unicode methods, …), `say`/`print`/`put`,
  regex match & substitution, `@*ARGS`, type objects (any bareword), junctions,
  and deterministic dynamic vars (`$*CWD`, `$*DISTRO`, `$*OUT`, `$*RAKU`, …);
- **concurrency** — `Promise`/`start`/`await`, `Supply`, `Supplier`,
  `react`/`whenever`/`supply` (the synchronous model);
- `do`, `try`, `gather`/`take`, `EVAL`, phasers
  (`BEGIN`/`INIT`/`ENTER`/`LEAVE`/`END`), and `CATCH` blocks (`when`/`default`);
- the **routines of the modules the program `use`s**: each module travels in the
  binary as its parsed AST, and the bodies of its subs and methods are compiled
  to native code that the interpreter enters after binding each call (see
  [NATIVE.md](NATIVE.md#modules)).

The main remaining fallback is **grammars** — where an interpreter-in-a-box is
the right tool (they *are* the grammar engine). A few other constructs still
bundle: `where`-constrained parameters, `multi` *methods*, index adverbs
(`:exists`/`:delete`), state-dependent dynamic vars (`$*EXECUTABLE`, `$*PROGRAM`),
and `CATCH` inside a sub body. Fallback is always safe — it produces a correct
binary that bundles the interpreter. See [ROADMAP.md](../status/ROADMAP.md).

## Measuring against Roast

The test harness is **written in Raku and run by Raku++ itself** — a
self-hosting milestone: the compiler is complete enough to run its own
spec-suite runner.

Point it at a [Roast](https://github.com/Raku/roast) checkout with the `ROAST`
environment variable (it defaults to `$HOME/roast` if unset):

```sh
export ROAST=/path/to/roast
build/rakupp tools/run-roast.raku             # run the suite, print a summary
build/rakupp tools/run-roast.raku S03-operators   # only paths matching a substring
build/rakupp tools/run-roast.raku S04             # filter by path substring
build/rakupp tools/run-roast.raku --all       # every .t in the checkout, not just Rakudo's list
build/rakupp tools/run-roast.raku --help      # every option with its default, and the environment
```

The harness runs every file Roast's own `spectest.data` lists — Rakudo's run
list, kept in the Roast checkout — parses its TAP output, and classifies it as
fully-pass / partial / no-TAP / timeout, reporting aggregate assertion counts.
It streams a per-file line as each test finishes. `--all` runs every `.t` file
in the checkout instead, and `--skip-marker=stress` leaves out the files the
list marks `stress`, as Rakudo's own `make spectest` does.

`--suite=rakudo` and `--suite=mutsu` run another project's own test directory
on the same machinery instead of Roast: Rakudo's `t/` (`$RAKUDO_ROOT`, default
`~/rakudo`) or mutsu's `t/` (`$MUTSU_ROOT`, default `~/mutsu`). Files that test
the project's internals rather than the language (Rakudo's `nqp::` and back-end
directories, NativeCall fixtures) are left out and counted. These are not
specifications, so the bar is the set Rakudo passes: run the suite under
`rakudo tools/run-roast.raku --suite=… --list=FILE` first and compare against
that list.

## Architecture

```
src/
  Token.h / Lexer.*      Hand-written lexer (Raku needs a custom one).
  Ast.h                  AST node definitions (one NK enum, dispatched in the interpreter).
  Parser.*               Recursive-descent statements + a Pratt expression core.
  Value.*                Runtime value type and coercions (incl. BigInt/Rat number tower).
  Interpreter*           Tree-walking evaluator, scopes, calls, control flow (the hot paths in InterpreterCore.cpp).
  Builtins*.cpp          Named builtins (BuiltinsRegister*), the Test module (TAP), supplies, nqp:: ops, and method dispatch.
  Regex.*                Regex/grammar engine (recursive-descent + backtracking matcher).
  Unicode.* / unicode_*_gen.cpp Graphemes (UAX #29), normalization, UCA collation, names/properties (UCD/UCA 18.0 — see UNICODE.md).
  Runtime.*              Shared entry point (parse + interpret); the static library.
  Codegen.*              Native backend: transpiles the AST to C++ (`--exe`).
  codegen/Js.* / js-rt/  JavaScript backend: AST to JS, plus its runtime (`--target=js`).
  MethodCall*.cpp        The rest of the method-dispatch chain, split across five files.
  main.cpp               CLI entry point: the run modes, the compile modes and the tooling subcommands.
```

The runtime (everything except `main.cpp`) builds into a static library,
`librakupp_rt.a`, which the `rakupp` CLI and every `--bundle`/`--aot`/`--exe`
binary link against.

For a detailed walk-through — including exactly what happens to a source program
in each run mode, with a real transpilation example — see
**[ARCHITECTURE.md](../internals/ARCHITECTURE.md)**.

**Why interpreter-first:** Raku has features that resist static compilation
(`EVAL`, runtime grammars, `BEGIN`-time code), so the reference implementation
(Rakudo) is interpreter/VM based. We follow the same path: get the language
correct under Roast first, then add compiler back ends for the statically
compilable subset — [bundling, ahead-of-time AST embedding, and native
transpilation](#four-ways-to-run-a-program) have all landed; widening the
native-codegen subset toward the whole language is the
next direction.

## License

[Artistic License 2.0](../../LICENSE) — the same license Raku itself uses.
