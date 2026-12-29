# The Installer and the Store

`rakupp install Foo` downloads a distribution from the Raku ecosystem, runs
its tests, and installs it — into **the same on-disk store that Rakudo and zef
already share**. That sentence carries the whole design: there is no rakupp
package database, no private format, no import step. The store *is* the
interface between the engines, and this chapter is about both sides of it —
the layout that makes a directory tree function as a protocol, and the
installer that writes it.

The order of construction matters here. Raku++ could **read** the store long
before it could write it: Chapter 33 has `use` resolving zef-installed
modules straight out of Rakudo's install tree. Then the zef-compatibility work
gave the engine a **writer** — enough of `CompUnit::Repository::Installation`
that zef itself, running under rakupp, could install things. `rakupp install`
came last, as a thin, careful client of a writer that already existed. Install
is a new front door on machinery the engine already had.

## The layout

A store is one directory — a *prefix* — with this inside:

```
~/.raku/
├── version              the layout version (2), written by Rakudo
├── repo.lock            what writers flock before mutating anything
├── sources/<id>         one file per installed module source
├── dist/<dist-id>       one JSON file per distribution: its full META
├── short/<sha1(name)>/  the index: one entry per (module name, dist)
├── resources/<id>       content of each resource file and bin/ script
├── bin/<name>           one named, executable wrapper per bin/ script
├── precomp/             Rakudo's bytecode cache (rakupp ignores it)
└── rakupp-install/      the installer's own: provenance, index cache, log
```

The last line is not part of the layout. It is where `rakupp install` keeps
what only it reads: the `owned` list, the cached indexes, a trace log of every
run, and the per-script pins described below. A store only rakupp has written
has no `version` file, and rakupp's reader does not ask for one.

Every engine's default chain includes at least two prefixes. Rakudo's is
`home` (`~/.raku`) then `site`/`vendor`/`core` under its own installation;
rakupp searches `~/.raku` first and then the `site` and `vendor` of every
Rakudo that Homebrew or rakubrew installed — so a module zef installed for
Rakudo is found by rakupp with no configuration at all. The two installers
default to *different ends* of the
shared chain: zef writes Rakudo's site store, `rakupp install` writes `~/.raku`
(`--to` to aim elsewhere). Both engines read both.

The clever part of the layout is `short/`. A `use JSON::Fast` must find one
file among thousands without scanning anything, so the index is **addressed by
hash**: the directory name is the SHA-1 of the module name, and each file
inside it describes one installed distribution providing that name. The file's
*name* is the distribution's id; its *content* is five short lines:

```
$ cat site/short/E0FD4AFC…0FB899A/8270A3B9…41A908A
      # …/short/<sha1("File::Temp")>/<dist-id>
0.0.12                                ← version
zef:raku-community-modules            ← auth
                                      ← api
DBE25863E06AEC6820058FA548E27780308E6C43   ← the sources/ file to load
1375FC65817F5B56701E20EC2F4101028E8363F6   ← a checksum (see below)
```

Resolution is: hash the name, open the directory, pick the entry with the
newest first line that satisfies the `use` version constraint, load
`sources/<line 4>`. Three
lines of metadata, one pointer, done. The `dist/<dist-id>` JSON is *not* read
to resolve a `use` — it exists for everything else: `%?RESOURCES` and
`$?DISTRIBUTION` binding, listing, uninstalling.

## Two writers, one reader contract

Rakudo's writer and rakupp's writer produce interchangeable stores, but they
are not byte-identical, and the differences say what the contract actually is:

| | Rakudo / zef | Raku++ |
|---|---|---|
| `sources/` file name | SHA-1 of *module name + dist-id* | SHA-1 of the file's *content* |
| line 5 of a short entry | SHA-1 of the CRLF-normalised source — its precomp layer's validation checksum | the dist-id, repeated |
| `precomp/` | written and maintained | never written, never read |

Neither engine's reader cares about any of these. The `sources/` name is an
opaque token — you read whatever line 4 names; nothing recomputes the hash.
Line 5 is consulted only by Rakudo's precompilation machinery, which rakupp
does not participate in. That is the contract in practice: **filename of the
short entry, lines 1–4, and the blob those point at**. Everything else is a
writer's private convention riding along in a shared file.

(The formulas above are measured, not quoted from documentation: hash a real
store's entries and compare. Line 5 of a 2021-era entry in a long-lived home
store matches *no* current formula — the checksum recipe has changed across
Rakudo versions, which is itself evidence that nothing load-bearing reads it.)

One Raku++ divergence from Chapter 33 reads differently in this light: the
`:ver` of a `use Foo:ver<1.2+>` is checked against line 1 of each candidate
entry here, and against the `META6.json` version for a module found on the lib
path. `:auth` and `:api` are still not consulted when choosing among installed
distributions.

## The writer is the engine's

`CompUnit::Repository::Installation.install` is implemented in C++, in the
same method-dispatch code that serves every other built-in class:

```cpp
// src/Builtins.cpp
// $cur.install($dist, :$force) — write the CURI layout under `prefix`
// (sources/<sha>, short/<sha1(name)>/<dist-id>, dist/<dist-id> JSON,
// resources/, bin/). rakupp reads exactly this to resolve `use`.
```

It computes the dist-id as `sha1hex(name + "\0" + ver + "\0" + auth + "\0" + api)`,
which is **not** what that line looks like it does. `std::string + const char*`
stops at the terminator, so each `"\0"` appends nothing at all and the id is the
four fields simply concatenated. That is a bug frozen into a format: every
dist-id on every store on disk was computed this way, so adding the separators
would rename every record and orphan every installed distribution. The source
carries a comment saying exactly that, because it is the kind of line a reader
tidies up. It then writes each
provided module's source as a content-addressed blob, writes one short entry
per provided name, copies `resources/` and `bin/` payloads into `resources/`
(Rakudo's layout: `bin/` holds only the named wrappers, which carry a `rakupp`
shebang), and writes the
`dist/` record with a `files` map — relative path → blob id — which is what
later makes uninstall able to know exactly which blobs are this
distribution's. It returns the dist-id, and that return value is load-bearing:
the installer records it as provenance.

This writer exists because of zef, not because of `rakupp install`. Running
zef under rakupp meant implementing the parts of the `CompUnit` API zef
drives, and `.install` is the heart of it. When the time came to build our own
installer, the choice was already made: use the engine's writer through the
same public spelling zef uses —

```raku
# tools/install.raku
my $repo = CompUnit::RepositoryRegistry.repository-for-spec("inst#$prefix");
my $dist = InstallableDist.new(meta => %meta, root => $root.Str);
my $dist-id = with-repo-lock($prefix, {
    my $id = $repo.install($dist, :force($force || $repair || ?%e<replace>));
    record-owned($prefix, ~$id) if $id ~~ Str;
    $id
});
```

**What went wrong.** The first version constructed the repository by hand:

```
CompUnit::Repository::Installation.new(prefix => $to)
```

which parsed, ran, and installed nothing, silently. `.new` did not thread the
prefix through to the writer, so every file operation targeted `"/sources"` and
failed into the void. The fix was twofold: `repository-for-spec` was the
constructor that carried the prefix, and the writer now *refuses loudly* when
its prefix is empty rather than failing file-by-file in silence. A writer aimed
at a shared store does not get to guess. (`.new` has since learned to carry the
prefix too; the installer keeps the spelling zef uses.)

## The installer is a Raku program the binary carries

`rakupp install` and `rakupp uninstall` are not implemented in the binary — not
in C++, anyway. `main.cpp` recognises the command words (`reinstall` and `test`
are the same program under other flags) and rewrites its own
argument vector so the command becomes `rakupp install.raku …`:

```cpp
// src/main.cpp — the same trick `python -m pip` pulls, with a nicer spelling
const char* tool = isDocCmd ? "doc.raku"
                 : isUpgrade ? "upgrade.raku" : "install.raku";
g_embeddedTool = tool;
g_embeddedSrc  = isDocCmd  ? rakupp::docToolSource()
               : isUpgrade ? rakupp::upgradeToolSource()
                           : rakupp::installerSource();
```

Those three functions return the program's text, and the argument scan
recognises the name and takes the source from there instead of opening a file.
The text is a byte array in a translation unit that does not exist in the
repository: `cmake/EmbedTools.cmake` writes it into the **build** tree at build
time, from `tools/install.raku`, `tools/doc.raku`, `tools/upgrade.raku` and the
two guides `doc` reads, listed as the custom command's `DEPENDS` so editing any
of them rebuilds exactly that one file. (The third tool, `rakupp upgrade`,
replaces the engine itself with a newer release and has nothing to do with the
store. The same file also carries the `rakulib/` modules of Chapter 33.)

Three decisions are packed into that sentence, and each one was arrived at the
long way.

**Bytes, not string literals.** MSVC caps a single string literal at 16 KB, and
the installer is 149 KB, so a literal would have to be split into chunks — and a
chunk boundary is a thing to get wrong. `file(READ … HEX)` has no cap, needs no
escaping, and has no delimiter the content could accidentally contain. It is
what `src/AstEmit.cpp` has always done with serialized ASTs, for exactly this
reason.

**CMake, not Raku.** The obvious generator is a Raku program, since everything
else in `tools/` is one. But generating the blob would then require a working
`rakupp` — which is the thing being built. That forces the generated file to be
*committed*, and a committed generated file is a second copy of the installer in
git: one diff in the `.raku` and one in the `.cpp` for every edit. CMake needs
nothing but CMake, so the output can live in the build tree and the duplication
never arises.

**Compiled in, not shipped beside.** Which is the subject of the rest of this
chapter.

The guides are the one part that is not a straight copy. `docToolSource()`
splices them into `doc.raku`'s `my %DOCS;` declaration as `Q:to/…/` heredocs —
`Q` interpolates nothing and unescapes nothing, so Markdown goes in as it is.
`doc.raku` reads that hash before it goes looking on disk, so a checkout leaves
it empty and reads files, and a shipped binary answers from itself. The one
thing that could break it is a line in a guide spelled exactly like the heredoc
terminator, which would end the heredoc early and produce a doc tool that fails
to *parse* — at run time, in a binary that compiled perfectly. CMake is in no
position to check that, so the gate does.

The reasons for Raku-not-C++ are worth spelling out either way, because "write
the package tool in C++" is the default instinct and it is wrong here:

- It is dogfood: the project's own tooling running on the interpreter it
  ships, which is the policy everywhere else in the repo. What an installer
  actually does — parse index JSON, compare version ranges, join paths, run
  subprocesses, write a store — is the work Raku is short for and C++ is long
  for.
- It stays readable as a *program*, which matters for a tool whose failures
  are all about somebody else's distribution.

What is **not** a reason, though it reads like one: "so that `--exe` binaries
do not carry an HTTP client". An `--exe` binary is a compiled user program; it
can never be invoked as `rakupp install`, so its payload has nothing to say
about how the installer is written. And the size question is settled by where
the translation unit is linked, not by its language — the generated blob sits
in the CLI-only group beside `Js.cpp`, and a C++ installer in `main.cpp` would
have sat there just as well. The engine carries no network code for a
different and better reason: fetching is `curl` and unpacking is `tar`, both in
a subprocess, so no HTTP client, TLS stack, tar reader or index parser exists
in rakupp in *any* language. That is a property of this design, not a
consequence of choosing Raku.

### It used to be a *sidecar*, and that was the bug

The rewrite above once produced a **path**, looked up beside the executable:

```cpp
for (const char* rel : {"/../libexec/rakupp/install.raku",
                        "/../tools/install.raku"}) {
    std::string cand = exeDir + rel;
    if (std::ifstream(cand).good()) { script = cand; break; }
}
```

The argument for shipping the file separately was that the installer changes at
ecosystem speed and the engine at engine speed, so decoupling them would let one
be fixed without rebuilding the other. In practice they shipped in the same
release every time, and the decoupling only ever produced its failure mode: a
binary with no installer. `COPY rakupp` into a container, a bare `rakupp.exe`
dragged out of the Windows ZIP, a package that installed `bin/` and skipped
`libexec/` — each one earned "cannot find install.raku beside this binary", and
the fix was always for the *user* to reassemble a pair the project had split.

A cadence that never materialised is not worth a path the user has to get
right. Nothing is looked up now, so there is no wrong path to have.

The program is 3,129 lines and its shape is a pipeline. It was 840 lines when
this chapter was first drafted (2026-08-19), and the additions are worth naming
because most of them are not in the pipeline below: `--list` and `--check` and
`--gc`, `reinstall` and `test`, installing from a local path, the REA archive
fallback when a name is not in the fez index, the `rakulib`
shadowing rule that skips a distribution whose name a bundled shim answers
(the plan says `provided by rakupp, not fetched`), a trace log, and `--auto`,
the mode the engine itself calls.

**Index.** `https://360.zef.pm/index.json` — the fez ecosystem's index, one
JSON array of every distribution's META plus an archive path. Cached in
`~/.raku/rakupp-install/` for 24 hours; `--refresh` refetches;
`RAKUPP_INSTALL_INDEX` substitutes a file or URL, which is how the test suite
runs without a network and how a mirror slots in.

**Resolve.** Breadth-first over `depends`, newest satisfying version first,
`:from<native>` and `:from<bin>` dependencies reported but not fetched, plan
reversed at the end so dependencies install before their dependents:

```
$ rakupp install --dry-run JSON::Class
plan (6 distributions, dependencies first):
  JSON::Fast:ver<0.20.1>:auth<zef:timo>   https://360.zef.pm/J/SO/JSON_FAST/…
  JSON::Name:ver<0.0.7>:auth<zef:jonathanstowe>   …
  JSON::OptIn:ver<0.0.2>:auth<zef:jonathanstowe>   …
  JSON::Unmarshal:ver<0.18>:auth<zef:raku-community-modules>   …
  JSON::Marshal:ver<0.0.25>:auth<zef:jonathanstowe>   …
  JSON::Class:ver<0.0.21>:auth<zef:jonathanstowe>   …
dry run: nothing written
```

`--no-deps`, or `RAKUPP_INSTALL_NO_DEPS=1`, stops the walk at the names given.
It is for deb and rpm builds: the resolver looks only in the store it writes,
which for a package is an empty directory, so it would copy into the package
every dependency the package manager had already installed. A declared
dependency that no store on the search path holds is reported and is not an
error.

**Fetch and verify.** Transport is `curl` and `tar` — present on every
platform this targets, TLS certificate verification on (the installer never
passes `-k`). And the archive URLs above contain their own second factor: fez
archives are content-addressed, the path stem *is* the SHA-1 of the tarball.
A fetched archive is hashed and refused on mismatch, so a compromised mirror
or a truncated download cannot become an installed module. When an index
entry carries no checksum in its path, the installer says so out loud rather
than pretending the gate applied.

**Three ways in, one path out.** Everything above is what a *name* goes
through. A directory argument is not resolved — it already is a
distribution, and only its dependencies go to the resolver — and a URL is
fetched and unpacked into a directory first. All
three then produce the same entry, so Test and Write below have no idea which
one they are serving. That is the whole reason `url-dist-entry` ends by calling
`local-dist-entry` on what it unpacked rather than building an entry itself: a
second construction of the same thing is a second thing to keep correct.

The URL forms are a `.tar.gz` archive and a github.com repo or `/tree/` page,
rewritten to the tarball github already serves. `/tree/REF/SUBDIR` reaches a
distribution inside a monorepo, which is the shape that prompted it — the URL
someone has is the one from their address bar, not one they would have to
construct. And the fetch-and-verify paragraph above is exactly where the three
stop being equivalent: **a URL cannot be verified.** A fez archive's URL carries
the SHA-1 of its own contents; an arbitrary URL names nothing about the bytes it
will deliver. So a URL install prints the TLS-only note rather than quietly
skipping a gate the reader has just been told about. `uninstall` refuses a URL
for a related reason: the store is keyed by name, and learning the name behind a
URL would mean fetching it first, which is not a thing an uninstall should do.

Two more kinds of argument arrived later, and both end in the same entry
shape. **A directory of module files with no `META6.json`**, or one module
file, is not a distribution, but it can stand for one. The directory gives
the module files directly in it; `-r` takes those below it too. When it lies under the `lib/` of a
checkout — a `META6.json` in some directory above it — the entry is that
checkout's, and every module file found in the directory (with `-r`, below it
too) that the META's `provides` does not list is added to it. The META is the
only place a name, a version and a dependency list are written down. Giving the
found files an identity of their own would put a partial second copy of the
distribution in the store, and `use` would choose between the two by version.
With no `META6.json` above, an identity is made: version 0, named for the
namespace the modules share, its dependencies whatever the files `use`:

```
$ rakupp install -r loose
loose: no META6.json above it — installing module Acme::Util
  as Acme::Util:ver<0>                  (one line, wrapped here)
```

Loose modules have no version to tell one copy from the next, so the
directory's always replaces the store's.
**A program** contributes no entry at all, only wants: its `use` and `need`
lines, read as text, because a program whose dependencies are missing is
exactly the program that cannot be compiled to find them. Nothing states a
version for a want that a scan found, so one the store already answers is
left alone:

```
$ rakupp install app.raku
app.raku: a program — installing the 2 modules it uses, not the program
2 of the modules found by reading the source are installed already
nothing to install
```

**Build.** A distribution that ships a build step has it run before its
tests, by either of zef's two protocols: a `builder` class named in the META,
or a `Build.rakumod` at the root with a `build` method (or only a `MAIN`).
The hook is a child rakupp that sees the target store as `-I inst#<prefix>`,
so a builder the plan just installed resolves. The ecosystem's build recipes
read their toolchain out of `$*VM.config` behind a `$*VM.name eq 'moar'` test,
so for the duration of the hook, and only there, the child answers in that
dialect with this machine's real compiler and flags.

**Test.** Before a distribution is installed, its own `t/` suite runs under
rakupp — dependencies were installed first, so the tests see them. This gate
earned its keep on its very first live run: JSON::Unmarshal 0.18's suite
failed one test under rakupp, the installer refused the whole chain, and the
failure became an engine bug report (a real bug — named-argument
unmarshalling — since fixed). `--no-test` is the documented override, and it
is a statement about what "installed" means here: not "files copied" but
"demonstrated to work under this engine, on this machine". The suite runs with
`RAKUPP_DEPS=0`, so a test that uses a module its META never declared fails
here as it does under Rakudo instead of having the module fetched for it.
`rakupp test Foo` is the gate alone: it installs the dependencies, runs the
suite, and leaves `Foo` out of the store.

**Write.** The engine's `.install`, under a real `flock` on the store's
`repo.lock` (two new builtins, `rakupp-repo-lock`/`-unlock`, because the
store is shared and a half-written short entry is another engine's crash).
Then the returned dist-id is appended to `<prefix>/rakupp-install/owned` —
one line per distribution *this tool* installed. That file is the whole
provenance system, and uninstall is its consumer.

## A `use` that fetches, on request

`rakupp --auto app.raku` runs a program whose modules are not installed. The
loader of Chapter 33 reaches the point where it would report a missing module
and instead starts a child:

```
rakupp install --auto --for=app.raku No::Such
```

with `RAKUPP_DEPS=0` in its environment, so that nothing the child loads can
ask again. When the child exits 0 the loader searches the stores once more.
The engine still carries no network code: it has started the installer.

It is opt-in. The first design fetched on any miss with no option to type, and
was revised after it shipped (`DEPS-PLAN.md`, 2026-10-14): too dangerous a
default for someone new to the language. Without `--auto`
nothing is fetched and the error names the two commands that would. Three
things never fetch even with it: a `require`, a `--sandbox` run, and a binary
built with `--exe` — though `--auto --exe` fetches while *compiling*, so the
binary can embed what it found.

The `--auto` mode of the installer is its own short path, and differs from the
pipeline above in four ways:

- **It says nothing unless it installs.** One `installed …` line per
  distribution goes to the program's stderr; stdout stays the program's.
- **No test gate.** The distributions install with their suites unrun. The
  person asked for the program to run, not for an audit.
- **A typo guard.** A name one or two edits away from a far more depended-on
  name is refused with `did you mean …?`, and installs only when the `use`
  carries an `:auth<…>` or a `:ver<…>`. A mistyped `use` is otherwise a way to
  run a stranger's code. On the zef index of 2026-10-14 the guard refused 4 of
  9,698 module names (the count is the installer's own comment).
- **The rest of the program comes along.** The child reads the program's other
  `use` lines and installs what the store lacks in the same run, so the first
  miss is the last.

What a script's first run chose is written down, in
`rakupp-install/scripts/<sha1 of the script's path>.json`: every module name a
fetched distribution provides, with its version and auth. The loader reads
that record and, for a pinned name, takes that version from the store rather
than the newest — unless the `use` now asks for a version the pin does not
satisfy. So a script keeps running against what it first ran against, after
something newer is installed for another program. An edit keeps the pins; a
move starts over.

## Update means add

`rakupp install Foo` with a newer version available installs the newer version
**beside** the old one. Nothing is removed; the store's resolution — pick
among short-entry siblings by version — does the rest, and an installed
program pinned to `:ver<1.2.3>` keeps resolving to it. This is not an
implementation shortcut, it is what the layout wants: the store is
content-addressed and append-friendly, and "replace" would be a delete
wearing a trench coat. Reclaiming space is uninstall's job, explicitly.

## Uninstall is garbage collection

Deleting from a shared, content-addressed store is the hard half, which is
why it landed last and why the checker (below) was written *before* the
delete path. `rakupp uninstall Foo` refuses two ways before it touches
anything:

- **Not installed by us.** If the dist-id is not in `rakupp-install/owned`,
  it is zef's (or something else's), and removing another manager's
  installation silently is a surprise in someone else's tool. `--force` for
  people who mean it.
- **Still depended on.** Any other installed distribution whose `depends`
  names a module this one provides blocks the removal, with the dependents
  named.
A bare name that matches *several* installed distributions is not one of the
refusals. Two versions behind one name is the ordinary result of an upgrade —
the store keeps versions side by side by design — and `zef uninstall` answers
it by matching every installed distribution against the spec and removing each
one that matches. rakupp does the same, saying how many it found first. The
refusal this replaced asked for a version instead, and the identity it asked
to be typed (`Foo:ver<1.0>`) is a redirection to every shell that would have
had to pass it through, which left the name unremovable in practice.

Each match still goes through the two gates above on its own, and a match a
gate refuses does not stop the others: what was removed is reported line by
line, and the exit code reports that something asked for did not happen.

The removal itself is ordered by failure mode, under the same `repo.lock`:

1. **Index entries first** — every `short/<sha1(name)>/<dist-id>` this
   distribution owns. A crash after this step leaves orphaned blobs, which is
   wasted disk; the reverse order would leave live index entries pointing at
   deleted blobs, which is a broken `use`.
2. **Blobs nothing else references.** The `files` maps of every *other*
   `dist/` record are the mark phase; only unreferenced blobs are swept. Two
   distributions shipping a byte-identical file share one blob under rakupp's
   content-addressed writer, and the suite pins that the shared blob survives
   the first uninstall.
3. **The dist record last** — a crash mid-way leaves a record that still
   describes what remains to finish.

Note what provenance does *not* do: nothing stops zef from removing a
distribution rakupp installed. The store has no owner field, and adding one
would break the symmetry that makes the whole arrangement work. `owned` binds
only rakupp's own destructive path; politeness is enforced at home.

## The checker

`rakupp install --check` walks one store and reports; it fixes nothing:

```
$ rakupp install --check
store: /Users/ash/.raku
store check: 3 distributions, 0 broken, 0 unreferenced blobs
```

It distinguishes two severities. **Broken** — an unreadable `dist/` record, a
short entry pointing at a missing dist record, a missing blob behind a live
entry, a blob that no longer holds the bytes it was named for, a provided
module with no index entry — each is a `use` that will fail or a record that
cannot be trusted, and any of them makes the exit code 1.

That fourth one is why the store being content-addressed is worth the
indirection it costs: a blob's file name IS the SHA-1 of its content, so
"still the right bytes" is a question with an exact answer and nothing to
record alongside. It is asked only of the records this installer wrote — zef
and Rakudo name their blobs by something else, so hashing theirs would report
every one of them damaged, and the summary says how many were checked for
presence only rather than letting `0 broken` imply more than was asked:

```
$ rakupp install --check
store: /Users/ash/.raku
BROKEN: fez (43BE78BF…) lib/Fez/CLI.rakumod: sources/70C8E494… holds
  different bytes (SHA-1 DA39A3EE…)           (one line, wrapped here)
  4 distributions not installed by rakupp: blobs checked for presence,
  not content                                 (one line, wrapped here)
store check: 135 distributions, 1 broken, 0 unreferenced blobs
```

A blob truncated to nothing was the case that made presence alone
insufficient, and it is worse than an absent one: `stat` is satisfied, so the
record still answers "already installed" to every attempt to repair it, and an
empty module compiles, so `use` SUCCEEDS and imports nothing. An installed
`fez` in that state answered every subcommand with silence and exit 0 — its
script is one `use Fez::CLI`, and an empty `Fez::CLI` left the program with no
`MAIN` to run. No error anywhere to go on (issue #72).
**Unreferenced blobs** are wasted disk, reported and exempt: in a shared
store, a blob this engine cannot account for might be another writer's, and a
checker that "cleans" what it does not understand is how shared state gets
destroyed. There is deliberately no `--fix`. Removing them is a separate
command, `rakupp install --gc`, which builds the same picture under the lock
and leaves a store alone if any `dist/` record in it is unreadable: deleting
against an incomplete live set is how a collector eats an installation.
`--gc --dry-run` lists what it would remove.

## What went wrong: damage travels between engines

The checker's first run on a real machine found real damage — and the story
is a compressed lesson in what sharing a store means.

A July experiment (zef running under rakupp, mid-debugging) had left a
`File::Temp` registration in the home store whose source blob no longer
existed: a live short entry pointing at a deleted `sources/` file. It sat
there for a month without a symptom, because **Rakudo's precomp cache was
serving `use File::Temp` without ever touching the store's blob** — the
dangling pointer was behind a cache hit. The first mutation of that store in
a month (the lock file the new uninstall path created) perturbed the mask,
Rakudo revalidated, followed the dangling entry, and began dying *at compile
time* on any `use File::Temp` — while rakupp kept working, because its
reader skips an entry whose blob is missing and falls through to the site
store, where zef's intact copy lives.

Read that again with the roles labelled: a **rakupp**-era write broke
**Rakudo**, a month later, unmasked by a **third** tool's lock file, and the
two engines disagreed about whether anything was wrong because their readers
degrade differently. A shared store is shared blast radius. That is why every
mutation locks, why uninstall orders its deletions by what a crash would
leave behind, why the checker exists and reports the store path it checked —
and why it was written before the code that deletes.

(The cleanup itself was two file moves — the stale entry and its dist record
out of the store — after which both engines loaded File::Temp again. The
checker, the refusals and the ordering all predate the first real damage they
were designed for; the damage predates them all.)

## Interchange, stated precisely

What "rakupp and zef are interchangeable" means, claim by claim, each one
gated in CI or verified on a real store:

| Claim | Evidence |
|---|---|
| rakupp reads zef-installed modules | Chapter 33's resolver; the whole module battery runs on zef-installed deps |
| Rakudo reads rakupp-installed modules | a 7-distribution graph (`License::SPDX` ← `JSON::Class` ← …) installed by `rakupp install` loads under Rakudo from the same store, resources included — `License::SPDX.new.licenses.elems` is 727 under both |
| zef itself runs under rakupp | zef's install path drives the engine's `.install` — the same writer `rakupp install` uses |
| the stores compose | one `~/.raku` holding zef-written and rakupp-written distributions side by side resolves under both engines; the two entry dialects differ only in lines no reader consults |
| mutation is coordinated | both writers `flock` the same `repo.lock` (on Windows rakupp proceeds unlocked, and says so) |

And the honest boundary of the claim: **precompilation does not travel.**
Rakudo's `precomp/` is keyed to its compiler build and rakupp neither writes
nor invalidates it; rakupp's own AST cache (Chapter 30) lives outside the
store entirely, in `~/.cache/rakupp/precomp`, and is off by default. Each
engine's cache is private state layered over shared truth — which the
File::Temp story shows is exactly where the seams are: the store stayed
consistent between engines, and it was a *cache* that made them disagree.

The suite behind all of this is `t/install/run.raku` — 164 checks, fully
offline (a fixture index, local archives, a scratch `HOME`), covering the
plan, the checksum refusal, the test gate, additive updates, every uninstall
refusal, the deletion ordering, shared-blob survival, and `--check` clean
before and after every mutation. Two smaller gates stand beside it:
`t/deps/run.raku`, 57 checks on `--auto` and on what stays fatal without it,
and `t/installed/run.raku`, 13 checks on a binary copied into a bare prefix
with no `rakulib/` near it and an empty `HOME`. All three run in CI on every
push.
