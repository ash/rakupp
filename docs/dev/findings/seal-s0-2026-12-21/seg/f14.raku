my $evens = 0; for 1 .. 200_000 -> $x { $evens += $x + 1 if $x %% 2 }; say $evens;
