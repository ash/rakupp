# Regression: an EVAL knew a program's operators by name alone, so each one had
# the default precedence and grouped to the left whatever its declaration said
# (src/OperatorProps.cpp seedScopeOps, 2026-12-30):
#
#     sub infix:<avg>($a, $b) is tighter(&infix:<+>) { ($a + $b) / 2 }
#     say 1 + 2 avg 4;             # 4
#     say EVAL '1 + 2 avg 4';      # 4, was 3.5
#
# So did code in a regex, and `»avg«` did not parse there at all. A text parsed
# once was also run again, as it stood, where another declaration of the
# operator was in scope (src/KeptCode.cpp).
#
# A grammar's code did not know the program's operators at all (`{ make 1 + 2 avg
# 4 }` made 3), and `"{ … }"` in a string grouped every one to the left.
#
# In the file itself, a second `multi` candidate without the trait put the
# operator back at the default (`2 * 3 mm 4` was 10), and so did a program's own
# `multi infix:<gcd>` for the built-in: `1 + 12 gcd 8` was 1. An `is assoc<non>`
# in one block made `1 sb 2 sb 3` a parse error in the next (Parser.h).
#
# Expectations checked against Rakudo 2026.12. The siblings are in
# t/siblings/families/eval-keeps-an-operators-precedence.txt.
use MONKEY-SEE-NO-EVAL;

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub infix:<avg>($a, $b) is tighter(&infix:<+>) { ($a + $b) / 2 }
sub infix:<lo>($a, $b) is looser(&infix:<+>)   { "($a lo $b)" }
sub infix:<rt>($a, $b) is assoc<right>         { "($a rt $b)" }
sub infix:<via>($a, $b) is tighter(&infix:<avg>) { $a * $b }
sub prefix:<neg>($a) is looser(&infix:<+>)     { "neg($a)" }

ck EVAL('1 + 2 avg 4'), 4, 'is tighter';
ck EVAL('1 + 2 lo 3 + 4'), '(3 lo 7)', 'is looser';
ck EVAL('1 rt 2 rt 3'), '(1 rt (2 rt 3))', 'is assoc<right>';
ck EVAL('2 avg 2 via 3'), 4, 'placed by another of the program\'s';
ck EVAL('neg 1 + 2'), 'neg(3)', 'a prefix';
ck EVAL('(1, 2) »avg« (3, 4)').join(' '), '2 3', 'under a hyper';
ck ('7' ~~ / \d <?{ 1 + 2 avg 4 == 4 }> /).so, True, 'code in a regex';

{
    sub infix:<ov>($a, $b) is tighter(&infix:<*>) { "($a ov $b)" }
    ck EVAL('2 ~ 3 ov 4'), '2(3 ov 4)', 'the declaration in scope';
    {
        sub infix:<ov>($a, $b) is looser(&infix:<~>) { "($a OV $b)" }
        ck EVAL('2 ~ 3 ov 4'), '(23 OV 4)', 'the same text under an inner one';
    }
    ck EVAL('2 ~ 3 ov 4'), '2(3 ov 4)', 'and back outside it';
}

grammar G { token TOP { \d+ <?{ 1 + 2 avg 4 == 4 }> { make 1 + 2 avg 4 } } }
ck G.parse('7').made, 4, 'code in a grammar';
ck "{ 1 rt 2 rt 3 }", '(1 rt (2 rt 3))', 'code in a string';

class V { has $.n }
multi infix:<mm>(Int $a, Int $b) is tighter(&infix:<*>) { $a + $b }
multi infix:<mm>(Str $a, Str $b) { "$a-$b" }
multi infix:<gcd>(V $a, $b) { "V$b" }
ck 2 * 3 mm 4, 14, 'a second multi candidate leaves the precedence';
ck 1 + 12 gcd 8, 5, 'a multi of a built-in leaves the built-in\'s';
{ sub infix:<sb>($a, $b) is assoc<non> { "($a sb $b)" } }
{ sub infix:<sb>($a, $b) { "($a sb $b)" }; ck 1 sb 2 sb 3, '((1 sb 2) sb 3)', 'associativity ends with its block' }

say $fails ?? "NOT OK: $fails" !! "PASS";
exit $fails ?? 1 !! 0;
