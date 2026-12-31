# Milestones

A running timeline of the headline moments in Raku++'s development — the dates,
the numbers, and what landed. This is the quick-reference companion to the
narrative in [LONGREAD.md](../../LONGREAD.md) (the round-by-round story) and
[JOURNEY.md](../dev/JOURNEY.md) (the method and principles). The
forward-looking counterpart — what each major version *set out* to do, and
the plan for the next one — is [VERSIONS.md](../dev/plans/VERSIONS.md). For
how Roast reached 100%, see [100.md](../dev/plans/100.md).

Every figure here is measured, not projected; the methodology is in
[COUNTING.md](COUNTING.md).

## At a glance

| Date | Release | Headline |
|---|---|---|
| 2026-07-02 | — | Initial commit: a Raku interpreter **and** native compiler in C++ |
| 2026-07-10 | **v0.1.0** | ~300 Roast files passing; Homebrew tap |
| 2026-07-14 | — | **Raku.js** — the same interpreter in the browser via WebAssembly |
| 2026-07-16 | **v0.7.1** | NativeCall FFI (dlsym, no libffi); browser showcases |
| 2026-07-19 | **v0.9.0** | the satellite sites take shape (playground, examples) |
| 2026-07-22 | **v1.0.0** | **90% of declared Roast** (194,496 / 216,066); ~39% of files fully pass |
| 2026-07-24 | **v1.1.0** | **100% of S15 (Unicode) assertions** (91,752 / 91,752) |
| 2026-07-26 | **v1.2.0** | **835 documentation examples byte-identical to Rakudo** (from 596) |
| 2026-07-28 | **v1.2.5** | **936 documentation examples byte-identical** (from 835); semantic-duplication audit begins |
| 2026-07-28 | **v1.2.6** | Proc rendering — `say shell(…)` no longer prints its output twice |
| 2026-07-29 | **v1.5.0** | **the measured gap with Rakudo, halved** — 202 → 152 divergences; a performance gate on every release |
| 2026-07-29 | **v1.5.1** | **fib −17.6%** — argument vectors moved not copied; the 9,138-line dispatcher split into four files (CI's GCC job 25m → 1m32s) |
| 2026-07-31 | **v1.5.2** | **a module counts as working only when its own test suite passes** — 630 Roast files, 180 regression tests |
| 2026-08-01 | **v1.7.0** | **node specialization** — the largest single interpreter speed-up since the performance campaign (`$a OP $b` −18.3%); **18 / 59 distributions** pass their own suites (from 11) |
| 2026-08-03 | **v1.8.0** | **other people's code** — `zef` installs and `use` works end to end; `URI` 88 → 222 of 222 on twenty general fixes; TLS runs with certificate verification; a precompiled-parse cache; **32 / 59 distributions** pass their own suites (from 18) |
| 2026-08-07 | **v2.0.0** | **other people's code, honestly counted** — **50 / 59 distributions** pass their own suites (from 32); Pair-form subtests actually RUN (the honest Roast bar: −2,340 vacuous passes, re-earned by real fixes); a nine-pass fresh-eyes review of the whole source; `Supply.interval` is a real timer and `done` is a real control exception |
| 2026-08-08 | **v3.0.0** | **parallel by default, true LTM, and the CLI overhaul** — `start` runs on real threads with no flag (the GIL survives only as `RAKUPP_GIL=1`); longest-token matching done right; the perl one-liner family (`-n`/`-p`/`-a`/`-i`), `--profile` |
| 2026-08-09 | **v3.0.1** | the `Value` string representation replaced under a 3-run measurement discipline; the release procedure itself becomes a documented, gated artifact ([RELEASING.md](../dev/RELEASING.md)) |
| 2026-08-11 | **v3.1.0** | **something you can link against** — the extension ABI (`rakupp_ext.h`, ABI 2: `rk_call`, rooted handles) and the embedding API (`rakupp.h`: `rk_eval`/`rk_run`) share one value vocabulary; `librakupp` ships with a policed export table; Raku.js rides the public API; ten interpreter bugs found by the ABI's own gates |
| 2026-08-11 | **v3.14.0** | **only what the program needs** — `--exe --slim` proves features unused and cuts them: `say "Hello"` 9.83 → **4.86 MB** (−50.6%); a wrong cut throws typed `X::Feature::NotBuilt`, never lies; `list`/`why:`/`verify` introspection; the differential gate (241/270 corpus + 51/60 battery programs byte-identical, 0 different); twelve missing Unicode digit decades and a platform-identity lie fixed on the way |
| 2026-08-20 | **v3.5.0** | **the 6.e language revision** — `use v6.e.PREVIEW` switches 6.e on per compilation unit, so 6.d and 6.e code mix; 630 / 1,462 Roast files |
| 2026-08-20 | **v3.5.1** | the Raku.js build finds its headers — v3.5.0 had shipped without its playground bundle |
| 2026-08-21 | **v3.6.0** | **the Perl 5 lessons** — an insertion-ordered stored-hash table under `Hash` (`hash` kernel 20.5 → 13.1 ms native); 633 / 1,464 files |
| 2026-08-24 | **v3.7.0** | **the whole ecosystem** — all 2,524 zef distributions run through `rakupp test`: **637** pass their own suites |
| 2026-08-27 | **v3.20.0** | **the cooldown** — one implementation of everything, and `fez` installs; 638 / 1,464 files |
| 2026-08-27 | **v3.20.1** | v3.20.0 rebuilt from the commit that bumps the version, so its binaries name it |
| 2026-08-29 | **v3.21.0** | **the state after the changes** — the first of three consolidation releases; 643 / 1,464 files |
| 2026-08-29 | **v3.22.0** | **the instruments, fixed and then proved** — every gate shown to catch a planted defect; 642 / 1,464 files |
| 2026-08-29 | **v3.23.0** | **the re-baseline** — every figure re-measured through the repaired instruments; 643 / 1,464 files |
| 2026-09-01 | **v3.24.0** | **what other people's code asked for** — eight GitHub issues and six distributions that would not install; 646 / 1,464 files |
| 2026-09-03 | **v3.25.0** | **the roots under the top hundred** — the most-depended-on distributions and the 69 beneath them; 651 / 1,464 files |
| 2026-09-08 | **v3.26.0** | **the Grand Review** — all of `src/`, every user-facing document and the Internals book, reviewed; 661 / 1,464 files |
| 2026-09-11 | **v3.27.0** | **Windows becomes a platform** — installers, `$*DISTRO.is-win` answered truthfully, and the code other people wrote; 669 / 1,464 files |
| 2026-09-12 | **v3.28.0** | **RakuAST, a formatter, and Raku in your own language** — RakuAST as a view built on demand, `--fmt`, localized keywords; 670 / 1,464 files |
| 2026-09-17 | **v4.0.0** | **Raku that travels** — modules install without Rakudo and travel inside `--exe` binaries; one C API with bindings for six languages; 676 / 1,464 files, 91.5% of declared tests; 1,006 distributions pass their own suites |
| 2026-09-17 | **v4.0.1** | `::T:U` constrains, it does not capture — a fix-only release, for YAMLish |
| 2026-09-29 | **v5.0.0** | **100.00% of Roast** — 218,421 of 218,422 tests pass without skip/todo, and 1,423 of the 1,424 files of `spectest.data` |
| 2026-09-29 | **v5.0.1** | YAMLish loads, and parses in linear time — a fix-only release |
| 2026-09-30 | **v5.1.0** | **Every file of Roast passes** (1,424 / 1,424, on Roast `1f749e338`) — the interpreter up to 29% faster on sixteen of eighteen kernels, native `int`/`num` semantics, `--cnp` kernels that call and index, `--hints` |
| 2026-10-02 | **v5.2.0** | **Integer and loop kernels** — every benchmark kernel faster interpreted, `fib` by 97% and `loopsum` by 93%; a Value of 80 bytes instead of 128; `cro run`, DBIish from an installed binary, a Docker image; Roast unchanged at 1,424 / 1,424 |
| 2026-10-03 | **v5.2.1** | Cro at full scale, native module bodies in `--exe`, `pip install rakulang` — a patch release; Roast unchanged at 1,424 / 1,424 |
| 2026-10-09 | **v5.3.0** | Unicode 18.0, linear string building, `--sandbox`, spreadsheet formulas — loop kernels over arrays, hashes, Nums and Rats (`arraypush` −86%, `rats` −85%); Roast 1,425 / 1,425 on a Roast that moved to Unicode 18 |
| 2026-10-13 | **v5.4.0** | `.hyper` and `.race` on every core, `use JSON::Native` answered by the engine, loading linear again (#141) and a scaling gate; `rakupp install` takes folders and programs — Roast unchanged at 1,425 / 1,425 |
| 2026-10-13 | **v5.4.1** | `use Data::Native` inside a routine works again without the distribution installed — a patch release; Roast unchanged at 1,425 / 1,425 |
| 2026-10-22 | **v5.5.0** | Reference cycles freed by a backup collector (#151), `rakupp --auto` installs what a program is missing, Alpine/musl archives and NativeCall on i386, decimal-literal float code on the fast tiers — Roast unchanged at 1,425 / 1,425; measured on an Apple M4 standing in for the M3 |
| 2026-11-04 | **v5.6.0** | `--target=arduino` writes a program as an Arduino sketch, `--detect-races` reports data races between threads, a program runs from a URL, native-typed code compiles at the untyped code's speed (`exprnext` −99%, `strscan` −94%) — Roast unchanged at 1,425 / 1,425, now 219,395 tests: v5.5.0's 1,425 were 1,424, one file passed by a harness fault |
| 2026-11-04 | **v5.6.1** | v5.6.2's source under a tag cut before the version bump, so its binaries, wheels and Raku.js engine call themselves 5.6.0 — superseded by v5.6.2 |
| 2026-11-05 | **v5.6.2** | v5.6.1, correctly named: an `is copy` parameter takes a constant (#218), `--cnp` keeps a method's writes to its invocant (#219), and the Raku.js archives v5.6.0 lacked — a patch release; Roast not re-run |
| 2026-11-06 | **v5.6.3** | `--target=arduino` sketches the Arduino IDE compiles, carrying only the helpers they call; objects, hashes and Rats take less memory; a metaop and `~` meet the program's own operator — a technical release from `main`; Roast and perf not re-run |
| 2026-11-11 | **v5.7.0** | A `Value` of 32 bytes where it was 80; an untyped array of Ints or Nums kept as machine words; `--doc-links` links a program to its documentation; `use Arduino::WiFi` on the Uno R4 WiFi; natives ranked in multi dispatch as Rakudo ranks them — Roast 1,425 / 1,425 on a Roast three commits on; benchmarks not re-run |
| 2026-11-12 | **v5.8.0** | `--exe` gives the interpreter's answer on all 1,573 programs of `examples/` and `t/regression/`, held there by `t/exe/parity.raku`; twenty-two reported issues fixed — a quick release; Roast 1,425 / 1,425 files, its tests not re-counted; benchmarks not re-run |
| 2026-11-17 | **v5.9.0** | Rakudo's 3,222 issues classified and 2,017 run under both engines, then twelve batches of fixes (1,264 → 1,368 of 1,777 snippets answering as Rakudo does); `--target=microbit` for the BBC micro:bit V2; JSON Lines in JSON::Native — Roast 1,425 / 1,425 files and 219,395 / 219,395 tests, three runs alike |
| 2026-11-19 | **v5.10.0** | A loop that makes, reads and changes objects of a plain class runs in the loop kernel, each attribute in a frame slot (`objects-steady` 1.42 s → 23 ms; Rakudo 2026.09 0.91 s); method calls, attribute reads, construction and `where` multis at Rakudo's steady-state time or under; `--exe` compiles an EVAL of a literal natively — Roast 1,425 / 1,425 files and 219,395 / 219,395 tests, one run |
| 2026-11-23 | **v5.11.0** | `--exe` compiles a class declared in a routine or block, allomorph literals and seven more constructs (577 of Roast's 1,425 files native, from 545) and gives the interpreter's answer in more than a dozen more places; `is export` names are JavaScript globals; `Duration(120)` and the other built-in coercer calls — Roast 1,425 / 1,425 files and 219,395 / 219,395 tests, one run |
| 2026-12-09 | **v5.12.0** | `rakupp deps` and `rakupp info`; `--rat` runs a program on Nums or keeps it exact; big Ints multiplied by number-theoretic transform (`[*] 1..1_000_000` in 0.12 s); `map`, `grep` and their views run as they are read; work on 39 reported issues; release archives with the version in their names — Roast 1,425 / 1,425 files and 219,395 / 219,395 tests at `cf28a323c`, one run |
| 2026-12-24 | **v5.13.0** | macOS and Linux downloads built with a profile (seven ordinary programs 18–22% faster); calls, methods, regexes and compiled objects in fewer instructions; the compiled grammar matcher by default; `rakupp install --to=site` for every user of a machine; `--jit` removed; answers corrected from RakuLaws and 36 reported issues — Roast 1,425 / 1,425 files and 219,402 / 219,402 tests at `f0516eb8a`, one run |
| 2027-01-01 | **v6.0.0** | All 30 performance-gate kernels under Rakudo 2026.12's time on an Apple M4; loops with method, multi and sub calls compiled whole (13–35× faster than v5.13.0); big-number division, bases, `expmod` and `is-prime` on fast algorithms; Num and Complex loops on machine numbers; typed places checked whatever stores into them; 24 modules that v5.12.0 and v5.13.0 had broken work again; a release is public only when every file is there — Roast 1,425 / 1,425 files and 219,402 / 219,402 tests at `f0516eb8a`, one run with 30 seconds a file |

**By the numbers:** v0.1.0 → v2.0.0 in 36 days (2026-07-02 to 2026-08-07).

---

## The first burst — a working implementation (Jul 2–10)

The initial commit already carried a hand-written lexer, a recursive-descent
parser with a Pratt expression core, a tree-walking evaluator, **and** a native
code generator (`--exe`). From there the loop was: pick a failing
[Roast](ROAST.md) file, make it pass, repeat.

- **Jul 6** — ~254 Roast files; 6.e features (hyperslices, `HyperWhatever`),
  proto-token multi variants, `unit class/role/grammar`, S19 (command-line) to 100%.
- **Jul 7** — `--cpp` (print the C++ that `--exe` generates) and `-O` optimizer
  levels; S05-substitution closed; ~277 files.
- **Jul 8–9** — S16 (I/O) work to ~291 files; parameterized native containers;
  `augment` on built-in types; **NativeCall** — `is native` C FFI via `dlsym`,
  no libffi. [COUNTING.md](COUNTING.md) lands to fix the methodology (~57% of all
  declared tests, ~20% of files at the time).
- **Jul 10** — **v0.1.0**, ~300 files. Homebrew tap (`brew install ash/rakupp/rakupp`).

## Reach and surface — the browser and the ecosystem around it (Jul 10–20)

The interpreter grew a second life beyond the terminal.

- **Jul 13** — **v0.5.0 / v0.5.1**.
- **Jul 14** — **Raku.js**: `src/` compiled to WebAssembly with Emscripten — the
  exact same semantics running client-side, no server. An in-page playground
  (editor + live output) with the `examples/` built in.
- **Jul 16** — **v0.7.1**. Raku.js measured against native (clean-host wasm tax
  1.3–6.8×); browser showcases; `Str.succ`/`.pred` across Unicode scripts.
- **Jul 19–20** — **v0.9.0 / v0.9.1**. The playground gains the language
  showcases (Lisp/Forth/JS interpreters written in Raku), stdin, and shareable
  URLs — the seed of [raku.online](https://raku.online/).

## The 90% campaign → v1.0.0 (Jul 21–22)

A concentrated two-day push, driven entirely by the Roast tail: typed exception
diagnostics (matching Rakudo's exact `X::` types and messages), no-TAP unlocks
(parse fixes that revive whole files), `RUN-MAIN`, declarator pod, Unicode quote
families, `Set`/`Bag` completeness, and dozens more.

- **Jul 22** — **v1.0.0: 90% of declared Roast** — **194,496 / 216,066**
  assertions; **~39% of files fully pass** (the strict all-or-nothing bar). The
  language was proven; what remained was the ecosystem.

## v1.1.0 — 100% Unicode (Jul 24)

A pause in the module work to close S15 (Unicode / strings / NFG) completely.

- Full UCD case mapping (`uc`/`lc`/`tc`/`fc`), NFG-aware at the grapheme level;
  grapheme-level regex; complete `uniprop`; UTF-16/UTF-32 decode.
- **S15 at 100% of assertions — 91,752 / 91,752**, 80/82 files. (The lone
  holdout, `concat-stable.t`, is a performance timeout, not a correctness gap.)
- The complete case tables lifted string-heavy tests suite-wide: **576 → 598
  files fully passing, 194,506 → 194,904 assertions**, no regressions. See
  [UNICODE.md](../guide/UNICODE.md).

## Conformance, then speed — v1.2.0 → v1.5.1 (Jul 26–29)

Two measured campaigns back to back, each with its own yardstick.

- **Documentation conformance (v1.2.0 → v1.2.5).** Every runnable example in the
  official docs, executed on both engines and classified three ways: **596 → 835
  → 936 byte-identical**. The sweep also started the semantic-duplication audit —
  the same rule implemented twice in the C++ source, diverging.
- **Jul 29 — v1.5.0: the measured gap with Rakudo, halved.** 202 → 152
  divergences across the documentation sweep and the operator behaviour matrix
  (833 expressions over 121 operators). The other half of the release was
  turning properties we care about into **gates that fail a release** rather than
  numbers someone has to remember to check — performance among them.
- **Jul 29 — v1.5.1: no behaviour change at all**, Roast byte-for-byte identical
  before and after. Five candidates ranked from a profile; three landed, one was
  measured and abandoned, one measured and never attempted (**fib −17.6%**, from
  moving a call's argument vector instead of copying it). The 9,138-line
  dispatcher split into four files took CI's GCC job from 25m to 1m32s.

## The road to modules — v2.0 (Jul 22 → ongoing)

The current campaign: **run the programs people actually write — the ones that
`use` ecosystem modules installed by zef.** Raku++ already reads the same store
zef populates (see [MODULES.md](../guide/MODULES.md)); the goal is breadth and depth.

- The `nqp::` compatibility subset (zero-cost when unused) unblocks modules that
  lean on it; package version adverbs (`module M:ver<…>`) parse, unblocking
  JSON::Fast and friends.
- **Jul 24 — a live `HTTP/1.1 200 OK` over TLS**, through `IO::Socket::Async::SSL`
  and the system OpenSSL on Raku++'s own NativeCall. "Get HTTPS working" was
  never one feature: it was a chain of ~13 independent bugs, each hidden behind
  the last, and nearly every one a *general* correctness bug — the Roast numbers
  went up the whole way. The story is in [HTTPS.md](../guide/HTTPS.md).
- Real modules load and run today — JSON::Fast, URI, Terminal::ANSIColor, … —
  and the top-50 working set is being worked tier by tier (loads clean → usage
  matches Rakudo → own test suite passes). Progress and triage live in
  [V2-MODULES-PLAN.md](../dev/ecosystem/V2-MODULES-PLAN.md).
- **Jul 31 — v1.5.2 changed the standard.** A module counts as working only when
  **its own test suite passes** — the files zef runs at install time — instead of
  a one-line API probe. Encode, Trap, File::Temp and Digest::MD5 cleared the new
  bar, and every fix behind them was a general interpreter fix (`is raw`
  write-back, `CALL-ME` by name, `open :rw/:exclusive/:update`, a module's `END`
  at process end), not a module accommodation.
- **Aug 1 — v1.7.0: 11 → 18 of 59 distributions** past that bar, on ten more
  general fixes (`$*ARGFILES`, `method FALLBACK`, `.resolve`, `symlink`/`link`,
  the `X::IO` family, one-level slice assignment). The same release added
  **node specialization** — the interpreter recognises the four syntactic shapes
  hot loops are made of and takes a path that skips what the general case must
  do: `$a OP $b` −18.3%, `fib` −11.7%, against a control kernel that does not
  move. Only the shape is cached, never the variable or its value.
- **Aug 3 — v1.8.0: 18 → 32 of 59 distributions**, the largest move the number
  has made. `URI` went 88 → 222 of 222 assertions in a day on twenty general
  fixes with not one line of `URI` touched; `XML` and `YAMLish` reached
  `zef test`; and the parser stopped being blind to installed modules, which had
  meant a zef-installed module contributed none of its operators. Three fixes
  found running `IO::Socket::Async::SSL` gave TLS with certificate verification —
  none of them about TLS. Modules are also parsed once now and cached as ASTs
  (38% off `use XML` plus a mainline), and `--exe`/`--aot`/`--bundle` carry the
  modules they use, so a compiled binary runs with the module tree deleted.
- **The stretch flagship landed: `zef` itself runs under rakupp**, and its
  install writes a real repository entry, so `install` → `use` works end to end.
- **Aug 7 — v2.0.0: 32 → 50 of 59 distributions, on an honest bar.** The
  release-defining move was subtractive: Pair-form subtests (`subtest "…" =>
  {…}` — most of the suite's) had never run their bodies and auto-passed;
  making them run cost 2,340 vacuous passes and 39 "fully passing" files, and
  the campaign then re-earned the total with real fixes — Cro::HTTP, DBIish,
  HTTP::UserAgent and the rest of the top-50 among them. A nine-pass
  fresh-eyes review of the whole hand-written source closed the cycle:
  ~170 lines of dead dispatch arms out, four oracle-verified parser
  divergences and six compiler-only ones fixed, `Supply.interval` became a
  real timer, and `done` a real control exception.

## v3 — the language grows up operationally (Aug 8–11)

- **Aug 8 — v3.0.0: parallel by default and true LTM.** The two deepest
  architecture items on the v3 list landed together: `start` blocks run on
  real OS threads with no opt-in flag (the cooperative GIL survives only as
  an escape hatch), backed by ~63 thread-local execution contexts, a shared
  read-only AST, and two once-published cache disciplines that ThreadSanitizer
  signed off; and the regex engine's longest-token matching became the real
  UAX-shaped thing. The CLI grew the perl one-liner family and a wall-time
  profiler.
- **Aug 11 — v3.1.0: rakupp becomes a library, in both directions.** One value
  vocabulary serves extensions calling in (`rakupp_ext.h`, ABI 2 — `rk_call`,
  rooted handles, a call-scoped arena) and hosts embedding the interpreter
  (`rakupp.h` — `rk_eval` session semantics, `rk_run` program semantics).
  `librakupp` exports exactly the `rk_*` surface and nothing else, gated in
  CI; the browser playground became the embedding API's first real customer.
  The ABI's own smoke tests found ten interpreter bugs, from `|c` capture
  flattening to two SIGSEGV-grade data races.
- **Aug 11 — v3.14.0: only what the program needs.** The SLIM campaign end to
  end: dead-strip by default, the runtime split into five archives behind an
  accessor seam, throwing stubs for four cuttable features, and a scan that
  proves unreachability over the program plus its embedded module graph —
  `say "Hello"` compiles to 4.86 MB, half of v3.1.0's binary. Wrong cuts are
  structurally loud (typed `X::Feature::NotBuilt`, rethrown through eight
  once-lenient catch sites), and the release gate is a behaviour differential:
  every corpus and battery program byte-identical built slim and built full.
  The campaign's collateral finds: native codegen had been silently mis-running
  regexes that touch program variables; twelve newer scripts' digits never
  lexed as numbers in any prior binary; and `$*KERNEL.name` said "darwin" on
  every platform since the mac-only days — caught, in the end, by a Linux CI
  runner objecting to a darwin-only test gate.

## v3.5 — the 6.e revision, gated (Aug 19, unreleased)

- **Aug 19 — 6.e is implemented, and 6.d is 6.d again.** The revision became a
  property of the *code* rather than of the process: each compilation unit
  records what it was compiled under, every routine is stamped with its unit's
  revision, and the call path switches to the callee's — so a module written for
  6.e keeps its semantics when a 6.d program calls it, and a 6.d mainline is not
  changed by loading one. (Rakudo differs: `use`-ing a 6.e module there loads
  `CORE.e` process-wide, which its own 6.d mainline then sees.) On top of that,
  the thirteen behaviours that had been simply *on* went behind the pragma, the
  nineteen divergences were fixed, and the missing routines were written —
  `nano`, `trans`, `snitch` as a sub, `.Callable`, `.nomark`, `IO::Path.stem`.
  The scoreboard is measured, not asserted: [raku.online/spec/6e](https://raku.online/spec/6e/)
  runs all 51 tracked changes four ways (both engines × both revisions) and reads
  **50 full, 0 divergent, 1 not implemented** against 23/19/8 when the campaign
  started, with 46 of them gated. RakuAST is the one left, deliberately. Cost:
  about 1% on the interpreter hot path, at the noise floor, A/B'd against a
  same-arch build of the pre-campaign commit.

## v5 — 100.00% of Roast (Sep 17–29)

- **Sep 29 — v5.0.0.** On the 1,424 files of Roast's `spectest.data`, the files
  that pass completely went from 656 at v4.0.1 to **1,423**, and the tests from
  91% to **218,421 of 218,422** without skip/todo (220,054 of 220,055 counting
  skip and todo as passes). The work was a Roast campaign run synopsis by
  synopsis, three tracks on the runtime model (Scalar containers, a `gather`
  that suspends, one role per parameterization), and eighteen semantics sheets
  extracted from Rakudo's behaviour, eight of them implemented. The test left is the
  TTY case in `S16-io/eof.t`, which Roast marks todo on macOS 14–26 by release
  name; the machine of record runs macOS 27.
- **Sep 30 — v5.1.0.** Roast `1f749e338` marks that TTY test todo on every
  macOS, and on it all **1,424 of 1,424** files pass (218,420 / 218,420 without
  skip/todo). On v5.0.0's Roast the figures are v5.0.0's, the same file list.
  The release is otherwise the first speed work toward v6 — per-node work taken
  off the tree-walker's hot path, native `int`/`num` semantics in every tier,
  `--cnp` kernels that call routines and methods and index arrays and hashes —
  and a build that compiles in 23 s instead of 61.
- **Oct 2 — v5.2.0.** Roast as v5.1.0 left it (1,424 / 1,424, the same file
  list). The interpreter gained run-time compilation on by default: a sub of
  closed integer arithmetic, or a loop over plain Int and Str variables, runs on
  machine integers and strings — `fib(29)` 392 → 14 ms, `loopsum` 81 → 5 —
  and the tree-walker's hot path got leaner everywhere else. A Value is 80
  bytes, not 128. `cro run` works, DBIish runs from an installed binary, and
  the release is also a Docker image.
- **Oct 3 — v5.2.1.** Roast unchanged (1,424 / 1,424, the same file list).
  Cro runs at full scale — form bodies, WebSockets, parallel requests — after
  nine engine fixes; `--exe` compiles the routines of embedded modules to
  native code (Math::NIntegrate 1.5–1.6× faster); and `pip install rakulang`
  installs the Python binding with the engine inside it.
- **Oct 9 — v5.3.0.** Roast moved to Unicode 18.0 and gained a file, and all
  **1,425 of 1,425** pass (219,207 / 219,207 without skip/todo); v5.2.1 passes
  1,405 of them. The loop kernels reach arrays, hashes, Nums and Rats, a long
  string can be a view of a shared buffer so building one is linear, big-Int
  products are Karatsuba, and `--sandbox` confines a program to computing.
  Spreadsheets get `=RAKU` formulas, and editors a language server that
  answers hover, completion and definition. Method calls are 5-10% slower
  than in v5.2.1, measured and left for the next release.
- **Oct 13 — v5.4.0.** Roast unchanged (1,425 / 1,425, the same file list).
  `.hyper`, `.race` and numeric hyper operators run on every core; loading a
  source is linear in its length again, and a new scaling gate times 171
  shapes at n and 8n and fails one that grows quadratically; `use JSON::Native`
  needs nothing installed; `rakupp install` takes module folders and
  programs; `--target=js` compiles the modules a program uses. Interpreted
  `mainwhen` and `sortby` are 8-11% slower than in v5.3.0, measured and left
  open.
- **Oct 13 — v5.4.1.** Roast unchanged (1,425 / 1,425, the same file list).
  A `use` of Data::Native or a sibling inside a routine works again with
  nothing installed; v5.4.0 died on it, which kept its Raku.js archives and
  Sheets add-on from being built.
- **Oct 22 — v5.5.0.** Roast unchanged (1,425 / 1,425, the same file list).
  Objects that refer to each other are freed by a backup cycle collector
  beside reference counting (#151); `rakupp --auto` fetches the modules a
  program is missing; Alpine and the other musl Linuxes get release archives,
  NativeCall works on 32-bit x86 and the Linux build runs on glibc 2.18; float
  code written with decimal literals runs on the fast tiers. The machine of
  record was out of reach, so the release was measured on an Apple M4, tied to
  the M3 by two builds both machines timed. The call path (`subcall`,
  `strpass`, `method`) is 4-9% slower than in v5.4.0 and `regex` 4% a match,
  measured and left open.
- **Nov 4 — v5.6.0.** Roast unchanged (1,425 / 1,425, the same file list),
  with 188 more tests counted (219,395 / 219,395 without skip/todo): the
  harness no longer passes a file that dies before its `done-testing`, and
  under it v5.5.0's 1,425 files are 1,424. `--target=arduino` writes a program
  as an Arduino sketch and runs it on a simulated board; `--detect-races`
  reports data races between threads; `rakupp URL` runs a program from the
  web; native-typed code compiles at the untyped code's speed, and `next` or
  `return` written as an operand no longer throws (perf-guard's `exprnext`
  −99%). Every file of FatRoast's fattened Roast that Rakudo passes now
  passes here. Measured on the Apple M4 again: nothing in perf-guard is more
  than 5% slower than in v5.5.0, and `junctionwide`, at 4–5%, is accepted and
  left open.
- **Nov 5 — v5.6.2.** v5.6.1, correctly named: the v5.6.1 tag was cut before
  the version bump, so its binaries, Python wheels and Raku.js engine call
  themselves 5.6.0. Both carry two fixes on v5.6.0 — an `is copy` parameter
  given a constant is writable (#218), and under `--cnp` a method that changes
  its invocant changes the loop's variable (#219) — and the Raku.js archives,
  which v5.6.0's wasm job failed to build. Roast was not re-run.
- **Nov 6 — v5.6.3.** A technical release from `main`, so that a released
  binary writes Arduino sketches the Arduino IDE compiles: every sketch from
  v5.6.0 through v5.6.2 stopped the IDE's .ino step. It carries the rest of
  `main` too — leaner objects, hashes and Rats, a native array grown by a
  loop kept packed, a metaop and `~` that meet the program's own operator.
  Neither Roast nor any performance gate was re-run.
- **Nov 11 — v5.7.0.** A value takes 32 bytes: 80 at v5.6.3, 64 on the way,
  every reference count kept. An untyped array of plain Ints or Nums keeps
  them as 8-byte words and unpacks when anything else is stored.
  `rakupp --doc-links` links every construct of a program to its page on
  docs.raku.org, and the playground has a Docs tab on the same code. An Uno
  R4 WiFi joins a network and reads the time from it. Natives in multi
  dispatch are ranked as Rakudo ranks them, compiled dispatch included. A
  review of src/ and an audit of every closed issue account for most of the
  fixes; three of them are crashes between threads. Roast is unchanged at
  1,425 / 1,425, one run on a Roast three commits on. The benchmarks were not
  re-run.
- **Nov 12 — v5.8.0.** A quick release. A program built with `--exe` gives
  the interpreter's answer on all 1,573 programs of the examples and the
  regression tests, where 143 had answered differently and 14 had not built,
  and `t/exe/parity.raku` fails on the first that does not. Twenty-two
  reported issues are fixed, four of them `--exe`'s; among the rest, `$0`
  reading a stale match and JSON::Tiny's keys with it, a deadlocking
  `run(:in)`, a stack overflow in a long quantified group, and `s///`
  replacement escapes. Roast passes all 1,425 files, its tests not
  re-counted; the benchmarks were not re-run.
- **Nov 17 — v5.9.0.** Every issue on Rakudo's tracker, 3,222, was
  classified, and the code from 2,017 of them run under both engines; twelve
  batches of fixes followed, from a phaser used as a value to `is cached`,
  R over Z and X, grammar `:pos` and `use Telemetry`, and 1,368 of 1,777
  comparable snippets answer as Rakudo does, where 1,264 did. A Raku program
  runs on a BBC micro:bit V2, by MicroPython's names, from the simulated
  board to the `.hex`. JSON::Native reads and writes JSON Lines in one C++
  pass. A drained Seq and a large file's readers keep a window, not all they
  read. Roast passes all 1,425 files and all 219,395 tests, three runs alike.
- **Nov 19 — v5.10.0.** A loop that makes objects of a plain class, reads
  their attributes, calls their one-expression methods and writes their
  attributes runs in the loop kernel with each attribute in a frame slot,
  and an object leaves the loop only when it must, made from the slots:
  `objects-steady` takes 23 ms where v5.9.0 took 1.42 s and Rakudo 0.91 s.
  Outside a kernel, seven changes to method calls, attribute reads,
  construction and `where` bring objects and `where` multis at steady state
  to 0.84× and 1.00× of Rakudo's time. Roast passes all 1,425 files and all
  219,395 tests.
- **Nov 23 — v5.11.0.** `--exe` compiles a class declared inside a routine
  or block, allomorph literals and seven more constructs, and 577 of Roast's
  1,425 files now compile natively; a `my class` no longer takes a global
  type's name for good; `--target=js` makes `is export` names globals and
  its `--module` output loads in a browser; and `Duration(120)`, `Blob(1, 2)`
  and the other built-in coercer calls work. Roast passes all 1,425 files
  and all 219,395 tests.
- **Dec 9 — v5.12.0.** `rakupp deps` draws a module's dependency tree and
  `rakupp info` describes a distribution; `--rat` runs a numeric program on
  Nums or keeps it exact; big factorials take a fraction of their time; and
  `map`, `grep` and the views over them run as their result is read. Roast
  passes all 1,425 files and all 219,395 tests at the revision v5.11.0 used.
- **Dec 24 — v5.13.0.** The macOS and Linux downloads are built with a
  profile and run ordinary programs about a fifth faster; calls, built-in
  methods, regexes and compiled objects take fewer instructions; grammars use
  the compiled matcher by default; `rakupp install --to=site` installs a module
  for everybody; `--jit` is gone, `--cnp` stays; and RakuLaws, which states
  Roast's tests as laws, led to more than seventy commits of fixes. Roast
  passes all 1,425 files and all 219,402 tests, on a newer revision than
  v5.12.0's.
- **Jan 1 — v6.0.0.** The release about speed: every kernel of the performance
  gate takes less time than on Rakudo 2026.12. Loops that call methods, multis
  and subs are compiled whole, big numbers use fast algorithms, and loops over
  Nums and Complexes run on machine numbers. Small programs are 8 to 36 times
  faster than in v5.0.0, by set. Native coverage of `--exe`, compile and load
  time and modules in the web editions are left for later. Roast passes all 1,425
  files and all 219,402 tests.

Beyond the interpreter, the same source feeds a small constellation —
[raku.online](https://raku.online/) (playground),
[raku.online/spec](https://raku.online/spec/),
[raku.online/tour](https://raku.online/tour/), the raku-corpus differential
target, a `setup-rakupp` GitHub Action, and an OpenBSD release target. The map is
in [ECOSYSTEM.md](ECOSYSTEM.md).

---

*Keeping this current: add a row to the table (and a note under the right phase)
whenever a release is tagged or a headline figure moves — a new synopsis reaching
100%, the file/assertion totals stepping up, or a v2 tier boundary crossed.*
