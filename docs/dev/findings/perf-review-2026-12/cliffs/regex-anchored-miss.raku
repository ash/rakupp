# R7: an anchored pattern that fails on 16 KB, 100 times.
my $s = "a" x 16_000; my $n = 0;
for ^100 { $n++ if $s ~~ /^ a \d/ }
say $n;
