my $z = <007>; my $w = 0; my $i = 0;
while $i < 300 { $w = $z; $w = $w + 1; $i = $i + 1 }
say $w; say $w.^name;
my $n = <1.5e0>; my $m = 0e0; $i = 0;
while $i < 300 { $m = $n; $m = $m * 2e0; $i = $i + 1 }
say $m; say $m.^name;
