sub f($x is copy) { $x += 1; $x }
sub g($x is copy) { my $i = 0; while $i < 3 { $x = $x + 1; $i = $i + 1 }; $x }
my $m = 5 but role { method foo { "mixed" } };
my $r = f($m); say $r; say $r.^name;
my $q = g($m); say $q; say $q.^name;
my $b = f(0 but True); say $b; say ?$b; say $b.^name;
