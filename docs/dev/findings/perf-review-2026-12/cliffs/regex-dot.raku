# R4: `.` over 16 KB of ASCII, 100 times.
my $s = "a" x 16_000; my $n = 0;
for ^100 { $n++ if $s ~~ /^ .+ $/ }
say $n;
