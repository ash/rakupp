# L7/R3: a literal replaced everywhere in 200 KB.
my $s = "abcdefghi," x 20_000; my $t = 0;
$t += $s.subst("a", "b", :g).chars for ^5;
say $t;
