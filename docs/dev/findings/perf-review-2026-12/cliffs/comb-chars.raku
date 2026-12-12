# L8: a string taken apart into characters.
my $s = "abcdefgh ijklmn " x 60_000;
say $s.comb.elems;
