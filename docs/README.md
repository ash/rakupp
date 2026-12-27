# docs/

All Raku++ documentation. The [top-level README](../README.md) is the entry
point; everything else lives here, in six places:

| Directory | What is in it |
|---|---|
| **[guide/](guide/)** | the manual — how to *use* Raku++ |
| **[cookbook/](cookbook/)** | whole tasks worked end to end, with the programs beside the page |
| **[internals/](internals/)** | how it works inside |
| **[book/](book/)** | *Raku++ Internals* — the same ground at book length, as a PDF |
| **[status/](status/)** | how good it is: conformance, speed, roadmap |
| **[dev/](dev/)** | working notes: plans, findings, experiments |

---

## guide/ — the manual

### Start here

- **[guide/HIGHLIGHTS.md](guide/HIGHLIGHTS.md)** — the key features, in bullets, on one page.
- **[guide/OVERVIEW.md](guide/OVERVIEW.md)** — a one-page tour: what Raku++ is, its goals, capabilities, and how it compares to Rakudo.
- **[guide/GUIDE.md](guide/GUIDE.md)** — the full overview: goals, status, the compile modes, running against Roast, architecture.
- **[guide/faq/](guide/faq/)** — short answers to questions people actually ask, every snippet verified against both engines, with the Raku++/Rakudo differences called out. Includes [guide/faq/6e.md](guide/faq/6e.md), the consolidated 6.e-versus-6.d changelog that upstream has not written.

### Looking things up

- **[guide/FEATURES.md](guide/FEATURES.md)** — inventory of supported language features, by theme.
- **[guide/REFERENCE.md](guide/REFERENCE.md)** — the exhaustive, example-driven lookup sheet: every operator, subroutine and method with a verified example.
- **[guide/RECIPES.md](guide/RECIPES.md)** — recipes: short, runnable one-liner snippets, each verified against `rakupp`.

### Topics

- **[guide/UNICODE.md](guide/UNICODE.md)** — Unicode support: graphemes, normalization, UCA collation, character introspection.
- **[guide/ASYNC.md](guide/ASYNC.md)** — concurrency & async: promises, supplies, channels, threads, and the two execution modes.
- **[guide/PARALLEL-SPEEDUP.md](guide/PARALLEL-SPEEDUP.md)** — how to measure whether `start` actually made a program faster, with two runnable benchmarks and the numbers they produce.
- **[guide/NETWORKING.md](guide/NETWORKING.md)** — TCP over `IO::Socket::Async`, graceful shutdown with `signal()`, and TLS through the system OpenSSL.
- **[guide/FFI.md](guide/FFI.md)** — NativeCall: calling C from Raku++. Whether you need to install libffi (no — it is found at run time, and there is a fallback when it is missing), whether it works compiled as well as interpreted (yes, one marshaller serves both), the type map, structs and unions, callbacks, and variadic C functions, whose spelling matches Rakudo's.
- **[guide/HTTPS.md](guide/HTTPS.md)** — the story of one real HTTPS request, from "OpenSSL won't even load" to a live `HTTP/1.1 200 OK` over TLS.
- **[guide/MODULES.md](guide/MODULES.md)** — working with modules: the ones you write, and the ones zef installs from the ecosystem.
- **[guide/EXTENSIONS.md](guide/EXTENSIONS.md)** — native extension modules, the XS analogue: a distribution ships C, the build step compiles it against Raku++'s C ABI at install time, and the routines become ordinary Raku subs — so the module versions independently of the compiler. Why an extension never sees `Value`, the handle lifetime rules, how to write one that still runs on Rakudo (and why `&::('rakupp-ext-load')` rather than a plain call), packaging with `Build.rakumod`, the `Rakupp::` naming convention, and the current limits.
- **[guide/DATA-NATIVE.md](guide/DATA-NATIVE.md)** — `Data::Native`: one portable `use` for the codecs the engine already carries. The five tags (`json csv digest zlib random`) and their thirty-two names, each signature copied from the ecosystem module it stands in for; what `*-backend()` reports and why you check it first; where the tag is deliberately a superset (`:gzip`/`:raw`, `crc32`, HMAC's block size, an `Int` of any width from the CSPRNG); the measured cost against libz, the C extensions and pure Raku; why a program that uses it compiles to a standalone binary and one that uses a `<X>::Native` module directly does not; and the five cases in which the compiler stands aside and an installed distribution answers instead.
- **[guide/EMBEDDING.md](guide/EMBEDDING.md)** — the other direction: running Raku *from* your own program. One C API for lifecycle, evaluation and calling Raku routines, sharing the extension ABI's value vocabulary rather than inventing a second one; what a library must not do to its host uninvited (the big stack, `SIGPIPE`, stdout), when to reach for `rk_run` instead of `rk_eval`, capturing output, the rooted-handle lifetime, the one-interpreter-per-process limit, and building it into an iOS or Android app.
- **[guide/SANDBOX.md](guide/SANDBOX.md)** — `rakupp --sandbox`: running code you did not write. What a sandboxed program can still do (compute, print, read standard input, threads, modules from the host's search path), the table of what it is refused (files, processes, sockets, native code; `%*ENV` starts empty), the `X::SecurityPolicy::Sandbox` exception and its two attributes, `--mcp --sandbox`, `RkConfig.sandbox` for embedders, and the two layers: the interpreter's checks, and under them the kernel's (Seatbelt on macOS, Landlock and seccomp on Linux), without which plain `--sandbox` refuses to run and `--sandbox=language` runs on the checks alone. No resource limits yet.
- **[guide/integrations/](guide/integrations/README.md)** — the modes in which `rakupp` serves another tool rather than running a program: the language server, the MCP server and the Jupyter kernel, plus a pointer to the Wolfram Language binding. One table: which command, which protocol, which guide.
- **[guide/integrations/LSP.md](guide/integrations/LSP.md)** — `rakupp --lsp`: errors and lint warnings underlined in VS Code as you type. Building and installing the extension, the one setting it needs, what each squiggle means, a troubleshooting table, checking the server from the shell with no editor, and other LSP clients.
- **[guide/integrations/MCP.md](guide/integrations/MCP.md)** — `rakupp --mcp`: the interpreter served to AI agent clients over the Model Context Protocol, as two tools — `raku` (one persistent session per conversation) and `raku-parse` (a grammar compiled from source, parsing into a JSON tree, with line/column/rule diagnosis when it fails).
- **[guide/integrations/JUPYTER.md](guide/integrations/JUPYTER.md)** — `rakupp --jupyter`: the interpreter as a Jupyter kernel, so a notebook cell runs Raku. One session for the whole notebook, output streamed as it is produced, `jupyter-display` for HTML/SVG/Markdown output — and no ZeroMQ to install, because the binary speaks the wire protocol itself. What it deliberately does not do (stdin, interrupt) is listed too.
- **[guide/LINT.md](guide/LINT.md)** — `rakupp --lint`: the static-analysis rules that run over the AST without executing the program. Its harder sibling, the undeclared-variable check that *refuses* a program rather than warning about it, is in [guide/CLI.md](guide/CLI.md#undeclared-variables-are-refused-before-the-program-runs).
- **[guide/HINTS.md](guide/HINTS.md)** — `rakupp --hints` (or `RAKUPP_HINTS=1`): performance hints on stderr, off by default and changing nothing a program computes. The one hint so far, an exact `Rat` power whose result becomes a `Num` anyway (`(1 + 1/$n) ** $n`): exactly when it fires, a table of cases that do and do not, what `1e0` changes (the speed and the answers), and the static counterpart in `--lint`.
- **[guide/FMT.md](guide/FMT.md)** — `rakupp --fmt`: the source formatter. Zero configuration, whitespace only, and three gates on every run — the input must parse, the result must be the same program, and formatting it again must change nothing. The six rules, the long list of what it deliberately will not touch (Raku's whitespace is semantically significant), and the one known gap.

### Running and shipping programs

- **[guide/INSTALL.md](guide/INSTALL.md)** — every way to install: Homebrew, the prebuilt release archives, building from source (including Windows/MSVC), the Guix channel, the Nix flake, and `RAKUPP_HOME` for a relocated binary.
- **[guide/CLI.md](guide/CLI.md)** — the command line: position-independent flags, the perl one-liner family (`-n`/`-p`/`-a`/`-F`, `-i` in-place editing, `-0777`), `-M`, the `--profile` wall-time profiler, `--slim` (a `say "Hello"` binary goes 10.1 → 6.8 MB: dead-strip by default, a scan that proves features unused and cuts them, `list`/`why:`/`verify` introspection, and a typed `X::Feature::NotBuilt` where a cut is wrong), the undeclared-variable check that refuses a program before it starts, and a perl↔rakupp cookbook with the deliberate divergences listed.
- **[guide/TRACER.md](guide/TRACER.md)** — what an error tells you: the call chain innermost-first with the file, routine and line of every frame, the source line of the one it came from, the exception type, folded recursion, and the two-position errors (`fail` reports where the Failure was made *and* where it went off; `await` reports the worker's frames *and* the line that collected them). The `--ll-exception` / `RAKUPP_BACKTRACE` knobs, and the `$!.backtrace` API for reading the same chain from inside a program.
- **[guide/NATIVE.md](guide/NATIVE.md)** — the `--exe` native compiler: interpreter vs. compiled on the example programs (byte-identical output).
- **[guide/JIT.md](guide/JIT.md)** — `--cnp`, the tier-up compiler: how a running program stitches its own hot loops from machine-code snippets carried in the binary and enters them mid-loop; what tiers up and what refuses; which builds carry the snippets; and the measurements, including the ones that say what it is not worth.
- **[guide/JS.md](guide/JS.md)** — the `--target=js` JavaScript backend: the flags, the Raku-to-JavaScript value table, the core's exact boundary, `use js` interop, `react`/`supply`/`Channel` on one thread, `--module` for npm, and the browser.
- **[guide/ARDUINO.md](guide/ARDUINO.md)** — `--target=arduino`, a Raku program as firmware: the mainline as `setup()` and the top-level `loop` as `loop()`, `use Arduino`, the simulated board that runs a program with no board attached (real or virtual time, fixed inputs) and the `--sim` build that checks the sketch against it, constants and `BEGIN` computed while building, the Uno R4 WiFi's LED matrix (`use Arduino::LEDMatrix`) and network (`use Arduino::WiFi`), the subset, and what the board refuses.
- **[guide/MICROBIT.md](guide/MICROBIT.md)** — `--target=microbit`, a Raku program on a BBC micro:bit V2: C++ for its own runtime, CODAL, built into the `.hex` you copy onto the board; `use MicroBit` by MicroPython's names spelt as Raku (`display.scroll`, `button-a.is-pressed`, `accelerometer.x`, `Image.HEART`), every name with its CODAL call and its MicroPython one, pictures made while building, text put together as the board runs, the simulated micro:bit (real or virtual time, buttons, tilt, gestures and sensors from the environment) and the `--sim` build that checks the C++ against it.
- **[guide/JS-TUTORIAL.md](guide/JS-TUTORIAL.md)** — the walkthrough: three programs converted and run under `bun` and `node` (a command-line factorial, the Mandelbrot kernel, and a 1,644-line Perl 5 interpreter), then the four questions — whether it converts anything, modules, standard input, and command-line arguments — answered with the measurements.
- **[guide/COMPILERS.md](guide/COMPILERS.md)** — which compiler and architecture to use: arm64 vs. x86_64 on macOS, GCC vs. Clang, MSVC vs. MinGW on Windows — both for building Raku++ and for the compiler `--exe` invokes.
- **[guide/CACHING.md](guide/CACHING.md)** — the precompiled parse: opt-in caching of parsed ASTs, with two switches (`--precomp-modules`, `--precomp-files`) because they are worth measurably different amounts. What is stored (the AST, not bytecode), where it lives, exactly what invalidates an entry, and how it compares with Rakudo's `.precomp` and Python's `__pycache__`.
- **[guide/MEMORY.md](guide/MEMORY.md)** — memory demands and limits: reserved vs. resident, stack sizes and measured recursion depths per mode (interpreter / `--exe` / wasm), and the data-side guardrails.
- **[guide/INF.md](guide/INF.md)** — what an endless list can still answer: why `[+] 1..Inf` is `Inf`, `[*] ^Inf` is `0` and `[~] 1..Inf` is an error, the one rule behind all three, and the two places a prefix is still walked.

---

## cookbook/ — whole tasks, worked end to end

One page per task, each built around programs that run — the files sit beside
the page, so a recipe can be cloned rather than copied out of prose. Longer
than [guide/RECIPES.md](guide/RECIPES.md), which is one-liners, and than
[guide/faq/](guide/faq/), which is a paragraph and a caveat.

- **[cookbook/dbiish.md](cookbook/dbiish.md)** — reading and writing a table with DBIish, the same program against SQLite, MySQL and PostgreSQL: the two things that differ between the engines, the placeholder that does not, and the five traps (`:database<$file>` silently not interpolating, `$sth.rows` answering 0 for a SELECT on SQLite, values interpolated into SQL, an architecture mismatch between interpreter and client library, and a driver whose missing library is named only on the second line).
- **[cookbook/cli.md](cookbook/cli.md)** — a command-line tool from a `sub MAIN` to a single binary: options and their types, the usage message Raku assembles from the signature, standard input, subcommands as `multi MAIN` candidates, `--exe`, and four traps (a named option after a positional is not seen, `--top 3` is not `--top=3`, a wrong type is a usage message, a `#|` that does not touch the routine documents nothing).
- **[cookbook/grammar.md](cookbook/grammar.md)** — a nested configuration file parsed into data by a grammar plus an actions class, and three levels of "which line is wrong": `.subparse`, a high-water mark recorded in `ws`, and `|| <.panic(…)>` placed where the grammar is committed.
- **[cookbook/http.md](cookbook/http.md)** — talking to a JSON API, with the Cro server it talks to shipped beside it: GET, POST, the four ways a call fails and one retry loop that tells them apart, and what HTTPS needs here.
- **[cookbook/parallel.md](cookbook/parallel.md)** — `start`/`await`, `react`/`whenever`, a `Channel` worker pool and eight threads sharing one `Array`, each with the milliseconds it produced on one box — including where `race`/`hyper` currently stand.

Mirrored at [raku.online/cookbook/](https://raku.online/cookbook/).

---

## book/ — the compiler book

- **[book/Raku++-Internals.pdf](book/Raku++-Internals.pdf)** — *Raku++
  Internals*, 44 chapters in ten parts: the front end, the value model, the
  interpreter, the regex and grammar engine, Unicode, the run modes and the
  native code generator, the boundaries (modules, the installer and the
  zef-shared store, `use nqp`, NativeCall, the extension ABI, concurrency), the
  tooling built on the AST, and the speed campaign — ending with the two tier-up
  back ends that compile a hot loop while the program runs. It covers
  several areas that have no page in `internals/` — `Value` in depth, the regex
  engine itself, NativeCall's internals, the extension ABI, and the concurrency
  runtime — and carries the reasons and measurements behind the designs, plus an
  "honest limitations" section per chapter. Built with
  `rakupp docs/book/build.raku`; see **[book/README.md](book/README.md)**.

---

## internals/ — how it works

- **[internals/ARCHITECTURE.md](internals/ARCHITECTURE.md)** — how it's built, and what happens to a program in each run mode.
- **[book/ch/03-classification.md](book/ch/03-classification.md)** — where Raku++ sits in the compiler taxonomy: recursive descent with a Pratt core over an operator table that changes mid-parse (so neither LL nor LR applies), a backtracking regex engine that borrows a Thompson NFA for one question only, and a back end with no IR at all outside the opt-in copy-and-patch tier-up — plus what each classification costs.
- **[book/ch/04-lexer.md](book/ch/04-lexer.md) and the three chapters after it** — the front end: from source text to AST — the lexer, the Pratt parser, and how user-defined operators (and other in-program grammar tweaks) are handled in a single pass. (`internals/PARSING.md` is a stub pointing there.)
- **[internals/RUNTIME.md](internals/RUNTIME.md)** — the runtime model: how statically-typed C++ runs dynamic Raku — what a `Value` is, how variables and containers relate, calls and dispatch, and lazy/infinite sequences.
- **[internals/VALUES.md](internals/VALUES.md)** — the short version of how data is stored: the 32-byte `Value`, big integers, Rats and strings, on one page.
- **[internals/METAPROGRAMMING.md](internals/METAPROGRAMMING.md)** — language-mutation coverage: custom operators, precedence traits, phasers, MOP, macros/slangs.
- **[book/ch/34-nqp.md](book/ch/34-nqp.md)** — the `use nqp` compatibility subset that lets ecosystem modules (JSON::Fast, …) run: what it covers, how it compiles, and why it's zero-cost when unused.
- **[internals/JSON.md](internals/JSON.md)** — JSON in the engine: one parser and one writer behind eight names, from `use JSON::Native` to the `Rakudo::Internals::JSON` zef calls — who each is for, what each does where the parser stops, and which one to use.
- **[book/ch/32-modules.md](book/ch/32-modules.md) and [33-installer.md](book/ch/33-installer.md)** — how modules work *inside* the compiler: what `use Foo;` does at parse time (a text scan, for operators only) versus at run time, the `Env` a module lives in during its load and what survives after, why a module's AST is executed once and then kept alive only as storage, why calling into a module is not a distinct operation, and the divergence table — starting with the fact that a module's whole environment is published to the global scope. (The *user-facing* guide is [guide/MODULES.md](guide/MODULES.md).)
- **[internals/OPTIMIZATION.md](internals/OPTIMIZATION.md)** — the `--exe -O` optimizer: the codegen passes and how fast they get.
- **[internals/CNP.md](internals/CNP.md)** — `--cnp` from the inside: the copy-and-patch tier-up backend as a reference — all 53 machine-code stencils with their holes and sizes, the register file and its tags, the helper and operator tables, what the lowering accepts and every reason it refuses; then five worked examples, from a `while` loop's sixteen IR ops through one stencil's disassembly before and after patching, the cold lane promoting an `Int` to a bignum, the three ways a loop is turned down, and what it measures here.
- **[book/ch/16-dispatch.md](book/ch/16-dispatch.md)** — call dispatch in `--exe` code: what each call shape costs (measured), the cached-builtin/inline-string-compare cuts, and what's deliberately left on the table.
- **[book/ch/23-ltm.md](book/ch/23-ltm.md)** — Longest-Token Matching: what the declarative prefix is, the NFA ranker that is the default since v3.0.0 and the probe it replaced, the gap-aware hybrid contract, subrule expansion, proto dispatch, and the oracle-confirmed corner cases. (`internals/REGEX-LTM.md` is a stub pointing here.)
- **[book/ch/09-strings.md](book/ch/09-strings.md)** — `CowStr`, the copy-on-write string behind every `Str` value: why a `std::string` member made every operation O(length), the two arms and the 64-byte threshold, why promotion is eager, the property cache on the immutable body — and the C++ survey behind it: the standard library had a COW string and C++11 removed it, what `string_view`/SSO/`shared_ptr` do and don't cover, how `folly::fbstring`, `QString` and `absl::Cord` compare, and the rules for working with the type. (`internals/STRINGS.md` is a stub pointing here.)
- **[book/ch/19-node-specialization.md](book/ch/19-node-specialization.md)** — the interpreter fast paths for `$a OP $b`, `$n OP literal` and `@a[$i]`: what is cached (the syntactic SHAPE, never the variable or its value), the guards that decline it, why it is not a new node kind, the measured numbers with a control kernel, and the three mistakes made getting there.

### In the browser

- **[../rakujs/README.md](../rakujs/README.md)** — **Raku.js**: the same runtime compiled to **WebAssembly** to run Raku in the browser — embedding it in a page, hosting it yourself, calling it from JavaScript. Its companions: [PLAYGROUND.md](../rakujs/PLAYGROUND.md) (the standalone playground), [TUTORIAL.md](../rakujs/TUTORIAL.md) (writing browser Raku programs) and [INTERNALS.md](../rakujs/INTERNALS.md) (build, design notes, performance, limits).
- **[../rakujs/TUTORIAL.md](../rakujs/TUTORIAL.md)** — writing real browser Raku programs on the WebAssembly build (feeding input, reading output, workers).
- **[../rakujs/STACKED-INTERPRETERS.md](../rakujs/STACKED-INTERPRETERS.md)** — the showcase interpreters running *inside* Raku.js, in the browser.
- **[../rakujs/COURSE-PLAY-BUTTONS.md](../rakujs/COURSE-PLAY-BUTTONS.md)** — how course.raku.org turns its solution code into runnable, editable Raku.js editors.

---

## status/ — how good it is

- **[status/ROAST.md](status/ROAST.md)** — Roast suite overview and per-section statistics.
- **[status/COUNTING.md](status/COUNTING.md)** — how the pass-rate numbers are defined and computed (the authoritative methodology).
- **[status/BENCHMARKS.md](status/BENCHMARKS.md)** — a fair speed comparison with Rakudo on the shared subset.
- **[status/ENGINES.md](status/ENGINES.md)** — Raku++, Rakudo and mutsu side by side: tools, platforms and integrations, one dot per engine.
- **[status/ROADMAP.md](status/ROADMAP.md)** — done / in-progress / next.
- **[status/MILESTONES.md](status/MILESTONES.md)** — a running timeline of the headline moments: the dates, the numbers, and what landed.
- **[status/ECOSYSTEM.md](status/ECOSYSTEM.md)** — the map of the constellation around the interpreter: what each satellite project is, where it lives, and how they relate.
- **[status/DOGFOODING.md](status/DOGFOODING.md)** — the Raku tools Raku++ uses to build, test, and measure itself.

---

## dev/ — working notes

See **[dev/README.md](dev/README.md)** for the annotated list. In short:

- **[dev/RELEASING.md](dev/RELEASING.md)** — the release checklist: the Roast, local-suite, **performance** and compiler-agreement gates that must pass before a version is bumped, and why each one exists.
- **[dev/plans/](dev/plans/)** — what we intend to build, and what we decided not to.
- **[dev/ecosystem/](dev/ecosystem/)** — the v2.0 campaign: the measured top-50, the plan, the triage log, the wishlist.
- **[dev/findings/](dev/findings/)** — living logs of what is broken and where we diverge from Rakudo.
- **[dev/experiments/](dev/experiments/)** — things measured and recorded, several of them reverted.
- **[dev/JOURNEY.md](dev/JOURNEY.md)** — a memoir of how Raku++ was built. Historical, not maintained as current reference.

---

## Elsewhere in the repository

- **[../README.md](../README.md)** — the project entry point.
- **[../CHANGELOG.md](../CHANGELOG.md)** — every release, with what changed.
- **[../LONGREAD.md](../LONGREAD.md)** — the round-by-round story of the build.
- **[../BLOG.md](../BLOG.md)** — the blog posts and the dev.to series about Raku and Raku++.
- **[../MENTIONS.md](../MENTIONS.md)** — where other people write about Raku++.
- **[../examples/README.md](../examples/README.md)** — the example programs.
- **[../showcase/README.md](../showcase/README.md)** — the mid-size showcase programs.
- **[../t/README.md](../t/README.md)** — the example + showcase regression suite.
