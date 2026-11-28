my $w = "wr" ~ "ap"; my $h = &abs."$w"(-> $x { 42 });
say abs(-3); my $x = -3; say abs($x); say sign($x);
my $t = 0; my $i = 0; while $i < 300 { $t = abs($x); $i = $i + 1 }; say $t;
