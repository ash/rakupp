# All but the last statement of a block are sunk, and a sunk `.map` runs. In the
# code of a regex, and in an EVAL seen before, it did not.

use MONKEY-SEE-NO-EVAL;
my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

my @p = 1, 2;
my @got;
'a' ~~ /a { @p.map({ @got.push("block$_") }); 1 }/;
'a' ~~ /a <?{ @p.map({ @got.push("assert$_") }); 1 }>/;
check @got.join(' '), 'block1 block2 assert1 assert2', 'a block and an assertion';
grammar G { token TOP { a { my @q; @p.map({ @q.push($_) }); make @q } } }
check G.parse('a').made.join(' '), '1 2', 'a token';
@got = ();
for ^3 { EVAL q[@p.map({ @got.push($_) }); 1] }
check @got.join(' '), '1 2 1 2 1 2', 'one EVAL text, three times';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
