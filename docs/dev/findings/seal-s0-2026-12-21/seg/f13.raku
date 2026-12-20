my @squares; for 1 .. 200_000 -> $x { my $y = $x ** 2; @squares.push($y) if $y %% 3 }; say @squares.elems;
