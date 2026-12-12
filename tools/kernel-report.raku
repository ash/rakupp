#!/usr/bin/env rakupp
# Which loops and routines of a program run in a kernel, and why the others
# do not: RAKUPP_KERNEL_TRACE=1, summed.
#
#   rakupp tools/kernel-report.raku PROGRAM.raku [ARGS...]
#   RAKUPP=/path/to/other/rakupp rakupp tools/kernel-report.raku PROGRAM.raku
#
# The trace prints a line each time a kernel is decided, and a loop that is
# met a million times is decided once per meeting until it compiles: a program
# of ordinary shape prints thousands of lines that say the same thing. This
# groups them:
#
#   compiled     the loops and routines a kernel took
#   declined     …refused when their kernel was built, by reason
#   not entered  …built, and refused at the door on some run, by reason
#   bailed       …entered, and left for the tree walk part-way
#
# and names the source lines of each group, most frequent reason first. The
# performance review of 2026-12-12 found that the kernels reach none of seven
# ordinary programs (docs/dev/findings/PERF-REVIEW-2026-12-12.md, X3); this is
# the instrument that says, for one program, what it would take.
#
# The program's own output is discarded; its exit status is reported.

my $repo = $*PROGRAM.absolute.IO.parent.parent;
use lib $?FILE.IO.parent.add('lib').Str;
use Gate;

unless @*ARGS {
    note "usage: rakupp tools/kernel-report.raku PROGRAM.raku [ARGS...]";
    exit 2;
}
my %PICK = pick-rakupp($repo);
my $p = run('/usr/bin/env', 'RAKUPP_KERNEL_TRACE=1', %PICK<path>, |@*ARGS, :out, :err);
$p.out.slurp(:close);
my @trace = $p.err.slurp(:close).lines.grep(*.starts-with('kernel: '));

# verdict => reason => what (a routine's name or `line N`) => count
my %seen;
for @trace -> $l {
    my $rest = $l.substr(8);
    my ($what, $verdict, $why);
    if $rest ~~ /^ 'loop at line ' $<n>=[\d+] \s+ $<v>=['declined' | 'not entered' | 'compiled' | 'bailed'] [ ':' \s* $<w>=[.*] | \s* $<w>=[.*] ]? $/ {
        $what = "line $<n>"; $verdict = ~$<v>; $why = ($<w> // '').Str.trim;
    }
    elsif $rest ~~ /^ $<name>=[\S+] \s+ $<v>=['declined' | 'compiled' | 'bailed' | 'shared'] \s* $<w>=[.*] $/ {
        $what = "routine $<name>"; $verdict = ~$<v>; $why = (~$<w>).trim;
    }
    else { $what = '?'; $verdict = 'other'; $why = $rest }
    $verdict = 'compiled' if $verdict eq 'shared';
    $why = '(no reason given)' if $why eq '' && $verdict ne 'compiled';
    $why = $why.subst(/ ^ '(' \d+ ' variable(s))' \s* /, '') if $verdict eq 'compiled';
    %seen{$verdict}{$why}{$what}++;
}

say "kernel-report: {%PICK<path>} {@*ARGS.join(' ')}  (exit {$p.exitcode}, {@trace.elems} trace lines)";
unless @trace {
    say "  no kernel was decided: the program has no loop or routine a kernel is tried for.";
    exit 0;
}
sub places(%w) {
    my @p = %w.sort({ -.value, .key }).map({ .value > 1 ?? "{.key} ×{.value}" !! .key });
    @p.elems > 8 ?? @p.head(8).join(', ') ~ ", … {@p.elems - 8} more" !! @p.join(', ')
}
for 'compiled', 'declined', 'not entered', 'bailed', 'other' -> $v {
    next unless %seen{$v}:exists;
    my %r = %seen{$v};
    my $sites = %r.values.map(*.keys).flat.unique.elems;
    say "";
    say "$v: $sites site(s), {%r.values.map(*.values.sum).sum} decision(s)";
    for %r.sort({ -.value.values.sum, .key }) -> $r {
        say "  {$r.value.values.sum.fmt('%6d')}  {$r.key || 'runs in a kernel'}";
        say "          {places($r.value)}";
    }
}
