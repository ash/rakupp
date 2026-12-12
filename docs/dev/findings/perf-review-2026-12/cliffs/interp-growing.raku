# A string grown by interpolating itself.
my $s = ""; $s = "$s,$_" for ^16_000;
say $s.chars;
