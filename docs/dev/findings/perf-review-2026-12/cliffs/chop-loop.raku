# L8: dropping the last character, until none is left.
my $s = "abcdef" x 2_000; my $t = 0;
while $s.chars { $t++; $s .= chop }
say $t;
