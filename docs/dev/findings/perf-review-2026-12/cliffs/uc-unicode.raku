# L11: upper-casing text that has one non-ASCII letter in sixteen.
my $s = "abcdefgh ijklmé " x 20_000; my $t = 0;
$t += $s.uc.chars for ^5;
say $t;
