# The compiled grammar matcher (src/GrammarFast.inc; the default, and
# RAKUPP_GRAMMAR_FAST=0 turns it off) gives what GrammarMatcher::parse gives,
# or declines. t/fixtures/grammar-fast-probe.raku
# prints every Match, every .made and the order the actions ran in, for 18 rules
# on some 80 texts under three actions classes; here it runs with the matcher
# off, on, and in check mode, where both matchers run on every parse and the
# engine compares their trees and their firing logs itself.
#
# Four things must hold: the output is the same line for line; check mode
# reports no MISMATCH; the compiled matcher really took the parses (a matcher
# that declines everything would pass the first two); and a run with nothing
# in the environment is the compiled matcher's.
#
# Contract: exit 0 + last line PASS.
my $probe = $?FILE.IO.parent.parent.add('fixtures/grammar-fast-probe.raku').Str;
my @fail;

# With no RAKUPP_GRAMMAR_FAST given the run is the interpreter's matcher alone,
# the reference; :default leaves the variable out, as a user's run has it.
sub probe-run(*%vars, :$file = $probe, :$default) {
    my %e = %*ENV;
    %e<RAKUPP_GRAMMAR_FAST RAKUPP_GRAMMAR_FAST_TRACE>:delete;
    %e<RAKUPP_GRAMMAR_FAST> = '0' unless $default;
    %e{.key} = .value for %vars;
    my $p = run($*EXECUTABLE, $file, :out, :err, :env(%e));
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    @fail.push("exit {$p.exitcode} with {%vars.raku}") if $p.exitcode != 0;
    ($out, $err)
}

my ($off,   $off-err)   = probe-run();
my ($on,    $on-err)    = probe-run(RAKUPP_GRAMMAR_FAST => '1', RAKUPP_GRAMMAR_FAST_TRACE => '1');
my ($check, $check-err) = probe-run(RAKUPP_GRAMMAR_FAST => 'check');
my ($dflt,  $dflt-err)  = probe-run(:default, RAKUPP_GRAMMAR_FAST_TRACE => '1');

@fail.push('the probe printed too little: ' ~ $off.lines.elems) if $off.lines.elems < 400;
@fail.push('a run with no RAKUPP_GRAMMAR_FAST differs from one with it off') if $dflt ne $off;
@fail.push('a run with no RAKUPP_GRAMMAR_FAST is not the compiled matcher\'s: '
           ~ +$dflt-err.lines.grep(*.contains(': compiled')) ~ ' parses compiled')
    if $dflt-err.lines.grep(*.contains(': compiled')) < 200;

# A parse without actions hands out a Match that builds its captures when they
# are first read; t/fixtures/grammar-lazy-probe.raku reads one every way.
{
    my $lazy = $?FILE.IO.parent.parent.add('fixtures/grammar-lazy-probe.raku').Str;
    my %e = %*ENV;
    %e<RAKUPP_GRAMMAR_FAST_TRACE>:delete;
    %e<RAKUPP_GRAMMAR_FAST> = '0';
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

# Positional captures and `regex` rules, the same three ways. Each probe has
# a few rules the matcher still declines, named here so a new reason shows.
for 'grammar-fast-captures.raku' => (150, /'p10:' .* 'unsupported regex node'/),
    'grammar-fast-regex.raku'    => (120, /'proto with a `regex` candidate'/),
    'grammar-fast-code.raku'     => (60, /'never'/, 140),
    'grammar-fast-dynamic.raku'  => (40, /'never'/, 70),
    'grammar-fast-args.raku'     => (60, /'never'/, 140),
    'grammar-fast-alternation.raku' => (95, /'never'/, 160),
    'grammar-fast-trim.raku'     => (70, /'never'/, 130),
    'grammar-fast-method.raku'   => (24, /'never'/, 100),
    'grammar-fast-probe-code.raku' => (28, /'never'/, 110),
    'grammar-fast-lookbehind.raku' => (28, /'never'/, 120),
    'grammar-fast-interp.raku'   => (18, /'never'/, 60),
    'grammar-fast-calls.raku'    => (14, /'never'/, 45),
    'grammar-fast-cursor.raku'   => (30, /'never'/, 70) -> $t {
    my $file = $?FILE.IO.parent.parent.add('fixtures/' ~ $t.key).Str;
    my ($min, $known, $lines) = $t.value;
    my ($o0, $) = probe-run(:$file);
    my ($o1, $e1) = probe-run(:$file, RAKUPP_GRAMMAR_FAST => '1', RAKUPP_GRAMMAR_FAST_TRACE => '1');
    my ($o2, $e2) = probe-run(:$file, RAKUPP_GRAMMAR_FAST => 'check');
    @fail.push("{$t.key} printed too little") if $o0.lines.elems < ($lines // 200);
    @fail.push("{$t.key}: flag on changed the output") if $o1 ne $o0;
    @fail.push("{$t.key}: check mode changed the output") if $o2 ne $o0;
    @fail.push("{$t.key} check mode: $_") for $e2.lines.grep(*.contains('MISMATCH')).head(5);
    my $took = +$e1.lines.grep(*.contains(': compiled'));
    @fail.push("{$t.key}: only $took parses went through the compiled matcher") if $took < $min;
    for $e1.lines.grep({ .starts-with('[grammar-fast]') && !.contains(': compiled') && !.contains('no match') && !.contains('parse():') && $_ !~~ $known }).unique.head(5) {
        @fail.push("{$t.key} declined: $_");
    }
}

.note for @fail;
say @fail ?? 'FAIL' !! 'PASS';
exit(@fail ?? 1 !! 0);
