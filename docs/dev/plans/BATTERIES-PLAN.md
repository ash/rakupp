# Plan: batteries — what people keep asking Rakudo's core for, and how Raku++ answers it

*Written 2026-12-21, before any code. Sources: the Raku IRC logs, 2023 to
2026-11-30 (#raku, #raku-dev, #raku-beginner), scanned for "should be in
core", "would be nice to have", "Python/Go has". Everything is checked against
what is already built: [DATA-PLAN.md](DATA-PLAN.md) (`Data::Native`: json,
csv, digest, zlib, random), [NATIVE-MODULES-PLAN.md](NATIVE-MODULES-PLAN.md),
[MODULE-WISHLIST.md](../ecosystem/MODULE-WISHLIST.md), and the distributions in
`~/raku-modules`. The probes were run 2026-12-21 against
`Raku++ 5.12.0-133` (`build/rakupp`) and Rakudo v2026.09.*

## The one-paragraph version

Rakudo's core team says no to batteries, on purpose: SQLite, File::Find,
terminal colours, JSON, the timezone database and tar all came up, and each time
the answer was "put it in a module". The answer is reasonable for Rakudo.
It leaves the user with a `zef install` (and sometimes a C compiler) before a
ten-line script runs. Raku++ already answers part of this. It answers
`use Data::Native` from the binary, and `--auto` fetches the rest. **What is
left is seven gaps:**

- **A compatibility bug:** Rakudo still has core `to-json`/`from-json`, and
  Raku++ does not.
- **Three that need engine work:** SQLite with nothing installed, the
  missing legacy encodings, and tar.
- **Two closed by bundling** existing pure-Raku modules unchanged.
- **One closed by releasing** what is already written.

None of them breaks the two house rules.

## The two house rules this plan obeys

1. **Do not reimplement an ecosystem module that works.** It is the best
   test oracle Raku++ has ([MODULE-WISHLIST.md](../ecosystem/MODULE-WISHLIST.md),
   `~/raku-modules/README.md`). Every battery below either *is* the existing
   module, shipped unchanged, or is a closed-spec codec with a named reference
   interface, which is the `Data::Native` test.
2. **No Raku++-only surface under a functional name.** A program that uses a
   battery must still run on Rakudo after `zef install`. A battery that
   cannot satisfy that is not a battery: it goes under `RakuPP::`, or it does
   not ship.

## What the logs ask for, and where each stands today

| asked for | who, when | today on Raku++ (probed 2026-12-21) | gap? |
|---|---|---|---|
| JSON in core, fast, not deprecated | ab5tract 2023-07-15, 2024-10-21, 2026-09-01; lizmat 2024-01-06 ("make a PR to put JSON::Fast in core") | `use Data::Native` / `use JSON::Native` answered by the binary; `use JSON::Fast` wrapped natively. **But bare `to-json`/`from-json` are undeclared on Raku++, while Rakudo v2026.09 still has them** (deprecated: they work and print "Saw 1 occurrence of deprecated code") | **yes, a compatibility gap**: §0 |
| SQLite in core | lizmat 2025-06-29 ("would love to see SQLite support in core"); ugexe 2025-05-07 ("not against sqlite being in core"); tbrowder 2025-06-29 (CSV → Red/SQLite cookbook) | `DBIish` + `DBDish::SQLite` load **only** where a system `libsqlite3` exists; Windows has none | **yes**: §1 |
| Legacy encodings | seeg123456 2024-03-22 (windows-1250 for a CSV); tbrowder 2023-10-09, lucs 2024-09-29 (ISO-8859 files) | `windows-1250` and `koi8-r` both throw `X::Encoding::Unknown`; `windows-1251`, `windows-1252` and `shiftjis` work. `Encoding::Registry` exists | **yes**: §2 |
| tar + gz in core | ugexe 2023-05-09 ("go has tar + gz extraction in core"); tonyo 2023-05-09 ("could merge tar from fez into core"); [Coke] 2023-01-31 (libarchive will not load on an M1) | gzip is in `Data::Native <zlib>`; there is no tar. `Archive::Tar` is not in the index; `Archive::Tar::PP` (zef:tony-o, v0.0.1) is | **yes**: §3 |
| File::Find in core | ab5tract 2026-08-31 ("still unclear why the functionality isn't included in core") | `use File::Find` works **after** `zef install`; the suite passes | small: §4 |
| Terminal colours / ANSI in core | problem-solving #453 (ab5tract 2024-11-09); [Coke] 2024-11-07 ("great to have something basic built in"), 2025-01-10 (named colours for the REPL prompt) | `Terminal::ANSIColor` loads after install; `Terminal::ANSI` is not installed here | small: §4 |
| A Rakudo Star you do not have to download | xinming 2024-02-03 (a "raku-bundle" rather than Cro in core); tbrowder 2025-06-24 ("i wish all were in star, esp. windows version") | `rakulib/` ships JSON::Native::Raku, NativeHelpers, Telemetry, Arduino and MicroBit | §4 |
| Python's `http.server` / `requests` | Voldenet 2024-02-03 | `App::Rakus` and `HTTP::Simple` exist in `~/raku-modules`, **unreleased** ("Nothing has been released to the ecosystem yet") | **yes, cheap**: §5 |
| SSL without a compiler on Windows | patrickb 2023-10-26; [Coke] 2025-01-17; nikolaich 2024-06-30 | `OpenSSL`, `IO::Socket::SSL` and `IO::Socket::Async::SSL` load here. Windows is the unknown | measure first: §6 |
| Olson database in core | lizmat 2024-09-29, 2025-08-09 (argues **against**: politics changes zones on a whim) | `use DateTime::Timezones; DateTime.now(:timezone<Europe/Riga>)` **fails**: `This type cannot unbox to a native integer: P6opaque, Str` | an **engine bug**, not a battery: §7 |
| `is cached`, ordered hashes | lizmat 2024-05-27; nahita3882 2025-02-02 | `is cached` works; `Hash::Ordered` loads | no |
| Line editing in the REPL | lizmat 2024-10-18 | `src/Repl.cpp` has its own line editor | no |

Found on the way, outside this plan's scope: **`use Cro::HTTP::Client` does
not compile** — `Unrecognized regex metacharacter -` in `Cro::HTTP::Cookie`,
the token `cookie-av:sym<samesite> { :i 'SameSite=' @same-site-opts }`. An
interpolated array whose name has a hyphen is read as `@same` followed by
`-site-opts`. A one-line repro for the issue tracker:
`my @a-b = <x>; say 'x' ~~ / @a-b /`. Rakudo v2026.09 prints `｢x｣`; Raku++
gives the parse error.

**A note for whoever re-runs these probes:** on this machine `raku` on `PATH`
is Raku++ (`build/raku`). The Rakudo results above come from
`/opt/homebrew/Cellar/rakudo/2026.09/bin/raku`.

---

## §0 — the core JSON subs Rakudo still has

Rakudo deprecated `to-json` and `from-json` in core, but never removed them:
`raku -e 'say to-json {a=>1}'` prints `{"a":1}` plus a deprecation notice on
v2026.09. On Raku++ the same line is `Undeclared routine`. That is a
compatibility bug before it is a battery. It is also the cheapest battery on
the list, because the codec is already in the binary (`rakupp-to-json` /
`rakupp-from-json`, `jfEncode`).

- Register `to-json` and `from-json` as core subs, with the signatures of
  Rakudo's core versions (`Rakudo::Internals::JSON`), not JSON::Fast's.
  Options Rakudo's versions do not take are refused, as there.
- **The deprecation notice: match Rakudo, or not?** ab5tract wants them
  undeprecated (2026-09-01). Raku++ has no standing to undeprecate a Rakudo
  core sub. So it matches Rakudo, printing one deprecation line at exit,
  until the problem-solving discussion decides. `use JSON::Fast` and
  `use Data::Native` still shadow the core subs, so programs that import a
  module see no notice, as on Rakudo. (Open decision 4.)

**Gate:** the core subs give byte-identical output to Rakudo's on JSON::Fast's
own test vectors, and `use JSON::Fast; to-json(…)` still resolves to the
module's sub.

## §1 — SQLite that needs nothing installed

**The shape:** the existing `DBIish` and `DBDish::SQLite`, unchanged. The
engine supplies the library they ask for.

`DBDish::SQLite` binds with `is native('sqlite3')`. The engine already
resolves library names by hand:
[InterpreterBinding.cpp](../../../src/InterpreterBinding.cpp) answers
`uuid_generate` from libSystem on macOS, where no libuuid exists, and maps
bare `libssl`/`libcrypto` names. The step here is to compile the SQLite
amalgamation (public domain, one C file) into the binary, and to have the
resolver answer the `sqlite3` name from inside the process **when no system
library is found**. A system library still wins, so a user's newer SQLite
is never shadowed.

Why this and not a `Data::Native <sqlite>` tag: DBIish is the interface the
ecosystem converged on (Red sits on it). A tag would ratify a second one,
which is the base64 mistake DATA-PLAN declined to make.

What it buys:

- `zef install DBIish` (or `--auto`) is the only step on every platform,
  Windows included. `Red` with `:driver<SQLite>` works on a clean box.
- **The WASM build gets SQLite too.** SQLite compiles to wasm as it is, and
  that gives Red in the browser over an in-memory or OPFS database, which
  SmokeMachine asked for (raku 2026-08-27, "do you think it may be possible
  to run Red on the browser?").

Cost: about 1.5 MB of binary and one more C file to keep compiling with
warnings as errors. It sits behind a CMake option that defaults to ON.
`--exe --standalone` embeds it only when the program's module graph contains
`DBDish::SQLite`.

**Gate:** `t/batteries/sqlite.raku`. On a machine (or container) with
`libsqlite3` removed from the search path:
`rakupp --auto -e 'use DBIish; my $d = DBIish.connect("SQLite", :database<:memory:>); $d.execute("create table t(x)"); say $d.execute("select 1").row'`
prints `(1)`. The same check runs with the system library present and asserts
that the system one was the one loaded (`sqlite3_libversion`).

## §2 — the encodings Raku++ does not know yet

**The shape:** more names in the engine's codec table, with the tables
generated from the WHATWG Encoding Standard. That is a closed spec, and it
gives one byte↔code-point table per single-byte encoding. A portable module
makes the same names work on Rakudo.

Today's table matches MoarVM's list, so Raku++ refuses exactly what Rakudo
refuses. The logs show who that hurts: CSV and text files from Central
Europe and the Cyrillic world. The `L10N::LV`/`RU`/`UK` audience meets
these encodings first:

- first batch: `windows-1250` (Central European), `windows-1253` (Greek),
  `windows-1254` (Turkish), `windows-1257` (Baltic), `koi8-r`, `koi8-u`,
  `iso-8859-2` … `-16`, `ibm866`, `macintosh`;
- not now: the multi-byte East Asian ones beyond what exists (`gb18030`,
  `euc-kr`, `big5`). They are large tables with little demand in the logs.

**Rule 2 holds through `Encoding::Registry`.** Rakudo can register an encoding
at run time, and so can Raku++ (probed: `Encoding::Registry.find('windows-1252')`
answers). So a distribution, `Encode::WHATWG` (name to check against the index
before release), registers the same tables in pure Raku on any engine. On
Raku++ it registers nothing, because the names are already built in.
`use Encode::WHATWG; $file.IO.lines(:enc<windows-1250>)` then runs everywhere,
fast here and correct there.

**Gate:** every table round-trips all 256 bytes, checked against the
WHATWG index files kept in `t/vectors/encodings/` together with their
generator. Unmapped bytes decode to U+FFFD, or throw under `:strict`. The
distribution's suite passes on both engines and produces identical bytes.

## §3 — tar, so `.tar.gz` needs nothing

**The shape:** a `tar` tag in `Data::Native`. It passes DATA-PLAN's
three-part test:

- **A closed spec:** POSIX ustar plus the pax extended headers (long names,
  large files, UTF-8 names). GNU long-name records are read and never written.
- **A reference interface:** `Archive::Tar::PP` (zef:tony-o) is the only one
  in the index, and the tag mirrors its spelling where it has one. That
  module is v0.0.1 and minimal, so the gap is documented the way `csv`'s
  was, and `Archive::Tar::Native` becomes the reference if the
  `Archive::Tar::PP` interface proves too thin (open decision 1).
- **A missing capability, not a slow one:** like `zlib`, the gap is that
  nothing works without an external binary or library.

Names (draft): `tar-list`, `tar-extract`, `tar-create`, with a `:gzip`
adverb that reuses the `zlib` tag's code. Extraction refuses `..`, absolute
paths, and symlinks that escape the destination. That rule is not optional:
it is the CVE class every tar implementation ships at some point.

**The second customer is our own installer.** `tools/install.raku` unpacks
distributions. If it does that through `tar` on `PATH` (to check), then a
Windows box without a `tar` on its `PATH` cannot install. Using the engine's
own `tar-extract` makes `rakupp install` depend on nothing but the binary.

**Gate:** round-trip against the system `tar` on 200 ecosystem archives,
with an identical file list and identical bytes. The path-escape refusals
have their own checks. The installer gate (`t/install/run.raku`) passes with
`tar` removed from `PATH`.

## §4 — bundle a small set of pure-Raku modules, unchanged

**The shape:** a curated set of existing distributions, shipped in `rakulib/`
inside the release archive and the Homebrew formula, at the **lowest**
priority. Anything in the user's store (a newer version, say) wins. This is
Rakudo Star's idea without the separate download. Nothing is reimplemented
and nothing is renamed, so rule 1 is untouched, and the module's own suite
still runs in CI as the oracle.

The criteria for a module to enter the set are all measured, not argued:

1. Pure Raku, with no `is native`.
2. In ECOSYSTEM-TOP100, or asked for in the logs by name.
3. Its own suite passes on Raku++ (`top100-battery.tsv`, verdict `pass`).
4. Small. The whole set stays under 1 MB of source.
5. A licence that permits redistribution, which in practice means
   Artistic-2.0 or MIT.

First candidates, each still to be checked against the criteria: `File::Find`,
`Terminal::ANSIColor`, `MIME::Base64`, `URI`, `File::Temp`, `Hash::Ordered`.
JSON is not on the list because the binary already answers it.

How the set changes:

- `rakulib/BUNDLED.md` lists each module with version, auth, licence and the
  commit it was taken from.
- `tools/bundle-refresh.raku` updates the copies, and the battery gate must
  pass before a refresh merges.
- A module leaves the set when its upstream stops passing here. It is not
  patched in place: we fix the engine, or we drop the module.

What `--auto` already gives, and why this is still worth doing: `--auto`
needs the network and the user has to choose it, so the first run of a
script someone emailed you fails without it. With the set bundled,
`use File::Find` simply works, offline, on a fresh install, and `--exe`
embeds it with no fetch. The bundled-module check in `collectModuleGraph`
already exists for `rakulib/`.

**Gate:** with an empty `HOME` and no network, every module in the set can be
`use`d and runs one smoke line. The set's suites run in CI against the
bundled copies.

## §5 — release what is written

`HTTP::Simple` and `App::Rakus` answer `requests` and `python -m http.server`,
and they pass on both engines. Neither is released. A battery nobody can
install does not count, so the work is the release:

1. Clear `.precomp/` and `sdist/` before each upload (see the README).
2. `fez upload` both.
3. Add `App::Rakus` to the bundled set (§4) once it is on raku.land, so
   `rakus` is on `PATH` from a Raku++ install.

Same for the other distributions in `~/raku-modules`: `Data::Native` is the
one users of this plan need most, because it is the portable spelling of
everything the binary answers.

## §6 — TLS on Windows: measure before building

The logs show the pain, but they show it on Rakudo: a compiler and a
system OpenSSL were needed at install time. What Raku++ does on Windows is not
known from this machine. **The first step is a probe, not code:** on the CI
Windows runner,

```
rakupp --auto -e 'use HTTP::Simple; say HTTP::Simple.get("https://raku.org").status'
```

If it passes, there is nothing to do. If it fails, the choices in order of
cost: map the `ssl`/`crypto` names to a DLL shipped next to `rakupp.exe` (the
§1 mechanism); or a SChannel backend behind the same names, which is large and
a last resort. A decision only after the probe.

## §7 — timezones: fix the engine, do not ship a database

lizmat's argument against a core tz database is right: the data changes
with politics, so it belongs in a module that can release on its own
schedule. `DateTime::Timezones` is that module, and Raku++ fails it.
That failure is a module-battery regression and goes on the issue list, not
into this plan. It is listed here only so nobody rebuilds the database as a
battery.

---

## Order of work

| step | what | why first | effort |
|---|---|---|---|
| B0 | Report the Cro cookie and DateTime::Timezones bugs; §0 core `to-json`/`from-json` | Each is small. Each fails code that runs on Rakudo today | hours |
| B1 | §5 release `HTTP::Simple`, `App::Rakus`, `Data::Native` | Nothing to build | hours |
| B2 | §2 encodings, engine half | Closed spec, generated tables, real users (Baltic/Cyrillic) | days |
| B3 | §4 bundled set, with its gate and refresh script | Makes "works on a fresh install" true for the common modules | days |
| B4 | §1 SQLite in the resolver | The largest single "nothing to install" win, and the browser case | a week |
| B5 | §3 `tar` tag, then the installer on it | Removes the last external binary from `install` | a week |
| B6 | §2 the `Encode::WHATWG` distribution | The portable half of B2 | days |
| B7 | §6 Windows TLS probe, then a decision | Measure first | an hour, then open |

## Gates, every step

- `t/run.raku`, Roast and `t/install/run.raku` unchanged.
- The step's own gate above passes, and fails on the commit before the step.
- Every portable distribution passes on Rakudo **and** Raku++, as
  `~/raku-modules` requires.
- Binary size is reported in the PR: §1 is the only step allowed to move it by
  more than 100 KB.

## Not in this plan

- **Undeprecating `to-json`/`from-json`.** §0 matches Rakudo, notice
  included. Removing the notice is a language decision for problem-solving,
  not for one engine.
- **A timezone database.** §7.
- **Cro, Red or any framework in the binary.** The bundled set is small
  pure-Raku utilities only.
- **Base64 as a tag.** DATA-PLAN deferred it because the interfaces have not
  converged. The logs add no new demand, and `MIME::Base64` (a candidate for
  §4) covers it.
- **Decimals, statistics, special functions.** These are the numeric plan's,
  [NUMERIC-NATIVE-PLAN.md](NUMERIC-NATIVE-PLAN.md).

## Open decisions

1. **The `tar` reference.** Mirror `Archive::Tar::PP` (thin, v0.0.1, the only
   one in the index), or write `Archive::Tar::Native` as the reference, the
   way `CSV::Native` became one. Mirroring first is the cheaper default.
2. **Bundled set on by default, or `--no-bundled`?** Default on with an opt-out
   is what Star users expect. The cost is that "works for me" can hide a
   missing `depends` in a META6. The installer could warn when a distribution
   uses a bundled module it does not declare.
3. **Is SQLite in the WASM build behind its own flag?** It adds about 1 MB to
   a download that people wait for in the browser. Probably a separate
   `rakupp-full.wasm`.
4. **The deprecation notice on core `to-json`** (§0). Match Rakudo, which is
   the default above, or stay silent. Staying silent is friendlier, but it
   makes a program behave differently on the two engines.
