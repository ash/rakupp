# Raku++ — Highlights

**Write it. Run it. Compile it.**

*The key features on one page, in bullets. More detail: [OVERVIEW.md](OVERVIEW.md)
(prose tour) → [GUIDE.md](GUIDE.md) (full picture) → [FEATURES.md](FEATURES.md)
(exhaustive inventory).*

## What it is

- A **from-scratch implementation of [Raku](https://raku.org)** — not a Rakudo
  fork, shares no code with it.
- **C++17, zero third-party dependencies** — hand-written lexer, parser,
  evaluator, bignum, Unicode tables, regex engine. Builds anywhere CMake and a
  C++17 compiler run.
- Both an **interpreter and a compiler**: the same binary tree-walks a script
  or compiles it to a standalone native executable.
- Measured against **[Roast](https://github.com/Raku/roast)**, the official
  Raku specification suite: **100.00% of its tests pass** with skip and todo
  left out (219,395 of 219,395), and **all 1,425 files** of
  `spectest.data` pass completely.
  Definitions and caveats: [ROAST.md](../status/ROAST.md), [COUNTING.md](../status/COUNTING.md).

## Language

- **Exact numbers** — arbitrary-precision `Int`, exact `Rat` (`0.1 + 0.2 - 0.3`
  is exactly `0`), `Num`, `Complex`, allomorphs.
- **Objects** — `class` / `role` / `grammar`, multi-method dispatch, `BUILD` /
  `TWEAK`, enums, `does` / `but` mixins, `augment` (even on built-in types),
  `.^name` / `.^methods` / `.^mro` introspection, routine `.wrap`.
- **Regexes & grammars** — a backtracking engine with Unicode property
  classes, named captures, `token` / `rule` / `regex`, `.parse` with action
  classes and `make` / `.made`.
- **Signatures** — `multi` / `proto`, type / literal / `where` constraints,
  named & slurpy params, sub-signature destructuring, coercion types
  (`Str(Cool)`), `callsame` / `nextsame`.
- **Functional** — closures, currying with `*` (WhateverCode), junctions
  (`any` / `all` / `one`), lazy sequences (`1, 2, * + * ... Inf`),
  `gather` / `take`, feeds and function composition.
- **Metaprogramming** — user-defined operators in all six categories
  (`sub infix:<...>` through `postcircumfix`), working precedence traits,
  meta-operators over user ops ([METAPROGRAMMING.md](../internals/METAPROGRAMMING.md)).
- **Concurrency** — real OS threads: `start` / `await`, `Supply` / `react` /
  `whenever`, `Channel`, `Lock`, atomics; true CPU parallelism by default since
  v3, with `RAKUPP_GIL=1` as the escape hatch ([ASYNC.md](ASYNC.md)). `hyper for`,
  `.hyper` and the hyper operators spread their work over the cores
  ([faq/hyper.md](faq/hyper.md)).
- **Unicode** — grapheme-correct strings (UAX #29 incl. emoji ZWJ), NFC/NFD/
  NFKC/NFKD, UCA collation (`unicmp`), names, properties — generated
  UCD/UCA 18.0 tables ([UNICODE.md](UNICODE.md)).
- **Phasers & control** — `BEGIN` / `END` / `ENTER` / `LEAVE` / `FIRST` /
  `NEXT` / `LAST` / `CATCH` / `CONTROL`, labeled loops, `temp` / `let`.
- **Language revisions** — 6.d by default and 6.e under `use v6.e.PREVIEW`,
  gated rather than merely available: a program without the pragma gets 6.d
  behaviour, and the revision belongs to the *code*, so a 6.e module keeps its
  semantics inside a 6.d program without changing that program's own.
- **System & FFI** — files and `IO::Path`, `run` / `shell` subprocesses,
  NativeCall C FFI (`is native`) marshalled by `libffi`, loaded at runtime so
  the binary stays dependency-free — `CArray`, `CStruct`, `CUnion`, variadics,
  `is rw` out-params and typed synchronous callbacks included.

## Four ways to run a program

- `rakupp prog.raku` — **interpret** (the default; covers the whole language).
- `rakupp --bundle prog.raku -o prog` — standalone binary, re-parses at startup.
- `rakupp --aot prog.raku -o prog` — standalone binary embedding the parsed AST.
- `rakupp --exe prog.raku -o prog` — **transpile to C++ and compile native**;
  anything unsupported falls back to `--bundle` automatically
  ([ARCHITECTURE.md](../internals/ARCHITECTURE.md), [NATIVE.md](NATIVE.md)).

…and a fifth: **in the browser**. As **[Raku.js](../../rakujs)** the interpreter
compiles to **WebAssembly** — same semantics as native, running client-side with
no server, with an embeddable in-page playground.

## Speed

- **~3 ms cold start** — a tiny native binary with no VM to spin up, fast enough
  to shell out to in a loop.
- **Big factorials in C++** — `[*]` over an `Int` range is a balanced product
  tree in the engine, not a left-to-right fold, and big integers multiply by
  number-theoretic transform: `[*] 1..100000` takes 28 ms, against 1.9 s on
  Rakudo.
- Competitive interpreter performance and native-compiled hot code; raw
  numbers and methodology in [BENCHMARKS.md](../status/BENCHMARKS.md) and
  [OPTIMIZATION.md](../internals/OPTIMIZATION.md).

## Platforms

- **macOS** (one universal binary: Apple Silicon + Intel), **Linux** x86_64
  and ARM64 (static libstdc++, glibc 2.18+), **Windows** x64 (static CRT — no
  redistributable needed), **OpenBSD** x86-64. What a compiled program
  needs, per platform: [COMPILERS.md](COMPILERS.md#what-runs-where).
- **Linux on RISC-V** (riscv64): a release archive too (static libstdc++,
  glibc 2.35+), cross-compiled in CI and tested on Ubuntu 22.04 under
  emulation. It also builds from source on the board — reported built on a
  Milk-V Pioneer (64 cores).
- Prebuilt archives on [GitHub Releases](https://github.com/ash/rakupp/releases);
  macOS also via `brew install ash/rakupp/rakupp`.
- CI runs Roast on every push, and builds and tests all three every night.
- **The browser**, too — compiled to WebAssembly as **[Raku.js](../../rakujs)**
  (no server; embeddable playground).
- **Microcontroller boards**, as targets: a program becomes an **Arduino**
  sketch (`--target=arduino`; Uno, Uno R4 WiFi, Due) or C++ for a **BBC
  micro:bit** V2's runtime, CODAL (`--target=microbit`), which the board's own
  toolchain builds into firmware. Either runs first on a simulated board, in
  the interpreter or compiled for this computer
  ([ARDUINO.md](ARDUINO.md), [MICROBIT.md](MICROBIT.md)).

## Tooling

- A **self-hosted Roast harness** — written in Raku, run by Raku++ itself
  (the whole list in about 40 seconds, [DOGFOODING.md](../status/DOGFOODING.md)).
- A parse-aware **syntax highlighter** (`--highlight`, HTML + ANSI).
- `--doc` (POD rendering), `-c` (parse-only check), `--cpp` (show generated C++).

## Examples & real programs

- **[examples/](../../examples)** — 24 complete programs (Mandelbrot, Game of
  Life, a JSON grammar, a calculator, an echo server, a quine, …); every one
  also compiles natively with `--exe`, with byte-identical output
  ([NATIVE.md](NATIVE.md)).
- **[showcase/](../../showcase)** — nineteen mid-size programs, each leaning on a
  different part of the language: interpreters for **Scheme**, **Forth**,
  **JavaScript/TypeScript**, **Perl 5** and **Python 3**, all on Raku grammars;
  a **Markdown→HTML** converter and a **JSON** parser/formatter; four servers on
  raw sockets — a **pastebin**, a concurrent **chat** server, a **key-value**
  store with its own protocol, and a static-file HTTP server (`rakus`); and
  **modinfo**, a distribution inspector built on **17 zef distributions** from
  the ecosystem's most-depended-on list, byte-identical under Rakudo and Raku++;
  a **grammar of Raku** that parse-checks Raku source with rakupp itself;
  **jsonreq**, a curl-plus-jq for JSON APIs built on our own modules; a
  **SQLite** client on NativeCall and a raw-mode terminal; **GUI** desktop apps
  on Cocoa or GTK with `react`/`whenever` as the event loop; and three
  `--target=js` programs — **eclipse**, **fourier** and **orbits**.
  The Markdown and JSON showcases also run **in the browser** (with a
  regex/grammar explorer) via WebAssembly ([showcase/web/](../../showcase/web)).
- Real applications run **unmodified**: the
  [raku-course](https://github.com/ash/raku-course) static-site generator
  regenerates the entire ~1500-page Raku course byte-for-byte identically to
  Rakudo (including the real zef-installed `YAMLish` module), and the
  [covid.observer](https://github.com/ash/covid.observer) site builder runs
  end-to-end — dogfooding beyond what Roast exercises
  ([DOGFOODING.md](../status/DOGFOODING.md)).

## Not there yet

- Macros and slangs; C structs passed or returned by value;
  callbacks a C library fires from its own thread;
  some `IO` / POD corners. The plan:
  [ROADMAP.md](../status/ROADMAP.md).

  `RakuAST` left this list: the classes, `.AST` / `.DEPARSE` / `.EVAL` /
  `visit-children` / `.rakudoc`, and `rakupp --rakuast` are all in. So did one
  family of slangs — `use L10N::DE;` writes the whole program in German
  ([FAQ](faq/l10n.md)) — because that kind renames keywords instead of changing
  the grammar.
