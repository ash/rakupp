my $h = &abs.wrap(-> $x { 42 });
my $x = -3; my $t = 0; my $i = 0;
while $i < 300 { $t = abs($x); $i = $i + 1 }
say $t; say abs($x);
