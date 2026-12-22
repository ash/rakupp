# A variable passed as an argument is its container, read once the arguments
# after it have run: `f($x, bump($x))` shows f what bump left in $x. The value
# was taken as the argument was reached, and an `is rw` parameter then wrote it
# back over the change. Siblings: t/siblings/families/arguments-pass-containers.txt
use Test;

sub bump($p is rw, $r = 7) { $p += 2; $r }
sub ro($p, $n) { $p }
sub rw($p is rw, $n) { my $s = $p; $p++; $s }

my $x = 1;
is ro($x, bump($x)), 3, 'a read-only parameter sees what a later argument did';
is rw($x, bump($x)), 5, 'and so does an `is rw` one';
is $x, 6, '…which does not write the old value back';
is ro($x, $x++), 7, 'f($x, $x++)';
is ro($x, ($x = 1)), 1, 'f($x, ($x = 1))';
is ($x, bump($x)).join(','), '3,7', 'a list';
is [$x, bump($x)].join(','), '5,7', 'an array composer';
is $x + bump($x), 14, 'an operand';
is ro($x + 0, bump($x)), 7, 'an expression has its value already';

my @a = 1, 2, 3;
is ro(@a[0], @a.shift), 1, 'an element shifted off is still the one that was there';
my $i = 0;
is ro(@a[$i], $i++), 2, 'and a subscript is not read again';

sub two($a, $b) { $a * 10 + $b }
my ($t, $u, $n) = 0, 0, 0;
while $n < 3000 { $t += two($n, $n++) }
is $t, 49513500, 'a loop hot enough for a kernel';
$n = 0;
while $n < 3000 { $u += $n * $n++ }
is $u, 8999999000, 'and its operators';

# Data::MessagePack: a length read by one argument moves the position another passes
sub be-int($b, $pos is rw, $bytes) { my $r = 0; for ^$bytes { $r = $r * 256 + $b[$pos++] }; $r }
sub items($b, $pos is rw, $count) { my @r; for ^$count { @r.push($b[$pos++]) }; @r }
my $at = 0;
is items([0, 3, 7, 8, 9], $at, be-int([0, 3], $at, 2)).join(','), '7,8,9', 'a decoder that passes its position along';
is $at, 5, '…which ends past what it read';

done-testing;
