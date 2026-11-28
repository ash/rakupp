class P { has $.x; method len { $!x * 2 } }
my $p = P.new(x => 3);
sub run { my $t = 0; for 1..300 { $t += $p.len }; $t }
say run();
$p does role { method len { 1 } };
say run();
