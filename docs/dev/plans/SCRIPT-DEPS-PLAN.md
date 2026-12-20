# Plan: a script that installs what it needs — with nothing to write but the script

*Written 2026-12-21, before any code. A follow-up to [DEPS-PLAN.md](DEPS-PLAN.md),
whose D0–D4 and D6 are built: a program's `use` lines are the declaration,
`--auto` fetches, `rakupp install app.raku` installs a program's modules, and
pins are recorded per script. This plan covers what is still between "I
emailed you a script" and "it ran". The constraint, from the maintainer: **the
least effort for the user. No metadata file beside the script, no header
format, no `freeze`/`lock` step.** And where a choice goes past what other
languages do, take it.*

## Where the idea came from, and what the other languages make you write

The logs (2023–2026) keep circling one wish:

- **timo, 2024-10-27:** Python lets the `pyproject.toml` content sit inside the
  script, "so you can have your entire thing distributed as a single plain
  text file". ab5tract: "that would be awesome indeed".
- **Voldenet, 2023-10-30:** "it would be nice to have some built-ins for
  `raku_modules`". nemokosch, the same day: npm's `node_modules` is movable.
- **rcmlz, 2023-08-24:** `zef install -r META6.json`, as in pip.
- **Nahita, 2023-02-15:** in Perl and Python, a module file put on the path
  just works. In Raku it does not.
- **[Coke], 2026-08-27:** "I upgrade pretty much every time a new raku
  release comes out because I have to reinstall everything." tbrowder asked on
  2023-10-20 for the same thing in other words: reuse the old store after an
  upgrade.
- **simon_sibl, 2026-10-16:** Raku's one pain point is that "its not easy to
  distribute to people who dont use Raku".

What it takes elsewhere to get a self-contained script:

| language | what the author writes besides the code |
|---|---|
| Python (PEP 723 + `uv run`) | a `# /// script` TOML block listing every package, because an import name is not a package name (`import yaml` → `PyYAML`) |
| Deno | full URLs or `npm:` specifiers on every import |
| Go | a `go.mod`, or nothing for a one-file `go run` with no dependencies |
| Ruby | `bundler/inline` with a `gemfile do … end` block |
| **Raku++ today** | **nothing**: a `use` name resolves to a distribution through the index's `provides`. The run command needs `--auto` |

So Raku++ starts ahead. Python needs the header because it cannot infer
packages from imports. Raku can, and DEPS-PLAN already decided "no header
format at all". **What is left is friction around the run, not a missing
declaration.** Seven pieces of it, in order of how often a user hits them.

---

## F1 — the opt-in has to be typed every time

`rakupp --auto app.raku` works. But the person running a script is often not
the one who wrote it. They type `rakupp app.raku` or `./app.raku`, get the
list of missing modules, and have to read it. The author knows the script is
meant to fetch, and has no way to say so.

**The fix: honour switches on the `#!` line, the way Perl does.**

```raku
#!/usr/bin/env -S rakupp --auto
use JSON::Fast;
use Terminal::ANSIColor;
say colored(to-json({:ok}), 'green');
```

- Run as `./app.raku`, the kernel already passes `--auto` (`env -S` splits
  it), and this works today.
- **Run as `rakupp app.raku`, it does not today** (probed 2026-12-21: the
  missing-module list comes back as if no switch were given). The change:
  when the main program file's first line is a `#!` line naming `rakupp`
  or `raku`, the engine reads the switches after the interpreter name and
  applies an allowlist. Perl has done this for 35 years (`perl -w` on the
  `#!` line works under `perl script.pl`), so the behaviour has precedent.
- **The allowlist is short:** `--auto` to begin with. Anything else is
  ignored silently, because the line is also read by the kernel and by
  Rakudo. It is never an error.
- **It is the author's opt-in, and it stays visible.** Every fetch still
  prints `installed X:ver<…>:auth<…> for app.raku` on stderr. The typo guard
  still applies. `RAKUPP_DEPS=0` still disables it. `--sandbox`, `-e`, stdin
  and `EVAL` never read a `#!` line.
- **It is portable.** Rakudo does not read switches from the `#!` line, so
  `raku app.raku` under Rakudo is unaffected. The line names `rakupp`, so
  `./app.raku` never hands `--auto` to Rakudo.

**This is the one decision the maintainer has to make** (open decision 1). The
2026-10-14 revision made fetching opt-in to protect inexperienced users. A
`#!` switch moves the opt-in from the person running the script to its
author. That is how `uv run` treats a PEP 723 header, but it is a different
trust model. The guards above keep it no worse than running someone's
script, which already runs their code.

**Gate:** `t/deps/run.raku` gains these checks:

- The `#!` line's `--auto` fetches under `rakupp FILE` (fixture index, no
  network).
- An unknown switch on the `#!` line is ignored.
- `-e`, stdin and `--sandbox` never read the line.
- `RAKUPP_DEPS=0` wins over it.
- A `#!` line naming another interpreter (`perl`) is never read.

## F2 — the versions stay on the author's machine

The first `--auto` run records what it chose under
`~/.raku/rakupp-install/scripts/<sha1 of path>.json` (for example
`{"program":"/Users/…/color.raku","pins":{"Color::Names":{"ver":"2.0.0",…}}}`).
That keeps the author's re-runs stable. A colleague, or the same author
after moving the file, gets whatever is newest that day.

What not to do: a lock file beside the script, or a `freeze` command. The
maintainer has ruled out both.

**What Raku already has instead: the version on the `use` line.**

```raku
use JSON::Fast:ver<0.21.0>:auth<zef:timo>;
```

That is ordinary Raku. Rakudo loads exactly that version when it is
installed, and zef installs exactly that version when asked. So the pin
travels with the code, in the one file, and needs no new syntax. Three
small changes make it zero-effort to use:

1. **`--auto` honours `:ver<…>` exactly, ranges included** (`:ver<0.21+>`,
   `:ver<0.21.*>`). Today `:auth` is kept (`UseStmt.authReq`). Check that
   `:ver` reaches `resolve()` the same way, and add a gate check for it.
2. **A pinned version that is not installed is fetched**, not replaced by
   the newest installed one. This is an open item in DEPS-PLAN ("A pinned
   version that was uninstalled"). It matters here, because a `use` with
   `:ver` on someone else's machine is exactly that case.
3. **The `installed …` line is already the text to paste.** It prints the
   full identity, auth included. The docs say so in one sentence, and that is
   the whole "pinning" workflow: copy the identity onto the `use` line if you
   want it to travel. Nobody has to.

And for copies on the same machine: **key the record by the set of `use`
lines as well as the path.** A copied or moved script whose `use` lines are
unchanged then finds the existing record instead of re-resolving. DEPS-PLAN
keyed by path so that an edit elsewhere in the file would not move versions.
A key made of the `use` lines alone keeps that property.

**Rejected, and why:** resolving "as of a date" so the same script resolves
the same way everywhere, without a pin. It needs a date that travels with the
file. An mtime does not travel, and a date written into the file is the
header this plan avoids.

**Gate:** a fixture index with two versions of a dist. `use X:ver<1.0>`
installs 1.0 even though 2.0 is newest. Uninstalling 1.0 and re-running
fetches 1.0 again. A copy of the script in another directory reuses the
record and makes no fetch.

## F3 — a module next to the script is not found unless you `cd` there

Probed 2026-12-21: with `proj/app.raku` and `proj/lib/Foo.rakumod`,
`cd proj && rakupp app.raku` prints `hi`, but `rakupp proj/app.raku` from
anywhere else fails `Could not find Foo`. `lib` is searched relative to the
**current directory**. That is Nahita's complaint from 2023 in a new form, and
it breaks every script that is run by its path from cron, `PATH` or another
directory.

**The fix:** add the **script's own directory's `lib/`** to the search path,
after `lib/` in the current directory and before the store. The program's
directory itself is not added, because Python's version of that is a
famous shadowing trap (a `json.py` beside the script). Rakudo searches
neither, so this extends a convenience Raku++ already has, and changes no
program that runs on Rakudo. `rakupp install app.raku` already treats modules
under a literal `use lib` as local. The installer and the engine use one rule.

**Gate:** the probe above passes from three working directories. A module of
the same name in the store loses to the script's `lib/`, as the current
directory's `lib/` already wins.

## F4 — the native library is the dependency nobody listed

`--auto` installs `DBIish` fine, and then the program dies on its first call
with NativeCall's `Cannot locate native library`. Distributions can declare
this already: META6 allows `"requires": ["sqlite3:from<native>"]`, and
`tools/install.raku` parses `:from<native>` as "reportable, not fetchable"
(line 164).

**The fix: report it before the run, with the command for this platform.**

```console
installed DBIish:ver<0.6.7>:auth<zef:raku-community-modules> for app.raku
app.raku needs a system library that is not installed: sqlite3
  macOS:  brew install sqlite      Debian/Ubuntu:  apt install libsqlite3-0
```

- The hint table covers the libraries the top-100 declare or bind
  (`ssl`, `crypto`, `sqlite3`, `pq`, `mysqlclient`, `xml2`, `archive`, `curl`,
  `notcurses`, `gsl`), with brew, apt, dnf and winget spellings. That is a
  data file, not code.
- When a dist binds a library it did not declare (common), the same hint is
  added to NativeCall's own `Cannot locate` error, keyed by the library name.
- [BATTERIES-PLAN.md](BATTERIES-PLAN.md) §1 removes the most common case,
  SQLite, completely.

**Gate:** a fixture dist with a `:from<native>` dependency that cannot be
loaded produces the report before `MAIN` runs. A dist whose library is
present produces nothing.

## F5 — a failed fetch leaves half a closure behind

DEPS-PLAN records it: `use BSON::Simple` installed six dependencies, then
failed on `Base64::Native`'s build hook, and refused the module the user
asked for. The store keeps the six.

**The fix:** an `--auto` run records what it wrote. If the distribution the
program asked for does not install, it removes those writes, newest first,
before reporting. Distributions that were already in the store are never
touched.

**Gate:** in the fixture index, the last dist's build hook fails. Afterwards
the store's listing is byte-identical to the one before the run.

## F6 — after an engine upgrade, nothing should need reinstalling

[Coke]'s complaint is about Rakudo, where each release precompiles
everything again and a store is often tied to one installation. Raku++ shares
one store (`~/.raku`), and keeps its AST cache versioned (v45 at the time of
DEPS-PLAN). So the claim to check is **"upgrading Raku++ never asks you to
reinstall a module"**. If that is true, it is a selling point that belongs on
the install page. If it is false anywhere, that is the bug to fix.

**Gate (a measurement first):** install the 20 most-used dists with the
previous release, upgrade the binary, and run each dist's smoke line. Expect
no reinstall, a recompile of the AST cache on first load only, and that
recompile timed and reported.

## F7 — untested installs are invisible

`--auto` installs without test suites (only 1,182 of 2,584 distributions
pass their own suites here, so with tests on half the ecosystem could not be
fetched). That is the right default, but the store does not remember it.
This is DEPS-PLAN's open question 2. The answer proposed here is the
smallest one:

- `rakupp install --list` marks such dists `(untested)`.
- A later explicit `rakupp install X` of the same version runs the suite it
  skipped, and clears the mark when the suite passes.

---

## What the user experience becomes

```console
$ cat app.raku
#!/usr/bin/env -S rakupp --auto
use JSON::Fast;
use DBIish;
...
$ rakupp app.raku                       # or ./app.raku, or from any directory
installed JSON::Fast:ver<0.21.0>:auth<zef:timo> for app.raku
installed DBIish:ver<0.6.7>:auth<zef:raku-community-modules> for app.raku
{"ok":true}
$ rakupp app.raku
{"ok":true}
```

The author writes one file. The person running it types nothing they would
not type for a script with no dependencies. Versions travel only if the
author puts them on the `use` line, in plain Raku. `--exe --auto` remains
the answer for someone with no Raku at all.

## Order of work

| step | what | effort |
|---|---|---|
| S1 | F3: the script's own `lib/` | small, and safe without any decision |
| S2 | F2.1, F2.2: `:ver` honoured by `--auto`, and a missing pin fetched | small. DEPS-PLAN already lists F2.2 as open |
| S3 | F5: roll back a failed `--auto` | medium |
| S4 | F4: the native-library report and hint table | medium. Mostly data |
| S5 | F1: `#!` switches | small to build, **gated on open decision 1** |
| S6 | F2: the record keyed by its `use` lines too | small |
| S7 | F6: the upgrade measurement, then whatever it finds | measure first |
| S8 | F7: the untested mark | small |

## Gates, every step

- `t/deps/run.raku` (52 checks today) keeps passing, and each step adds its
  checks above. Each new check fails on the commit before its step.
- `t/install/run.raku`, `t/run.raku` and Roast unchanged.
- No step writes a file into the user's project directory. That is this
  plan's own invariant, and the gate checks it by comparing directory
  listings.

## Not in this plan

- **A header block, a `META6.json` for a script, a lock file, or a `freeze`
  command.** The `use` line already carries name, version and auth.
- **`rakupp https://…/app.raku`, running a script from a URL.** `rakupp
  install <url>` already installs a remote script's modules. Running remote
  code by URL deserves its own decision, not a line in this one.
- **Project-local stores (`raku_modules/`).** Pins answer the "different
  versions per script" need without a second store.
  [LOCKFILE-PLAN.md](LOCKFILE-PLAN.md) P3 covers projects if that need ever
  comes up.

## Open decisions

1. **F1: does a `#!` line's `--auto` count as consent?** The proposal is yes,
   with the guards listed in F1 and the stderr line for every fetch. The
   alternative is to honour it only on a terminal, after asking
   `install 2 modules for app.raku? [Y/n]` once per script. That is
   friendlier for the inexperienced user the revision protects, but it
   blocks cron and CI unless `--auto` is also given on the command line.
2. **F3: the script's directory itself as well as its `lib/`?** No, for the
   shadowing reason. Revisit only if users trip over it.
3. **F2: should `rakupp install app.raku` offer to write the pins into the
   `use` lines?** It would be a convenience for authors who want versions to
   travel, but it is a form of `freeze`. Left out unless asked for.
