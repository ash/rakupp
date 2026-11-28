my $x = <007>; $x += 1; say $x; say $x.^name;
my $y = <007>; my $k = 3; $y = $k + 2; say $y; say $y.^name;
my $z = <007>; $z++; say $z; say $z.^name;
my $w = <007>; my $i = 0; while $i < 300 { $w = $w + 1; $i = $i + 1 }; say $w; say $w.^name;
my $v = <007>; for 1..300 { $v += 1 }; say $v; say $v.^name;
my $n = <1.5e0>; $i = 0; while $i < 300 { $n = $n + 1e0; $i = $i + 1 }; say $n; say $n.^name;
my $s = <42>; $i = 0; while $i < 300 { $s ~= "a"; $i = $i + 1 }; say $s.chars; say $s.^name;
