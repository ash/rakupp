# C2/D2: a sub called with a named argument.
sub f(:$a, :$b = 2) { $a + $b }
my $s = 0; for ^1_000_000 -> $i { $s += f(a => $i) }
say $s;
