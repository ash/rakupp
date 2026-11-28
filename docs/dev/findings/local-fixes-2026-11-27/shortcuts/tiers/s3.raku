sub tw($n) { $n * 2 }
sub run { my $t = 0; for 1..300 { $t = $t + tw($_) }; $t }
say run();
my $w = "wr" ~ "ap"; my $h = &tw."$w"(-> $n { 1 }); say run();
$h.restore; say run();
&tw = sub ($n) { 3 }; say run();
