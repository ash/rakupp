class P { has $.x; method len { $!x * 2 } }
sub run { my $t = 0; for 1..300 { my $p = P.new(x => $_); $t += $p.len }; $t }
say run();
EVAL 'use MONKEY-TYPING; augment class P { method len { 1 } }';
say run();
