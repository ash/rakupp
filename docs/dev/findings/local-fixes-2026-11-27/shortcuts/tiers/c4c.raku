my $x = -3; my $t = 0; my $i = 0;
sub go { $i = 0; while $i < 300 { $t = abs($x); $i = $i + 1 }; $t }
say go();
my $h = &abs.wrap(-> $x { 42 });
say go();
$h.restore; say go();
