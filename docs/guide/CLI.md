# The command line

Everything `rakupp` accepts on the command line: running programs, the
perl-style one-liner family (including in-place editing), module preloading,
the environment and reproducibility knobs (`--env-file`, `RAKUPP_OPT`,
`--seed`, `--stack-size`), what a run did as it did it (`--stagestats`,
`--trace`, `--repl-after`), the developer loop (`--watch`, `rakupp doc`,
shell completion), the profiler, and the inspection/compile modes. Mode flags
(`-c`, `--lint`, `--exe`, …), `-I`, `-M` and the run knobs are
position-independent and composable — `rakupp -I lib --lint prog.raku` and
`rakupp --lint -I lib prog.raku` are the same command — and everything after
the program token belongs to the program. The perl line-loop family
(`-n -p -a -l -0 -i -F`) is the exception: it is recognized only *before* a
mode flag, so `rakupp -n -c prog.raku` works while `rakupp -c -n prog.raku`
answers `Illegal option -n`. The refusal exits 0 and does nothing, so a
scripted `rakupp --lint -a f.raku` passes while analysing nothing — put the
family first. `-x` composes in either order.

```
rakupp prog.raku --lint      # --lint is in prog.raku's @*ARGS, not ours
```

A bare `--` ends option parsing early (`rakupp -- -strange-name.raku`).
Unknown options print `Illegal option …` and Rakudo's usage line, and exit 0, for
compatibility.

## Running programs

| Form | Meaning |
|---|---|
| `rakupp FILE ARGS…` | run a file; `ARGS` land in `@*ARGS` |
| `rakupp URL ARGS…` | run a program from an `https://` link — [below](#a-program-at-a-url) |
| `rakupp -e 'CODE' ARGS…` | one-liner (`-e'CODE'` glued also works) |
| `rakupp - ARGS…` | program text from stdin |
| `… \| rakupp` | same, implicit — for *running*: `-c` and `--lint` want the input named (`rakupp -c -`), and a bare `… \| rakupp -c` is a usage error, exit 4 |
| `rakupp` | the REPL, at a terminal |

- **A single-dash long option is accepted as a typo.** `-lint`, `-exe`,
  `-color=never`, `-env-file=x.env` and the other long names are unambiguous —
  none is a valid short cluster — so rakupp takes them, at any option position
  and with a `=VALUE`, and says so on stderr:
  `note: treating '-lint' as '--lint'`. The courtesy stops where the options
  stop: at the program file, at `--`, and at `-e`, after which the tokens are
  the program's.
- `-I <path>` — add a module search directory (repeatable, `-Ipath` works).
- `-M <module>` — load a module before the program runs (repeatable;
  `-MFoo` glued and `-m` both work — `-m` is a Perl-ism Rakudo rejects).
  It is not applied to a REPL session: `rakupp -M Foo` at a terminal opens a
  session without Foo. `--mcp` and `--jupyter` do preload.
  The program behaves as if it began with `use Foo;` *on its own first
  line*, so error line numbers do not shift.
- `-x` — perl's flag: the program starts at the first line that begins
  with `#!` and names `raku`; whatever precedes it (a mail header, the prose
  of a document the script is embedded in) is not code. A file with no such
  line is refused (`No Raku script found in input`, exit 2), and so is `-x`
  with `-e`. One divergence from perl: the skipped lines are blanked, not
  removed, so an error's line number still matches the file as an editor
  shows it (perl counts from the `#!` line). Clusters like the rest of the
  perl family (`-nx`). `-x` itself composes with `-c` and the other source
  modes in either order; the rest of the family must precede them (see above).
- `--env-file=FILE` — load `KEY=VALUE` lines into the environment before
  anything runs; see [The environment](#the-environment) below.
- `--seed[=N]`, `--stack-size=N` — pin the random generator, size the
  recursion ceiling; see [Pinning a run](#pinning-a-run---seed-and---stack-size).
- `--sandbox[=language]` — run code you did not write. The program may
  compute, print and read standard input, but it cannot touch files, start
  processes, open sockets or call native code, and `%*ENV` starts empty. The
  interpreter enforces this, and so does the operating system underneath it
  (Seatbelt on macOS, Landlock and seccomp on Linux). Where the OS cannot,
  plain `--sandbox` refuses to run, and `--sandbox=language` runs with the
  interpreter's checks alone; `rakupp -V` shows which applies. It works with
  a program, `-e`, the REPL and `--mcp`; see [SANDBOX.md](SANDBOX.md).
- `--color=auto|always|never` — ANSI colour on stderr and in the REPL; see
  [When something dies](#when-something-dies).
- `--hints` — performance hints on stderr (`RAKUPP_HINTS=1`); see
  [Performance hints](#performance-hints---hints).
- `--rat=num|fat|check|compare` — run a numeric program with Nums where it
  has Rats, keep its Rats exact past 64 bits, or find out where they come
  from (`RAKUPP_RAT`); see [Rats as Nums](#rats-as-nums---rat).
- `--detect-races` — report data races between threads, and exit 66; see
  [Finding data races](#finding-data-races---detect-races).
- `--stagestats`, `--trace`, `--repl-after` — what a run did, as it did it;
  see [Inside a run](#inside-a-run---stagestats---trace-and---repl-after).
- `--completions=bash|zsh|fish` — a completion script for the shell; see
  [Shell completion](#shell-completion).
- `--watch` — rerun on change; see [The developer loop](#the-developer-loop---watch).
- `rakupp doc SYMBOL` — look a builtin, method or operator up offline; see
  [Looking things up](#looking-things-up-rakupp-doc).
- `--doc` — render the program's POD to stdout instead of running it: as in
  Rakudo, BEGIN, CHECK and INIT run (and `DOC` phasers, which run only
  under `--doc`), the mainline, MAIN and END do not.
- `-q` / `--quiet` — drop what a mode says about itself; see
  [Quiet](#quiet-mode) below.
- `-v` / `--version`, `-V` / `--info` / `--version-full`, `-h` / `--help` —
  from any position.
  `-v` (and its long spelling `--version`) is one line — the release, the
  `git describe` commit the binary came from, the build date, and the
  platform it targets:

  ```
  Raku++ 4.0.0 (2026-09-12) arm64-darwin
  ```

  A build that is not a release says so in the same field, because that is
  what `git describe` already calls it — `Raku++ 3.28.0-6-gcb851ea-modified
  (2026-09-12) arm64-darwin`. The release number is never printed twice; if
  the tag and the built-in version ever disagree, both appear and the odd one
  is labelled `build`.

  The REPL banner opens with the same version, so a pasted session names its
  build too: `Raku++ 4.0.1 — \h for help, ^D to exit` from a release,
  `Raku++ 4.0.1-184-g55788fb5 — …` from a commit after it.

  At a terminal that line is followed by a dim pointer to `--info`, because a
  bug report that arrives without the compiler, the FFI backend and the path of
  the binary that answered costs a round trip to get them. Piped, redirected or
  under `-q` the pointer is not printed, so what a script captures is the one
  line above and nothing else.

  `-V` is the full report: the same identity as an aligned block, plus the
  Raku version implemented, the compiler that made the binary, the FFI
  backend NativeCall found, and the path of the binary that answered — the
  last one matters on a machine with more than one build. Quote `-V` whole
  in a bug report.

  ```
  Raku++  4.0.0 }i{ a Raku interpreter and compiler in C++
  Raku    6.d (6.e with `use v6.e.PREVIEW`)
  Build   v4.0.0, 2026-09-12
  Target  arm64-darwin, clang 17.0.0
  FFI     libffi: libffi.dylib (abi 1)
  Exe     /home/me/.rakupp/bin/rakupp
  Home    https://raku.online
  ```

  The split is Rakudo's: `-v` answers briefly, `-V` answers fully. Both long
  spellings are ours — Rakudo has only `-V` — for the scripts where one shift
  key is the whole difference. `--info` is the general case of `--ffi-info`,
  `--precomp-info` and `--exe-info`: the same question asked of the binary
  itself rather than one of its parts. `--version-full` is the same report
  under the name someone who knows `--version` would guess.

  Camelia is drawn as 🦋 at a terminal in a UTF-8 locale, and as `}i{` — the
  three ASCII characters every terminal draws alike — anywhere else. On
  Windows the terminal must also be Windows Terminal or VS Code: the classic
  console window behind `cmd.exe` and PowerShell draws a boxed `?` instead.
  A pipe, a file and a CI log always get the ASCII form, so captured output
  is the same bytes on every machine; `RAKUPP_UNICODE=0` or `=1` forces
  either.
  A UTF-8 locale is not a promise that the font holds an astral glyph, which
  is why the default is the cautious one.

### A program at a URL

```sh
rakupp https://github.com/antononcube/Raku-Mathematica-Serializer/blob/main/examples/Serializer-profiling.raku
```

The program is fetched with `curl` — the transport `rakupp install` uses, so
the engine itself has no HTTP or TLS code — and then runs as a file would:
the arguments after the URL land in `@*ARGS`, and `$?FILE`, `$*PROGRAM-NAME`
and every backtrace name the URL. Every mode that reads a program takes one
(`-c`, `--lint`, `--exe`, which names its binary after the file); `--watch`
does not, having nothing to watch.

- **A GitHub file page works as it is.** The link in the address bar
  (`…/OWNER/REPO/blob/REF/PATH`) is read as the file it shows, from where
  GitHub's Raw button points. Any other web page is refused rather than
  parsed: give the link to the file itself.
- **`https://` only.** A program fetched over plain `http://` could have been
  changed on its way, so rakupp will not run one — and curl is told not to
  follow a redirect down to it. To run one anyway, fetch it yourself:
  `curl -sSL URL | rakupp -`. `file://` URLs work too.
- **Modules are not fetched for it.** A program that uses modules that are not
  installed fails the way a local one does, and the error names the URL in
  both commands it offers: `rakupp install URL` installs what the program uses,
  and `rakupp --auto URL` installs it and runs.

### Quiet mode

`-q` (or `--quiet`) is one option, taken by every mode, before or after
its command. It drops the lines a mode prints *about itself* — progress,
success, banners — and never a mode's product, its warnings or its errors.
A quiet run that succeeds prints nothing; one that fails prints what it
always did.

| Mode | What `-q` drops |
|---|---|
| `install`, `reinstall`, `uninstall`, `test` | the plan, progress, `already installed:`, `provided by rakupp:`, `done:`, and the per-dist detail under `--list`'s identity lines — not warnings, refusals, failures, the identity lines themselves, or the `--check` and `--dry-run` reports |
| `deps` | the count under the tree, and the notes about where a name was resolved — not the tree |
| `-c` | `Syntax OK` (the exit code is the verdict) |
| `--lint` | the summary line; findings stay |
| `--exe`, `--aot`, `--bundle` | `Compiled …`, the embedded-module list and `--exe`'s count of natively compiled module routines; a module that could *not* be embedded is still reported |
| the REPL, `--mcp` | the banner |
| `--jupyter-install`, `--precomp-clean`, `--precomp-*=on\|off`, `--ast-roundtrip` | the success line |
| everything else | nothing — accepted, no effect |

## The one-liner family

The perl flags, with Raku semantics where the two disagree (each
divergence listed below):

| Flag | Meaning |
|---|---|
| `-n` | run the body once per input line, in `$_` (files in `@*ARGS`, else stdin) |
| `-p` | `-n`, then print `$_` after each line |
| `-a` | autosplit the record into `@F` (implies `-n`) |
| `-F<sep>` | set the autosplit separator (implies `-a`) |
| `-l` | accepted as a no-op — lines already arrive chomped, `-p` re-adds the newline |
| `-0777` | slurp mode: one record per **file** |
| `-0` | NUL-separated records (the `find -print0` partner) |
| `-i[.ext]` | with `-n`/`-p`: edit the argument files in place |

Flags cluster exactly as in perl: `-lane`, `-pi.bak`, `-0777pe`. An `e`
ends the cluster and takes the code (`-ne'say $_'`); an `i` takes the rest
of the token as the backup extension — including perl's famous `-pie` trap,
where the `e` becomes the extension.

### Cookbook: perl ↔ rakupp

```bash
# uppercase every line
perl   -ne 'print uc'            f.txt
rakupp -ne 'say $_.uc'           f.txt

# second whitespace-separated field
perl   -lane 'print $F[1]'       f.txt
rakupp -lane 'say @F[1]'         f.txt

# CSV second column (literal separator)
perl   -F, -lane 'print $F[1]'   f.csv
rakupp -F, -ane  'say @F[1]'     f.csv

# split on a run of digits (regex separator — note the explicit /…/)
perl   -F'[0-9]+'  -lane 'print join "|", @F'   f.txt
rakupp '-F/\d+/'   -ane  'say @F.join("|")'     f.txt

# sed-style in-place edit, with a backup
perl   -pi.bak -e 's/foo/bar/'                  *.txt
rakupp -pi.bak -e '$_ = $_.subst("foo", "bar")' *.txt

# whole-file (slurp) transform, in place
perl   -0777 -pi -e 's/\n\n+/\n/g'                        f.md
rakupp -0777 -pi -e '$_ = $_.subst(/\n\n+/, "\n", :g)'    f.md

# consume find -print0
find . -name '*.log' -print0 | perl   -0ne 'print "$_\n"'
find . -name '*.log' -print0 | rakupp -0ne 'say $_'
```

Inside an `-i` loop the current file is available as `$*ARGV`:

```bash
rakupp -ni -e 'say $*ARGV.IO.basename ~ ": " ~ $_' *.conf
```

### Where we deliberately differ from perl

- **`-F STR` is a literal separator**, with `\t`-style escapes (`-F'\t'` is
  a TAB). Perl treats every `-F` value as a perl regex — but perl regex
  syntax is not Raku regex syntax (`[0-9]+` means something else here), so
  the regex form is the explicit `-F/…/` spelling, in Raku regex syntax.
- **Records arrive chomped** (Raku's `lines()` semantics); `-p` re-adds the
  terminator (`\n`, or `\0` under `-0`). This is what perl's `-l` adds, so
  `-l` is a no-op here.
- **`-i` refuses loudly where perl is silent**: no file arguments is an
  error (perl edits *stdin* with a warning); `-i` without `-n`/`-p` is an
  error (perl silently ignores it); a file that cannot be opened is
  reported, skipped — and the exit code is 1 (perl exits 0). `-0` (NUL
  records) does not combine with `-i` at all; use line mode or `-0777`.

## Pinning a run: `--seed` and `--stack-size`

**`--seed=N`** pins `rand`, `pick`, `roll` and everything else the random
generator feeds, so a run reproduces: the same seed gives the same
sequence, on the program's thread and on every `start` block's thread (each
thread draws its own sequence, seeded from `N` plus the order in which the
threads first asked). An explicit `srand` in the program still wins after
it, as it always did. The seed only covers the random generator — hash
iteration order is insertion order here and never varied, so there is
nothing else to pin.

A bare **`--seed`** picks a seed, announces it on stderr, and runs with it —
which is how a flaky test gets a number to rerun with:

```
$ rakupp --seed t/flaky.raku
rakupp: --seed=64757666
…
$ rakupp --seed=64757666 t/flaky.raku      # the same run
```

The seed is not Rakudo's: rakupp's generator is `erand48`, so `--seed=42`
here and `srand(42)` under Rakudo produce different numbers.

**`--stack-size=N[K|M|G]`** sizes the stack of the thread the program runs
on, which is the recursion ceiling: the interpreter stops a runaway
recursion with `X::Recursion` while a margin of stack remains, and the
depth it allows is a function of this size. The default is 1 GiB — about
50,000 nested Raku calls on this engine — and a bare number is MiB
(`--stack-size=64` is 64 MiB, about 3,000 calls), from `1M` upwards. The
depths for every mode live in one place,
[MEMORY.md](MEMORY.md#recursion-depth-in-practice). It
shapes a *run*: a program, the REPL, an `--mcp` or `--jupyter` session. A
size the OS refuses is reported and the program runs on the default
instead. (`RAKUPP_MAIN_THREAD=1`, the knob Cocoa GUI programs use, runs the
program on the process's own stack, and this flag does not apply.)

## The environment

**`--env-file=FILE`** loads `KEY=VALUE` lines into the environment before
anything runs — the option is applied where it is read, so a `RAKULIB` from
the file is seen by the module loader, and a later option sees the
variables too. The grammar is dotenv's, the useful subset: blank lines and
`#` comments are skipped, an `export ` prefix is allowed, a value may be
single-quoted (taken raw) or double-quoted (`\n`, `\t`, `\r` and `\\`
apply), and an unquoted value runs to the end of the line with a trailing
` # comment` dropped. **A variable the shell already has is kept** — the
file supplies defaults, it does not override the environment (node's rule
too). A file that cannot be opened is an error, as is a line that is not
`KEY=VALUE` (reported with its line number). Repeatable; later files do not
override earlier ones either, for the same reason.

```
$ cat .env
DATABASE_URL=sqlite://dev.db
export DEBUG=1
$ rakupp --env-file=.env app.raku
```

**`RAKUPP_DEPS=0`** makes `--auto` do nothing. It is for a harness whose
child processes inherit `--auto` through `RAKUPP_OPT` and must not fetch:
`rakupp install` sets it for the test suites and build hooks it runs
([MODULES.md](MODULES.md#when-a-module-is-missing)).

**`RAKUPP_OPT`** holds standing options, prepended to every `rakupp`
command line — `PERL5OPT`, `NODE_OPTIONS` and `GOFLAGS` are the same idea.
Tokens are whitespace-separated; a single- or double-quoted token keeps its
spaces. The variable may hold *options only*: a token that would start the
program (`-e`, `-`, `--`, a file name, a `-ne`-style cluster) is refused
with the token named, so an environment can shape how programs run but
never replace what runs. The command line's own options come after the
variable's, so they win where order matters (a later `-I` outranks an
earlier one); a mode from the variable and another from the command line
is the usual `Cannot combine` error.

```
$ export RAKUPP_OPT='-I lib -M Test::Helpers'
$ rakupp t/thing.raku        # runs as rakupp -I lib -M Test::Helpers t/thing.raku
```

`--watch` is accepted here too, and then applies to every run, which is rarely
what a shell profile wants. The watch loop's own child carries
`RAKUPP_WATCH_CHILD=1` and ignores the inherited flag, so a `--watch` in
`RAKUPP_OPT` re-runs your program rather than spawning watchers of watchers.

Output buffering needs no flag: `$*OUT` is unbuffered, as under Rakudo, so
a `say` reaches a pipe as it is written (python's `-u` is the default
here). An output-heavy program can buy the block buffer back with
`$*OUT.out-buffer = 65536`.

## Inside a run: `--stagestats`, `--trace` and `--repl-after`

**`--stagestats`** (Rakudo's flag) prints, on stderr once the run is over,
how long each phase took and how long every module load inside the run
took — nested where a module's own `use` loads another:

```
$ rakupp --stagestats -I lib app.raku
…the program's output…
Stage precomp (miss):     0.32 ms
Stage lex     :     0.03 ms
Stage parse   :     0.15 ms
Stage check   :     0.09 ms
Stage run     :    99.80 ms
  use Outer                         97.18 ms
    use Inner                       40.22 ms
  use JSON::Native                   2.26 ms
```

`precomp` is the parsed-program cache lookup ([CACHING.md](CACHING.md)):
a hit replaces `lex` and `parse` outright, which is the number the cache
exists to show you. `check` is the undeclared-variable pass. Module loads
happen inside `run` (a `use` executes when the program starts), so their
times are part of that line, not extra to it; a module already loaded is
not listed again. The program's own output is untouched.

**`--trace`** (bash `-x`) prints every statement to stderr as it runs — the
file, the line and the source line, following calls into subs and into
modules:

```
$ rakupp --trace -I lib prog.raku
[trace] prog.raku:2  sub f($n) {
[trace] prog.raku:6  for 1..2 -> $i {
[trace] prog.raku:7  say f($i);
[trace] prog.raku:3  my $k = $n + 1;
2
[trace] prog.raku:7  say f($i);
[trace] prog.raku:3  my $k = $n + 1;
3
[trace] lib/Outer.rakumod:1  unit module Outer; use Inner; sub outer() is export { inner() }
```

Declarations come first — a `sub` is hoisted before the mainline starts,
which is why line 2 is traced before line 6 — and a loop body is traced
once per iteration. A `use` is traced once, when it loads. A statement
that is one of several on a line is traced by its line, so the line text
repeats. Values are not shown; the line is.

**`--repl-after`** (python's `-i`) runs the program, then opens a session on
whatever it left behind: its variables, subs and classes are live at the
prompt, `\v` lists them, `\q` leaves. Arguments after the file are the
program's `@*ARGS`, a `sub MAIN` is dispatched the way it would be in a
plain run, and the program's `END` blocks run when the session ends, as
the session's own do. An `exit` in the program is reported, not obeyed —
the point of the flag is what comes after — and so is an uncaught error,
whose backtrace prints and whose state is then there to inspect:

```
$ rakupp --repl-after app.raku data.csv
Raku++ 3.25.0 — \h for help, ^D to exit
…app.raku's output…
(app.raku finished; its declarations are live — \v lists them, \q quits)
> say %totals
```

The banner comes first, before the program's own output: the session is
announced when the run starts, not when the prompt appears.

The session opens whether or not stdin is a terminal — the flag is the
request — so a script can pipe questions into it. `-q` drops the banner
and the "declarations are live" line.

The key that ends a session is the console's, not rakupp's: `^D` on Unix,
`^Z` on an empty line followed by Enter on Windows. The banner and `\h` name
whichever one applies where they are printed. `\q` and `exit` work everywhere.

## Performance hints: `--hints`

**`--hints`** runs a program as usual and, on stderr, points out a construct
that costs far more than it looks, once per source line, with what to write
instead. It changes nothing the program computes. It is off by default,
because Rakudo prints nothing there and a program's stderr is part of what it
does. It sets `RAKUPP_HINTS=1` in the environment, as `--color` sets
`RAKUPP_COLOR`, so child processes hear it too.

```
$ rakupp --hints -e 'my $n = 10**4; say (1 + 1/$n) ** $n'
hint: line 1: an exact Rat raised to 10000: its numerator and denominator run to about 40000 digits each, and the result becomes a Num anyway; write the base with a Num (1e0 instead of 1) to compute in Num directly
2.718145926825225
```

| Knob | Meaning |
|---|---|
| `--hints` | turn the hints on for this run |
| `RAKUPP_HINTS=1` | the same, as an environment variable; `0` or empty is off |

The one hint so far, when it fires and what to do about it, is in
[HINTS.md](HINTS.md). Its static counterpart is the `exact-power` rule of
`--lint` ([LINT.md](LINT.md)).

## Rats as Nums: `--rat`

In Raku a decimal literal is a Rat, and so is one Int divided by another.
A Rat is exact, and it makes everything it meets a Rat: after
`my $h = 1 / $n`, every product and sum that `$h` takes part in is a
fraction of two integers, reduced after each operation. A numeric program
written the ordinary way therefore computes with Rats throughout, and runs
many times slower than the same program on Nums, which are machine floats.

`--rat` is a run that says where a program's Rats come from, a run that
compares the program both ways, and two switches that go in opposite
directions: `num` for speed, and `fat` for
[a program that has to stay exact](#staying-exact---ratfat-and-rat-overflow).

```raku
# integrate.raku
sub f($x) { $x * $x + 1 }
my $n = 2_000_000;
my $h = 1 / $n;
my $s = 0;
for ^$n -> $i { $s += f($i * $h) * $h }
say $s.Num.round(1e-9);
```

**`--rat=check`** runs the program as written and, when it ends, reports on
stderr. The program's own output is untouched.

```
$ rakupp --rat=check integrate.raku
1.333333083

--rat=check: integrate.raku

Divisions that made a Rat
  line 4  once  my $h = 1 / $n;

Variables that held a Rat
  $s  line 5  Int once, then Rat 2,000,000 times
  $h  line 4  Rat once

With --rat=num
  integrate.raku  0 literals and 1 division give Nums

A Num is a 64-bit float: 0.1 + 0.2 is no longer exactly 0.3, and a division by
zero fails at the division. To see what that does to this program:
  rakupp --rat=compare integrate.raku   run it each way; compare the output and the time
  rakupp --rat=num integrate.raku       run it with Nums
The other way, where the program has to stay exact:
  rakupp --rat=fat integrate.raku       a Rat that outgrows 64 bits becomes a FatRat, not a Num
```

One division, run once, is why two million additions were Rat additions.
The run is slower than a plain one, because every store into a scalar and
every division is recorded.

Each count is a number of assignments, sorted by what the variable held
afterwards. "Int once, then Rat 2,000,000 times" is written with "then"
because the variable held each type once, in that order. A variable that
goes back and forth is given as plain counts, with how often it left Rat for
Num:

```
  $zr  line 14  Rat 2,314,718 times, Num 1,825,134 times, going from Rat to Num 196,685 times
```

That is [mandel-rat.raku](../../tools/bench/types/mandel-rat.raku) at 900 ×
700. Each point starts from `0.0`, a Rat, and after a few squarings the exact
result needs a denominator past 64 bits, which makes it a Num. So 196,685
points finished on Nums as written, and `--rat=num` gives the same checksum
59 times faster.

**`--rat=compare`** runs the program three times: as written, with
`--rat=num` and with `--rat=fat`. It says how long each took and whether each
output agrees with the program as written. It exits 0 when every run that
finished printed the same, and 1 when one differs.

```
$ rakupp --rat=compare integrate.raku
--rat=compare: running integrate.raku three times
  as written      2.653 s
  --rat=num       0.383 s   6.9 times faster
  --rat=fat       2.683 s
  With --rat=num the output is the same (1 line).
  With --rat=fat the output is the same (1 line).
```

Here Nums are enough: the output does not change, and the run is seven times
shorter. A program whose digits are the point reads the other way.
[tools/bench/pi.raku](../../tools/bench/pi.raku) computes π by Machin's
formula on plain fractions, and says nothing about what its numbers are:

```
$ rakupp --rat=compare tools/bench/pi.raku 40
--rat=compare: running tools/bench/pi.raku three times
  as written      0.007 s
  --rat=num       0.007 s
  --rat=fat       0.008 s
  With --rat=num the output differs in 1 of 2 lines, first at line 1:
    as written   3.1415926535897936
    --rat=num    3.141592653589794
  With --rat=fat the output differs in 2 of 2 lines, first at line 1:
    as written   3.1415926535897936
    --rat=fat    3.1415926535897932384626433832795028841971
```

Only the last line is π to forty digits. A Num holds about sixteen: as
written the series left Rat at its third term, and with `--rat=num` it was
never in it.

Three things about the runs:

- **The program really runs three times,** so a program that writes files or
  talks to a network does that three times.
- **A file on standard input** (`< data.txt`) is given to every run; a
  terminal or a pipe is not read, and the runs get an empty input.
- **The exact run may never end:** a value squared in a loop doubles its
  digits each time round. It is given ten times what the run as written took,
  five seconds at the least, and is stopped there with a line saying so. The
  other two are still compared. On Windows, where a run cannot be stopped,
  the exact run is left out.

**`--rat=num`** runs the program with Nums. It works with `--exe` too, where
the gain is larger: the program above compiles to a binary that takes 2.4 s
as written and 0.03 s with `--rat=num --exe -O` (Apple M4).

| Knob | Meaning |
|---|---|
| `--rat=num` | decimal literals are Nums, and a division gives a Num |
| `--rat=fat` | a Rat that outgrows 64 bits becomes a FatRat, not a Num |
| `--rat=check` | run as written; report where the Rats come from |
| `--rat=compare` | run as written, with Nums and exact; compare the output and the time |
| `--rat=off` | as written, whatever the environment says |
| `RAKUPP_RAT=num`, `fat` or `check` | the same switch as an environment variable |

### What `--rat=num` changes

Each file of the program, the main one and every module it loads, is changed
in memory after it is parsed and before any of it runs. The source is not
touched, and neither is the parsed-module cache: the next run without the
flag gets the program as written.

- A decimal literal is a Num: `0.1` is `0.1e0`. So are `<1/3>`, `½` and
  `:16<A.8>`, and `<0.5>` is a `NumStr`.
- A division gives a Num: `$a / $b`, `$x /= $b`, `@a »/» $b`. The right
  operand is multiplied by `1e0` first, and a literal operand becomes a Num
  literal, so `1 / $n` runs as `1e0 / $n`.
- Nothing else changes. `div`, `%` and `**` give what they gave, an Int stays
  an Int, and a Complex division is a Complex division.

A Num is a 64-bit float, so three things a program can observe do change:

- **Sums of decimals are no longer exact.** `0.1 + 0.2 == 0.3` is False, and
  `say 0.1 + 0.2` prints `0.30000000000000004`.
- **A division by zero fails at the division.** `1 / 0` is a Rat that
  only dies when it is printed; `1e0 / 0` is a Failure at once.
- **The type is Num.** `.nude`, `.numerator`, `~~ Rat` and a `multi` on `Rat`
  no longer apply.

A file that depends on the third is left as it is: **a file that names
`Rat`, `FatRat`, `Rational` or `RatStr`, or calls `.nude`, `.numerator` or
`.denominator`, runs as written.** For the main program one line on stderr
says so; for a module `--rat=check` lists it as kept. The modules built into
rakupp are always kept, and a file that declares an `infix:</>` or
`infix:<*>` of its own keeps its divisions and has only its literals changed.

**What a kept file declared a Rat stays a Rat.** The values that reach it now
come from files that compute with Nums, so its declarations take a Num the
way the coercion type `Rat(Num)` does: a Rat is taken as it is, a Num is
converted with `.Rat`, and anything else is refused as before.

```raku
# Bank.rakumod, kept: it names Rat
sub cents(Rat $x) is export { ($x * 100).Int }

# the program, switched
say cents(19.99);        # 1999: $x is the Rat 1999/100
```

This covers a `Rat` parameter, a `has Rat` attribute and a `my Rat` variable.
`.Rat` finds the simplest fraction within 1e-6, so `0.1 + 0.2` arrives as
3/10, and a literal with more than six decimal places arrives rounded to a
nearby fraction. Two declarations are not covered:

- a `multi` with other candidates in the same file is left to dispatch as
  written, so a Num goes to the `Num` candidate if there is one and is
  refused if there is not;
- a `--> Rat` return type still refuses a Num.

### What it does not reach

These still give Rats under `--rat=num`:

- `**` with a negative exponent (`2 ** -1`), `[/]`, and `X/` or `Z/` between
  two lists;
- a string that becomes a number: `+"0.5"`, a value from `@*ARGS` or
  `prompt`;
- `.Rat`, `Rat.new` and `FatRat`, which ask for one by name;
- code compiled at run time: an `EVAL` string, a code block inside a regex.

Such a Rat becomes a Num at the first operation it shares with a Num, and at
any division. `--rat=check` shows the variables that still hold one.

A module that exports a `/` for its own type sees the right operand after
the multiplication by `1e0`: an Int there arrives as a Num. If that matters,
declare the operator in the file that uses it, or leave the flag off.

### Staying exact: `--rat=fat` and `$*RAT-OVERFLOW`

A Rat's denominator has 64 bits. Arithmetic that needs more gives a Num, so
a computation that starts exact can stop being exact part of the way
through, without a word:

```raku
# harmonic.raku
my $s = 0;
for 1..60 -> $i { $s += 1 / $i }
say $s.^name, " ", $s;
```

```
$ rakupp harmonic.raku
Num 4.679870412951737
$ rakupp --rat=check harmonic.raku
...
Variables that held a Rat
  $s  line 2  Int once, then Rat 46 times, then Num 14 times
$ rakupp --rat=fat harmonic.raku
FatRat 4.6798704129517378171888468119245
```

**`--rat=fat`** makes such a result a FatRat, whose numerator and denominator
have no limit. Nothing else changes: a Rat that fits is still a Rat, and
nothing in the program's tree is rewritten. It works with `--exe`, where the
binary keeps the setting.

It is Raku's own dynamic variable, set for the whole run. **`$*RAT-OVERFLOW`**
says what an overflowing Rat becomes, and rakupp reads it as Rakudo does,
with or without the flag:

| `$*RAT-OVERFLOW` | a Rat past a 64-bit denominator |
|---|---|
| `Num` | becomes a Num; the default |
| `FatRat` | becomes a FatRat; what `--rat=fat` makes the default |
| `CX::Warn` | becomes a Num, with a warning: `Downgrading Rat 1 / 1208925819614629174706176 to Num` |
| `Failure` | is a Failure: `Upgrading of Rat 1 / 1208925819614629174706176 not allowed` |
| `Exception` | dies with that message |

```raku
{
    my $*RAT-OVERFLOW = FatRat;     # for this block and what it calls
    ...
}
PROCESS::<$RAT-OVERFLOW> = FatRat;  # for the rest of the program, every thread
```

A program that sets the variable itself is obeyed where it does, under any
`--rat` value.

[tools/bench/pi.raku](../../tools/bench/pi.raku) is a whole program for it:
Machin's formula on plain fractions, with nothing in the source about what
its numbers are. It prints as many digits of π as it is asked for, when it is
run exact, and a thousand take 0.14 s:

```
$ rakupp --rat=fat tools/bench/pi.raku 50
3.14159265358979323846264338327950288419716939937510
FatRat, 50 digits asked for
$ rakupp tools/bench/pi.raku 50
3.1415926535897936
Num, 50 digits asked for
```

Three things to know before using it on a long computation:

- **Exact numbers grow.** Each multiplication adds the digits of its
  operands, so a value squared in a loop doubles in length every time
  round: after twenty squarings of `1/3` the denominator has half a million
  digits. An iteration that a Num runs in constant time may not finish at
  all when it is exact. `--rat=check` shows which variables overflow and how
  often, which is the place to look first.
- **Only arithmetic stays exact.** `sqrt`, `sin`, `exp` and `pi` are Nums
  whatever they are given, as in Rakudo, and a Num makes what it meets a Num.
- **Rakudo folds a literal expression before the setting applies:**
  `(1 / 2**40) * (1 / 2**40)` is a Num there even under
  `my $*RAT-OVERFLOW = FatRat`, because it is computed while compiling.
  rakupp computes it when it runs, so it is a FatRat. With variables the two
  agree.

## Finding data races: `--detect-races`

**`--detect-races`** runs a program under the race detector. It records
which thread touched each variable, array element and length, hash entry
and set of keys, and attribute, and which synchronization ordered those
accesses: an `await`, a `Lock`, a `Channel`, a `Supply`, a `⚛` operation.
Two accesses from different threads, at least one a write, that nothing
orders are a data race. Each is reported once, on stderr, when the program
ends. A run that raced exits 66, and one that failed keeps its own status.
stdout is untouched.

```
$ rakupp --detect-races counter.raku
127301
rakupp: data race on $n
  write at line 2 (thread T4, a start from line 2)
  previous write at line 2 (thread T2, a start from line 2)
  nothing orders them: no Lock, await, Channel, Supply or ⚛ between the two threads
rakupp: 1 data race (235,624 occurrences)
```

A race in a module names the file, and the access that found it lists the
routines it was in:

```
$ rakupp --detect-races -Ilib words.raku
8
rakupp: data race on the keys of %counts
  write at line 4 of lib/Tally.rakumod (thread T1, a start from line 5)
    in sub note-word, called at line 3
    in sub count-all, called at line 5
  previous read at line 4 of lib/Tally.rakumod (thread T2, a start from line 5)
  nothing orders them: no Lock, await, Channel, Supply or ⚛ between the two threads
  (inserting a key, deleting one or assigning the whole hash changes its keys,
  and every lookup reads them)
```

| Knob | Meaning |
|---|---|
| `--detect-races` | the detector, for this program; the program's own child processes run without it |
| `RAKUPP_RACE=1` | the same, as an environment variable, which child processes inherit |

The detector watches what the interpreter runs, so it is refused with the
compilers, `--target=js` and `--cnp`, and it turns the loop
kernels off. What it sees and what it misses is in
[faq/threads.md](faq/threads.md), "How do I find a data race?".

## `--profile`

`--profile` prints a routine-level wall-time profile to stderr after the
run; `--profile=FILE` writes it to a file, and a `.json` extension switches
to the machine-readable form.

```
$ rakupp --profile tools/bench/fib.raku
514229
Profile — wall time; builtins are attributed to their caller
  excl(ms)   incl(ms)      calls  routine
   340.598    340.598    1664079  fib (/home/me/rakupp/tools/bench/fib.raku:1)
```

(The routine's file is printed as the path the run resolved, never a bare
basename, with the line it was declared on; the milliseconds are one
machine's and will differ on yours.)

A `multi` sub or method gets one row per candidate, named with its
signature, so the candidates that share a name are told apart:

```
     1.437      1.462         10  multi quicksort($pivot, *@rest) (/home/me/rakupp/examples/quicksort.raku:10)
     0.025      0.025         11  multi quicksort() (/home/me/rakupp/examples/quicksort.raku:9)
```

The JSON form carries the same as `"line"` and, for a candidate,
`"signature"`; `"name"` stays the bare name.

Reading it:

- **calls** — exact invocation count.
- **incl(ms)** — wall time inside the routine *and everything it called*.
  Recursion counts once: a recursive routine's inclusive time is the wall
  time of the whole tree, not the sum over every frame.
- **excl(ms)** — inclusive minus time spent in *profiled* callees. Builtins
  are not separately profiled, so their cost lands in the calling routine's
  exclusive time — a routine that spends its life in `.sort` will show that
  time as its own.
- Multi candidates are profiled per candidate (same name, one row each);
  bare blocks land in their enclosing routine.
- The program's own output is untouched — a profiled run's stdout is
  byte-identical to an unprofiled one.

Boundaries: `--profile` applies to interpreted runs only (a `--exe`-compiled
binary has no interpreter inside — use the OS profiler there), and the
disabled hooks cost nothing measurable, so there is no separate
"profiling build".

## Checking and inspecting

| Flag | Meaning |
|---|---|
| `-c` | compile-check only, print `Syntax OK` (parse + the undeclared-variable and undeclared-routine checks — BEGIN does not run, unlike Rakudo); `-q` drops the `Syntax OK` |
| `--lint` | static analysis; `-q` drops the summary (see [LINT.md](LINT.md)) |
| `--fmt` | format source in the house style — whitespace only, gated on parse, same-program and idempotence. `-i` rewrites in place (`-i.bak` keeps backups), `--check` names files that would change (exit 1), `--diff` shows what (see [FMT.md](FMT.md)) |
| `--ast` | print the parsed AST (`--dump-ast`, `--target=ast` are aliases) |
| `--rakuast` | print the **RakuAST view** of the program — the same tree `.AST` builds, as an indented class-name tree, with the Raku each node renders back to in a second column. The value is a comma list, like `--slim`'s: `tree` drops the source column, `attrs` adds each node's scalar attributes, `compunit` wraps it the way `.AST(:compunit)` does, and they combine (`--rakuast=tree,compunit`). `tools/rakuast-oracle-dump.raku` prints the bare tree from Rakudo, so comparing the two engines is a `diff`. `--target=rakuast` is the same flag, without the comma list |
| `--target=parse\|ast\|rakuast\|js\|cpp\|raku` | one spelling for every backend — see [Choosing a backend](#choosing-a-backend) |
| `--ast-roundtrip` | prove the AST survives the precomp cache format |
| `--highlight` | syntax-highlight to HTML (`--ansi` for terminals) |
| `--doc-links` | every construct of the program, linked to its page on docs.raku.org: a list, or the program annotated (`--html`, `--ansi`), or `--json` — see [Linking a program to its documentation](#linking-a-program-to-its-documentation---doc-links) |
| `--precomp-*` | the parsed-module cache (see [CACHING.md](CACHING.md)) |
| `--ffi-info` | which FFI backend NativeCall will use (see [FFI.md](FFI.md)) |
| `--exe-info BIN` | a compiled binary's embedded build manifest (version, mode, `--slim` cuts, `--static`) |

### Diagnostics as data: `--json`

`-c --json` and `--lint --json` print the findings as one JSON array on
stdout, one object per finding, and nothing else there:

```
$ rakupp --lint --json prog.raku
[
{"file": "prog.raku", "line": 1, "severity": "warning", "rule": "unused-variable", "message": "'$x' is declared but never used"},
{"file": "prog.raku", "line": 4, "severity": "error", "rule": "undeclared-variable", "message": "'$y' is not declared"}
]
```

`severity` is `error`, `warning` or `note`; `rule` is the stable id
([LINT.md](LINT.md) lists them), with `parse-error`,
`undeclared-variable` and `undeclared-routine` for the compile failures; `line` is 1-based and
there is no column — the parser records lines. A clean `-c --json` prints
`[]` (no `Syntax OK`). Exit codes are unchanged: `-c` exits 2 on a parse
error and 1 on an undeclared variable or routine, `--lint` 2 / 1 / 0 for errors /
warnings / clean. The `--lint` summary line still goes to stderr, where a
consumer reading stdout never sees it (`-q` drops it). This is the
editor-integration surface for a tool that does not speak LSP; the one
that does is `--lsp`.

### `--lsp`: the language server

`rakupp --lsp` speaks the Language Server Protocol on stdin/stdout, for an
editor that talks to a server rather than shelling out per file. It parses what
the editor sends and answers with the same findings `-c` and `--lint` produce,
each underlined on the token it is about, so the errors an editor underlines
are the errors a build would report. It also answers hover, completion and
go-to-definition from the file's declarations and the built-in reference. It
never runs the file.

Start it the way the editor wants — a command of `rakupp --lsp`, no arguments —
and it runs until the editor closes the connection. `--stdio`, which some
clients append (VS Code's does), is accepted and changes nothing; stdio is the
only transport. Outside `--lsp` it is an illegal option. Malformed or hostile input
is dropped rather than fatal: the framing rejects an impossible
`Content-Length`, the parser caps nesting depth, and a bad `\u` escape ends
the string instead of the process. Setting it up in VS Code, what each
diagnostic means and what hover and completion know are in
[integrations/LSP.md](integrations/LSP.md); Emacs has
[integrations/EMACS.md](integrations/EMACS.md).

### Undeclared variables are refused before the program runs

An undeclared variable is a compile error, not a run-time one. Before a program
starts — and under `-c`, `--cpp`, `--bundle`, `--aot` and `--exe` — rakupp walks
the whole unit and refuses it if a variable is used that nothing declares:

```
$ rakupp t.raku
===SORRY!=== Error while compiling t.raku
Variable '$y' is not declared
at t.raku:3
------> say ⏏$y;
```

Nothing of the program runs, so a typo on line 90 no longer shows up after 89
lines of output. The check is one-sided by design: it stands down and says
nothing whenever the unit can conjure names it cannot see — `EVAL`, a symbolic
reference `::($name)`, `require`, or an import it cannot resolve on the module
search path — because refusing a program that works would be far worse than the
late error it replaces. `no strict` silences it too, but only where the pragma
reaches: it is lexical, so the check is back on at the closing brace of the
block that asked for it (and `use strict` turns it back on inside one). For the
same reason it reports a name only when the source declares it *nowhere*; a
variable declared in another scope is left to the run.

The REPL is untouched (each line is its own unit, and a mistake there costs you
one line), and so is an embedding host's `rk_run`, whose interpreter may already
hold globals no static pass over the source can see. `RAKUPP_NO_DECLCHECK=1`
turns the check off.

`--lint` is the separate, softer tool: warnings about declared-but-unused
variables, unreachable code and the like, none of which stop a program. It does
report this check too, as an `error:` line rather than a warning, so that
analysing a file never says less than running it would — a file `rakupp` refuses
must not come back from `--lint` as "no issues found".

## When something dies

An uncaught error prints its message, then where it happened and how the
program got there:

```
boom in baz with 2
  in method Foo::baz at t1.raku line 3
      3 |     method baz($x) { die "boom in baz with $x" }
  in method Foo::bar at t1.raku line 2
  in sub helper at t1.raku line 7
  in block <unit> at t1.raku line 10
```

The message stays line 1, so a script that reads it with `head -1` keeps
working. Below it, one line per live call, innermost first, and the source
line of the frame the error came from.

| Knob | Meaning |
|---|---|
| `--ll-exception` | every frame, nothing folded, no limit (Rakudo's flag) |
| `RAKUPP_BACKTRACE=full` | the same, as an environment variable |
| `RAKUPP_BACKTRACE=0` | the message alone, no frames |
| `--color=auto\|always\|never` | ANSI colour: `auto` (the default) means a terminal, unless `NO_COLOR` is set; `always` colours even into a pipe; `never` never. The same switch governs the REPL's prompt, echo and error colour. `--colour` is accepted too |
| `NO_COLOR` | no ANSI colour, by the no-color.org convention (present and non-empty) |
| `RAKUPP_COLOR=0` / `=1` | what `--color=never` / `always` set; the environment form |
| `TERM=dumb` | the REPL is plain: no colour, no line editor, a bare `> ` prompt and line-by-line reads. Emacs sets it for `M-x run-raku` and `M-x shell`, which cannot follow cursor movement. `RAKUPP_COLOR=1` still colours |
| `RAKUPP_UNICODE=0` / `=1` | the non-ASCII glyphs in rakupp's own output — `-V`'s Camelia — off or on. The default is on at a terminal in a UTF-8 locale (on Windows, Windows Terminal or VS Code) and off into a pipe, so captured output is the same bytes everywhere |

On Windows `auto` asks one more question: a console only *renders* an escape
sequence once virtual-terminal processing is on, and rakupp turns it on at
startup. Where that fails — a console older than Windows 10 1511 — `auto` gives
you plain text rather than a prompt reading `<-[1;32m>`. `--color=always` still
overrides, for a session piped into something that does render escapes.

The whole story — errors with two positions (`fail`, `await`), how `warn` and
syntax errors report, and the `$!.backtrace` API — is
[TRACER.md](TRACER.md).

## The developer loop: `--watch`

`--watch` runs the command, then reruns it whenever the program file
changes — or any `.raku`/`.rakumod` under the `-I` directories, `lib/` or
`RAKULIB`. It composes with `-c` and `--lint`, which makes a live check
loop:

```
$ rakupp --watch --lint prog.raku
prog.raku:1: warning: '$x' is declared but never used [unused-variable]
rakupp --lint: 1 warning, 0 notes in prog.raku
[watch] exit 1 — watching prog.raku (^C stops)
[watch] prog.raku changed; rerunning
rakupp --lint: no issues found in prog.raku
[watch] exit 0 — watching prog.raku (^C stops)
[watch] prog.raku is gone; stopping
```

That is a directory with no `lib/`. The line reads "watching prog.raku **and
the module directories**" only when there is something else to watch: a `-I`
path, a `RAKULIB` entry, or a `lib/` beside the program.

Each run is a fresh process with the same command line (minus `--watch`),
so nothing leaks between runs; the program's stdin, stdout and stderr are
the terminal's. Changes are found by polling every 300 ms — the program
file by content, the library trees by modification time and size — with
no kernel watcher to set up. The loop needs a program *file*: `-e` code
and a stdin program have nothing to watch. `^C` stops it, and so does the
program file disappearing, which is reported.

## Looking things up: `rakupp doc`

`rakupp doc SYMBOL` looks a builtin, method, operator or syntax form up in
the language reference, offline — `go doc`, `perldoc -f`, `pydoc`:

```
$ rakupp doc trim
REFERENCE.md › 6. Methods by receiver › On `Str`
    say '  hi  '.trim;               # → hi

REFERENCE.md › Appendix B — all methods
    to to-json to-posix today toggle total trans tree trim trim-leading
    …
```

The content is [REFERENCE.md](REFERENCE.md), every example of which was
executed on rakupp and shows its real output, with [FEATURES.md](FEATURES.md)
as the second source; each hit is shown under its heading trail. Table
rows come first (they carry the meaning column), then code examples, then
prose. `.trim` and `trim` are the same question; a symbol made of
punctuation (`<=>`, `»`, `Z`) is matched as a substring, a name as a whole
word. `--code` keeps only the examples, `--all` shows every hit instead of
the first dozen; several symbols at once are answered one after another.
An unknown symbol exits 1. Like the installer, the command is a Raku program
(`tools/doc.raku`) that the binary carries and dispatches to — and it carries
the two guides with it, so `rakupp doc` answers from an executable with
nothing beside it. `RAKUPP_DOCS=DIR` reads them from that directory instead,
which is how you check an edit to `REFERENCE.md` before rebuilding.

## Linking a program to its documentation: `--doc-links`

`rakupp doc SYMBOL` answers about one name. `rakupp --doc-links prog.raku`
answers about a whole program: every keyword, routine, method, operator, type,
special variable, quoting form and regex construct in it, each with the page
on [docs.raku.org](https://docs.raku.org) that documents it. Nothing runs, and
nothing is fetched — it works offline.

```
$ rakupp --doc-links examples/wordcount.raku
examples/wordcount.raku: 27 pages on docs.raku.org for 46 constructs (index of 2026-11-07)

Syntax
  my                  9, 18, 20, 21  https://docs.raku.org/syntax/my
  heredoc :to         9              https://docs.raku.org/syntax/heredocs%20%3Ato
  …
Routines
  Str.lc     18          https://docs.raku.org/type/Str#routine_lc
  Seq.Bag    18          https://docs.raku.org/type/Any#method_Bag  (documented on Any)
  Bag.total  20          https://docs.raku.org/type/Baggy#method_total  (documented on Baggy)
  .value     28, 29      https://docs.raku.org/routine/value  (invocant not known: Pair, Enumeration)
  …
Operators
  infix <=>          28             https://docs.raku.org/language/operators#infix_%3C=%3E
  prefix ^           28             https://docs.raku.org/language/operators#prefix_%5E
  …
```

The list is grouped — Syntax, Types, Routines, Operators, Variables, and the
program's own declarations last — and each group is in the order the program
first uses its entries. `rakupp doc prog.raku` is the same list: when the
argument to `doc` is a Raku file that exists, it is a program, not a symbol.

| Format | |
|---|---|
| (default) | the list above |
| `--html` | one self-contained page: the program highlighted, every construct a link (its tooltip says what it is), the list beside it; pointing at a construct lights up its other uses and its list entry |
| `--ansi` | the program in the terminal with each construct a clickable link (OSC 8 — iTerm2, kitty, WezTerm, GNOME Terminal, the VS Code terminal), then the list |
| `--json` | every linked span (`line`, `col`, byte `start`/`end`, UTF-16 `from`/`to`, `label`, `url`, `note`, `exact`) and the deduplicated `pages`; what the playground's Docs tab reads |

**How a construct is resolved.** The highlighter's tokens say where each
construct is and what kind of word it is; the parser says what it means where
a word cannot — that this `-` is prefix and that one infix, that `=` is an
item or a list assignment, that `Point` is the program's own class. A method
links to the page of its invocant's type when that type is known without
running anything — a literal, a declared type (`my Int $n`), a sigil (`@a` is
an Array), `T.new`, or a chain of methods whose result type is fixed
(`$text.lc.comb(…).Bag` is a Bag) — and walks up the type's parents to the one
that documents it: `@a.sort` is List's, `.total` on a Bag is Baggy's. When the
type is not known it links the page that lists every type's version of the
method, and the note names them; the HTML underlines those links dashed. A
method, sub or class the program declares links to the line that declares it.
A built-in with no page on docs.raku.org (a Raku++ extension) is listed at the
end. A program that does not parse still gets the links the tokens alone can
give, with a note saying so.

**Where the links come from.** docs.raku.org publishes the index its own search
uses (`/assets/searchData.json`): every page, every routine on every type with
the anchor the site gives it, every operator heading. Anchors cannot be
derived from names — on the Str page `uc` is `#routine_uc` and `contains` is
`#method_contains` — so the binary carries a copy of that index,
`src/raku_docs_index_gen.cpp`, and every URL it prints is one the site itself
links to. The index date is in the summary line. `tools/gen-raku-docs-index.raku`
regenerates the copy (`--fetch` downloads a new index with curl; nothing else
touches the network). The pages describe Rakudo; where Raku++ behaves
differently, its own guides say so.

## Shell completion

`--completions=bash`, `=zsh` or `=fish` prints a completion script for the
shell, generated from the binary's own flag table — so it travels with the
binary rather than with a copy in this page. That table is maintained beside
the option parser rather than derived from it, so an accepted alias can be
missing from it: `-m`, `--colour`, `--terminal`, `--emit-cpp` and `--js` all
work and are deliberately not offered. The `--target=` *values* are offered,
so `--target=` completes to `parse ast js cpp raku`. Flags complete with their descriptions (zsh,
fish), a `=` option completes its values (`--color=` offers `auto`, `always`,
`never`), the first word completes to a file or a subcommand (`install`,
`uninstall`, `reinstall`, `test`, `doc`), and everything else completes to
files.

```bash
eval "$(rakupp --completions=bash)"                     # bash, in ~/.bashrc
eval "$(rakupp --completions=zsh)"                      # zsh, in ~/.zshrc (after compinit)
rakupp --completions=fish > ~/.config/fish/completions/rakupp.fish
```

## Serving

Three modes turn the process into a server for another tool. [integrations/](integrations/README.md)
has a guide for each: `--lsp` (an editor's diagnostics, hover and completion,
described [above](#--lsp-the-language-server)), `--mcp` and `--jupyter`.

`--mcp` turns the process into a [Model Context Protocol](integrations/MCP.md) server on
stdio, so AI agent clients get `raku` (a persistent session) and
`raku-parse` (grammars) as tools. `--timeout=SECS` bounds a stuck call
(default 120, `0` = never), `-M` preloads modules into the session,
`RAKULIB` — not `-I` — adds module directories, and `--sandbox` confines
every call ([SANDBOX.md](SANDBOX.md)). The whole story is
[MCP.md](integrations/MCP.md).

`--jupyter FILE` runs the process as a [Jupyter kernel](integrations/JUPYTER.md) against
the connection file the frontend passes as `{connection_file}`, and
`--jupyter-install` writes the kernelspec that makes `jupyter lab` and
`jupyter console --kernel raku` able to launch it (`--name=NAME` for a second
build, `--prefix=DIR` for another location). `raku` is Jupyter::Kernel's
name too, so the default install replaces that kernel and warns that it did;
`--name=rakupp` keeps both. `-M` preloads modules into the
notebook's session. No ZeroMQ is needed: the binary speaks the wire protocol
itself. The whole story is [JUPYTER.md](integrations/JUPYTER.md).

## `--cnp`: compiling while the program runs

**Work in progress, and the spelling is provisional.** The plan is for it to
become the default, at which point tiering up stops being something you ask
for. Use it to experiment, not as something a script depends on.
[JIT.md](JIT.md) has the whole story.

Off by default. `--cnp` lets a running program compile its own hot loops to
native code and start using them mid-loop, without you asking for a build:

```bash
rakupp --cnp prog.raku
```

It builds the native code by **copy and patch**. Snippets of machine code were
compiled when rakupp itself was built and are carried inside the binary; to
compile a loop that has gone round 100 times, rakupp copies the snippets it
needs and fills in the blanks. The interpreter switches over at an iteration
boundary — the loop's whole state lives in its variables, so entering partway
through is entering at the top. So:

- **No C++ compiler has to be installed.** Nothing is looked for on your
  machine, because the machine code is already in the binary you are running.
- **Nothing is written to your disk.** There is no cache to warm, to clean, or
  to invalidate.
- **The first run is the fast one.** A kernel takes microseconds to build, so
  it is ready long before the loop finishes.

`--cnp=SPEC` takes a comma-separated list:

| spec | |
|---|---|
| `off` | explicitly off — the default |
| `verbose` | say what tiered up, and why a loop did not |
| `stats` | one summary line at exit |
| `threshold=N` | iterations before a loop counts as hot (default 100) |

**What tiers up is a list, and a loop outside it stays interpreted, which
costs nothing.** A `while`, `until`, C-style `loop`, a `for` over a Range of
integers or over an array, whose body is built from what the snippets cover.
A `for` over anything else, and every `.map`, is not refused but *invisible*:
those forms are the only ones counted at all, so nothing else becomes a
candidate and `--cnp=verbose` will not mention it — on the 40 runnable
programs in `examples/` and `tools/bench/`, 20 have no countable loop at all,
and [JIT.md](JIT.md#how-much-of-a-program-it-reaches) has that measurement.
`--cnp=verbose` names the construct that refused each loop that *was*
examined. The interpreter's own loop kernels are asked first, so `--cnp` sees
the loops they decline.

A loop reached **while another thread is live** is entered only if no other
thread can reach its variables, it indexes no array and it calls nothing: a
kernel keeps the loop's variables in registers for the loop's duration, and
another thread's write would not be seen.

The flag is accepted by every mode, as `-q` is, but only a *run* acts on it:
the compile modes and the source tools never tier-walk anything, so they take
it and ignore it. `rakupp -V` reports whether the binary in front of you
carries any snippets, and for which instruction set; a binary with none says
so once and runs interpreted. Which builds carry them is in
[JIT.md](JIT.md#which-snippets-your-binary-has). The design is in
[CNP-PLAN.md](../dev/plans/CNP-PLAN.md).

`--bundle` can carry it. A bundled binary has no options of its own — everything
after its name belongs to the program inside it — so the choice is made when you
build the bundle, and `RAKUPP_CNP=1` turns it on for a single run of a bundle
built without it (`RAKUPP_CNP=0` turns it off again):

```bash
rakupp --bundle --cnp prog.raku -o prog   # prog tiers up its own hot loops
```

There was a second backend, `--jit`, which emitted the loop as C++, ran the
machine's compiler and kept the result in a cache. It was removed before
v6.0.0, with `--jit-info` and `--jit-clean`; each now says so and exits. What
it left under `~/.cache/rakupp/jit` can be deleted.

## Choosing a backend

Six things rakupp can emit instead of running your program: an analysis, C++,
JavaScript, an Arduino sketch, a micro:bit program, or Raku. Most answer to two spellings — a bare
flag and a `--target=` key — because the two grew up apart and there was no way
to guess which was which:

| emits | bare flag | target key |
|---|---|---|
| the parse, checked | `-c` | `--target=parse` |
| the parsed AST | `--ast` | `--target=ast` |
| the RakuAST view | `--rakuast` | `--target=rakuast` |
| C++, what `--exe` compiles | `--cpp` | `--target=cpp` |
| JavaScript | `--js` | `--target=js` |
| an Arduino sketch | | `--target=arduino` |
| C++ for a micro:bit's CODAL | | `--target=microbit` |
| Raku, formatted | `--fmt` | `--target=raku` |

The `--target=` spellings of `parse` and `ast` are there for Rakudo muscle
memory, which is where the key came from. The rest are rakupp's own, and two are
worth a second look. Emitting Raku out of Raku *is* the formatter, so
`--target=raku` is `--fmt`, and `-i`, `--check` and `--diff` reach it through
that spelling too. And `--rakuast` takes a comma list of its own
(`--rakuast=tree,attrs,compunit`), which stays on that flag, because `--target=`
has a comma meaning to protect; `--target=rakuast` gives the default view.

Both source backends write to stdout, or to a file with `-o`:

```bash
rakupp --cpp prog.raku -o prog.cpp      # or --target=cpp
rakupp --js  prog.raku -o prog.js       # or --target=js
```

An unknown target is refused and lists the eight that exist.

## Transpiling to JavaScript

`--target=js` (or `--js`) emits a JavaScript program (to stdout, or `-o prog.js` with the
runtime `rakupp-rt.js` written beside it; `--standalone` inlines it) that
runs under Bun, Node, Deno or a browser — **bun** by default, because it runs
an ES module `.js` without consulting a `package.json`, which is the one thing
that makes node's answer depend on where the file sits. `--verify` runs the
program under the interpreter and under the JavaScript host and emits only when
they agree byte for byte; a program outside the JavaScript core is refused with the
construct and line, or accepted with `--fallback=wasm` as a wrapper around
the WebAssembly engine. See [JS.md](JS.md).

## Transpiling to an Arduino sketch

`--target=arduino` emits one Arduino sketch (to stdout, or `-o prog.ino`): the
mainline before the top-level `loop { }` becomes `setup()`, one iteration of
that loop is one call of `loop()`, and `use Arduino` names the board's API.
`BEGIN` blocks and every `constant` run while building, so the board gets only
their values. `--sim` compiles the sketch for this computer instead, against a
simulated board (`-o` names the executable), and `rakupp prog.raku` runs the
same program on the same simulated board in the interpreter. A construct
outside the board's subset is refused with its line, exit 5. See
[ARDUINO.md](ARDUINO.md).

## Transpiling for a micro:bit

`--target=microbit` emits one C++ file for the BBC micro:bit V2's own
runtime, CODAL (to stdout, or `-o main.cpp`): the mainline runs in `main()`
after `uBit.init()`, the top-level `loop { }` is a C loop there, and `use
MicroBit` names the board by MicroPython's names spelt as Raku. CODAL's
build (`python3 build.py` in a checkout of microbit-v2-samples, with the
program as its `source/main.cpp`) makes the `MICROBIT.hex` the board takes.
`--sim` and `rakupp prog.raku` run the program on a simulated micro:bit, as
for the Arduino. See [MICROBIT.md](MICROBIT.md).

## Compiling

`--cpp` prints the C++ that `--exe` would compile, so you can read it before
committing to a binary; `-O` prints the optimized codegen instead, and `-o`
writes it to a file.

`--bundle`, `--aot` and `--exe` produce standalone binaries — see
[COMPILERS.md](COMPILERS.md) and [NATIVE.md](NATIVE.md). Their flags
(`-o OUT`, `-O[level]`, `-I`, `--slim[=SPEC]`, `--standalone`, `--static`)
compose in any order with the mode, before or after the source file. `-q`
drops the `Compiled …` line, the list of embedded modules and the count of module
routines compiled natively (see [NATIVE.md](NATIVE.md#modules)); a module that
could *not* be embedded is still reported, because the binary will need the
disk for it.

The first `--exe` compile on a machine also precompiles the C++ runtime
header, once per rakupp build and compiler, and says so; later compiles are
about a third faster. `RAKUPP_NO_PCH=1` turns it off — see
[COMPILERS.md](COMPILERS.md#the-precompiled-runtime-header).

A module's distribution travels with it: its `resources` files are embedded
too, and `%?RESOURCES` and `$?DISTRIBUTION` answer inside the binary as they do
under the interpreter, with the store hidden. The compile lists them beside the
modules. Resources are written to a temp directory on first use rather than
served from memory, because `is native(%?RESOURCES<libraries/x>)` is a path
handed to `dlopen`; the directory goes away when the program exits, and a
program that reads no resource never creates one.

`--static` links the C++ runtime into the binary where the platform has one
to link — libstdc++ and libgcc on Linux, the whole MinGW runtime on Windows —
so the program needs only the C library of the machine that runs it. MSVC
output and macOS already are that way, and the flag says so and does nothing.
What each platform's output needs, with and without it, is the table in
[COMPILERS.md](COMPILERS.md#what-runs-where).

### Constants and BEGIN blocks are computed when the binary is built

A binary is the program precompiled, the way Rakudo precompiles a module, so
its compile-time code runs when the binary is **built** and the binary carries
what it came to. A constant's initializer, a `BEGIN` used for its value, and
what the top-level `BEGIN` and `CHECK` blocks leave in the program's variables
are computed by `--exe`, `--aot` and `--bundle`, and none of that code runs
again when the binary starts:

```raku
constant DATA = $?FILE.IO.parent.add('data.txt').slurp;   # read while building
my %words;
BEGIN %words{$_} = True for 'words.txt'.IO.lines;          # so is this
```

The binary needs neither file. A `BEGIN` that prints, prints during the build,
and `constant WHO = %*ENV<USER>` is whoever built the binary. Code that should
run each time the binary starts belongs in the mainline or an `INIT`.

A value is carried as Raku source (its `.raku`), and only when that reads back
to an equal value of the same type: strings, numbers, `Bool`, enums, type
objects, and lists, arrays, hashes, maps, pairs, ranges, sets, bags and blobs
of them. An object, a closure or a lazy list is computed when the binary
starts, and the build names it; so are a constant that reads one of the
program's own variables and one inside a routine. A `BEGIN` block that
reaches past the program's variables — EVAL, a package's stash, a dynamic
variable it changes, a routine a module supplies — keeps the `BEGIN` blocks
running when the binary starts, and the build says which. If the
compile-time code dies while building, the build says so and the binary runs
it when it starts instead.

### `--slim` — how much of itself a compiled binary keeps

Compiled binaries are **dead-stripped and symbol-stripped by default** (level
`safe`): the linker drops unreferenced sections and local symbols stay out of
the symbol table. That removes no Raku feature and runs no analysis — `say
"Hello"` goes from 12.4 MB to 10.1 MB and behaves byte-identically. Two escapes:

```
rakupp --exe --slim=none      prog.raku   # the old output, bit for bit
rakupp --exe --slim=+symbols  prog.raku   # dead-strip, but keep the symbol
                                          # table (a crash report worth reading)
```

The practical cost of `safe` is exactly that second case: a C++-level crash in
a shipped binary reports addresses instead of names. If you are debugging a
binary, build it `--slim=safe,+symbols`.

**The levels** — a ladder, at most one per SPEC:

| level | what it does |
|---|---|
| `none` | nothing at all: no dead-strip, symbols kept. For debugging a compiled binary. |
| `safe` | **the default with no flag.** Dead-strip + symbol strip. No Raku feature removed, no analysis run. |
| `auto` | **what bare `--slim` means.** `safe`, plus every feature the scan *proves* no site in the program — or in any embedded module — can reach. Anything the scan cannot decide keeps the feature; any force-full trigger (below) keeps everything. Sound. |
| `max` | `auto`, but ignoring the force-full triggers. Unsound by design: code the scan never saw may need a cut feature at run time, and then it throws `X::Feature::NotBuilt` — never a crash, never a wrong answer. |

A SPEC that names no level means `auto` — so `--slim=+eval` is "automatic
pruning, but keep eval".

`say "Hello"` under bare `--slim`: 10.1 → 6.8 MB, all four features cut,
because hello provably uses none of them.

**The force-full triggers.** Under `auto`, any of these means the program can
run code the scan never saw, so everything is kept — and stderr says so, with
the construct named: `EVAL`/`EVALFILE`/`require`; a symbolic reference
(`::($name)`); an indirect method call (`."$name"()`) or metamodel lookup
(`.^lookup`); a regex interpolating a subregex (`<$var>`/`<{…}>`); a `use`d
module that could not be embedded alongside the program. Literal regex code
blocks (`{…}`) are NOT triggers — their source is visible, so the scan parses
and walks them like any other code.

**Explicit feature cuts.** The same four features can be cut (or kept) by
name, overriding whatever the level concluded — each cut drops its data (or
the parser) from the binary and replaces it with a stub that throws
`X::Feature::NotBuilt`, a typed, catchable exception naming the feature and
the rebuild flag:

| feature             | what leaves the binary        | what then throws                          |
|---------------------|-------------------------------|-------------------------------------------|
| `unicode-names`     | the Unicode name/numeric tables | `uniname`, `uniparse`, `unival`         |
| `unicode-collation` | the DUCET tables              | `unicmp`, `coll`, `.collate`              |
| `unicode-props`     | Script/Block/Bidi_Class ranges, the binary properties (Math, Emoji, ID_Start, …), and the properties only `uniprop` names (Age, Line_Break, East_Asian_Width, …) | `uniprop('Script')`, `uniprop('Math')`, `<:Script<…>>`, `<:Emoji>`, … |
| `eval`              | the lexer and parser          | `EVAL`, `require`, runtime-compiled regexes |

What none of them takes: the general category and the ordinary regex classes
(`\w`, `<alpha>`, `<:Lu>`), case mapping, normalization, grapheme breaking,
digits and fractions in numification (`"½".Numeric`). A module the engine
answers itself (`use Data::Native`, `JSON::Native` and their siblings) is part
of the runtime, not a module loaded from disk, and the few classes the runtime
keeps as Raku source (the Supply combinators, `Channel.Supply`,
`IO::CatHandle`) travel pre-parsed in a binary that cut `eval`.

```
rakupp --exe --slim                     prog.raku   # the button: sound automatic pruning
rakupp --exe --slim=max,+unicode        prog.raku   # smallest, the Unicode features intact
rakupp --exe --slim=safe,-eval          prog.raku   # one deliberate cut, no scan
rakupp --exe --slim=-all,+unicode-names prog.raku   # auto is implied; a named feature
                                                    # beats a group: cut three, keep names
```

The groups are `unicode` (the three Unicode features) and `all`; a named
feature beats `unicode` beats `all`. Whatever ends up cut, using it throws
the named exception at the point of use — never a crash, never a quiet wrong
answer. Every conflict (two levels, `+x` with `-x`, an unknown name, `none`
with any override) is an error listing what exists.

Two modes decline the scan, loudly: `--bundle` embeds source and parses it at
run time, so nothing can be proven unused (and `--slim=-eval` is refused there
outright — bundling *is* the eval feature); `--aot` keeps every feature until
the scan is wired for it (SLIM-PLAN P7). Explicit `±feature` still applies in
both.

Every compiled binary embeds a one-line build manifest; `rakupp --exe-info
BIN` prints it (version, mode, slim level, cut list). It survives symbol
stripping — the reader scans bytes, not symbol tables — so `strings BIN |
grep RAKUPP-EXE` finds it too.

**The directives** — one per SPEC, and the key documents itself:

| directive | |
|---|---|
| `help` | the grammar, the feature table with what each feature adds to a binary (the code and data in its archive beside this rakupp), and examples. Stands alone: `rakupp --slim=help`. |
| `list` | for *this* program: keep/cut per feature with the reason (`used: uniname (line 3)`, `proven unused`, the trigger list) and the bytes. The bytes are the code and data in each feature's archive, not the archive file's size, which also counts symbol tables and relocation records that never reach a binary; when an archive holds a member it cannot read, `list` falls back to the file sizes and labels them an overestimate. Analyses only — does not compile. |
| `why:FEAT` | every site — program or module, with the line — that forces FEAT to be kept; or the honest `no use anywhere`. |
| `verify` | build the slim binary AND a full reference, run both, and emit the slim one only if stdout, stderr and exit status agree. A nondeterministic program cannot agree with anything, so `verify` refuses it too. |

`list` and `why:` compose with a level (`--slim=max,list` shows what `max`
would decide); `verify` verifies whatever the rest of the SPEC asks for —
including an explicit cut, which is exactly when you want the proof.

`--slim` shapes the link, so it applies to the compile modes only — the
interpreter never slims.

## Installing modules

A program can also install what it is missing as it starts:
`rakupp --auto app.raku` fetches each module a `use` cannot find and runs on
([MODULES.md](MODULES.md#when-a-module-is-missing) has the rules). Without
`--auto`, the error lists every missing module and offers both commands. The
engine fetches by running `rakupp install --auto --for=PROGRAM MODULE`, an
internal mode: no test suites, a typo guard, one `installed …` line per
distribution on stdout, and exit codes the engine reads (3 not in the index,
4 index unreachable, 5 refused by the typo guard).

`rakupp install` is the ecosystem installer — a Raku program shipped with
the release and dispatched by the binary. It writes the same CURI store
zef and Rakudo share (`~/.raku` by default), so an installed module is
loadable by either engine.

```console
rakupp install Foo::Bar          # newest satisfying, plus dependencies
rakupp install Foo:ver<1.2.3>    # a specific version (installs are additive)
rakupp install .                 # this directory's dist; deps from the index
rakupp install my-dist           # any path: a directory name, ./x, ~/x, /x,
                                 # dists/x, C:\x, \\host\share\x
rakupp install lib/Foo           # module files with no META6.json: the ones
                                 # in that directory (-r: and every one below)
rakupp install Foo.rakumod       # one module file
rakupp install app.raku          # the modules a program uses, not the program
rakupp install https://github.com/ash/raku-modules/tree/main/Prompt-Hidden
                                 # a github page URL, subdirectory and all
rakupp install https://host/Foo-1.0.tar.gz     # or a release tarball
rakupp test Foo                  # build + run Foo's own suite; installs its
                                 # deps, never Foo — the measurement command
rakupp uninstall Foo             # remove what THIS installer put there —
                                 # every installed version behind the name
rakupp uninstall --dry-run Foo   # what that would remove, and nothing removed
rakupp reinstall Foo             # uninstall + install fresh, one command
rakupp info Foo                  # what the store holds for Foo: META6 fields,
                                 # deps, files, bin, what depends on it; or,
                                 # not installed, the index's newest release
rakupp deps Foo                  # the dependency tree under Foo: what answers
                                 # each dependency, installed or not
                                 # (--runtime, --reverse, --dot)
rakupp install --list            # what is installed: identity, installer,
                                 # module files, bin wrappers (-q: identities)
rakupp install --check           # store integrity report; fixes nothing
rakupp install --gc              # remove the blobs --check calls unreferenced
                                 # (--dry-run lists them and removes nothing)
rakupp install --refresh         # refetch the cached ecosystem index(es)
rakupp install --to=PATH Foo     # another store prefix (default ~/.raku)
rakupp install --to=site Foo     # the store every user of this rakupp shares
rakupp install -q Foo            # only warnings and failures; nothing on
                                 # success (-q goes with every command here)
```

A **URL** is fetched, unpacked and then treated exactly as a directory on disk
would be — same dependency resolution, same build hook, same test gate, same
store write. Two shapes are understood: a `.tar.gz`/`.tgz` archive, and a
github.com repo or `/tree/` page, which is rewritten to the tarball GitHub
already serves for it. A `/tree/REF/SUBDIR` URL installs the distribution in
that subdirectory, which is how a monorepo of modules is laid out; without a
`/tree/`, `main` is tried and then `master`. `file://` works too, which is what
lets the installer gate exercise the whole path offline.

Nothing in a URL names the bytes it should deliver, so there is no checksum to
check and `install` says so — the same note the REA archive path prints. That
is a real difference from an index install, where a fez archive's own URL
carries the SHA-1 and a mismatch is refused. `uninstall` does **not** take a
URL: the store knows distributions by name, and finding the name behind a URL
would mean downloading it first.

`--list` prints one identity line per installed distribution and, under
it, who installed the dist — `rakupp`, or `zef` for one this installer did
not put there — then the store path of every module file it provides and
the wrapper path of every command it put in `bin/`. Paths are absolute
(shortened here):

```console
$ rakupp install --list
HTTP::Tiny:ver<0.2.6>:auth<zef:jjatria>  (HTTP::Tiny)
    installed by: rakupp
    HTTP::Tiny  ~/.raku/sources/B8D9978ECCC705A8781DD91A00AAF3500916C95C
    bin/rakurl  ~/.raku/bin/rakurl
```

A blob or wrapper the record names but the disk lacks is flagged beside its
path; `--check` is the full audit. With `-q` only the identity lines print.

`rakupp info Foo` is the one-dist view, what `zef info` answers: the identity,
the META6 fields a reader asks about, who installed it, its dependencies by
phase, each provided module with its blob, its `bin/` wrappers, and the
installed distributions that depend on it — the question to ask before an
uninstall. A name matches as `uninstall` matches one: the dist's own name or a
module it provides, narrowed by `:ver<>`/`:auth<>`, every installed version
shown, newest first. A name the store does not have is looked up in the
ecosystem index, as `zef info` does: its newest release (or the one a `:ver<>`
picks) is described from its META6, marked `(not installed)`, with the
archive `install` would fetch. That index is the one `install` reads, cached
for 24 hours, so an installed name never touches the network. A name in
neither fails (exit 1), with a `did you mean` if a known name is near. With
`-q` only the identity lines print.

```console
$ rakupp info Cro::TLS
Cro::TLS:ver<0.8.10>:auth<zef:cro>
    description:   Cro pipeline components for building services that use TLS.
    authors:       Jonathan Worthington <jnthn@jnthn.net>
    license:       Artistic-2.0
    source-url:    https://github.com/croservices/cro-tls.git
    tags:          SSL, TLS
    installed by:  rakupp
    record:        ~/.raku/dist/3A870ED54EAB0803F1C126032DF97EF05CD8183B
    depends:       Cro::Core:ver<0.8.10+>:api<0>:auth<zef:cro>
                   IO::Socket::Async::SSL:ver<0.7.10+>
    provides:
        Cro::TLS  ~/.raku/sources/8BA6A4DF4B28D82235E52882FE3E40BECE5C3502
    required by:   Cro::HTTP:ver<0.8.13>
```

`rakupp deps Foo` draws what `info` shows one level of: the whole dependency
graph under a module, as a tree. Each line is the distribution that answers a
dependency — the installed one when the store has one that satisfies it,
otherwise the release `install` would fetch, marked `(not installed)`. So a
fully installed module is drawn from the store alone, and the index (the same
24-hour cache) is read only when the store lacks a name:

```console
$ rakupp deps Cro::TLS
Cro::TLS:ver<0.8.10>:auth<zef:cro>
├── Cro::Core:ver<0.8.10>:auth<zef:cro>
└── IO::Socket::Async::SSL:ver<0.8.2>:auth<zef:raku-community-modules>
    └── OpenSSL:ver<0.2.10>:auth<zef:raku-community-modules>
        ├── File::Directory::Tree:ver<0.2>:auth<zef:raku-community-modules>  (build)
        └── JSON::Fast:ver<0.21.0>:auth<zef:timo>  (build)
5 distributions, all installed
```

Every phase `install` fetches is in the tree, and a build or test dependency
says so on its line; `--runtime` keeps `depends` alone, which is what a
program needs to load the module. A distribution already drawn is not expanded
a second time: `(*)` marks the repeat, and is also where a cycle stops. A
system library or command (`ssl:from<native>`) is named and marked, an
alternation is shown as written because `install` chooses none of them, and
what the engine ships (`Test`, `NativeCall`) is left out. Under the tree is a
count, which `-q` drops.

The argument is whatever `install` takes except a URL: `rakupp deps .` is the
distribution in this directory, with the dependencies its own `META6.json`
declares, and `rakupp deps app.raku` is the modules a program uses. A name
with several installed versions draws the newest; `:ver<…>` picks another.

`--reverse` asks the opposite question — which installed distributions need
this one, and what needs those — and reads the store only:

```console
$ rakupp deps --reverse Cro::TLS
Cro::TLS:ver<0.8.10>:auth<zef:cro>
└── Cro::HTTP:ver<0.8.13>:auth<zef:cro>
    ├── Cro::HTTP::Test:ver<0.8.1>:auth<>
    │   └── Cro::RPC::JSON:ver<0.1.6>:auth<zef:vrurg>:api<2>  (test)
    ├── Cro::RPC::JSON:ver<0.1.6>:auth<zef:vrurg>:api<2>
    └── Cro::WebSocket:ver<0.8.10>:auth<zef:cro>
        ├── Cro::RPC::JSON:ver<0.1.6>:auth<zef:vrurg>:api<2>
        └── cro:ver<0.8.10>:auth<zef:cro>
needed by 5 installed distributions
```

`--dot` prints either graph for Graphviz instead of drawing it — one `digraph`
for every name given, an arrow from each distribution to what it depends on,
build and test edges dashed and labelled, anything not installed dashed:

```console
$ rakupp deps --dot Cro::HTTP | dot -Tsvg > cro-http.svg
```

`--check` reports a blob that is present but no longer holds what it should,
too. The store is content-addressed — a blob's file name is the SHA-1 of its
content — so a truncated or overwritten copy is provable, and it is the damage
worth naming: an absent blob fails `use` loudly, while an empty one compiles to
a module that exports nothing and leaves the program silently doing less than
it should. Only distributions this installer wrote are checked that way (zef
names its blobs by something other than the content); the summary says how many
were checked for presence alone. `rakupp install <name>` repairs either kind
rather than answering "already installed".

`--check` also counts blobs that nothing references — an orphan left by an
interrupted install, or by a file some later version replaced. They are wasted
disk rather than damage, so they do not fail the check, and `--gc` is what
removes them:

```console
$ rakupp install --gc --dry-run
store: ~/.raku
  sources/9426E1FB2DABFEF01CCE4403DB08A6A816F32B87  2.9 KB
  resources/libB2AECA0D0203E5AB9680EA5F9EA463F0B5B458B1.dylib  49.1 KB
store gc: 5 blobs, 144.8 KB would be reclaimed (--dry-run: nothing removed)
```

Without `--dry-run` it removes them and reports what it recovered. The
collector and the checker compute the live set with the same routine, so a
blob one calls live is never a blob the other deletes; it takes the store lock
while it works, and a store it cannot read in full — an unreadable `dist/`
record — makes it refuse and remove nothing, since an incomplete live set is
how a collector would eat an installation.

`--list`, `--check` and `--gc` each answer on their own: a run that asks for
two is refused rather than silently answering as one of them, and all three
belong to `rakupp install` — asking `uninstall`, `reinstall` or `test` for one
is refused the same way, naming where it belongs. `rakupp info` and `rakupp
deps` take none of them either, and `--runtime`, `--reverse` and `--dot` belong
to `deps` alone.

A distribution that ships commands in `bin/` gets a named, executable
wrapper per script — `~/.raku/bin/s6` for Sparrow6's `s6` — the same
dispatch stub Rakudo writes, runnable by name once the store's `bin/` is on
`PATH`. The wrapper's shebang names `rakupp`, so a command `rakupp install`
put there runs under rakupp even on a machine where `raku` is Rakudo. When
nothing on `PATH` answers to `rakupp` (a `build/rakupp` run by its path), the
install links `~/.raku/bin/rakupp` to this engine and says so, so the one
`PATH` entry above also resolves the shebangs. `uninstall` removes the
wrapper unless another installed dist still provides a script of that name.
(Installs from before this existed have no wrappers, and older wrappers
name `raku`; a `reinstall` of the dist writes them anew.)

### Installing for every user

`~/.raku` belongs to one account: under `sudo`, `rakupp install Foo` writes
root's, and nobody else finds Foo there. The **site store** is the one every
user of a rakupp shares. It sits under the installation prefix, the directory
above rakupp's `bin/`, as Rakudo's `share/perl6/site` does under its own:

```console
$ curl -fsSL https://raku.online/install.sh | sudo sh -s -- --dir /opt/rakupp --no-path --yes
$ sudo /opt/rakupp/bin/rakupp install --to=site JSON::Fast
$ /opt/rakupp/bin/rakupp -MJSON::Fast -e 'say to-json [1, 2]'   # as any user
```

That store is `/opt/rakupp/share/rakupp/site`. Every user's `use` searches it
after their own `~/.raku`, so a module a user installs for themselves still
wins. `--to=site` works with every command here (`--list`, `uninstall`,
`--check`, …), and `zef install --to=site` under rakupp writes the same store.
An account that cannot write it is told so before anything is fetched. Bin
wrappers go to the store's `bin/`, so `/opt/rakupp/share/rakupp/site/bin` is
the `PATH` entry for the commands a site install brings. A package build that
keeps the store somewhere else sets `RAKUPP_SITE` to that directory, for the
installs and for every user. Putting rakupp itself on every account's `PATH`
is in [INSTALL.md](INSTALL.md#for-every-user).

`--to=home` names `~/.raku`, and every other `--to` value is a path (`./site`
for a directory called `site`).

A distribution with a `Build.rakumod` (zef's build protocol — OpenSSL
generates its `resources/libraries.json` in one) gets it run before its
tests, with `build-depends` and `test-depends` installed like runtime deps.
Test and build children see the target store as `-I inst#<prefix>`, so the
suite imports exactly what the plan installed, wherever `--to` pointed.

### Without the dependencies

`--no-deps` installs what you name and nothing it depends on. It is for
building a deb or rpm package, where the package manager installs the
dependencies and a second copy inside the package would conflict with them:

```console
$ rakupp install --no-deps --to="$DESTDIR/usr/share/rakupp/site" .
```

Without it, that command finds none of the dependencies in the empty
directory it writes to, and installs them all there. For a whole build, set
`RAKUPP_INSTALL_NO_DEPS=1` instead; empty and `0` are off, and `--no-deps` or
`--/no-deps` on the command line wins over it.

The build step and the test suite still run, and find the dependencies in any
store `use` searches: the site store, `~/.raku`, and Rakudo's `site` and
`vendor`. A dependency that none of them holds is named in a warning, and the
install goes on, because the package manager may bring it later:

```
warning: 1 module was not installed:
  JSON::Fast — Foo needs it, and it is in no store rakupp searches (--no-deps)
```

If the build step or the suite needs that module, it fails as usual;
`--no-test` skips the suite, and leaves test dependencies out of the warning.

`rakupp test` and `rakupp reinstall` take the option too. A program
(`rakupp install --no-deps app.raku`) is refused, since installing a program
means installing the modules it uses, and so is `--auto` with `--no-deps`.
The variable alone does not change `--auto`; `RAKUPP_DEPS=0` turns that off.

A name nothing answers is usually a name mistyped, so every command that
reports one names the nearest names it knows:

```console
$ rakupp install JSON::Fsat
cannot resolve: JSON::Fsat (not in the ecosystem index — did you mean JSON::Fast?)
$ rakupp deps Cro::HTTP::Clinet
Cro::HTTP::Clinet: not installed, and not in the ecosystem index — did you mean Cro::HTTP::Client?
$ rakupp uninstall Cro::HTPP
not installed: Cro::HTPP — did you mean Cro::HTTP?
```

`install`, `test`, `reinstall`, `deps`, `info` and `--auto` look in the
ecosystem index they have already read, so the suggestion costs no fetch;
`uninstall` and `deps --reverse` look among what is installed. Names compare
without regard to case or to how the separators are spelled (`json-fast` is
`JSON::Fast`). Beyond that a name is near when it is one slip away — a letter
wrong, missing or extra, or two swapped — or two slips for a name of five
characters or more, or when what was typed is the end of a longer name with its
namespace left off (`UserAgent` for `HTTP::UserAgent`). Only the nearest are offered, three at most, the one more
distributions depend on first. The suggestion is only ever printed: the command
still fails, and nothing is installed, removed or drawn under a name that was
not typed.

Resolution is zef-index-first with the community's REA archive
(github.com/Raku/REA) as the fallback, the same order zef itself uses —
names and exact `:ver`/`:auth` pins the live index no longer carries still
resolve. A pin neither index answers is put to the STORE next: a dependency
installed from a checkout is in no index at all, and an already-installed
version that satisfies the pin satisfies it. Only then does the pin loosen,
and loosening drops `:auth` before `:ver` and never drops a `ver<X+>` floor —
answering "at least X" with a release older than X is the one answer that
cannot work, so an unsatisfiable floor is reported instead.
A distribution's own test suite runs under rakupp before it is
marked installed (`--no-test` skips; `-v` / `--verbose` shows each test
file's output as it runs, where by default it is captured and shown only on
failure; `--dry-run` prints the plan and writes nothing). `-v` works the same
for `rakupp test`, and cannot be combined with `-q`. Each command alone
prints its full usage.

A build step (a `Build.rakumod`, or a `builder` in `META6.json`) sees
`$*VM.name` as `moar`, because the ecosystem's build recipes check for that
name and have no other branch. A test suite sees the engine's own `cpp`,
except that one which stops on the name (*Unknown VM; don't know how to
build*, *Unexpected backend name*) runs once more seeing `moar`; that is how
LibraryMake, which tests its own recipe and has no build step, installs.
[faq/unknown-vm.md](faq/unknown-vm.md) has the rest.

Installs are additive, and a repeat is answered from the store: every plan
entry the store already holds is marked `(already installed)` and skipped
before anything is fetched, built or tested, so re-running an install you
already did costs a plan, not a download. `--force` (or `reinstall`) is how
you mean it anyway. One case still pays full price: a distribution whose
index identity disagrees with its own `META6.json` — a different `:auth`,
say — cannot be recognized until its archive is open, and the engine refuses
it at the end.

With `-q` that re-run prints nothing at all: the plan, the progress lines,
`already installed:` and `done:` are narration, and narration is what
`-q` removes ([Quiet mode](#quiet-mode)). Warnings, refusals, failures and
the `--check` and `--dry-run` reports stay, as do `--list`'s identity lines
(only the detail under each goes).

An argument naming a directory whose `META6.json` is the dist is a PATH. It
installs from disk: no fetch and no checksum (the directory is the source
of truth), while the build hook and the test gate stand unchanged, and its
dependencies still resolve from the ecosystem and install first.

zef's rule for which arguments are paths is a leading `.` or `/` and
nothing else. That is a rule about spelling, and people do not spell a
directory that way when it is in front of them — they type its name. So a
path here is any of: a leading `.`, `/`, `~`, `C:\`/`C:/` or `\\host\share`;
a `/` or `\` anywhere in the argument (`dists/Foo`); a bare word that
names a directory holding a `META6.json` or module files, which is
`rakupp install Foo` beside a `Foo/` checkout; or a bare word ending in a
source extension (`app.raku`, `Foo.rakumod`). A bare word that is none of
these stays a module name, and an identity — anything with `::` or a
`:ver<…>`-style adverb — is always a name, whatever directory happens to
sit beside it.
`rakupp install .` is the development loop; `rakupp test .` measures the
suite without installing; `uninstall` and `reinstall` accept the same
spelling and act on whatever dist the directory names. A path install
whose dist has no ecosystem dependencies touches no network at all.

A directory **without** a `META6.json` installs the module files in it
(`.rakumod`, `.pm6`, `.pm`): the ones directly in it, or with `-r`
(`--recursive`) every one below it, hidden directories aside. A path to
one module file installs that module. Where the path lies under a
distribution's `lib/` — a `META6.json` in a directory above it — that
distribution is what installs: its name, version and dependencies come
from its META, and a module file found there that the META's `provides`
does not list is added to it. A store copy of the same version that lacks
an added module is replaced, so `rakupp install -r lib` in a checkout
installs the module its author forgot to list. With no `META6.json` above
the path (the climb stops at a `.git`), the modules install as a
distribution of their own: version 0, named for the namespace they share
(`Foo` for `Foo::A` and `Foo::B::C`) or else for the directory, with
the modules they `use` as its dependencies. A module file is named by
its own `unit class`/`module`/`role` declaration when that matches the
file name, else by its path below the nearest `lib/`. Nothing states a
version for such a set, so installing it again replaces the store's copy.

A **program** — any other source file, `app.raku` — installs the modules
it uses and not itself. Its `use` and `need` lines are read from the
source text: pod blocks, heredocs and everything after `=finish` are
skipped, `require` is not followed (it runs at run time and is usually
optional), pragmas and the core modules are left out, and a module found
in one of the program's literal `use lib` directories counts as local.
`:from<Perl5>` and `:from<Python>` ask for `Inline::Perl5` and
`Inline::Python`. A module any installed distribution already provides
is skipped; the rest resolves like a name on the command line. `rakupp
install app.raku -r lib` takes both at once: the program's imports, with
those the `lib/` tree provides installed from it.

A module no index has is listed as `skipped:` in the plan, and the rest
still installs. If nothing else was left to install, the run fails with
`cannot resolve:`. Otherwise it ends with a `warning:` on stderr that
names each module that was not installed and the program that uses it.
The warning also prints under `-q`. When the module sits under a
namespace a published distribution owns, the note names that
distribution and its newest release:

```
warning: 1 module was not installed:
  Math::NIntegrate::VariableTransformer::AffineEnBloc — Fast-Affine.raku uses it: not in the ecosystem index; Math::NIntegrate:ver<0.0.6>, the newest release, does not provide it — a newer Math::NIntegrate, not yet published, may: see its author's repository
```

A dependency declared under a META6 condition, such as
`{"name": {"by-distro.name": {"mswin32": "Win32::Registry", "": ""}}}`,
resolves to the branch for the machine running the install. An empty
branch means no dependency. The selector can be `by-distro`, `by-kernel`,
`by-vm` or `by-raku` with a field, or `by-env.VAR` or
`by-env-exists.VAR`.

Every run appends a step-by-step account of itself — engine build, OS,
arguments, resolution, fetches, checksums, hook and suite verdicts, store
writes down to each bin wrapper — to `~/.raku/rakupp-install/trace.log`
(at 512 KB it rotates once, to `trace.log.1`). A failed run prints the
file's path. When an install misbehaves on a machine you cannot see,
that one attachable file answers which build, which OS and what happened,
in order — ask for it before asking anything else.

## MAIN: how a program's own arguments parse

A program with a `sub MAIN` gets Rakudo-compatible argument parsing —
byte-identical on a 46-case oracle matrix
(`t/regression/main-args-conventions.raku`, which passes under both
engines). The generated **usage text** follows Rakudo's with one known
difference: named parameters are listed in declaration order where Rakudo
hoists the required ones to the front. (An option whose type would take the
bare flag — `Int`, `Cool`, `Any` and their subsets — prints its value as
optional, `-n[=Int]`, and a `Str` or `Num` one as required, `--name=<Str>`,
as in Rakudo.) Do not diff a usage line against Rakudo's in a golden-file
test. The conventions, which are also the ordinary Unix ones:

- **`--key=value` and `--key value` both work — the space form for
  `Str`-typed named parameters.** `sub MAIN(Str :$foo, Bool :$verbose)`
  accepts `prog --foo abc --verbose`. Only `Str`-typed named params pair
  this way (Rakudo's rule, exactly: with `Int :$n`, `--n 42` fails — spell
  it `--n=42`), and the next token is consumed unconditionally:
  `--foo --verbose` makes `$foo eq "--verbose"`. Decided per multi
  candidate.
- **Options end at the first positional argument** (POSIX). After
  `prog xx`, a later `--foo=abc` is the literal string `"--foo=abc"`. A
  bare `--` is consumed and ends options — which is how you pass a
  positional that starts with a dash: `prog -- -5`. Setting
  `my %*SUB-MAIN-OPTS = :named-anywhere;` in the mainline lifts the
  boundary — options (and space-form pairing) bind wherever they appear,
  as in `prog URL --verbose` — while a bare `--` still ends them.
- **Single-dash spellings are named options too**: `-v` is `:v`, `-n=3`
  binds `:n(3)`, `-foo=bar` binds `:foo<bar>`. The whole rest of the token
  is the name (`-xyz` is `:xyz`, not a `-x -y -z` cluster), and `--/key`
  passes `False`.
- **A repeated option collects every value**: `--x=a --x=b` is
  `:x(["a","b"])`, which binds `:@x` whole — and fails to bind a scalar
  `Str :$x`, exactly as under Rakudo, instead of silently keeping the
  last value.
- **A word that NAMES an enum value IS that value.** Each argument is
  resolved against the program's own scope before any signature is looked at,
  and an enum value found there is what binds: a program declaring
  `enum Color <Red Green>` receives `Red` as `Color::Red` (so a `Color $c`
  parameter can be driven straight from the command line), and `True`,
  `Less`, `Kept`, `BigEndian`, `SeekFromEnd`, `PROTO_TCP` and `SIGINT` arrive
  as their CORE members. The qualified spelling works too (`Color::Red`,
  `Bool::True`). This is what lets `prog --tls=True` drive a `Bool :$tls`
  written for the bare `--tls` (issue #95), and it is Rakudo's rule
  (rakudo#2794; roast `S06-other/main.t` "enums are converted").

  Being a rule about the spelling rather than about the parameter, it cuts
  both ways: `--tls=1`, `--tls=yes` and `--tls=true` name nothing, stay
  strings and do *not* bind that `Bool`, while a `Str :$a` refuses
  `--a=True` because what it is offered is a `Bool`. Positionals read the
  same way, including past a `--` or the first-positional boundary — those
  end *option* parsing, not the reading of each word.

  What the lookup does **not** convert is as much the point, since it sees
  every argument of every program: a type name (`Int`, `Any`, `Mu`, `Nil`),
  an enum's own name (`Color`), a class, a sub — which is never *called*,
  the lookup being deliberately narrower than a term evaluation — and any
  name the program has taken for something else. `my constant True =
  "shadow"` leaves `True` the string, so a program that redefines a name
  keeps its own meaning, and an enum of its own whose members shadow CORE's
  wins for those names. A constant *bound to* an enum value does convert:
  what is tested is the value, not how the name was declared. Everything
  else goes through `val()` as before, so `--n=42` arrives as a real
  `IntStr` and a `UInt` parameter rejects `-2` by its value rather than its
  spelling. (`t/regression/main-enum-argument.raku` and
  `main-bool-named-value.raku` are those matrices, and both pass under
  either engine.)

  **Across the backends**: `--exe` reads argument lines identically — a
  natively compiled program's members are C++ statics that no scope holds,
  so the generated startup hands them to the reader. `--target=js` converts
  the members it compiles, plus CORE's `Bool`, `Order` and `PromiseStatus`;
  a constant merely *holding* an enum value is not a member and is not
  registered there, and `Endian`, `Signal`, `SeekType` and `ProtocolType`
  are enums that runtime does not carry at all.

### The usage text

The auto-generated usage: `--help` prints it to stdout (exit 0); a failed
dispatch prints it to stderr (exit 2). `#|` docs the routine (the ` -- …`
suffix on the usage line), a parameter's trailing `#=` docs that parameter
in the option list (and answers its `.WHY`), and a required named parameter
prints without the optionality brackets. The text is byte-identical to
Rakudo's.

### Compiled binaries follow the same protocol

Everything above holds for a `--exe` binary too. A natively-compiled program
embeds its MAIN signatures (bodies detached, written by the same serializer
as the module cache) and dispatches through the interpreter's own protocol —
pairing, candidate scoring, alias keys like `:r(:$string)`, the usage text,
`--help`, exit codes. `--slim` binaries included: the metadata is data, not
source, so none of it needs the parser. One deliberate boundary: a `where`
clause on a MAIN parameter is not scored in a native binary — it may close
over lexicals that compile to C++ globals the runtime env cannot see, and
refusing a good command line would be worse than accepting a bad one.
`t/regression/main-args-exe.raku` compiles three probes and holds the
compiled answers to the oracle matrix; it used to be that a compiled binary
silently ran on argument lines the same program would refuse under the
interpreter.

A compiled binary also names *itself*. `$*PROGRAM-NAME`, `$*PROGRAM` and
`$*EXECUTABLE` are the binary as it was invoked — `./analyze`, which is what
the first line of the usage text prints — not the `.raku` file it was built
from, which need not still exist on the machine that runs it. `$?FILE` and
the diagnostics keep naming the source, where the code was written. This
holds for `--bundle` and `--aot` as well as `--exe`.
