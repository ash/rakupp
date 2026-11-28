sub postfix:<++>($x is rw) { $x = $x + 10; $x }
my $n = 0; for 1..5 { $n++ }; say $n;
my $m = 0; my $i = 0; while $i < 300 { $m++; $i = $i + 1 }; say $m;
