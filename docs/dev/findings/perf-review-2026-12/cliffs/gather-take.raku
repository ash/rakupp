# F8: 200,000 values through gather/take.
my $s = 0; for gather { take $_ for ^200_000 } { $s += $_ }
say $s;
