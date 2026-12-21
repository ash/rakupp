# The Raku++ ecosystem

Raku++ is not just the interpreter — it is the hub of a small constellation of
projects that all trace back to the same C++ source in [`../src`](../../src). This
page is the map: what each piece is, where it lives, and — crucially — **the
runbook for what to rebuild and redeploy after a release**, so nothing is left
on a stale interpreter.

## The pieces

There is one implementation here, wrapped several ways. Raku.js is
[`../src`](../../src) built with Emscripten so it runs in a browser; the GitHub
Release and the Homebrew tap distribute that same source built natively; the
sub-sites on raku.online host no engine of their own and embed the WebAssembly.
Nothing below reimplements anything, which is why a release has a runbook at
all: one interpreter changes, and every surface has to be handed the new one.

The pieces divide by which way they face. Most **consume** the interpreter —
those are the ones a release has to redeploy. Nine **measure** it, and those
are where a fix session gets its worklist:

- **raku-corpus** — real-world Raku programs, run differentially.
- **Rakugrid** — a generated behavioural grid asking what Roast does not: not
  whether this is Raku, but whether it survives contact with real programs.
  Fired by hand, at release time (**[E](#e-fire-rakugrid-and-record-the-point)**).
- **Rakumap** — a bounded differential explorer that generates valid programs,
  compares Rakudo with Raku++, checks stability, and preserves replayable
  findings. Run deliberately when searching beyond the known grid
  (**[F](#f-explore-with-rakumap)**).
- **Rakuglaze** — short snippets taken from real ecosystem modules, each a
  construct as its author wrote it, reduced to run with no module installed.
  Run like Roast, by the interpreter under test, after any engine change
  (**[G](#g-run-rakuglaze)**).
- **FatRoast** — Roast with the fat added: Roast's own files, every
  expectation unchanged, with string literals in other scripts, declared names
  renamed and Texas operators spelled in Unicode. Run beside plain Roast by
  `tools/run-fatroast.raku`, or as a campaign that shrinks each divergence
  (**[H](#h-run-fatroast)**).
- **RakuLaws** — the laws of Raku: properties that hold for every value, tried
  on generated values. Roast says that `sign(-100)` is `-1`; a law says that
  `sign(-x) == -sign(x)` for every real `x`. It runs on any engine, and compares
  two of them table by table (**[I](#i-run-rakulaws)**).
- **raku-bench** — the same programs on every Raku implementation: Rakudo,
  Raku++, mutsu and microraku. It checks what each one answers and records what
  it cost; a wrong answer gets no time (**[J](#j-run-raku-bench)**).
- **raku-eye** — the weekly unattended run that measures `main` against fresh
  Weekly Challenge solutions, new ecosystem releases and the corpus, and
  publishes a ranked list of what to fix. It does not run Rakugrid. Its design
  and rules live in [dev/plans/RAKU-EYE-PLAN.md](../dev/plans/RAKU-EYE-PLAN.md).
- **Raku Behind the Docs** — the book at raku.online/deep, whose every example
  is verified on Rakudo at build time and also run on Raku++. Each page notes
  where Raku++ differs, and the build's `--report` writes the whole list to
  [dev/findings/behind-the-docs/](../dev/findings/behind-the-docs/raku-divergences.md);
  what writing it found in the semantics sheets is in
  [dev/findings/BEHIND-THE-DOCS.md](../dev/findings/BEHIND-THE-DOCS.md).

| Project | What it is | Repository | Serves |
|---|---|---|---|
| **Raku++ (rakupp)** | The interpreter + native compiler in C++17. Source of truth for everything below. | [ash/rakupp](https://github.com/ash/rakupp) | native binary, `--exe` |
| **Raku.js** | `../src` compiled to WebAssembly (Emscripten) — Raku in the browser, no server. Additive: nothing in `../src` is modified. | (part of rakupp, [`rakujs/`](../../rakujs/README.md)) | `rakujs.{js,wasm}` |
| **raku.online** | The public playground built on Raku.js — editor, output pane, share/open links, an embeddable widget (`raku.js`). | [ash/raku.online](https://github.com/ash/raku.online) | [raku.online](https://raku.online/) |
| **spec** (was `raku-spec`) | The behavioural spec: one page per feature, every example runnable live (via raku.online's engine). Its generator is written in Raku and run *by* rakupp. | [ash/raku.online `sites/spec`](https://github.com/ash/raku.online/tree/main/sites/spec) | [raku.online/spec](https://raku.online/spec/) |
| **tour** (was `raku-tour`) | "A Tour of Raku": 18 interactive lessons, every example a live editor (raku.online's engine) with output verified against the interpreter. Same generator pattern as the spec. | [ash/raku.online `sites/tour`](https://github.com/ash/raku.online/tree/main/sites/tour) | [raku.online/tour](https://raku.online/tour/) |
| **drills** | Raku Drills: 150 graded practice questions, A1 to C2 — multiple choice, true/false, type-the-answer and fill-the-gap, the `fill` ones checked by running the finished program in the browser. Hand-maintained JS + a question bank, not generated. | [ash/raku.online `www/drills`](https://github.com/ash/raku.online/tree/main/www/drills) | [raku.online/drills](https://raku.online/drills/) |
| **examples** | "Raku by example": one page per program in [`examples/`](../../examples) — the README's prose, the full source in a live editor (raku.online's engine), and what it prints. The outputs are **captured from the native interpreter** (`--capture`) and cross-checked byte-identical under Rakudo (`--oracle=raku`), then committed — the site can never show output a program did not produce. | [ash/raku.online `sites/examples`](https://github.com/ash/raku.online/tree/main/sites/examples) | [raku.online/examples](https://raku.online/examples/) |
| **showcase + live + in-use** | The [`showcase/`](../../showcase) projects and [`live/`](../../live) entries as browsable pages, one per README, the index driven by the table in `showcase/README.md` (so a directory the table does not name never reaches the site). The same generator builds the **/in-use/ hub** they hang off, and the adoptions page behind it — both from [`live/ADOPTIONS.md`](../../live/ADOPTIONS.md), so a row added there reaches the site through the ordinary sync rather than by hand-editing HTML. | [ash/raku.online `sites/showcase`](https://github.com/ash/raku.online/tree/main/sites/showcase) | [raku.online/showcase](https://raku.online/showcase/) + [/live](https://raku.online/live/) + [/in-use](https://raku.online/in-use/) |
| **Raku Behind the Docs** (deep) | An interactive book of what Raku actually does, corner by corner: each behaviour stated as a claim and shown by a short program with the output Rakudo prints, written from the semantics sheets in [`dev/findings/semantics/`](../dev/findings/semantics/). Its generator is written in Raku and run *by* rakupp; `--verify` runs every example on Rakudo (any difference fails the build) and on Raku++ (a difference becomes a note beside the example), and `--report` writes the Raku++ divergence list. Built and verified in its own repository, then copied into raku.online by `./build.sh deep`; its editors load the same origin's `raku.js`. | [ash/raku-behind-the-docs](https://github.com/ash/raku-behind-the-docs) | [raku.online/deep](https://raku.online/deep/) |
| **raku-corpus** | Real-world Raku programs used as a beyond-Roast differential test target. | [ash/raku-corpus](https://github.com/ash/raku-corpus) | — (test input) |
| **Rakugrid** | An engine-neutral behavioural suite for the *language*, organised as a grid: atoms (one construct, one behaviour) and molecules (constructs in combination) over eight orthogonal facet axes, mostly machine-generated. Rakudo is the **oracle, not the arbiter** — every test stores what Rakudo did next to what we assert, and a divergence without a signed ruling fails the build. Runs under any implementation and tests any implementation; its generators run on rakupp. The whole grid — every recorded test, matrix by matrix, plus the divergence clusters and the signed rulings — is browsable at raku.online/grid, rendered by `sites/grid` in the raku.online repo. | [ash/rakugrid](https://github.com/ash/rakugrid) | [raku.online/grid](https://raku.online/grid/) |
| **Rakumap** | An autonomous differential explorer for behaviour not yet represented in the known grid. Its deterministic, domain-specific generators run under rakupp; Rakudo and Raku++ are bounded child engines. Stable differences become replayable evidence dossiers, not automatic language rulings, and may later graduate into Rakugrid or an implementation regression suite. | [ash/rakumap](https://github.com/ash/rakumap) | — (development tool) |
| **Rakuglaze** | Short snippets taken from real ecosystem modules — a `new` over `bless`, a `subset … where any(…)`, a grammar rule with `*%%` — each reduced until it runs alone, with no module installed and nothing fetched, and tagged with the dist, version, file and line it came from (permissively licensed dists only). Expected output is recorded from Rakudo; the suite is run by the engine under test, the way `tools/run-roast.raku` is, and over a thousand snippets finish in seconds, so it is a check to run after every change rather than once a release. Its mining tool ranks constructs by how many dists use them, from `rakupp --ast` over the sources of the last ecosystem sweep. Runs under Raku++, Rakudo and mutsu. | [ash/rakuglaze](https://github.com/ash/rakuglaze) | — (test suite) |
| **FatRoast** | Roast with the fat added. Named, versioned transforms rewrite each file Roast's `spectest.data` lists — `strings-v1` maps the letters in string literals through a palette (Latin-1, Cyrillic, CJK, Hangul, astral, combining marks, or all of them in turn), `names-v1` renames declared variables, subs and types the same way, `ops-v1` spells Texas operators in Unicode — and both engines run the result: the same test suite with mangled characters, every expectation one Roast's authors wrote. Its edits are placed by the tokens of `rakupp --highlight`, and it runs under rakupp. The fattened trees for one Roast revision are committed in its `fat/`, `#?` directives kept, and this repo's `tools/run-fatroast.raku` runs them through `tools/run-roast.raku` beside plain Roast; its own `run` is a campaign against Rakudo that delta-debugs a divergence down to the edits it needs. | [ash/fatroast](https://github.com/ash/fatroast) | — (test suite) |
| **RakuLaws** | Roast's directories restated as laws: 12,993 of them in 725 files, each a name, a domain and a predicate, tried on values from a generator that gives the same ones on every engine for one seed. Its tables are not laws: they print a function's value over a domain, and `--reference` compares two engines row by row, which finds differences nobody wrote a law for. Every hand-written Roast test is listed with the laws that state it or the reason why none does. The checker, `Test::Laws`, is one file with no dependencies and also a module for laws about one's own code. | [ash/RakuLaws](https://github.com/ash/RakuLaws) | — (test input) |
| **raku-bench** | One runner for the benchmarks and tests of several projects: Anton Antonov's Raku Application Benchmarks (as `fieldwork`), the kernels of Raku++ and of mutsu, Roast, RakuLaws, and the two projects' own tests. It copies none of them: a suite is a small file that says where a checkout is, which programs to take and how to check the answers. Programs run one at a time with the engines taking turns to go first, Roast's `#?` marks are blanked so that no engine is excused a test, and each run is recorded with its verdict, time, memory and instructions. `tools/run-bench.raku` remains the source of BENCHMARKS.md. | [ash/raku-bench](https://github.com/ash/raku-bench) | — (test input) |
| **raku-eye** | The standing watch: a weekly, unattended GitHub Actions run that measures `main` against fresh Weekly Challenge solutions, new ecosystem releases and the corpus, benchmarks it against the latest Rakudo release, and publishes the result. Measures only — it never edits the compiler, and there is no AI in it. | [ash/raku-eye](https://github.com/ash/raku-eye) | [eye.raku.online](https://eye.raku.online/) |
| **Homebrew tap** | The `ash/rakupp` tap — `brew install rakupp`. Apple Silicon gets the prebuilt release binary; Linux/Intel build from the source tarball; `--HEAD` builds from `main`. | [ash/homebrew-rakupp](https://github.com/ash/homebrew-rakupp) | `brew install rakupp` |

## How they connect

```mermaid
graph TD
    SRC["src/ — the C++ interpreter<br/>(this repo)"]
    NATIVE["native rakupp<br/>+ --exe compiler"]
    WASM["Raku.js<br/>rakujs.{js,wasm}"]
    ONLINE["raku.online<br/>playground + raku.js widget"]
    SPEC["raku.online/spec<br/>feature spec, live examples"]
    TOUR["raku.online/tour<br/>interactive lessons"]
    DRILLS["raku.online/drills<br/>150 practice questions"]
    EXAMPLES["raku.online/examples<br/>the programs, live + captured output"]
    SHOWCASE["raku.online/showcase + /live + /in-use<br/>the projects, page per README;<br/>the hub, from live/ADOPTIONS.md"]
    DEEP["raku.online/deep<br/>Raku Behind the Docs<br/>every example checked on Rakudo"]
    CORPUS["raku-corpus<br/>real-world programs"]
    GRID["Rakugrid<br/>atoms + molecules<br/>oracle vs expect"]
    MAP["Rakumap<br/>generated programs<br/>stable differential findings"]
    GLAZE["Rakuglaze<br/>snippets from real modules<br/>run by the engine under test"]
    FAT["FatRoast<br/>Roast with mangled characters<br/>fat/ trees, both engines"]
    LAWS["RakuLaws<br/>Roast restated as laws<br/>generated values, one seed"]
    BENCH["raku-bench<br/>the same programs<br/>on every implementation"]
    EYE["raku-eye<br/>weekly measurement<br/>eye.raku.online"]
    PWC(["Weekly Challenge<br/>+ REA releases"])
    BREW["Homebrew tap<br/>ash/rakupp"]
    REL["GitHub Release<br/>binaries + wasm zip"]

    SRC --> NATIVE
    SRC -->|rakujs/build.sh<br/>Emscripten| WASM
    WASM -->|copied into www/| ONLINE
    ONLINE -->|raku.js engine<br/>embedded cross-origin| SPEC
    ONLINE -->|raku.js engine<br/>embedded cross-origin| TOUR
    ONLINE -->|same-origin rakujs.js<br/>own worker| DRILLS
    ONLINE -->|same-origin raku.js<br/>editor per page| EXAMPLES
    NATIVE -->|--capture runs every program,<br/>Rakudo as oracle| EXAMPLES
    NATIVE -->|build.raku generator,<br/>READMEs synced from this repo| SHOWCASE
    ONLINE -->|same-origin raku.js<br/>editor on demand| DEEP
    NATIVE -->|rakupp build.raku --verify,<br/>Rakudo as oracle| DEEP
    DEEP -.->|divergence report<br/>+ sheet corrections| SRC
    NATIVE -->|rakupp build.raku<br/>--verify generator| SPEC
    NATIVE -->|differential run| CORPUS
    NATIVE -->|gen/*.raku run BY rakupp| GRID
    GRID -->|rakugrid fire --engine=| NATIVE
    GRID -.->|divergence clusters<br/>+ unsigned rulings| SRC
    NATIVE -->|hosts generators;<br/>runs as candidate child| MAP
    MAP -.->|replayable finding dossiers| SRC
    MAP -.->|confirmed behaviour graduates| GRID
    NATIVE -->|rakupp bin/rakuglaze:<br/>the running engine is tested| GLAZE
    GLAZE -.->|failing snippets,<br/>each with its dist and line| SRC
    NATIVE -->|rakupp bin/fatroast;<br/>edits placed by --highlight| FAT
    FAT -->|tools/run-fatroast.raku<br/>overlays on Roast| NATIVE
    FAT -.->|fat findings,<br/>shrunk to min.t| SRC
    NATIVE -->|run.raku --engine=| LAWS
    LAWS -.->|broken laws and<br/>differing table rows| SRC
    NATIVE -->|one engine of four| BENCH
    LAWS -->|a suite of| BENCH
    BENCH -.->|slower rows and<br/>wrong answers| SRC
    SRC -->|tag → release.yml CI| REL
    NATIVE -->|rakupp build.raku<br/>--verify generator| TOUR
    REL -->|bump url + sha256| BREW
    SRC -->|Monday: builds main,<br/>runs tools/ from main| EYE
    CORPUS -->|golden battery| EYE
    PWC -->|weekly delta| EYE
    EYE -.->|ranked mismatch clusters<br/>+ regressions| SRC

    %% Everything above is ours except PWC, drawn unboxed: it is upstream
    %% material we observe, not a thing we build or ship.
    classDef external fill:none,stroke:none
    class PWC external
```

Every box is something we build and therefore something a release can leave
stale. The one unboxed label is not: the **Weekly Challenge** solutions and the
**REA** release index are other people's output, arriving on their own schedule.
The Eye reads them; nothing here rebuilds or redeploys them.

Two things are worth internalising because they drive the release runbook:

- **The version string flows from one place.** `rakujs/build.sh` reads the
  version out of [`../CMakeLists.txt`](../../CMakeLists.txt)
  (`project(RakuPP VERSION …)`) and bakes it into the WebAssembly build. Bump the
  version there *before* rebuilding wasm and every surface reports it correctly.
- **None of the sub-sites hosts an engine of its own.** The spec's and the
  tour's runnable examples load raku.online's `raku.js`, and the drills run
  their answers through their own worker importing the same origin's
  `/rakujs.js` — all of it the one `rakujs.{js,wasm}`. So **every sub-site
  automatically inherits a new interpreter the moment raku.online is
  redeployed** — updating them is then only about the *content* (new feature
  pages, lessons, questions), not the engine.
- **raku-eye reads this repo's `main`, including its tools.** The Monday run
  builds `main` and then drives `tools/pwc-sweep.raku`, `tools/run-bench.raku`
  and `tools/eco-fresh/` *from that same checkout* — the tools are also tests.
  So a driver that asks for a flag the pushed tool does not have is a red
  Monday, not a silent skip: **push a tool change before the Eye needs it**
  (the Eye's first run died exactly this way, on `exit 2` and a Usage block).
  The flow is one-way — the Eye has no write access here and no fixing logic;
  its output is a ranked list that a human fix session consumes.
- **One origin, one deploy, no CI build.** The spec and the tour were once
  separate repos on `spec.raku.online` and `tour.raku.online`, each with its own
  Pages workflow that downloaded a release binary and built itself. Both repos
  are gone; the sources live in `raku.online` under `sites/`, and raku.online's
  Pages workflow publishes `www/` **verbatim**. Whatever is not built locally and
  committed does not go live. Older notes describing a CI that builds the spec
  are describing the retired setup. The one section whose sources live
  elsewhere is the book at `/deep`: it is built in its own repository, and
  `./build.sh deep` copies the finished site into `www/`, where it is committed
  like everything else.

---

## Release runbook — what to rebuild after a new version

Do these in order. Steps A–B are required for every release; C is required
whenever the release adds or changes user-visible behaviour; D and E are the
measurement pass — D is a safety net, E is the one that leaves a record. F is
the optional discovery pass for searching beyond behaviour already catalogued.
G and H run beside Roast, after any engine change as much as at a release.

### A. Cut the release (in this repo)

1. **Bump the version** — the single source of truth is
   [`CMakeLists.txt`](../../CMakeLists.txt): `project(RakuPP VERSION X.Y.Z …)`.
   Everything (native `--version`, the wasm build, doc footers) derives from it.
2. **Rebuild and re-gate** — `cmake --build build-arm64 --target rakupp`, then
   run the Roast harness and confirm zero fully-passing-file regressions
   (see [COUNTING.md](COUNTING.md)).
3. **Update `CHANGELOG.md`** — move the `## Unreleased` block to
   `## vX.Y.Z — <date>`.
4. **Refresh the stat/doc numbers** — README status table, ROAST/COUNTING/
   FEATURES/OVERVIEW/GUIDE/ROADMAP. (The full checklist of which files carry
   which numbers is the doc-sync discipline; grep the old figures to find every
   occurrence.)
5. **Re-run the benchmarks** — always, not just when a kernel *looks* like it
   moved: a perf regression can hide anywhere, and the release is exactly when to
   catch it (v0.9.1 shipped an O(n²) `~=` regression that only a benchmark run
   surfaced). Run both harnesses and update [BENCHMARKS.md](BENCHMARKS.md):
   ```sh
   build/rakupp tools/run-bench.raku        # interp / --exe / Rakudo kernels
   build/rakupp tools/run-optbench.raku     # --exe vs --exe -O
   ```
   Refresh both comparison tables, the `-O` table, the short-version bullets, the
   prose speed-ups, and the dated footer snapshot. If a number went the wrong way,
   fix the code before tagging — don't just record the regression.
6. **Push the commits FIRST, then tag** — `git push && git tag vX.Y.Z && git push --tags`.
   Order matters, and getting it wrong is expensive: a tag pushed ahead of its
   commits builds a release from whatever the branch held at that moment, and
   because **`releases/latest` follows publication TIME rather than version
   order**, a wrongly-published release keeps the `Latest` flag even after its
   tag is deleted — and `Latest` is what the Homebrew formula and the
   `setup-rakupp` Action install. Deleting the tag is not enough;
   delete the *release* (`gh release delete vX.Y.Z`) and confirm with
   `gh release list` that the flag moved. The
   [`release.yml`](../../.github/workflows/release.yml) CI then builds the
   binaries for macOS (universal), Linux (static), and Windows (MSVC + MinGW),
   **and** the `wasm` job builds `rakujs-<tag>.zip` (playground bundle) and the
   showcase bundle, attaching all of them to the GitHub Release. No manual
   binary building is needed.
7. **Bump the Homebrew formula** — in the [ash/homebrew-rakupp](https://github.com/ash/homebrew-rakupp)
   repo (`Formula/rakupp.rb`), after the Release CI (Step A.6) has published the
   assets. The formula pins the version in **three** places — all must move together:
   - top-level `url` → `…/archive/refs/tags/vX.Y.Z.tar.gz` + its `sha256`
     (the **source** tarball, used by the Linux/Intel build-from-source path);
   - the `on_macos` block's `url` → `…/releases/download/vX.Y.Z/rakupp-macos-universal.tar.gz`,
     its `sha256`, and `version "X.Y.Z"` (the **prebuilt** Apple-Silicon binary).

   Compute each hash straight from the published asset, e.g.:
   ```sh
   curl -sL https://github.com/ash/rakupp/archive/refs/tags/vX.Y.Z.tar.gz | shasum -a 256
   curl -sL https://github.com/ash/rakupp/releases/download/vX.Y.Z/rakupp-macos-universal.tar.gz | shasum -a 256
   ```
   Then `brew install --build-from-source rakupp` and `brew test rakupp` to
   verify before committing and pushing the tap. (The `head "…"` line needs no
   change — `--HEAD` always tracks `main`.)

### B. Regenerate the WebAssembly and update raku.online

This repo's CI attaches a wasm zip to the Release, but the **live playground is
published from the `ash/raku.online` repo**, whose own Pages workflow serves
`www/` — so the artifacts have to be rebuilt here and copied there by hand. The
publish itself is that repo's push, not anything in this one.

1. **Build native rakupp first** (Step A already did this) — `build.sh` uses it
   to regenerate `examples.js` from `examples/*.raku`. It searches
   `build/rakupp`, `build-arm64/rakupp` and `./rakupp`, and now prefers the
   first whose architecture matches the host, falling back to the first that
   exists — so a stale x86_64 `build/` beside a native `build-arm64/` no longer
   shadows it. Pass the binary explicitly anyway, or verify the line it prints:
   ```sh
   RAKUPP=build-arm64/rakupp rakujs/build.sh     # or: check "==> generating examples.js with …"
   ```
2. **Build the wasm** — from this repo:
   ```sh
   rakujs/build.sh          # → rakujs/playground/rakujs.{js,wasm} + examples.js
   ```
   (Bootstraps Emscripten into `rakujs/emsdk/` on first run; `-Oz` release build.
   The version string is baked from `CMakeLists.txt`, so Step A.1 must precede this.)
3. **Copy the built artifacts into the site** — into the `raku.online`
   checkout: `rakujs.js` and `rakujs.wasm` into `www/`, `examples.js` into
   `www/play/` (always), plus `worker.js` into `www/play/` **only if** it
   changed upstream in `rakujs/playground/` (raku.online keeps its own branded
   `www/play/index.html`).
4. **Stamp the cache tag** — from the `raku.online` checkout:
   ```sh
   ./build.sh
   ```
   Its `stamp_cache_tag` writes the **content-hash `?v=` tag** over every
   versioned engine asset, so browsers refetch the new wasm instead of serving
   the old one from cache. It runs on every build, so what is committed is
   already what gets served. (An earlier `deploy.sh` did this and also rsynced
   to an sshfs mount; it is gone, and the mount never published anything — see
   below.)
5. **Commit and push** the `raku.online` repo. **This is the publish**: the site
   is served by **GitHub Pages** from `www/`, via
   [`.github/workflows/pages.yml`](https://github.com/ash/raku.online/blob/main/.github/workflows/pages.yml),
   which runs on every push to `main`. Copying to the sshfs mount does *not*
   update the live site — `curl -sI https://raku.online/` answers
   `server: GitHub.com`. Verify after the Pages run finishes:
   ```sh
   curl -s https://raku.online/ | grep -o '?v=[0-9a-f]\{8\}' | head -1   # matches the tag build.sh stamped
   ```

### C. Update the spec for the new feature list

The spec uses the engine in **two** places, and they update on different
schedules — worth keeping straight:

- the **live examples** a reader runs in the browser load raku.online's
  `raku.js`, so they inherit the new engine as soon as Step B ships;
- the **build-time verification** runs against whichever binary you point
  `RAKUPP` at when you build locally — so it is the engine you just cut only if
  you say so.

What remains for you here is **content** — documenting features the release
newly supports. The *data* behind the graphs and listings (conformance,
divergences, the Roast map, the dashboard timeline) is a separate step, and it
runs after the tag: see step 6 of [dev/RELEASING.md](../dev/RELEASING.md).

1. **Author/update feature pages** — one Markdown-ish file per feature under
   the spec site's `sites/spec/src/pages/<category>/<slug>.md` (categories: `literals`,
   `operators`, `types`, `variables`, `control`, `subs`, `methods`, `builtins`,
   `regexes`, `phasers`, `concurrency`). Give each a ```` ```raku ```` example and,
   where deterministic, a matching ```` ```output ```` block — the build verifies
   these against the real interpreter. Update `status:` (`full`/`partial`/
   `divergent`/`ni`) for features whose support level changed.
2. **Build + verify locally** — from `sites/spec/` in the raku.online checkout:
   ```sh
   rakupp build.raku --clean --verify     # every example run through rakupp
   rakupp rules.raku                      # the /rules sub-site
   ```
   Every example is executed through rakupp (and the Rakudo oracle, if
   `ORACLE=rakudo`); **any drift fails the build**, so the spec can never
   contradict the shipped interpreter.
3. **Assemble and publish** — from the root of the raku.online checkout:
   ```sh
   ./build.sh spec        # sites/spec -> www/spec
   ```
   then commit `www/` **together with** `sites/spec/`, and push. **That is the
   publish**: Pages serves `www/` verbatim and builds nothing, so a commit of the
   sources alone changes nothing a visitor sees. This is the one mistake the
   split between `sites/` and `www/` invites.

**The tour** ([ash/raku.online `sites/tour`](https://github.com/ash/raku.online/tree/main/sites/tour))
works exactly the same way — `./build.sh tour`, commit `www/`, push — and
re-verifies every lesson against your `RAKUPP` as it builds. After a release with
no content change, rebuild it once anyway so the lessons are re-verified against
the new interpreter. `./build.sh` with no argument does the whole site.

(The in-browser engine updates with raku.online, same as the spec.)

**The drills** are the tour's counterpart — the tour shows, the drills ask —
and they are the one sub-site that is *not* generated: the question bank
(`www/drills/data/drills.js`) and the page's own JS/CSS are edited in place
under `www/drills/`. So there is no `--verify` pass to catch a question whose
`expect` block the new release changed; a release that alters user-visible
output means re-checking the `fill` questions by playing through the levels.
The build still matters, though: `./build.sh` hashes the drills' own JS, CSS
and data into a separate `?v=` tag (they change independently of the engine),
so **editing the bank without re-running `./build.sh` leaves returning visitors
on the cached old questions**. Commit `www/` and push, as ever.

**The book** (Raku Behind the Docs, [ash/raku-behind-the-docs](https://github.com/ash/raku-behind-the-docs))
is built and verified in its own checkout, because its build needs both
engines: every example runs on Rakudo, and any difference from the page fails
the build. A new Raku++ changes only the notes beside the examples (and the
divergence report), never the book's text:

```sh
# in the book's checkout
rakupp build.raku --verify                     # new or changed examples on both engines
rakupp build.raku --verify --report=<raku++>/docs/dev/findings/behind-the-docs/raku-divergences.md
# in the raku.online checkout
./build.sh deep                                # the book's out/ -> www/deep
```

then commit `www/` and push. While chapters are still being written, build a
clean copy of the finished ones into a separate directory with
`--out=DIR --exclude=<slugs>` and run `RAKU_DEEP=<DIR's parent> ./build.sh deep`,
so no half-written page is copied.

**The examples and the showcase** are the two sections whose *content* lives in
this repo — [`examples/`](../../examples), [`showcase/`](../../showcase) and
[`live/`](../../live) — and is synced into the raku.online checkout rather than
read from here at build time, so the site stays buildable on its own. When a
program or README changes here:

```sh
# in the raku.online checkout
sites/examples/sync.sh   ~/raku++      # programs + README
sites/showcase/sync.sh   ~/raku++      # showcase/ + live/ READMEs + live/ADOPTIONS.md (skips raytracer)
( cd sites/examples && rakupp build.raku --capture --oracle=rakudo ) # re-run every program
./build.sh examples && ./build.sh showcase
```

then commit `sites/` **together with** `www/`, and push. `--capture` executes
every example under the native interpreter and stores what it printed; with
`--oracle=rakudo` it fails on any byte difference under Rakudo (the one
random-soup program, `life`, is exempt). An ordinary `./build.sh` never runs
the programs — it renders the committed captures, so a page can never show
output the program did not produce. The live editors on the example pages load
the site's own `raku.js`, so they inherit a new engine with Step B like every
other section.

### D. Differential-check against raku-corpus

Optional but recommended: run the new binary over
[raku-corpus](https://github.com/ash/raku-corpus) to catch real-world
regressions that Roast's unit granularity misses. This is a test pass, not a
deploy — nothing to publish, just a signal before (or right after) tagging.

**raku-eye already does this every Monday**, so the question at release time is
narrower: has the Eye run since the commits you are about to tag? Check
[eye.raku.online](https://eye.raku.online/) — the corpus line should hold or
climb and the regression box should be empty. If the release lands mid-week,
either run the corpus leg by hand as above or trigger the Eye off-schedule:

```sh
gh workflow run weekly --repo ash/raku-eye
```

That is a measurement, not a publish decision: the Eye records the number that
came out, so a bad week appears in the ledger either way.

### E. Fire Rakugrid and record the point

[Rakugrid](https://github.com/ash/rakugrid) asks the question Roast does not:
Roast tells you whether an implementation *is* Raku; Rakugrid tells you whether
it survives contact with real programs. It exists because Raku++ passed the
large majority of Roast's assertions and still could not run ordinary programs
without hitting hundreds of bugs — every test in it records the bug, corpus
program, module or documented rule it came from.

Two facts about it drive how a release uses it:

- **Rakudo is the oracle, not the arbiter.** Each test stores what Rakudo
  actually did (`oracle:`) next to what we assert (`expect:`). Usually they
  agree. Where they do not, the test carries a signed ruling with a rationale
  and a date, and **a divergence without one fails the build** — so `rakugrid
  check` is the gate, not `fire`'s pass count. Divergence from Rakudo is always
  available here; it is never silent.
- **The generators run on rakupp.** Every `.grid` file in the repository was
  produced by the interpreter this repo builds, so regenerating is itself a
  test of the new binary — on a workload that is nothing like Roast.

From a [Rakugrid](https://github.com/ash/rakugrid) checkout:

```sh
rakupp bin/rakugrid stats                                   # atoms / tests / rulings
rakupp bin/rakugrid fire --engine=/path/to/new/rakupp       # TAP; last line is the counts
rakupp bin/rakugrid check                                   # no unsigned divergences
rakupp bin/rakugrid diverge                                 # where the engines disagree, clustered
```

Then **append one row** to [dev/rakugrid-history.tsv](../dev/rakugrid-history.tsv)
in this repo — `date, commit, ran, failed, parked, roast_pass, roast_files,
note`, one tab between each, appended and never rewritten. Read its header
before adding a point; the two traps it records are worth repeating:

- `ran` and `parked` move only when Rakugrid itself grows or a ruling is
  signed, so a drop in `failed` **between two rows with the same `ran`** is
  engine progress and nothing else. When `ran` changes, the rows either side
  are **not comparable** — start a fresh comparison rather than drawing a line
  across the step.
- the `roast_pass` column carries real timeout noise (up to ~1,400 assertions
  in a single run, since one file is 2,282 assertions on its own). Treat
  anything inside a ~40-assertion band as unchanged and gate on the **per-file**
  diff, not on that column.

Two charts draw this file. `sites/grid/src/site.raku` reads this very path at
build time and the [/grid](https://raku.online/grid/) home charts it, so a row
appended here reaches that page at the next build. The spec dashboard's
Rakugrid chart takes it at the release-time run of
`sites/spec/tools/gen-dashboard.raku`, which draws each stretch of one `ran`
as a line of its own. Keep appending: the series is the point, and a gap in
the rows is a gap in both charts.

### F. Explore with Rakumap

[Rakumap](https://github.com/ash/rakumap) searches for behaviour that is not yet
represented by a known Rakugrid cell. It produces deterministic programs from
domain-specific generators, runs both implementations as bounded child
processes, repeats differences to reject noise, and stores each stable result
as a replayable dossier. A dossier is evidence, not a ruling: confirm the
language requirement before turning it into a Raku++ regression or Rakugrid
atom.

Rakumap itself must run under Raku++. From its checkout,
use the new binary as both host and candidate while
Rakudo remains only the observed oracle child:

```sh
/path/to/new/rakupp -Ilib bin/rakumap generate \
  --generator=all --seed=1 --cases=100 --out=out/generated

/path/to/new/rakupp -Ilib bin/rakumap explore \
  --generator=all --seed=1 --cases=1000 --repeat=3 \
  --oracle=rakudo --candidate=/path/to/new/rakupp --out=out/release-candidate
```

Bulk output stays in the ignored `out/` directory. Preserve only useful,
stable findings in Rakumap's `fixtures/findings/`; confirmed cases then move to
the permanent suite that owns the result. Rakumap currently implements the
`numeric`, `containers`, `signatures`, `unicode`, `regex`, `control`,
`operators`, `types`, `variables`, `subs`, `methods`, `builtins`, `literals`,
`phasers`, bounded `concurrency`, and intentional `invalid` diagnostic domains.
Campaigns record engine identities, resume from atomic seed records, cluster and
automatically shrink stable findings, classify sanitizer reports, and export
Raku++ regression or Rakugrid interchange artifacts. In this command,
`--generator=all` means all generators available in that checkout—not every
Raku language domain promised by its roadmap.

### G. Run Rakuglaze

[Rakuglaze](https://github.com/ash/rakuglaze) asks whether the code module
authors actually publish still works. Each snippet is a construct taken from a
real module — its `from:` line names the dist, version, file and line — reduced
until it runs with no module installed. That makes it the quick stand-in for the
ecosystem sweep: the sweep installs and tests whole dists and takes hours;
Rakuglaze runs in seconds, so it belongs after every engine change, next to
Roast, not only at release time.

It is run the way `tools/run-roast.raku` is: the interpreter that runs the
script is the engine under test, and bare arguments filter. From a
[Rakuglaze](https://github.com/ash/rakuglaze) checkout:

```sh
/path/to/new/rakupp bin/rakuglaze             # every snippet; failures, then a table per area
/path/to/new/rakupp bin/rakuglaze -v hashes   # one area, with expected/got for each failure
/path/to/new/rakupp bin/rakuglaze -j2         # two engine processes instead of every core
```

A failure names the snippet and its file and line, and the snippet's `from:`
line points at the module line it came from, so it arrives already reduced.
Expected output is recorded by Rakudo (`rakudo bin/rakuglaze --oracle`); a
snippet whose expectation was ruled against Rakudo carries `ruled:` with the
reason. New snippets come from `tools/mine.raku`, which ranks constructs by how
many dists use them and finds real uses of each.

### H. Run FatRoast

[FatRoast](https://github.com/ash/fatroast) asks whether a feature Roast
checks in ASCII still works when it meets other input. Roast's tests are
mostly ASCII, with Latin names and Texas operators; FatRoast rewrites the
same files — the letters in string literals through a palette (`latin1`,
`cyrillic`, `cjk`, `hangul`, `astral`, `marks`, or `mixed`, each letter from
the next), declared names through the same palettes, `<=` as `≤` — and leaves
every expectation as Roast's authors wrote it. Its first samples found Raku++
defects the plain files do not show: binding and typed declarations with
non-ASCII names, and regex interpolation of a non-ASCII variable.

Two facts about it drive how to read it:

- **Its edits are placed by this repo's highlighter.** FatRoast runs under
  rakupp and edits each file through the spans of `rakupp --highlight
  --html`; a file whose tokens do not reassemble it exactly is skipped (one
  of Roast's 1,425 is: `S15-unicode-information/uniprop.t`). A change to
  `src/Highlight.cpp` is therefore a change to what FatRoast writes: run its
  tests under the new binary, and when the change moves token boundaries,
  regenerate `fat/` with `fatten` and read the diff.
- **A fattened test may fail on every engine.** A sort over `mixed`-palette
  strings is no longer sorted. A transform has to keep the file valid, not
  passing, so a part's pass count says little alone; the question is what
  was lost against plain Roast, and whether two engines agree.

The fattened trees for one Roast revision are committed in FatRoast's
[`fat/`](https://github.com/ash/fatroast/tree/main/fat) — Roast's raw files,
`#?` directives kept, so Raku++ applies them itself and a foreign engine gets
run-roast's `fudge`. From this repo, with FatRoast checked out at
`$FATROAST` (default `~/fatroast`) and Roast at `$ROAST` (default
`~/roast`):

```sh
nice build/rakupp tools/run-fatroast.raku -j2                              # every tree, plain Roast as the baseline part
nice build/rakupp tools/run-fatroast.raku -j2 --engine=build/rakupp,rakudo # two engines, outcomes compared
build/rakupp tools/run-fatroast.raku --parts=roast,ops-v1 S03-operators    # one case, one chapter
build/rakupp tools/run-fatroast.raku --help                                # the cases and their file counts
```

Each part runs from an overlay of the Roast checkout (at `$FATROAST_OVERLAY`,
default `~/roast-fat`) with the tree laid over it, restored before every
engine's run; it warns when the Roast checkout is not the revision
`fat/README.md` names. Read `OVERLAY/lists/PART.ENGINE.lost`, the files that
fully pass in Roast and not fattened, and with two engines
`PART.A-vs-B.diff`: `fat` where the engines agree on the plain Roast file,
`base` where they disagree there too.

For test-by-test verdicts and a reproducer, run the campaign from a FatRoast
checkout; Rakudo is the oracle, and each divergence the fat caused is
delta-debugged to the edits it needs and kept as a dossier with its `min.t`:

```sh
rakupp bin/fatroast run --roast=/path/to/roast --transform=all --per=5 \
    --oracle=rakudo --candidate=/path/to/new/rakupp --jobs=2
```

As with Rakumap, a finding is a lead: reproduce it outside FatRoast against
Rakudo before it becomes a Raku++ regression test. Results so far are in its
[docs/RESULTS.md](https://github.com/ash/fatroast/blob/main/docs/RESULTS.md).

### I. Run RakuLaws

[RakuLaws](https://github.com/ash/RakuLaws) asks whether a rule holds for values
nobody chose. Run it after a change to a built-in type, an operator or
dispatch, and before a release. From its checkout:

```sh
/path/to/new/rakupp run.raku --seed=20261219              # every law, about 3 minutes
/path/to/new/rakupp run.raku S32-num -v --seed=20261219   # one section, with what each broken law got
/path/to/new/rakupp run.raku S32-num --seed=20261219 --reference=/path/to/rakudo
```

Always give a seed: without one every run tries new values, so two runs do not
compare. Raku++ does not pass every law. On 2026-12-20, with the seed above, it
broke 1,141 and Rakudo 2026.11 broke 580, about 290 of them the same ones. Compare
with the run before the change, and look first at laws that Rakudo keeps. A few
laws meet hash order or thread timing, so a handful may move by themselves; run
the suite on a quiet machine.

### J. Run raku-bench

[raku-bench](https://github.com/ash/raku-bench) says how Raku++ stands beside the
other implementations. It runs by hand. Copy `engines.example.conf` to
`engines.conf`, put in the paths of the engines, and from its checkout:

```sh
rakupp bench.raku fieldwork --rounds=3     # one suite, on every engine
rakupp report.raku                         # the newest results, as Markdown
```

The other suites are `rakupp-kernels`, `mutsu-kernels`, `roast`, `rakulaws`,
`rakupp-tests` and `mutsu-tests`. The engine under test is the one in
`engines.conf`, not the one that runs the script. Its Roast figures are lower
than those in [ROAST.md](ROAST.md), because there no test is excused. Take times on a
quiet machine; on a busy one read the instructions.

---

## Quick reference

| I changed… | …so I must |
|---|---|
| the interpreter (`src/`) | bump `CMakeLists.txt`, re-gate Roast, rebuild wasm (**B**), redeploy raku.online (**B**) — the spec then picks up the engine for free |
| example programs (`examples/`) | rebuild wasm so `examples.js` regenerates (**B.2**), redeploy raku.online (**B**) — and resync the gallery: `sites/examples/sync.sh`, `rakupp build.raku --capture --oracle=raku`, `./build.sh examples`, commit `www/` (**C**) |
| a showcase or live README (`showcase/`, `live/`, `live/ADOPTIONS.md`) | `sites/showcase/sync.sh` + `./build.sh showcase` in the raku.online checkout, commit `sites/` + `www/`, push (**C**) — the same two commands also rebuild the [/in-use](https://raku.online/in-use/) hub and its adoptions list |
| the playground UI (`rakujs/playground/`) | copy the changed file into `raku.online/www/` and redeploy (**B.3–4**) |
| a feature's support level or a new feature | write/update its spec page and redeploy the spec (**C**) |
| a tour lesson | `./build.sh tour` in the raku.online checkout, commit `www/`, push (**C**) |
| a chapter of Raku Behind the Docs | `rakupp build.raku --verify` in the book's checkout, then `./build.sh deep` in the raku.online checkout, commit `www/`, push (**C**) |
| a drills question | edit `www/drills/data/drills.js` in the raku.online checkout, re-run `./build.sh` so the drills' `?v=` tag moves, commit `www/`, push (**C**) |
| stat numbers (Roast) | refresh the docs per the doc-sync checklist (**A.4**) |
| a sweep tool (`tools/pwc-sweep.raku`, `tools/run-bench.raku`, `tools/eco-fresh/`) | push it to `main` before the next Monday — raku-eye runs the tools from `main`, so an unpushed change is a failed run (**D**) |
| the interpreter, and you want the behavioural delta rather than a pass count | fire Rakugrid against the new binary, `rakugrid check` for unsigned divergences, append one row to [dev/rakugrid-history.tsv](../dev/rakugrid-history.tsv) (**E**) |
| a Rakugrid atom, generator or ruling | regenerate with rakupp in the rakugrid checkout, commit there; the next `ran` step makes the history rows either side non-comparable (**E**) |
| the interpreter, and you want its standing against the book's verified examples | `rakupp build.raku --verify --report=<raku++>/docs/dev/findings/behind-the-docs/raku-divergences.md` in the book's checkout; each example Raku++ gets wrong is listed with both outputs (**C**) |
| the interpreter, and you want to search beyond known tests | run a bounded Rakumap `--generator=all` campaign with the new binary as host and candidate; inspect stable dossiers before promoting any result (**F**) |
| a Rakumap generator or comparator | run its fixed-seed tests under rakupp, then regenerate only its committed fixture corpus in the Rakumap checkout (**F**) |
| the interpreter, and you want to know whether real modules' constructs still work | `rakupp bin/rakuglaze` in the rakuglaze checkout, with the new binary running it — seconds, so after every change (**G**) |
| the interpreter, and you want to know whether Roast's features survive other scripts and Unicode operators | `nice build/rakupp tools/run-fatroast.raku -j2` with FatRoast checked out at `~/fatroast`; read the `.lost` lists, and with `--engine=build/rakupp,rakudo` the `.diff` lists (**H**) |
| a built-in type, an operator or dispatch, and you want to know whether the rule holds beyond the tested values | `rakupp run.raku --seed=20261219` in the RakuLaws checkout, with the new binary running it; compare the broken laws with those before the change (**I**) |
| the interpreter, and you want its standing beside Rakudo, mutsu and microraku | `rakupp bench.raku SUITE --rounds=3`, then `rakupp report.raku`, in the raku-bench checkout (**J**) |
| the highlighter (`src/Highlight.cpp`) | run FatRoast's tests under the new binary — its edits are placed by the highlighter's tokens; if token boundaries moved, regenerate its `fat/` with `fatten` and read the diff (**H**) |
| anything, and you want to know what it broke in the wild | read [eye.raku.online](https://eye.raku.online/) — the week's regressions and the ranked mismatch clusters are the fix-session worklist (**D**) |
| the interpreter, at release time | re-run both benchmark harnesses and update BENCHMARKS.md — every release, not just when a kernel looks moved (**A.5**) |
| cut a new version tag | bump the three pins in the Homebrew formula once CI has published the assets (**A.7**); rebuild the tour so its lessons re-verify on the new binary (**C**); republish the site data (**[RELEASING.md](../dev/RELEASING.md) step 6**) |
