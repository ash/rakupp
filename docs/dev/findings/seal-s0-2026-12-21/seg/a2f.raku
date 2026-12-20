my @a = 1 .. 200_000; my @s; for @a -> $x { my $y = $x ** 2; @s.push($y) if $y %% 3 }; say @s.elems;
