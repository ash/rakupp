# An exception crossing 1,000 routine frames, 20 times.
sub r($n) { $n == 0 ?? die("x") !! r($n - 1) + 1 }
my $c = 0; for ^20 { try { r(1000) }; $c++ }
say $c;
