sub run { my $t = 0; for 1..300 { $t += (-$_).abs }; $t }
say run(); Int.^find_method('abs').wrap(-> |c { 42 }); say run();
