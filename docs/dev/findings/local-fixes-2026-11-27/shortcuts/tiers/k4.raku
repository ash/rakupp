sub run { my $t = 0; for 1..300 { $t += (-$_).abs }; $t }
say run(); Int.^add_method('abs', my method abs { 42 }); say run();
