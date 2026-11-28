class P { has $.x; method len { $!x * 2 } }
sub run($c) { my $t = 0; for 1..300 { my $p = $c.new(x => $_); $t += $p.len }; $t }
sub run2 { my $t = 0; for 1..300 { my $p = P.new(x => $_); $t += $p.len }; $t }
say run2();
{ my class P { has $.x; method len { 7 } }; say run2(); }
say run2();
