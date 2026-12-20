my @s; for 1 .. 200_000 -> $x { @s.push($x ** 2) }; say @s.elems;
