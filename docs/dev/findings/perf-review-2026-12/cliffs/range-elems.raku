# L3: asking a Range kept in a variable how long it is.
my $r = 1 .. 16_000; my $t = 0;
$t += $r.elems for ^16_000;
say $t;
