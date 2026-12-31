# Regression: outside a grammar, a `make` in a `my regex`, a `my token` or a
# `( … )` was lost, or set the .made of the whole match. One slot served the
# whole match; now each regex called has its own (src/Regex.h MState::made,
# carried by ParseNode::made, 2026-12-30).
# Expectations checked against Rakudo 2026.12.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub m($v) { $v.defined ?? ~$v !! 'none' }

my regex r { \d+ { make 5 } };
my token t { \d { make +$/ * 2 } };
my token n { <t> { make $<t>.made + 1 } };
my regex b { \d+ { make ~$/ } };
my token z { \d { $/.make(4) } };
my $rx = / \d { make 6 } /;

'7' ~~ /<r>/;
ck m($<r>.made), '5', 'a named regex';
ck m($/.made), 'none', '… and the match around it has none';
'7' ~~ /<x=r>/;
ck m($<x>.made), '5', 'under an alias';
'123' ~~ /<t>+/;
ck $<t>.map(*.made).join(' '), '2 4 6', 'one for each time it matched';
ck '1 2'.subst(/<t>/, { $<t>.made }, :g), '2 4', 'in a .subst block';
'7' ~~ /<n>/;
ck m($<n>.made) ~ ' ' ~ m($<n><t>.made), '15 14', 'a regex that calls another';
'7' ~~ / <t> { make $<t>.made + 1 } /;
ck m($/.made) ~ ' ' ~ m($<t>.made), '15 14', 'a block of the pattern itself';
'123' ~~ / <b> 3 /;
ck m($<b>.made), '12', 'after backtracking';
'7' ~~ /<z>/;
ck m($<z>.made), '4', '$/.make';
'7' ~~ / (\d { make 3 }) /;
ck m($0.made) ~ ' ' ~ m($/.made), '3 none', 'a ( … )';
'7' ~~ / <?t> \d /;
ck m($/.made), 'none', 'a lookahead makes nothing for the match';
'7' ~~ / $rx /;
ck m($/.made), 'none', 'nor does a regex in a variable';
'7' ~~ $rx;
ck m($/.made), '6', '… which has its own when matched itself';

say $fails ?? "FAILED $fails" !! 'PASS';
exit $fails ?? 1 !! 0;
