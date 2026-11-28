sub tw($n) { $n * 2 }
sub go { my $t = 0; my $i = 0; while $i < 300 { $t = tw($i); $i = $i + 1 }; $t }
say go();
my $h = &tw.wrap(-> $n { 1 }); say go();
$h.restore; say go();
