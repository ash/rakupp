# C3: a store to a Str-typed variable.
my Str $s = "a"; my $n = 0;
for ^1_000_000 { $s = "b"; $n++ }
say $n, $s;
