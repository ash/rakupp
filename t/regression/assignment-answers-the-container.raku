# An assignment answers the CONTAINER it assigned to: `$n = …`, `$n op= …`
# and `$n .= m` give back `$n`, and whatever holds that operand reads it when
# it uses it — after the operands to its right have run. From `my $n = 1`,
# `($n += 2) * ($n += 2)` is 5 * 5 = 25, as in Rakudo; the interpreter read
# the value at the assignment and said 3 * 5 = 15.
#
# The same holds in a list, an array composer, a reduce, a pair, a range and
# an argument list, for a variable, an element and an attribute. A native
# (`my int $n`) has no container and keeps the value it was given. A target
# whose reading would run code (a call in the subscript) is not read twice.
# Contract: exit 0 + last line PASS.
my @fail;
sub is-it($got, $want, $what) { @fail.push("$what: got {$got.raku}, want {$want.raku}") unless $got eqv $want }

my $n;
$n = 1; is-it(($n += 2) * ($n += 2), 25, 'op= in an infix');
$n = 1; is-it(($n += 2) * ($n += 2) * ($n += 2), 175, 'a chain: the inner infix applies first');
is-it(($n = 2) * ($n = 3), 9, 'plain =');
is-it((my $d = 2) * ($d = 3), 9, 'a declaring assignment');
my $s = 'a'; is-it(($s ~= 'b') ~ ($s ~= 'c'), 'abcabc', '~=');
$s = 'a'; is-it(($s .= uc) ~ ($s .= lc), 'aa', '.=');
$n = 1; is-it(($n max= 5) + ($n max= 7), 14, 'a metaop assignment');
$n = 1; is-it(($n += 1) == ($n += 1), True, 'a comparison');
$n = 1; is-it(($n += 1) + $n++, 5, 'a later postfix is seen');

$n = 1; is-it((($n += 1), ($n += 1)), (3, 3), 'a list');
$n = 1; is-it([($n += 1), ($n += 1)], [3, 3], 'an array composer');
$n = 1; is-it(([*] ($n += 1), ($n += 1)), 9, 'a reduce');
$n = 1; is-it((($n += 1) => ($n += 1)), (3 => 3), 'a pair');
$n = 1; is-it((($n += 1) .. ($n += 1)), 3..3, 'a range');
sub f($a, $b) { "$a $b" }
$n = 1; is-it(f($n += 1, $n += 1), '3 3', 'sub arguments');
class K { has $.x = 1; method m($a, $b) { "$a $b" }; method twice { ($!x += 1) * ($!x += 1) } }
$n = 1; is-it(K.m($n += 1, $n += 1), '3 3', 'method arguments');
is-it(K.new.twice, 9, 'an attribute');
my @a = 1; is-it((@a[0] += 1) * (@a[0] += 1), 9, 'an element');
my %h = a => 1; is-it((%h<a> += 1) * (%h<a> += 1), 9, 'a hash element');

# what keeps the value, as Rakudo does
$n = 1; my $r = ($n += 1); $n = 100; is-it($r, 2, 'stored elsewhere: a copy');
$n = 1; is-it("{$n += 1} {$n += 1}", '2 3', 'interpolated: read at once');
my int $i = 1; is-it(($i += 2) * ($i += 2), 15, 'a native int has no container');
my str $t = 'a'; is-it(($t ~= 'b') ~ ($t ~= 'c'), 'ababc', 'a native str neither');
my $calls = 0; sub idx { $calls++; 0 }
my @b = 1; is-it((@b[idx()] += 1) * 10, 20, 'a subscript that calls');
is-it($calls, 1, '... is called once');

if @fail { .say for @fail; say 'FAIL' } else { say 'PASS' }
