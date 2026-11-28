class P { has $.x; method len { $!x * 2 } }
sub run { my $t = 0; for 1..300 { my $p = P.new(x => $_); $t += $p.len }; $t }
say run();
P.^add_method('new', method (*%h) { self.bless(x => 1) }); P.^compose;
say run();
