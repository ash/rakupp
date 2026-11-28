my $x = -5 but role { method abs { 42 }; method Str { "five" } };
my $t = 0; for 1..300 { $t += $x.abs }; say $t;
my $s = ""; for 1..2 { $s ~= $x }; say $s;
my $y = 5 but "five"; my $q = ""; for 1..300 { $q = "" ~ $y }; say $q;
my $z = <7>; my $w; for 1..300 { $w = $z }; say $w.^name;
