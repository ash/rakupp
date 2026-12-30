#!/usr/bin/env rakupp
# Runs the numeric kernels on several engines, taking turns, and compares the
# answers. A kernel's time on one engine and on the next are taken a moment
# apart, so a machine that gets busy slows both.
#
#   rakupp tools/bench/numeric/run.raku ENGINE [ENGINE …]
#       --only=base16,expmod2048   these kernels
#       --script=shapes.raku       another file of kernels, beside this one
#       --rounds=3                 turns each engine takes; the best is kept
#       --reps=3                   runs inside one turn's process; the best is kept,
#                                  so an engine that warms up is not timed cold
#       --timeout=60               seconds for one turn
#       --tsv                      tab-separated, for a results file
#
# An ENGINE is a command, or NAME=COMMAND to name its column. The last column
# is the first engine's time over the second's. Exit 1 when two engines answer
# a kernel differently.

my @engines;
my @only;
my $rounds  = 3;
my $reps    = 3;
my $timeout = 60;
my $tsv     = False;
my $file    = 'kernels.raku';
for @*ARGS -> $a {
    if    $a.starts-with('--only=')    { @only = $a.substr(7).split(',') }
    elsif $a.starts-with('--script=')  { $file = $a.substr(9) }
    elsif $a.starts-with('--rounds=')  { $rounds = $a.substr(9).Int }
    elsif $a.starts-with('--reps=')    { $reps = $a.substr(7).Int }
    elsif $a.starts-with('--timeout=') { $timeout = $a.substr(10).Int }
    elsif $a eq '--tsv'                { $tsv = True }
    elsif $a.starts-with('--')         { note "unknown option $a"; exit 2 }
    elsif $a ~~ /^ (<[\w-]>+) '=' (.+) $/ { @engines.push: (~$0, $1.words.List) }
    else                               { @engines.push: ($a.words[0].IO.basename, $a.words.List) }
}
unless @engines { note "usage: run.raku ENGINE [ENGINE …]"; exit 2 }

my $script = $*PROGRAM.parent.add($file);
my @cases  = $script.lines.map({ $_ ~~ /^ \s* "when '" (<-[']>+) "'"/ ?? ~$0 !! Empty });
if @only {
    my @unknown = @only.grep({ $_ ne any(@cases) });
    if @unknown { note "no such kernel: @unknown[]"; exit 2 }
    @cases = @cases.grep({ $_ eq any(@only) });
}

# (best milliseconds, checksum), or nothing when it failed or ran out of time
sub one-run(@command, Str $case) {
    my $proc = Proc::Async.new(|@command, $script.Str, $case, ~$reps);
    my $out = '';
    $proc.stdout.tap(-> $c { $out ~= $c; Nil });
    $proc.stderr.tap(-> $c { Nil });
    my $done = $proc.start;
    await Promise.anyof($done, Promise.in($timeout));
    unless $done.status eq 'Kept' { $proc.kill(SIGKILL); return () }
    my @f = $out.lines.tail.split("\t") if $out.lines;
    @f.elems == 3 && @f[0] eq $case ?? (@f[1].Num, @f[2]) !! ()
}

my @head = 'kernel', |@engines.map(*[0]);
@head.push: 'ratio' if @engines >= 2;
say $tsv ?? @head.join("\t") !! @head[0].fmt('%-12s') ~ @head.skip.map(*.fmt('%12s')).join;

my $differ = 0;
for @cases -> $case {
    my @best = Inf xx @engines;
    my @sum  = '' xx @engines;
    my @dead = False xx @engines;
    for ^$rounds {
        for ^@engines -> $e {
            next if @dead[$e];
            my @r = one-run(@engines[$e][1], $case);
            unless @r { @dead[$e] = True; next }
            @best[$e] min= @r[0];
            @sum[$e] = @r[1];
        }
    }
    my @cell = @best.map({ $_ == Inf ?? '-' !! .fmt('%.2f') });
    @cell.push: (@best[0] == Inf || @best[1] == Inf || !@best[1] ?? '-' !! (@best[0] / @best[1]).fmt('%.2f')) if @engines >= 2;
    my @said = @sum.grep(*.chars).unique;
    my $note = @said > 1 ?? "  DIFFER: @said.join(' | ')" !! '';
    $differ++ if @said > 1;
    say ($tsv ?? ($case, |@cell).join("\t") !! $case.fmt('%-12s') ~ @cell.map(*.fmt('%12s')).join) ~ $note;
}
note "$differ kernel(s) answered differently" if $differ;
exit $differ ?? 1 !! 0;
