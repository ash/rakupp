my $evens   = (1 .. 200_000).grep(* %% 2).map(* + 1).sum; say $evens;
