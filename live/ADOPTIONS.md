# adoptions — Raku++ inside somebody else's software

[live/](README.md) runs other people's Raku programs on this engine,
unchanged. This file is the other direction: other people's *software* that
reached for the engine — packaged it for an ecosystem of their own, embedded
it in their own page, built it with their own tooling.

Nothing listed here is ours, and nothing here is copied into this repository.
Each entry is a link, a credit, and a plain account of what its author
actually does with Raku++ — including, where there is one, the gap they had to
work around.

The bar is the same shape as an entry in `live/`: **somebody else's decision,
published where a third party can get it without going through us, credited
and linked rather than vendored.** Our own packaging is not an adoption — the
Homebrew tap, the `setup-rakupp` action, the [bindings/](../bindings),
raku.online — those are ours and belong in
[docs/status/ECOSYSTEM.md](../docs/status/ECOSYSTEM.md).

| What | Who | What it does with Raku++ |
|---|---|---|
| [**RakuppLink**](https://resources.wolframcloud.com/PacletRepository/resources/AntonAntonov/RakuppLink/) | Anton Antonov | ships the Wolfram binding as a paclet in Wolfram's own repository |
| [**Raku Playground**](https://fco.github.io/Raku-Playground/?runtime=rakupp) | Fernando Correa de Oliveira | offers rakupp as one of four runtimes, in the browser |
| [**koans.app**](https://koans.app/raku/) | Naoum Hankache | grades 105 Raku koans with Raku.js in the browser, one of fourteen languages on a koans site that grew out of Raku Koans |
| [**rakupp-dsci**](https://github.com/melezhik/rakupp-dsci) | Alexey Melezhik | ports the Raku++ release matrix to another CI |
| [**sibl**](https://github.com/4zv4l/sibl-channel) | 4zv4l | packages rakupp in a personal Guix channel |
| [**321**](https://github.com/nige123/cli.321.do) | Nigel Hamilton | compiles an agent runtime, written in Raku, into one standalone file per system |
| [**iz4**](https://github.com/nige123/cli.iz4.you) | Nigel Hamilton | ships a tool for keeping a project's invariants as Raku++-built files that update themselves |
| [**xc**](https://github.com/hjxkyw/xc) | hjxkyw | compiles a business language to TL++, the language of the TOTVS Protheus platform, with a compiler written in Raku and run by rakupp |
| [**Raku full-stack skills**](https://github.com/ealvar3z/dotfiles/tree/master/prompts/.codex/skills/raku-full-stack-dev) | e. alvarez | teaches a coding agent to build Raku applications for Raku++, web backends included |
| [**raku-webview**](https://github.com/dontlaugh/raku-webview) | Coleman McFarland | calls Raku subs from the page of a desktop webview, through the C++ binding and a prebuilt `librakupp` |
| [**OneFit-Engine**](https://github.com/fitteia/OneFit-Engine) | Pedro Sebastião | ships a scientific curve-fitting tool as native packages for Debian and macOS, compiled with a fork of Raku++ |
| [**Rocky Linux's Sparky guide**](https://docs.rockylinux.org/10/guides/automation/sparky_getting_started/) | Chris Stackpole, Alexey Melezhik | installs Raku++ as `raku` on RISC-V, to run the Rocky Linux Testing Team's automated tests |
| [**Sparrowdo**](https://github.com/melezhik/sparrowdo) | Alexey Melezhik | sets up Rocky Linux hosts with Raku++ before running automation tasks on them |

## RakuppLink — the Wolfram binding as an official paclet

[**RakuppLink**](https://resources.wolframcloud.com/PacletRepository/resources/AntonAntonov/RakuppLink/)
is in Wolfram's Paclet Repository, packaged by Anton Antonov
([source](https://github.com/antononcube/WL-RakuppLink-paclet)) — v1.0.3, MIT,
Wolfram Language 13.3+, context ``AntonAntonov`RakuppLink` ``. So a Wolfram
user reaches Raku with `PacletInstall["AntonAntonov/RakuppLink"]` and never
sees this repository.

What the paclet packages is
[bindings/wolfram/RakuLang.wl](../bindings/wolfram/RakuLang.wl) with every
exported symbol renamed `Raku*` → `Rakupp*` (`RakuppEval`, `RakuppCall`,
`RakuppGrammar`, …), plus in-product reference pages per function and a
resource definition notebook — the parts that make it a paclet rather than a
file you `Get`. The Wolfram half is Anton Antonov's; the engine half is
unchanged, and the `librakupp` it loads is still one the user builds
(`-DRAKUPP_BUILD_SHARED=ON`). Our file stays the source of truth for the
binding; the paclet is its packager's to version.

The same author filed [#38](https://github.com/ash/rakupp/issues/38) — the
`Math::NumberTheory` install that cost twelve engine fixes — so the packaging
and the bug reports arrived in the same week. That is the pattern `live/`
predicts: somebody using the thing for their own purposes finds what we would
not have thought to test. [#56](https://github.com/ash/rakupp/issues/56) went
round the whole loop: in a RakuMode notebook, `say` under the binding printed
nothing and returned `True`; the fix landed here on 2026-10-27 (fb9009bc), and
v1.0.3, published 2026-10-31, took the fixed RakuLang.wl into the paclet.

## Raku Playground — one dropdown, four runtimes

[**Raku Playground**](https://fco.github.io/Raku-Playground/) is Fernando
Correa de Oliveira's browser playground
([source](https://github.com/FCO/Raku-Playground), Artistic-2.0): a
Swift-Playgrounds-inspired learning site — guided *sagas*, an animated puzzle
world, a CodeMirror editor, step-through, English and Português (BR) — served
statically from GitHub Pages, no backend.

It was built on Rakudo compiled to JavaScript, and that is still its default.
The runtime dropdown now offers four: `Rakudo (perl6.js)`, two WASM MoarVM
builds (one wasm32 single-threaded, one wasm64 with threads) — and
**`rakupp (WASM)`**, which is this project's Emscripten build. Pick it in the
dropdown, or arrive at
[`?runtime=rakupp`](https://fco.github.io/Raku-Playground/?runtime=rakupp).

The wiring is in their `raku-worker.js`: a Web Worker does
`importScripts("rakujs.js")`, calls `ccall("rakupp_run", …)` per run and
rebuilds the module afterwards — the same shape as
[rakujs/playground/worker.js](../rakujs/playground/worker.js) here. The pair
is vendored into their site rather than fetched from raku.online; as served on
2026-08-28, `rakujs.wasm` is 4,786,262 bytes and `rakujs.js` 103,353, against
the ~77 MB their README quotes for the Rakudo-to-JavaScript bundle.

Checked 2026-08-28, with `rakupp (WASM)` selected, in Free play:

```raku
say $*RAKU.compiler.name ~ ' ' ~ $*RAKU.compiler.version;
say (1..20).grep(*.is-prime).join(',');
say [+] 1..1000;
```
```
Raku++ 6.d
2,3,5,7,11,13,17,19
500500
```

The first line dates the snapshot: current builds answer `Raku++ 2026.08`,
since `$*RAKU.compiler.version` reports the era of the Rakudo we verify
against.

**What their author had to work around is our gap, not theirs.** The WASM
build has no JavaScript bridge. Under `perl6.js` the playground has
`EVAL :lang<JavaScript>` — that is how Free play renders into the preview pane
and how the puzzle world talks to the page. On the rakupp runtime it cannot, so
the whole simulation runs in Raku and reports over stdout behind an ASCII
sentinel (`@@PZ@@`), on the channel their elevator and snake sagas already
used; and because a prelude is prepended to the user's source, their worker
subtracts a line offset from our `line N` errors to point them back at the
user's own code. Two workarounds, both fair descriptions of something this
engine does not offer an embedder.

## koans.app — Raku Koans, grown into fourteen languages

[**koans.app**](https://koans.app) is Naoum Hankache's site for learning a
language by fixing failing tests
([source](https://github.com/hankache/koans-app); code Artistic-2.0, koans
CC BY-SA 4.0): 1,108 koans in fourteen languages, each run in the browser by
that language's own interpreter compiled to WebAssembly — Pyodide for Python,
ruby.wasm for Ruby, webR for R — and, for [Raku](https://koans.app/raku/), by
Raku.js, the WebAssembly build of this engine. It grew out of
[Raku Koans](https://hankache.github.io/raku-koans/), the same author's Raku
course, and the Raku path is that course carried over: 105 koans in sixteen
groups in the order of [raku.guide](https://raku.guide), which Naoum Hankache
also wrote, from `Test` assertions to grammars. Each koan is a short program
whose tests fail until the learner fills in every `___`, and every language's
tests are written with its own testing tools — Raku's `Test` module here. The
idea is Ruby Koans'.

A Web Worker loads Raku.js once and calls `rakupp_run` per koan, building a
fresh instance when a run crashes. The site downloads Raku.js from a Raku++
release and pins it by checksum — v5.4.1 as of 2026-10-30 — and its CI runs
every koan on the pinned build, under Node. Every Raku++ release candidate runs
that same check first, natively and on Raku.js: gate 6b in
[RELEASING.md](../docs/dev/RELEASING.md). The original course is still online,
pinned to v5.0.1 and unchanged since 2026-09-30.

**Where it meets our plans.** Three koans in the original course teach code
Rakudo refuses: two calls it rejects at compile time as ones that "will never
work", and a `next OUTER` that it resolves differently. Builds after v5.2.1
refuse all three the same way on the command line
([V5-PLAN.md](../docs/dev/plans/V5-PLAN.md), B3). In the browser only
`next OUTER` fails, because `rk_run`, which Raku.js calls, skips the CLI's
compile-time checks, and koans.app's loop-control koan labels that loop `ROW`
instead; gate 6b runs the koans natively with the same two checks off. Should
`rk_run` take those checks on (a decision open in
[TODO.md](../docs/dev/plans/TODO.md)), the two `dies-ok` koans would have to
change. What the course had to build around — a Raku.js that runs only
in a browser, no way to stop a running program, shallow recursion in a Web
Worker — is under "A fresh WebAssembly build" in
[V5-IDEAS.md](../docs/dev/plans/V5-IDEAS.md).

## rakupp-dsci — the release matrix on somebody else's CI

[**rakupp-dsci**](https://github.com/melezhik/rakupp-dsci) is Alexey
Melezhik's port of this repo's
[`.github/workflows/release.yml`](../.github/workflows/release.yml) to DSCI
pipelines: a `.dsci/jobs.yaml` with six jobs — `linux-x86_64`,
`macos-universal`, `windows-msvc`, `windows-mingw`, `wasm` (which builds and
packages Raku.js) and `gcc-portability`.

By its own README it is an example of porting a workflow, not a pipeline
anything here depends on: releases still come out of GitHub Actions. It is
listed because the traffic runs both ways — Melezhik's Sparrow6 is the
software [live/sparrow](sparrow) drives.

## sibl — a Guix channel with a rakupp package

[**sibl**](https://github.com/4zv4l/sibl-channel) is 4zv4l's personal Guix
channel, and `sibl/rakupp.scm` in it is a rakupp package: a `git-fetch` of a
pinned tag with its base32 hash, `cmake-build-system`,
`-DCMAKE_POSITION_INDEPENDENT_CODE=ON`, tests off, Artistic-2.0.

It pins **v1.2.0**, and it is independent of the module this repo ships for
its own Guix gate
([.guix/modules/rakupp-package.scm](../.guix/modules/rakupp-package.scm),
which builds the working tree rather than a tag). Somebody wrote a channel
package without asking us, which is exactly why it is worth recording.

## 321 — an agent runtime shipped as one file

[**321**](https://github.com/nige123/cli.321.do) is Nigel Hamilton's
harness-agnostic agent runtime and its command-line front door (Apache-2.0):
it loads an agent package, picks an installed harness or a deterministic
procedure, enforces capability grants and approvals, and writes an immutable
receipt of each run. It began in Go; in September 2026 it was ported to Raku,
module by module with its test suites, and the Go tree was removed.
[The commit that removed it](https://github.com/nige123/cli.321.do/commit/5fc651b374fda85b42d33de485f8732edb66f064)
lists what was checked first — fixtures reproduced byte for byte, packages and
receipts accepted across the two binaries, identical `help` and `doctor`
output, 794 tests passing against the compiled file — and the Raku++ quirks
met on the way, each worked around at the call site.

Raku++ is how it ships. Its own CI fetches a pinned Raku++ release, checks the
archive's SHA-256, and runs `rakupp --aot --standalone` on each of four
systems — Linux x86-64 and arm64, a universal macOS file, 64-bit Windows —
then runs the whole suite against each compiled file before publishing them
as a GitHub release. The person who installs `321` gets one file and needs no
Raku at all.

Its author has filed thirteen engine bugs here since September, among them
[#80](https://github.com/ash/rakupp/issues/80) (`--bundle` on Windows) and
[#112](https://github.com/ash/rakupp/issues/112) (a `MAIN` imported from a
module under `--exe`).

## iz4 — invariants, installed as one file

[**iz4**](https://github.com/nige123/cli.iz4.you) is the same author's tool
for the few truths a piece of software must never accidentally lose
(Apache-2.0). An `IZ4` file beside the code says what the project is for, who
it is for, and a handful of invariants, each with the reason it must survive,
so that the people and agents who rewrite the code cannot build them away.
The format is a Raku grammar, and the parser is that grammar; `iz4 test`
writes a failing test per invariant that has no evidence yet. Its agentic
commands run through `321`.

It is built exactly as `321` is — `rakupp --aot --standalone` from a pinned,
checksum-verified Raku++, for the same four systems, with the suite run
against each file. Its one-line installer downloads the file for the machine,
verifies it and puts it on `PATH`, and `iz4 update` replaces it in place with
the newest release; only where no file fits does it fall back to a source
install on Rakudo. So the usual way to get iz4 is a Raku program compiled by
Raku++, on a machine with no Raku installed.

## xc — a compiler for a business platform, run by rakupp

[**xc**](https://github.com/hjxkyw/xc) (MIT) compiles xtpl, a source language
for the TOTVS Protheus ERP, to TL++, the platform's own language: a real
grammar, an action pass, checks against an exported data dictionary, and an
emitter whose output the platform's AppServer compiles. It replaces an older
compiler, xtpl's own, whose test corpus and error cases it keeps and passes;
`run-protheus.raku` has an AppServer compile and run its self-tests and read
back the totals. Most of the project's text is in Portuguese, as the
platform's community is.

Its README begins with installing Raku++: download a pinned release (v5.2.1),
check the archive against its published SHA-256, put `rakupp` on `PATH`.
Every command it shows is `rakupp bin/xc …` and `rakupp run-tests.raku`.
Rakudo is the second engine, not the first — the suite has to pass on it as
well (`raku run-tests.raku`), and a September commit is titled "xc runs under
Rakudo again".

What it met on the way is written down in its own comments, each beside the
code that works around it, naming the release it was found on (v4.0.1):
grammar alternations (`|` in a `rule`, captures and actions left behind by a
failed `||` branch, an alias running its actions twice, `>>` in a
lookahead), match offsets counted in UTF-8 bytes rather than characters, a
lexical `sub` the grammar could not see, and two container differences. Those
notes are the most detailed outside report of grammar behaviour this project
has had.

## Raku full-stack skills — an agent taught to write for Raku++

e. alvarez keeps two skills for the Codex coding agent in their
[dotfiles](https://github.com/ealvar3z/dotfiles):
[**raku-full-stack-dev**](https://github.com/ealvar3z/dotfiles/tree/master/prompts/.codex/skills/raku-full-stack-dev),
for designing and building Raku applications — command-line entry points,
modules, HTTP and TCP services, parsers, persistence, concurrency, and Raku.js
in the browser — "following Raku++-compatible, data-oriented Raku style"; and
a reference in their Datastar skill for writing a
[Datastar backend on Raku++](https://github.com/ealvar3z/dotfiles/blob/master/prompts/.codex/skills/datastar-full-stack-dev/references/rakupp-backend.md),
the server half of a hypermedia web app that streams its updates as SSE.

The skills tell the agent to treat the active Raku++ checkout, its
documentation and what `rakupp` actually does as the source of truth, to use
Rakudo as a behavioural comparison when the semantics are uncertain, and not to
claim that an ecosystem module works under Raku++ until the exact path has
been run. The same repository has a script of their own on the engine,
[`bin/todo.raku`](https://github.com/ealvar3z/dotfiles/blob/master/bin/todo.raku)
(`#!/usr/bin/env rakupp`), a to-do list that records which Codex session each
item belongs to.

## raku-webview — Raku subs behind a desktop window

[**raku-webview**](https://github.com/dontlaugh/raku-webview) is Coleman
McFarland's starting point for a desktop program whose logic is Raku: a
[saucer](https://github.com/saucer/saucer) webview window, an HTML page, and
`app/*.raku`. Every sub in those files can be called from the page —
`sub word-count($text)` is `await raku.wordCount(text)` — with arguments and
results crossing as JSON. A `die` rejects the promise with Raku's message, a
sub whose name starts with `_` stays private, and `raku.$reload()` evaluates
the files again without restarting the program.

It is the first entry here compiled against the C++ binding. Its
`CMakeLists.txt` downloads the release archive for the machine — v5.12.0,
macOS universal or Linux x86-64 / aarch64, checked against a SHA-256 written
into the file — and uses it as an SDK: `include/rakupp/raku.hpp` and the
prebuilt `librakupp`, nothing built from source (`-DRAKUPP_ROOT` points it at
an existing install instead). One native function does the work: JSON to
`rakupp::Tree`, `rakupp::call(name, args)`, `Tree` back to JSON, behind a
mutex because one thread may talk to the interpreter at a time. The
repository appeared two days after the release it pins.

Three things the binding does not offer, it does by hand:

- **A fresh interpreter.** Reload has to forget subs that were deleted from
  the files, and [raku.hpp](../include/rakupp/raku.hpp) has no reset. So it
  calls `rk_free` on the session's interpreter and constructs
  `rakupp::detail::Session` again in place. That works on 5.12.0 — replayed
  here twenty times in a row and from a second thread — but it is `detail`,
  and now somebody's build depends on its layout.
- **The list of subs.** It asks `MY::` for the names that start with `&` and
  their signatures, and subtracts what was there before the app's files were
  loaded: the six `rk-*` subs of the grammar shim, which live in the same
  mainline scope as the embedder's own.
- **JSON.** `Tree` maps onto JSON one to one, but the binding converts in
  neither direction; the repository has a writer of its own and a JSON
  library for reading.

## OneFit-Engine — curve fitting for scientists, as native packages

[**OneFit-Engine**](https://github.com/fitteia/OneFit-Engine) (Artistic-2.0) is
the fitting core of fitteia, created and maintained by Pedro Sebastião: a Raku
command-line tool, with an optional web service on Cro, that fits model
functions to experimental data. Raku reads the data and the models, runs the
fits in parallel and draws the results; CERN's MINUIT, called through generated
C, does the minimisation. It comes in three versions, on Rakudo, on Raku++ and
in Go, and a source install uses Rakudo.

The Raku++ version, `onefite-rakupp` or `ofepp` for short, is how the Raku code
reaches people as a package. Release 1.3.9 has Debian packages for amd64 and
ARM64 and an archive for Apple Silicon, built with `rakupp --exe --standalone`.
The build reads the executable's manifest and stops if Raku++ fell back from
native code to bundling. `onefite test parity` runs the same fits through the
versions installed and compares parameters, uncertainties, chi-squared and
MINUIT's status, with the Rakudo version as the reference.

It is the first entry here built from a fork. Compiling a program of this size
to native code took work on the compiler, so the packages pin a commit of
[fitteia/rakupp](https://github.com/fitteia/rakupp), 18 commits on top of ours
of 16 December. What its author met is reported here:

- [#340](https://github.com/ash/rakupp/issues/340), a regex in `Cro::HTTP::Cookie` that did not parse.
  Release 1.3.9 patches the module; the engine has been fixed since, in
  [f5ce8c09](https://github.com/ash/rakupp/commit/f5ce8c09).
- [#345](https://github.com/ash/rakupp/issues/345), `.race` running serially when its block holds a word
  list, closed; and [#347](https://github.com/ash/rakupp/issues/347), `race for` and `hyper for` ignoring
  `:batch` and `:degree`, open.
- [#342](https://github.com/ash/rakupp/issues/342), assignment into a nested array attribute;
  [#349](https://github.com/ash/rakupp/issues/349), `^N` with a very large `N`; and
  [#350](https://github.com/ash/rakupp/issues/350), an exported class hiding a core type in another
  module. All three are open.

## Rocky Linux's Sparky guide — the Raku for RISC-V

The Rocky Linux Testing Team runs its use-case tests with
[Sparky](https://github.com/melezhik/sparky), Alexey Melezhik's continuous
integration server written in Raku. The distribution's documentation has a
guide to setting it up,
[**Getting started with Sparky testing**](https://docs.rockylinux.org/10/guides/automation/sparky_getting_started/),
by Chris Stackpole, with Alexey Melezhik and Howard Van Der Wal as
contributors.

On x86-64 and ARM64 the guide installs Rakudo. On RISC-V it installs Raku++: it
downloads a `rakupp` binary, links it as `raku`, and installs Sparky, Sparrowdo
and `Sparky::JobApi` with `rakupp install`. Until October that section built
MoarVM and Rakudo from source, and warned that the first attempt was "almost
certainly going to fail".
[The change of 9 October 2026](https://github.com/rocky-linux/documentation/pull/3450)
replaced the build with the download. The guide still marks RISC-V support as
being in early testing, and installs Sparky and Sparrowdo there with
`--no-test`.

The binary is not one of ours. The guide takes it from sparrowhub.io, and the
`rakupp --info` output it prints is of a build from Alexey Melezhik's home
directory, 21 commits after v5.2.1. Our releases had no RISC-V archive until
v5.3.0, published the same day as the change. On 24 December 2026 the
guide's download address answered 404, so its RISC-V steps stop there;
`rakupp-linux-riscv64.tar.gz` from
[our releases](https://github.com/ash/rakupp/releases/latest) is built for
glibc 2.35 or later, which Rocky Linux 10 has. We have not run the guide
ourselves.

## Sparrowdo — Raku++ as what a Rocky Linux host gets

[**Sparrowdo**](https://github.com/melezhik/sparrowdo)
([raku.land](https://raku.land/zef:sp1983/Sparrowdo), Artistic-2.0) is Alexey
Melezhik's tool for running [Sparrow6](https://github.com/melezhik/Sparrow6)
tasks on other machines, over SSH or in a container. A new host is
bootstrapped first: a shell script installs a Raku, Sparrow6 and
`Sparky::JobApi` on it.

Since 28 December 2026 the Raku that a Rocky Linux host gets is Raku++. Version
0.1.59 (tagged [0.0.59](https://github.com/melezhik/sparrowdo/releases/tag/0.0.59))
replaced the Rakudo packages the script had used on Rocky Linux 9 and 10
([the change](https://github.com/melezhik/sparrowdo/pull/8)). It runs our
`install.sh` with `--raku-alias` into `/opt/rakupp`, then adds the modules with
`rakupp install --to=site --no-test`. The next version, the same day, pinned
v5.13.0. The reason is in
[the issue that started it](https://github.com/melezhik/sparrowdo/issues/7):
Raku++ is "mature enough", and the scenarios should run faster.

RISC-V hosts, on Rocky Linux, Debian and Ubuntu, get Raku++ too, but from the
author's own build on sparrowhub.io, the one the guide above uses. The other
systems still get Rakudo.

**What it asked of us.** The author needed one installation for every user of
a host, modules included, and reported in
[#363](https://github.com/ash/rakupp/issues/363) that this did not work: first
modules went to root's own `~/.raku`, then installing Sparrow6 with
`--to=site` failed on v5.12.0. The author confirmed it working in v5.13.0. A
[proposed change](https://github.com/melezhik/sparrowdo/pull/9), open on
31 December, would take Raku++ from the Rocky Linux testing team's RPM
repository instead of our installer. We have not run the bootstrap ourselves.

## What they have in common

Nearly every one of these pins a snapshot. The playground vendors a July
build, the Guix channel a v1.2.0 tag, the koans, `321` and `iz4` a v4.0.1
release by checksum, `xc` a v5.2.1 release by checksum, raku-webview a v5.12.0 release by
checksum, OneFit-Engine a commit of its own fork, the Rocky Linux guide a build made
shortly after v5.2.1, Sparrowdo v5.13.0 by version number, and the
paclet carries its own copy of RakuLang.wl (v1.0.3's code is the file as
fb9009bc left it), written against the C ABI in
[include/rakupp/rakupp.h](../include/rakupp/rakupp.h), linking whatever
`librakupp` its user happened to build. A fix landing here reaches none of
them until their author re-vendors or re-pins — worth remembering before
reading a report from one of them as a live bug, and worth remembering the
other way round: that ABI is the one part of this project other people's
builds are compiled against, so it is the part to keep still. raku-webview is
the first to be compiled against the C++ header as well, `detail` included. The agent skills
are the exception: they pin nothing, and tell the agent to check whatever
`rakupp` it finds.

None of this is under our control. Rows can move or disappear without notice;
the links are what they were on the date each was last checked —
**2026-12-31** for Sparrowdo, **2026-12-24** for the Rocky Linux guide, **2026-12-23** for OneFit-Engine, **2026-12-11** for raku-webview, **2026-10-31** for RakuppLink, **2026-10-04** for xc and the agent skills, **2026-10-03** for 321 and iz4, **2026-09-28** for Raku Koans, **2026-08-28** for
the rest.
