#!/usr/bin/env rakupp
# Benchmark harness — times each program in tools/bench/ on every engine it can
# find and prints a comparison table:
#   * interp — Raku++ interpreting the source
#   * native — Raku++ `--exe` (transpiled to C++, compiled to a native binary)
#   * mutsu  — mutsu, a Raku implementation in Rust (bytecode VM + Cranelift JIT)
#   * rakudo — Rakudo interpreting the source
#
# The mutsu lane is OPTIONAL and skipped when no mutsu is installed; see
# resolve-mutsu below. Rakudo is the correctness oracle for every lane.
#
# Run it with Raku++ (dogfooding, matches run-roast.raku):
#
#     ./build/rakupp tools/run-bench.raku
#
# It also runs under Rakudo (`rakudo tools/run-bench.raku`). Either way the runner
# only spawns each engine as a fresh subprocess and times it, so the language it
# is written in does not favour any contestant.
#
# The engines are interleaved: each measured round times every engine once,
# back to back, so a load spike hits all lanes rather than one column. The
# table prints the best (minimum) run, as it always has; the machine-readable
# output carries the median as well, for consumers on noisy shared hardware.
#
# Options (also fine under Rakudo):
#     --only=name,name     run just these kernels
#     --tsv=PATH           write a machine-readable TSV: metadata header lines
#                          (`# key=value`), then one row per kernel with min
#                          and median per lane
#     --rusage             also measure CPU time (user+sys) and peak RSS per
#                          lane, printed as a second table; with --tsv each
#                          row also ends in every lane's peak RSS in KiB.
#                          Measured in its own pass AFTER the timing rounds,
#                          so the wall-clock numbers stay exactly what they
#                          were without it.
#     --suite=mutsu        time ANOTHER project's benchmarks instead of ours:
#                          every benchmarks/*.raku of a mutsu checkout
#                          ($MUTSU_ROOT, default $HOME/mutsu). Opt-in only —
#                          a plain run is always our own kernels. These are
#                          the files mutsu's bench CI times us on (it pins a
#                          release; this times the build in hand). A file that
#                          prints `bench-section-seconds: S` gets a second
#                          `name@section` row: the in-process time of the
#                          operation it exists for, minus startup and module
#                          load — the row to read when the operation is small.
#     --no-native          skip the `--exe` lane (compiling 40 foreign files
#                          is most of a --suite run's wall time)
#     --no-cnp             skip the `--cnp` lane (the interpreter with its
#                          copy-and-patch JIT on; loop kernels still go first);
#                          a binary without `--cnp` skips it on its own
#     --no-mutsu           skip the mutsu lane even when mutsu is installed
#     --with=OPTION        run our own lanes with OPTION, as in
#                          `--with=--rat=num`; give it again for another. The
#                          interpreter and `--cnp` get it on their command
#                          line and `--exe` when it compiles, so the binary is
#                          built that way. Rakudo and mutsu are run as ever:
#                          they are what an option that changes an answer is
#                          caught against, and the row says `≠ rakudo` where
#                          it did. Two runs, one with and one without, are the
#                          comparison; the TSV records the options given.
#     --slow=SECONDS       a lane whose first run of a kernel (the correctness
#                          one) takes longer than this is not timed 7 more
#                          times: that one run is its figure, printed in
#                          seconds with a `*`. Default 5; 0 times every lane in
#                          full. Without it one row could take an hour: intcat
#                          is ~5 min a run on mutsu 0.25 and 28 s on Rakudo.
#     --timeout=SECONDS    kill a lane's first run of a kernel after this long;
#                          the cell reads `>Ns` and the lane sits the row out.
#                          Default 600; 0 never kills. Needs `perl` (its
#                          `alarm`); without one nothing is killed.
#
# Override the binaries via environment:
#     RAKUPP=/path/to/rakupp RAKUDO=rakudo ./build/rakupp tools/run-bench.raku

my $tools = $*PROGRAM.absolute.IO.parent;   # tools/
my $repo  = $tools.parent;                  # repo root
my $bench = $tools.add('bench');            # benchmark programs live here
use lib $?FILE.IO.parent.add('lib').Str;
use Gate;
my $RAKUDO = %*ENV<RAKUDO> // 'rakudo';
# `raku` may be rakupp on this machine (install.sh offers the alias), so the
# Rakudo lane runs only a binary that says it is Rakudo.
my $RAKUDO-OK = do {
    my $p = try run($RAKUDO, '--version', :out, :err);
    my $b = $p ?? $p.out.slurp(:close) ~ $p.err.slurp(:close) !! '';
    note "run-bench: no Rakudo lane — $RAKUDO is not Rakudo{$b ?? " (it says «{$b.lines.head.trim}»)" !! ''}; set RAKUDO=/path/to/rakudo"
        unless $b.contains('Rakudo');
    $b.contains('Rakudo')
};
my $PERL   = %*ENV<PERL>   // 'perl';   # only used by benches that ship a .pl twin

my $tsv-path = '';
my @only;
my $rusage = False;
my $suite  = '';
my $want-native = True;
my $want-mutsu  = True;
my $want-cnp    = True;
my @with;            # options for our own lanes; see --with
my $SLOW    = 5;     # seconds; see --slow
my $TIMEOUT = 600;   # seconds; see --timeout
for @*ARGS -> $a {
    if $a.starts-with('--tsv=') { $tsv-path = $a.substr(6) }
    elsif $a.starts-with('--only=') { @only = $a.substr(7).split(',')>>.trim }
    elsif $a.starts-with('--suite=') { $suite = $a.substr(8) }
    elsif $a eq '--rusage' { $rusage = True }
    elsif $a eq '--no-native' { $want-native = False }
    elsif $a eq '--no-mutsu'  { $want-mutsu = False }
    elsif $a eq '--no-cnp'    { $want-cnp = False }
    elsif $a.starts-with('--with=') && $a.chars > 7 { @with.push: $a.substr(7) }
    elsif $a ~~ /^ '--slow=' (\d+ ['.' \d+]?) $/    { $SLOW = +$0 }
    elsif $a ~~ /^ '--timeout=' (\d+) $/            { $TIMEOUT = +$0 }
    else { note "run-bench: unknown argument $a"; exit 2 }
}
if $suite && $suite ne 'mutsu' {
    note "run-bench: unknown suite '$suite' (known: mutsu)";
    exit 2;
}

# A binary built for ANOTHER ARCHITECTURE runs under translation, which costs a
# uniform 1.7-2x. This harness once silently benchmarked one: a stale x86_64
# build/ beside a build-arm64/ inflated every interp row ~1.9x and startup 8x,
# and the numbers nearly shipped in BENCHMARKS.md at v3.14.0. tools/lib/Gate.rakumod
# owns the check now — and the DEFAULT is searched rather than hardcoded, because
# `build/rakupp` was both the documented default and, for two releases, the wrong
# binary: this tool's own documented command exited 2 rather than measuring.
my %PICK = pick-rakupp($repo);
require-native(%PICK, :tool<run-bench>,
    :consequence('It would be measured under translation, which costs 1.7-2x uniformly.'));
my $RAKUPP = %PICK<path>;
note provenance-line('run-bench', %PICK);
note "run-bench: interp, native and cnp are run with {@with.join(' ')}" if @with;
# Inherited by every lane we spawn, so a figure has to say it was set.
my $grammar-fast = %*ENV<RAKUPP_GRAMMAR_FAST> // '';
note "run-bench: RAKUPP_GRAMMAR_FAST=$grammar-fast is set for interp, native and cnp" if $grammar-fast;

# A release before the JIT has no `--cnp` (rakupp-bench-sweep.sh runs this
# harness over every old tag): the lane is left out, as with --no-cnp, rather
# than flagging every row "cnp did not run".
$want-cnp = False if $want-cnp && !capture([$RAKUPP, '--cnp=on', '-e', 'print 1']).defined;

my $RUNS   = 7;   # 1 warm-up round (discarded) + 6 measured

my @benches =
    %( :name<startup>,  :file("startup.raku"),  :note('hello world (startup-dominated)') ),
    %( :name<loopsum>,  :file("loopsum.raku"),  :note('sum 1 .. 1_000_000 in a for loop') ),
    %( :name<fib>,      :file("fib.raku"),      :note('naïve recursive fib(29)') ),
    %( :name<strcat>,   :file("strcat.raku"),   :note('50_000 string concatenations') ),
    %( :name<arrayops>, :file("arrayops.raku"), :note('grep+map+sum over 200_000') ),
    %( :name<arraypush>,:file("arraypush.raku"),:note('200k push, then indexed read and write') ),
    %( :name<sortnums>, :file("sortnums.raku"), :note('sort 50_000 integers') ),
    %( :name<sortby>,   :file("sortby.raku"),   :note('sort 30_000 strings by a 1-ary key extractor') ),
    %( :name<regex>,    :file("regex.raku"),    :note('50_000 regex matches') ),
    # grammar-* (2026-12-09): the three costs of a grammar, one a row — matching,
    # the Match and the call an action needs, and what a parse costs before it
    # matches. They time the default matcher, the compiled one;
    # RAKUPP_GRAMMAR_FAST=0 in the environment reaches interp, native and cnp,
    # and times the interpreter's.
    %( :name<grammar-raw>,     :file("grammar-raw.raku"),
       :note('62 KB of JSON parsed 3 times, no actions') ),
    %( :name<grammar-actions>, :file("grammar-actions.raku"),
       :note('JSON parsed into data twice: proto tokens and an actions class') ),
    %( :name<grammar-lines>,   :file("grammar-lines.raku"),
       :note('5_000 log lines, one .parse each, one in ten failing') ),
    %( :name<hash>,     :file("hash.raku"),     :note('100_000 hash increments') ),
    %( :name<hashfill>, :file("hashfill.raku"), :perl("hashfill.pl"),
       :note('200k-key hash fill + values sweep + 50k-append string build') ),
    %( :name<bigint>,   :file("bigint.raku"),   :note('factorial(5000) via BigInt multiply') ),
    %( :name<streq>,    :file("streq.raku"),    :note('1M string eq/lt comparisons') ),
    %( :name<textsplit>,:file("textsplit.raku"),:perl("textsplit.pl"),
       :note('20k lines split into fields, reordered, rejoined') ),
    # intcat (2026-10-06): a string built by appending Ints, issue #130's
    # shape — every append copied the whole string until 775a15e1/b6b38a6a.
    %( :name<intcat>,   :file("intcat.raku"),   :perl("intcat.pl"),
       :note('2M Int appends into two strings, one with a separator') ),
    %( :name<rats>,     :file("rats.raku"),     :note('200k short-lived Rats summed and read') ),
    # pi (2026-11-30): the other end of the Rat type from the row above. A
    # thousand digits of π by Machin's formula, on fractions that outgrow 64
    # bits at the third term. The program says nothing about what its numbers
    # are, so that `--rat` can be tried on it; `:rat<fat>` is what keeps this
    # row exact, and makes it the first that times FatRat arithmetic, and the
    # gcd behind it, on operands of a thousand digits.
    %( :name<pi>,       :file("pi.raku"),       :rat<fat>,
       :note('1000 digits of π in exact fractions (--rat=fat, Machin)') ),
    # multiwhere (2026-09-15): a `where`-constrained multi candidate, 400k calls.
    # Nothing else here dispatches on a constrained signature, which is where
    # UInt and most of the ecosystem's validated types are actually checked.
    # NOTE for whoever reads the table: the --exe column is NOT compiled code for
    # this row. Codegen declines a `where` on a multi candidate and bundles the
    # interpreter, so `native` here is the interpreter plus binary startup. That
    # is worth charting rather than hiding — it is exactly the shape the compiler
    # currently hands back — but it is not a like-for-like native reading.
    %( :name<multiwhere>, :file("multiwhere.raku"),
       :note('400k calls into a `where`-constrained multi candidate (--exe falls back to the interpreter)') ),
    %( :name<objects>,  :file("objects.raku"),  :note('200k .new + 300k method calls') ),
    # objects-steady, multiwhere-steady (2026-11-05, V6-PLAN P0): the two rows
    # above at the size where Rakudo's ~80 ms of startup and warm-up stop
    # counting — the steady-state figures V6's first number is judged by.
    %( :name<objects-steady>,    :file("objects-steady.raku"),
       :note('objects ×10: 1M .new + 1.5M method calls') ),
    %( :name<multiwhere-steady>, :file("multiwhere-steady.raku"),
       :note('multiwhere ×7.5: 3M calls (--exe falls back to the interpreter)') ),
    # issue47 (2026-11-05, V6-PLAN P0): issue #47's Math::NumberTheory driver.
    # It needs the distribution installed, so it runs only where the module
    # loads (`:needs`), and the table says so where it does not.
    %( :name<issue47>, :file("issue47/numbertheory.raku"), :needs<Math::NumberTheory>,
       :note('eleven Math::NumberTheory functions over 1 .. 3000 (issue #47)') ),
    # mainwhen (2026-09-20): a `given`/`when` ladder inside a loop, written AT
    # THE MAINLINE. It is perf-guard's kernel of the same name, same source and
    # same iteration count, promoted to a timed program so the published table
    # and the gated one are one workload — the gate had been carrying a 59%
    # improvement that reached no reader, because nothing in tools/bench/
    # measures `when` at all. Keep it at the mainline: moved into a sub it
    # measures the path that always worked, not the one that was broken.
    %( :name<mainwhen>, :file("mainwhen.raku"),
       :note('200k iterations of a 3-way given/when ladder at the mainline') );
# A foreign suite REPLACES the list above rather than adding to it, so our own
# table never silently grows by forty rows. The files are read where they live
# — this repo references upstream suites and never copies them in — and the
# checkout's commit goes into the TSV header, so a figure names its source.
my $suite-commit = '';
if $suite eq 'mutsu' {
    my $root = (%*ENV<MUTSU_ROOT> // ((%*ENV<HOME> // '.') ~ '/mutsu')).IO;
    $bench = $root.add('benchmarks');
    unless $bench.d {
        note "run-bench: no mutsu benchmarks at $bench; set MUTSU_ROOT to a mutsu checkout";
        exit 2;
    }
    my $p = run('git', '-C', ~$root, 'rev-parse', '--short=12', 'HEAD', :out, :err);
    $suite-commit = $p.out.slurp(:close).trim; $p.err.slurp(:close);
    # The note is the header's first comment line that says something, so the
    # table explains a row without anyone opening the file.
    @benches = $bench.dir(test => *.ends-with('.raku')).sort.map: -> $f {
        my $note = $f.lines.first({ .starts-with('#') && !.starts-with('#!') && .substr(1).trim.chars > 3 }) // '#';
        %( :name($f.basename.subst(/'.raku' $/, '')), :file($f.basename),
           :note($note.substr(1).trim.substr(0, 70)) )
    };
}
@benches = @benches.grep({ .<name> (elem) @only }) if @only;
unless @benches {
    note "run-bench: --only matched no kernels";
    exit 2;
}

# Compile a program to a native binary via `--exe`; True on success.
sub compile-native(Str $path, Str $out, @flags = () --> Bool) {
    my $p = run($RAKUPP, |@flags, '--exe', $path, '-o', $out, :out, :err);
    $p.out.slurp(:close); $p.err.slurp(:close);
    $p.exitcode == 0;
}

# Capture a command's stdout (stderr is drained but ignored — Raku++ prints
# compile-time warnings there). Returns Nil if the program exits non-zero, so a
# crash reads as "no output" and is flagged rather than silently compared.
sub capture(@cmd --> Str) {
    my $p = run(|@cmd, :out, :err);
    my $out = $p.out.slurp(:close);
    $p.err.slurp(:close);
    $p.exitcode == 0 ?? strip-section($out) !! Str;
}

# A `bench-section-seconds: S` line is a timing, different on every run and on
# every engine, so it is lifted out before outputs are compared; section-of
# reads it back for the @section row. Our own kernels never print one.
sub strip-section(Str $out --> Str) {
    $out.lines(:!chomp).grep({ !.starts-with('bench-section-seconds:') }).join
}
sub section-of(Str $out) {
    my $m = $out ~~ / ^^ 'bench-section-seconds:' \h* $<s>=[\d+ ['.' \d+]? [<[eE]> '-'? \d+]?] \h* $$ /;
    $m ?? +$m<s> * 1000 !! Nil
}

# The correctness run of one lane, which is also where a lane that will not
# finish is caught. Returns <out wall timeout cpu rss>: stdout as capture gives
# it (undefined when the run failed or was killed), the wall time in ms, whether
# the --timeout alarm killed it, and under --rusage the CPU and peak RSS of this
# very run — so a lane too slow to repeat still has a row in both tables
# without being run a second time.
#
# The limit is perl's `alarm`, which survives the exec: the kernel delivers
# SIGALRM to the engine itself, so nothing is left running behind a killed
# wrapper. /usr/bin/time goes OUTSIDE it for the same reason.
my $ALARM-OK = $TIMEOUT > 0 && capture([$PERL, '-e', 'alarm 60; print 1']).defined;
sub gate-run(@cmd --> Hash) {
    my @full = @cmd;
    @full = $PERL, '-e', 'alarm shift; exec { $ARGV[0] } @ARGV; exit 127', ~$TIMEOUT, |@full if $ALARM-OK;
    @full = '/usr/bin/time', rusage-flag(), |@full if $rusage;
    my $t0 = now;
    my $p = run(|@full, :out, :err);
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    my $wall = (now - $t0) * 1000;
    my $timeout = $ALARM-OK && $wall >= $TIMEOUT * 1000;
    # A signalled child reads exitcode 0 under both engines; .signal says so.
    my $ok = $p.exitcode == 0 && !$p.signal && !$timeout;
    my %r = out => ($ok ?? strip-section($out) !! Str), wall => $wall, timeout => $timeout;
    if $rusage && $ok { %r{.key} = .value for parse-rusage($err, 1) }
    %r
}

# First stdout line of a command, or '' — for the metadata header.
sub first-line(@cmd --> Str) {
    my $p = run(|@cmd, :out, :err);
    my $out = $p.out.slurp(:close);
    $p.err.slurp(:close);
    $p.exitcode == 0 ?? ($out.lines[0] // '') !! ''
}

# The mutsu lane is OPTIONAL. mutsu (github.com/tokuhirom/mutsu) is a separate
# Raku implementation — a Rust bytecode VM with a Cranelift JIT — and most
# machines running this harness will not have one. Resolution order is $MUTSU,
# then `mutsu` on PATH, then a checkout under $HOME; when nothing answers
# `--version` with a mutsu banner the column reads `—` and no other lane is
# affected. A mutsu disagreement is REPORTED but never fails the run: this
# harness gates OUR lanes, and another implementation's result is a reference
# point, not a defect in our suite.
sub resolve-mutsu(--> Str) {
    my @cand;
    @cand.push(%*ENV<MUTSU>) if %*ENV<MUTSU>;
    @cand.push('mutsu');
    @cand.push(%*ENV<HOME> ~ '/mutsu/target/release/mutsu') if %*ENV<HOME>;
    for @cand -> $c {
        my $v = (try first-line([$c, '--version'])) // '';
        return $c if $v.lc.starts-with('mutsu');
    }
    return Str;
}
my $MUTSU = $want-mutsu ?? resolve-mutsu() !! Str;

sub median(@ms --> Numeric) {
    my @s = @ms.sort;
    my $n = +@s;
    $n %% 2 ?? (@s[$n div 2 - 1] + @s[$n div 2]) / 2 !! @s[$n div 2]
}

# The lanes whose peak RSS a --rusage TSV row carries, in column order.
my @RSS-LANES = <interp native mutsu rakudo perl cnp>;
my $tfh = $tsv-path ?? $tsv-path.IO.open(:w) !! Nil;
if $tfh {
    # The metadata every ledger row needs: what ran, on what, compiled by what.
    my $commit = do {
        my $p = run('git', '-C', ~$repo, 'rev-parse', 'HEAD', :out, :err);
        my $c = $p.out.slurp(:close).trim; $p.err.slurp(:close);
        $p.exitcode == 0 ?? $c !! ''
    };
    my $rakudo-v = $RAKUDO-OK ?? first-line([$RAKUDO, '--version']) !! '';
    my $mutsu-v  = $MUTSU.defined ?? first-line([$MUTSU, '--version']) !! '';
    my $rakupp-v = first-line([$RAKUPP, '--version']);
    my $cpu = do {
        my $p = run('sysctl', '-n', 'machdep.cpu.brand_string', :out, :err);
        my $c = $p.out.slurp(:close).trim; $p.err.slurp(:close);
        if $p.exitcode != 0 || !$c {
            # Split across statements on purpose: as one chained ternary, with
            # `.split(':')` continued onto its own line, Rakudo ends the
            # expression before the `[1]` and dies with "Missing infix inside
            # []" — so `rakudo -c tools/run-bench.raku` failed even though rakupp
            # parsed it. This file documents that it runs under BOTH engines.
            my $model = '/proc/cpuinfo'.IO.e
                        ?? ('/proc/cpuinfo'.IO.lines.first(*.starts-with('model name')) // '')
                        !! '';
            $c = ($model ?? ($model.split(':')[1] // '') !! '').trim;
        }
        $c
    };
    # Mirror main.cpp's --exe compiler choice: $CXX, else clang++ on PATH, else c++.
    my $cxx = '';
    for (%*ENV<CXX> // Empty), 'clang++', 'c++' -> $cand {
        my $line = first-line([$cand, '--version']);
        if $line { $cxx = "$cand: $line"; last }
    }
    $tfh.say: "# date={Date.today}";
    $tfh.say: "# rakupp_commit=$commit";
    $tfh.say: "# rakupp_version=$rakupp-v";
    $tfh.say: "# rakudo_version=$rakudo-v";
    $tfh.say: "# mutsu_version=$mutsu-v";
    $tfh.say: "# cpu=$cpu";
    $tfh.say: "# cxx=$cxx";
    $tfh.say: "# with={@with.join(' ')}" if @with;
    $tfh.say: "# grammar_fast=$grammar-fast" if $grammar-fast;
    $tfh.say: "# suite=mutsu benchmarks @ $suite-commit" if $suite;
    $tfh.say: ('kernel',
               'interp_min_ms', 'interp_med_ms', 'native_min_ms', 'native_med_ms',
               'mutsu_min_ms', 'mutsu_med_ms',
               'rakudo_min_ms', 'rakudo_med_ms', 'perl_min_ms', 'perl_med_ms',
               'flags', 'cnp_min_ms', 'cnp_med_ms',
               # under --rusage, each lane's peak RSS in KiB (min of 3 runs), appended
               # so a reader of the columns before them is unaffected
               |($rusage ?? @RSS-LANES.map({ "{$_}_rss_kib" }) !! ())).join("\t");
}

my $mismatch = False;
my $W = $suite ?? max(12, |@benches.map({ .<name>.chars + 8 })) !! 12;   # room for a name@section row
my @rusage-rows;   # one per kernel, filled only under --rusage
my $any-slow = False;      # some cell is one run's time (`*`)
my $any-timeout = False;   # some cell is a killed run (`>Ns`)
printf "%-{$W}s %10s %10s %10s %10s %10s %10s   %s\n", 'benchmark', 'interp', 'native', 'cnp', 'mutsu', 'rakudo', 'perl', 'note';
for @benches -> %b {
    # A kernel that needs a distribution is a row only where it loads; a
    # missing module is not a correctness failure, so it stays out of @bad.
    if %b<needs> && !capture([$RAKUPP, '-e', "use %b<needs>; print 1"]).defined {
        printf "%-{$W}s   — skipped: needs %s (rakupp install %s)\n", %b<name>, %b<needs>, %b<needs>;
        next;
    }
    my $path = $bench.add(%b<file>).Str;
    my $nbin = "/tmp/rakupp-bench-$*PID-{%b<name>}"; # unique per run: macOS wedges re-execs of an overwritten exe path
    my $ppath = %b<perl> ?? $bench.add(%b<perl>).Str !! Str;

    # Correctness gate: every engine must emit byte-identical stdout, else the
    # timings aren't a like-for-like comparison. Rakudo is the oracle; if it
    # isn't available, Raku++'s interpreter is the reference instead.
    # `:rat<fat>`: the kernel is run exact. Our lanes get `--rat=fat`, which
    # the compiled binary keeps. Rakudo has no such flag, and gets the same
    # default from a module of one line (tools/bench/lib/RatFat.rakumod).
    # mutsu is run as it is, and its row says so if it then disagrees.
    # (--with comes after it, so `--with=--rat=num` is what the kernel gets)
    my @rat  = |(%b<rat> ?? ("--rat=%b<rat>",) !! ()), |@with;
    my @ratR = %b<rat> ?? ('-I', $bench.add('lib').Str, '-MRatFat') !! ();
    my $built = $want-native && compile-native($path, $nbin, @rat);
    my %g;   # lane => its gate-run
    my sub gate(Str $k, Bool $want, @cmd) { $want ?? (%g{$k} = gate-run(@cmd))<out> !! Str }
    my sub why(Str $k) { %g{$k}<timeout> ?? "timed out after {$TIMEOUT}s" !! 'did not run' }
    my $oi = gate('interp', True,            [$RAKUPP, |@rat, $path]);
    my $on = gate('native', $built,          [$nbin]);
    my $oc = gate('cnp',    $want-cnp,       [$RAKUPP, '--cnp=on', |@rat, $path]);
    my $or = gate('rakudo', $RAKUDO-OK,      [$RAKUDO, |@ratR, $path]);
    my $om = gate('mutsu',  $MUTSU.defined,  [$MUTSU, $path]);
    my $op = gate('perl',   $ppath.defined,  [$PERL, $ppath]);
    my $oracle = $or.defined ?? 'rakudo' !! 'interp';
    my $ref    = $or // $oi;
    my @bad;
    @bad.push("interp {why('interp')}")    unless $oi.defined;
    @bad.push("native {why('native')}")    if $built && !$on.defined;
    @bad.push("perl {why('perl')}")        if $ppath.defined && !$op.defined;
    # Rakudo is the oracle, not a lane under test: one that ran out of time
    # leaves the row compared against the interpreter, and says so.
    my @othereng;
    @othereng.push("rakudo {why('rakudo')}") if $RAKUDO-OK && !$or.defined;
    @bad.push("interp ≠ $oracle")          if $oi.defined && $or.defined && $oi ne $or;
    @bad.push("native ≠ $oracle")          if $on.defined && $ref.defined && $on ne $ref;
    @bad.push("cnp {why('cnp')}")          if $want-cnp && !$oc.defined;
    @bad.push("cnp ≠ $oracle")             if $oc.defined && $ref.defined && $oc ne $ref;
    @bad.push("perl ≠ $oracle")            if $op.defined && $ref.defined && $op ne $ref;
    # A third-party engine's disagreement is recorded next to the row and stays
    # out of @bad: it must not turn our own correctness gate red.
    @othereng.push("mutsu {why('mutsu')}")  if $MUTSU.defined && !$om.defined;
    @othereng.push("mutsu ≠ $oracle")       if $om.defined && $ref.defined && $om ne $ref;
    my $flag = '';
    if @bad { $mismatch = True; $flag = "   ⚠ {@bad.join('; ')}"; }
    $flag ~= "   ({@othereng.join('; ')})" if @othereng;

    # One lane per engine that produced output; each measured round times every
    # lane once, back to back, warm-up round discarded.
    my @lanes;
    @lanes.push: 'interp' => [$RAKUPP, |@rat, $path]       if $oi.defined;
    @lanes.push: 'native' => [$nbin]                       if $built && $on.defined;
    @lanes.push: 'cnp'    => [$RAKUPP, '--cnp=on', |@rat, $path]  if $oc.defined;
    @lanes.push: 'mutsu'  => [$MUTSU, $path]               if $om.defined;
    @lanes.push: 'rakudo' => [$RAKUDO, |@ratR, $path]      if $or.defined;
    @lanes.push: 'perl'   => [$PERL, $ppath]               if $ppath.defined && $op.defined;
    my %times;
    my %sections;
    # A lane whose gate run was already slow is not run $RUNS more times: seven
    # rounds of a five-minute kernel is the best part of an hour in which the
    # table prints nothing. Its one run is the figure, and is marked as one.
    my %slow;
    if $SLOW > 0 {
        for @lanes -> $lane {
            next unless %g{$lane.key}<wall> > $SLOW * 1000;
            %slow{$lane.key} = True;
            %times{$lane.key}.push(%g{$lane.key}<wall>);
        }
    }
    my @timed = @lanes.grep({ !%slow{.key} });
    for ^$RUNS -> $i {
        for @timed -> $lane {
            my @cmd = |$lane.value;
            my $t0 = now;
            my $out = run(|@cmd, :out).out.slurp(:close);   # drain stdout => waits for exit
            next unless $i > 0;
            %times{$lane.key}.push((now - $t0) * 1000);
            with section-of($out) { %sections{$lane.key}.push($_) }
        }
    }
    # A SEPARATE pass, after the timing rounds: every run here is wrapped in
    # /usr/bin/time, and that wrapper's own fork/exec would otherwise land
    # inside the wall-clock figures the rest of this file publishes.
    my %ru;
    if $rusage {
        for %slow.keys -> $k {
            %ru{$k} = { cpu => %g{$k}<cpu>, rss => %g{$k}<rss>, one => True } if %g{$k}<cpu>.defined;
        }
        for @timed -> $lane {
            # Enough repetitions to clear ~80ms of CPU, from the wall time this
            # lane just recorded: a 300ms kernel needs one, a 7ms kernel twelve.
            # Capped so a pathologically fast lane cannot spawn hundreds.
            my $wall = %times{$lane.key} ?? %times{$lane.key}.min !! 100;
            my $reps = $wall > 0 ?? min(20, max(1, ceiling(80 / $wall))) !! 1;
            my (@cpu, @rss);
            for ^3 {
                my %r = rusage-run($lane.value, $reps);
                if %r { @cpu.push(%r<cpu>); @rss.push(%r<rss>) }
            }
            %ru{$lane.key} = { cpu => @cpu.min, rss => @rss.min } if @cpu;
        }
        @rusage-rows.push: { name => %b<name>, ru => %ru };
    }

    my sub cell(Str $k) {
        if %g{$k} && %g{$k}<timeout> { $any-timeout = True; return ">{$TIMEOUT}s" }
        if %slow{$k} { $any-slow = True; return sprintf('%.1fs*', %times{$k}.min / 1000) }
        %times{$k} ?? sprintf('%.1fms', %times{$k}.min) !! 'n/a'
    }
    my $interp = cell('interp');
    my $native = cell('native');
    my $cnp    = $want-cnp ?? cell('cnp') !! '—';
    my $mutsu  = $MUTSU.defined ?? cell('mutsu') !! '—';
    my $rakudo = cell('rakudo');
    my $perl   = $ppath.defined ?? cell('perl') !! '—';
    printf "%-{$W}s %10s %10s %10s %10s %10s %10s   %s%s\n", %b<name>, $interp, $native, $cnp, $mutsu, $rakudo, $perl, %b<note>, $flag;
    # The @section row only when every measured run of a lane reported one.
    my %sec = %sections.grep({ .value.elems == $RUNS - 1 });
    if %sec {
        my sub scell(Str $k) { %sec{$k} ?? sprintf('%.1fms', %sec{$k}.min) !! 'n/a' }
        printf "%-{$W}s %10s %10s %10s %10s %10s %10s   %s\n", %b<name> ~ '@section', scell('interp'), scell('native'),
               ($want-cnp ?? scell('cnp') !! '—'), ($MUTSU.defined ?? scell('mutsu') !! '—'), scell('rakudo'), '—',
               'in-process time of the measured operation';
    }

    if $tfh {
        my sub pair(Str $k) {
            %times{$k} ?? (sprintf('%.1f', %times{$k}.min), sprintf('%.1f', median(%times{$k})))
                       !! ('', '')
        }
        my @all = |@bad, |@othereng, |%slow.keys.sort.map({ "$_ single run" });
        $tfh.say: (%b<name>,
                   |pair('interp'), |pair('native'), |pair('mutsu'),
                   |pair('rakudo'), |pair('perl'),
                   (@all ?? @all.join('; ') !! 'ok'), |pair('cnp'),
                   |($rusage ?? @RSS-LANES.map({ %ru{$_} ?? sprintf('%.0f', %ru{$_}<rss>) !! '' }) !! ())).join("\t");
        if %sec {
            my sub spair(Str $k) {
                %sec{$k} ?? (sprintf('%.1f', %sec{$k}.min), sprintf('%.1f', median(%sec{$k}))) !! ('', '')
            }
            $tfh.say: (%b<name> ~ '@section', |spair('interp'), |spair('native'), |spair('mutsu'),
                       |spair('rakudo'), '', '', 'ok', |spair('cnp'),
                       |($rusage ?? @RSS-LANES.map({ '' }) !! ())).join("\t");
        }
    }
}
$tfh andthen .close;
if $any-slow || $any-timeout {
    say '';
    say "# * one run, not the best of {$RUNS - 1}: it took over {$SLOW}s, so the lane was not timed again (--slow=SECONDS; 0 times it in full)" if $any-slow;
    say "# >{$TIMEOUT}s: killed at the time limit, no figure (--timeout=SECONDS; 0 never kills)" if $any-timeout;
}

if @rusage-rows {
    # Two figures per lane: CPU is user+sys, so a lane that uses more than one
    # core reads ABOVE its own wall time — that is the point of showing it next
    # to the first table rather than instead of it. Peak RSS is the high-water
    # mark of the process, which for the native lane includes no interpreter.
    my @lanes = <interp native cnp mutsu rakudo perl>;
    say '';
    say '# CPU time (user+sys) and peak RSS — min of 3 runs, measured separately'
        ~ ($any-slow ?? '; * is the one run of a slow lane' !! '');
    printf "%-{$W}s %s\n", 'benchmark',
           @lanes.map({ sprintf '%18s', $_ }).join;
    for @rusage-rows -> %row {
        printf "%-{$W}s %s\n", %row<name>,
               @lanes.map(-> $l {
                   my %r = %row<ru>{$l} // {};
                   sprintf '%18s', %r ?? sprintf('%.0fms/%.1fMB%s', %r<cpu>, %r<rss> / 1024, %r<one> ?? '*' !! '')
                                      !! '—'
               }).join;
    }
}

if $mismatch {
    note '';
    note '⚠ OUTPUT MISMATCH — a flagged engine disagreed with the reference; those rows are not a like-for-like comparison.';
    exit 1;
}
say '';
say '# all engines produced identical output';
