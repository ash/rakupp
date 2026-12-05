# Regression: a `/` after a user postfix divides.
#
# With `sub postfix:<!>` declared, `9! / 8 / 7` was a parse error: the lexer
# took the `!` for an operator still waiting for its term, so `/ 8 /` opened a
# regex; `50pct / 5 / 2` read `/ 5 /` as one too. A declared postfix tight behind a term ends that term (2026-12-05).
#
# Expectations checked against Rakudo 2026.11.
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

sub postfix:<!>($n) { [*] 1..$n }
sub postfix:<²>($n) { $n * $n }
sub postfix:<pct>($n) { $n / 100 }
my $x = 4;
my @a = 1, 2, 3;

check 9! / 8 / 7 / 6,       1080.0, 'after a literal';
check 6!/ 2 /3,             120.0,  'tight on the left';
check $x! / 4 / 2,          3.0,    'after a variable';
check (2+1)! / 3 / 2,       1.0,    'after parens';
check @a[2]! / 2 / 3,       1.0,    'after a subscript';
check 3!! / 10 / 2,         36.0,   'after stacked postfixes';
check 3² / 3 / 3,           1.0,    'a non-ASCII postfix';
check 50pct / 5 / 2,         0.05,   'a word postfix';
check EVAL('7! / 6 / 5'),   168.0,  'under EVAL';
check ('a' ~~ !/b/),        True,   'a prefix ! still takes a regex';
check (so !/a/),            True,   '…a spaced one too';
check [9! / 8 / 7 / 6 + 5**4 + 321, 1 + 2 * 3 / 4 / 5 / 6 * 7! * 8 + 9],
      [2026.0, 2026.0], 'inside an array literal';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
