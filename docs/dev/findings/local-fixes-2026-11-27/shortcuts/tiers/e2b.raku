sub f($n) { $n ~ "x" }
my $m = "wr" ~ "ap"; &f."$m"(-> $x { 42 });
say f(3);
