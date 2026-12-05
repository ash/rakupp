# The compiled grammar matcher (RAKUPP_GRAMMAR_FAST, src/GrammarFast.inc) gives
# what GrammarMatcher::parse gives, or declines. t/fixtures/grammar-fast-probe.raku
# prints every Match, every .made and the order the actions ran in, for 18 rules
# on some 80 texts under three actions classes; here it runs with the matcher
# off, on, and in check mode, where both matchers run on every parse and the
# engine compares their trees and their firing logs itself.
#
# Three things must hold: the output is the same line for line; check mode
# reports no MISMATCH; and the compiled matcher really took the parses (a
# matcher that declines everything would pass the first two).
#
# Contract: exit 0 + last line PASS.
my $probe = $?FILE.IO.parent.parent.add('fixtures/grammar-fast-probe.raku').Str;
my @fail;

sub probe-run(*%vars) {
    my %e = %*ENV;
    %e<RAKUPP_GRAMMAR_FAST RAKUPP_GRAMMAR_FAST_TRACE>:delete;
    %e{.key} = .value for %vars;
    my $p = run($*EXECUTABLE, $probe, :out, :err, :env(%e));
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    @fail.push("exit {$p.exitcode} with {%vars.raku}") if $p.exitcode != 0;
    ($out, $err)
}

my ($off,   $off-err)   = probe-run();
my ($on,    $on-err)    = probe-run(RAKUPP_GRAMMAR_FAST => '1', RAKUPP_GRAMMAR_FAST_TRACE => '1');
my ($check, $check-err) = probe-run(RAKUPP_GRAMMAR_FAST => 'check');

@fail.push('the probe printed too little: ' ~ $off.lines.elems) if $off.lines.elems < 400;

# A parse without actions hands out a Match that builds its captures when they
# are first read; t/fixtures/grammar-lazy-probe.raku reads one every way.
{
    my $lazy = $?FILE.IO.parent.parent.add('fixtures/grammar-lazy-probe.raku').Str;
    my %e = %*ENV;
    %e<RAKUPP_GRAMMAR_FAST RAKUPP_GRAMMAR_FAST_TRACE>:delete;
    my $eager = run($*EXECUTABLE, $lazy, :out, :err, :env(%e));
    my $want = $eager.out.slurp(:close) ~ $eager.err.slurp(:close);
    %e<RAKUPP_GRAMMAR_FAST> = '1';
    my $late = run($*EXECUTABLE, $lazy, :out, :err, :env(%e));
    my $got = $late.out.slurp(:close) ~ $late.err.slurp(:close);
    @fail.push('the lazy probe did not finish: ' ~ $want.lines.tail) unless $want.lines.grep(*.starts-with('32 '));
    if $got ne $want {
        my @a = $want.lines; my @b = $got.lines;
        my $i = (^max(+@a, +@b)).first({ (@a[$_] // '') ne (@b[$_] // '') });
        @fail.push("lazy Match differs at line {$i + 1}: eager [{@a[$i] // ''}] lazy [{@b[$i] // ''}]");
    }
}

if $on ne $off {
    my @a = $off.lines; my @b = $on.lines;
    my $i = (^max(+@a, +@b)).first({ (@a[$_] // '') ne (@b[$_] // '') });
    @fail.push("flag on differs at line {$i + 1}: off [{@a[$i] // ''}] on [{@b[$i] // ''}]");
}
@fail.push('check mode changed the output') if $check ne $off;
@fail.push('check mode: ' ~ $_) for $check-err.lines.grep(*.contains('MISMATCH')).head(5);

# the matcher took most of the parses that match…
my $compiled = +$on-err.lines.grep(*.contains(': compiled'));
@fail.push("only $compiled parses went through the compiled matcher") if $compiled < 200;
# …and declined none of these grammars for a reason other than "no match"
for $on-err.lines.grep({ .starts-with('[grammar-fast]') && !.contains(': compiled') && !.contains('no match') && !.contains('parse():') }).unique.head(5) {
    @fail.push("declined: $_");
}

.note for @fail;
say @fail ?? 'FAIL' !! 'PASS';
exit(@fail ?? 1 !! 0);
