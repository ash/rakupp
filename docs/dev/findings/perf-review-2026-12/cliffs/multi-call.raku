# D3: a multi sub called with an Int.
multi f(Int $a) { 1 }; multi f(Str $a) { 2 }
my $s = 0; for ^1_000_000 -> $i { $s += f($i) }
say $s;
