#!/usr/bin/env rakupp
# The walk guard: what the common operations of an ordinary program cost on
# the tree walk, in instructions retired, against a recorded baseline.
#
# tools/perf-guard.raku times a set of tight loops, and since v5.2.0 nearly all
# of them run in an integer or object kernel. The performance review of
# 2026-12-12 (docs/dev/findings/PERF-REVIEW-2026-12-12.md) measured seven
# programs of ordinary shape, and the kernels took none of them: a call with a
# named argument, a multi, a closure, a custom `new`, a hash of arrays all run
# on the walk. A change that made the walk 10% slower would have passed every
# gate. This one runs the walk on purpose (RAKUPP_NO_KERNELS=1) and compares
# what it costs.
#
# It counts INSTRUCTIONS RETIRED, not time. The count of a run repeats to
# within 0.1% whatever else the machine is doing, and it does not move with
# code placement, so the tolerance can be 3% and the gate needs no idle
# machine. The price: the number belongs to one architecture and one compiler,
# so the baseline says which, and a check on another is INCONCLUSIVE.
#
#   rakupp tools/walk-guard.raku                  # measure and print
#   rakupp tools/walk-guard.raku --check          # exit 1 on a rise over the tolerance
#   rakupp tools/walk-guard.raku --record         # write tools/walk-baseline.txt
#   rakupp tools/walk-guard.raku --only=multi,closure
#   RAKUPP=/path/to/other/rakupp rakupp tools/walk-guard.raku
#
# Exit 0: nothing rose. Exit 1: a probe rose by more than the tolerance (or
# --record could not write). Exit 2: INCONCLUSIVE, nothing was judged — no
# instruction counter on this machine, another target or compiler than the
# baseline's, or a program that did not run.
#
# A probe is `SETUP; my $s = 0; for ^N -> $i { BODY }; say $s`, run at N and at
# 2N; the difference over N is one iteration with start-up, parsing and SETUP
# cancelled. `base` is the loop alone: subtract it to read a body. A program
# is run whole and counted whole, in millions.
#
# Adding a probe: a line in @PROBES, then --record and say so in the commit.
# The baseline moves down on purpose too: a task of BOTTLENECK-PLAN.md that
# makes a probe cheaper records it, so the gain is held.

my $repo = $*PROGRAM.absolute.IO.parent.parent;
use lib $?FILE.IO.parent.add('lib').Str;
use Gate;

my %PICK = pick-rakupp($repo);
require-native(%PICK, :tool<walk-guard>, :verdict<INCONCLUSIVE>,
    :consequence('Its instruction counts would be those of a translated binary.'));
my $RAKUPP   = %PICK<path>;
my $BASEFILE = $repo.add('tools/walk-baseline.txt');
my $TOL      = 3;      # percent a probe may rise

#   name, N, SETUP, BODY
my @PROBES =
    ['base',            2_000_000, '', '$s += $i'],
    # calls: the shapes a signature takes outside the plain positional one
    ['sub-1',           1_000_000, 'sub f($a) { $a + 1 }', '$s += f($i)'],
    ['sub-default',     1_000_000, 'sub f($a, $b = 2) { $a + $b }', '$s += f($i)'],
    ['sub-named',         500_000, 'sub f(:$a, :$b = 2) { $a + $b }', '$s += f(a => $i)'],
    ['multi',             500_000, 'multi f(Int $a) { 1 }; multi f(Str $a) { 2 }', '$s += f($i)'],
    ['closure',         1_000_000, 'my $f = -> $a { $a + 1 };', '$s += $f($i)'],
    # objects
    ['method',          1_000_000, 'class P { has $.x; has $.y; method sum { $!x + $!y } }; my $p = P.new(x => 1, y => 2);', '$s += $p.sum'],
    ['method-named',      500_000, 'class P { method n(:$v) { 1 } }; my $p = P.new;', '$s += $p.n(:v)'],
    ['accessor',        1_000_000, 'class P { has $.x; has $.y }; my $p = P.new(x => 1, y => 2);', '$s += $p.x'],
    ['new-custom',        200_000, 'class B { has $.x; method new($x) { self.bless(:$x) } }', 'my $b = B.new($i); $s += 1'],
    ['type-user',       1_000_000, 'class P {}; my $p = P.new;', '$s++ if $p ~~ P'],
    # control
    ['try-die',           100_000, '', 'try { die \'x\' }; $s += 1'],
    # strings and hashes
    ['str-concat',      1_000_000, '', 'my $t = \'ab\' ~ $i; $s += 1'],
    ['str-contains',    1_000_000, 'my $t = \'hello world foo bar \' x 10;', '$s++ if $t.contains(\'bar\')'],
    ['hash-read',       1_000_000, 'my %h = (^1000).map: { "k$_" => $_ }; my @k = %h.keys;', '$s += %h{@k[$i % 1000]}'],
    ['hash-keys-small',   300_000, 'my %h = a => 1, b => 2;', '$s += %h.keys.elems'];

# whole programs of ordinary shape, from the review's kit
my $WORK = $repo.add('docs/dev/findings/perf-review-2026-12/work');
my @PROGRAMS = <records pipeline>;

my $check  = so @*ARGS.grep('--check');
my $record = so @*ARGS.grep('--record');
my $force  = so @*ARGS.grep('--force');
my @only   = do { my $a = @*ARGS.first(*.starts-with('--only=')); $a ?? $a.substr(7).split(',').grep(*.chars) !! () };
for @*ARGS.grep({ $_ ne '--check' && $_ ne '--record' && $_ ne '--force' && !.starts-with('--only=') }) {
    note "unknown option: $_"; exit 2;
}

sub inconclusive(Str $why) {
    note "walk-guard INCONCLUSIVE — $why";
    exit 2;
}

# Instructions retired by one run of FILE on the walk, or Nil: the fewest of
# $runs. macOS reports them from `/usr/bin/time -l`; Linux needs `perf stat`.
# Most programs repeat to 0.1%. A few do not: a multi's cost per call moved by
# 3% between runs (the address of a table, which differs per process, decides
# how long a lookup is). The fewest of several runs is steady, so --record
# takes five, and --check takes two and measures again, six times, before it
# calls a rise.
my $MAC = so $*DISTRO.name.lc.contains('macos' | 'darwin');
sub instructions(Str $file, Int $runs = 2) {
    my @cmd = $MAC
        ?? ('/usr/bin/time', '-l', '/usr/bin/env', 'RAKUPP_NO_KERNELS=1', $RAKUPP, $file)
        !! ('perf', 'stat', '-x,', '-e', 'instructions:u', '/usr/bin/env', 'RAKUPP_NO_KERNELS=1', $RAKUPP, $file);
    my $best;
    for ^$runs {
        my $p = try run(|@cmd, :out, :err);
        return Nil without $p;
        $p.out.slurp(:close);
        my $err = $p.err.slurp(:close);
        return Nil unless $p.exitcode == 0;
        my $n = $MAC
            ?? ($err ~~ / $<n>=[\d+] \s+ 'instructions retired' / ?? +$<n> !! Nil)
            !! ($err ~~ / ^^ $<n>=[\d+] ',' <-[\n]>* 'instructions' / ?? +$<n> !! Nil);
        return Nil without $n;
        $best = $n if !$best.defined || $n < $best;
    }
    $best
}

my $tmp = $*TMPDIR.add("walk-guard-{$*PID}-{1e6.rand.Int}.raku");
END { .unlink with $tmp }

sub probe-cost(@p, Int $runs = 2) {
    my ($name, $n, $setup, $body) = @p;
    my @ins;
    for 1, 2 -> $k {
        $tmp.spurt("$setup\nmy \$s = 0; for ^{$n * $k} -> \$i \{ $body \}; say \$s;\n");
        my $i = instructions($tmp.Str, $runs);
        inconclusive("the probe `$name` did not run, or this machine has no instruction counter "
                   ~ "(macOS `/usr/bin/time -l`, Linux `perf stat`).") without $i;
        @ins.push: $i;
    }
    ((@ins[1] - @ins[0]) / $n).round
}

# The compiler a binary says it was built with: the `Target` line of `-V`.
sub compiler-of(Str $bin --> Str) {
    my $p = run($bin, '-V', :out, :err);
    my $t = $p.out.slurp(:close); $p.err.slurp(:close);
    my $l = $t.lines.first(*.starts-with('Target'));
    $l ?? $l.subst(/^ 'Target' \s+/, '') !! 'unknown'
}
# …and the commit it was built from: the `Build` line.
sub build-of(Str $bin --> Str) {
    my $p = run($bin, '-V', :out, :err);
    my $t = $p.out.slurp(:close); $p.err.slurp(:close);
    my $l = $t.lines.first(*.starts-with('Build'));
    $l ?? $l.subst(/^ 'Build' \s+/, '').subst(/ ',' .* $/, '') !! 'rakupp ' ~ %PICK<version>
}
sub build-is-modified(Str $bin --> Bool) {
    my $p = run($bin, '--version', :out, :err);
    my $t = $p.out.slurp(:close); $p.err.slurp(:close);
    so $t.contains('-modified')
}

my $RUNS = $record ?? 5 !! 2;
say provenance-line('walk-guard', %PICK);
my @names;      # in order
my %now;
my %unit;
say "probe              now        unit";
say "-" x 46;
for @PROBES -> @p {
    next if @only && @p[0] !(elem) @only;
    %now{@p[0]} = probe-cost(@p, $RUNS); %unit{@p[0]} = 'instr/iter'; @names.push: @p[0];
    printf "%-16s %9d  %s\n", @p[0], %now{@p[0]}, %unit{@p[0]};
}
for @PROGRAMS -> $w {
    next if @only && $w !(elem) @only;
    my $f = $WORK.add("$w.raku");
    inconclusive("the program {$f.relative($repo)} is not there.") unless $f.e;
    my $i = instructions($f.Str, $RUNS);
    inconclusive("the program `$w` did not run.") without $i;
    %now{$w} = ($i / 1e6).round; %unit{$w} = 'Mi, whole'; @names.push: $w;
    printf "%-16s %9d  %s\n", $w, %now{$w}, %unit{$w};
}

my $TARGET = compiler-of($RAKUPP);   # `arm64-darwin, clang 21.0.0`

if $record {
    if build-is-modified($RAKUPP) && !$force {
        note "";
        note "walk-guard REFUSED to record — $RAKUPP was built from a modified tree, so";
        note "its numbers name no commit. Commit, rebuild, re-run (or --force, and say why).";
        exit 1;
    }
    if @only {
        note "walk-guard REFUSED to record a subset: run it without --only.";
        exit 1;
    }
    my @out =
        "# The walk guard's baseline: instructions retired on the tree walk.",
        "# `rakupp tools/walk-guard.raku --check` fails when a line rises by more than",
        "# the tolerance. Regenerate with --record, from a committed build, and say in",
        "# the commit what moved and why. The numbers belong to this architecture and",
        "# compiler; a check on another is INCONCLUSIVE.",
        "recorded\t{Date.today} ({build-of($RAKUPP)})",
        "target\t$TARGET",
        "tolerance-pct\t$TOL",
        |@names.map({ "$_\t%now{$_}\t%unit{$_}" });
    $BASEFILE.spurt(@out.join("\n") ~ "\n");
    say "recorded {@names.elems} lines in {$BASEFILE.relative($repo)}";
    exit 0;
}

if $check {
    inconclusive("no baseline: {$BASEFILE.relative($repo)} is not there (--record writes it).") unless $BASEFILE.e;
    my %base;
    my %meta;
    for $BASEFILE.lines.grep({ .chars && !.starts-with('#') }) -> $l {
        my @f = $l.split("\t");
        if @f[0] eq 'recorded' | 'target' | 'tolerance-pct' { %meta{@f[0]} = @f[1] }
        else { %base{@f[0]} = +@f[1] }
    }
    my $tol = +(%meta<tolerance-pct> // $TOL);
    say "baseline: {%meta<recorded> // '?'}, {%meta<target> // '?'}";
    inconclusive("the baseline was recorded on `{%meta<target>}`, this build is `$TARGET`: "
               ~ "the counts differ for that reason alone. Record again to judge here.")
        if (%meta<target> // $TARGET) ne $TARGET;
    my @rose;
    my @fell;
    my @new;
    for @names -> $k {
        without %base{$k} { @new.push: $k; next }
        my $pct = 100 * (%now{$k} - %base{$k}) / %base{$k};
        if $pct > $tol {   # measure again, harder, before calling it
            my $p = @PROBES.first({ .[0] eq $k });
            my $again = $p ?? probe-cost(@$p, 6) !! (instructions($WORK.add("$k.raku").Str, 6) / 1e6).round;
            %now{$k} = min(%now{$k}, $again);
            $pct = 100 * (%now{$k} - %base{$k}) / %base{$k};
        }
        @rose.push: "$k {%base{$k}} -> {%now{$k}} (+{$pct.round(0.1)}%)" if $pct > $tol;
        @fell.push: "$k {%base{$k}} -> {%now{$k}} ({$pct.round(0.1)}%)" if $pct < -$tol;
    }
    note "note: not in the baseline yet: @new.join(', ') (--record adds them)" if @new;
    note "note: cheaper than the baseline; record to hold the gain: " ~ @fell.join('; ') if @fell;
    if @rose {
        note "";
        note "walk-guard REGRESSION — more than $tol% over the baseline:";
        note "  $_" for @rose;
        exit 1;
    }
    say "walk-guard: OK — {@names.elems - @new.elems} lines within $tol% of the baseline";
}
