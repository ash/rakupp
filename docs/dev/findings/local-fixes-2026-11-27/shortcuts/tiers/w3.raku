sub f($n) { $n ~ "x" }
sub g($n) { f($n) ~ "y" }
my $name = "f";
&::($name).wrap(-> $n { "W" });
say g(1); say f(1);
