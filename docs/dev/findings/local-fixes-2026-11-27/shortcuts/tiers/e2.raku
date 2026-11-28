sub f($n) { $n * 2 }
my $m = "wr" ~ "ap"; &f."$m"(-> $x { 42 });
say f(3);
