my @a = 1 .. 200_000; my @s = @a.map({ $_ ** 2 }).grep({ $_ %% 3 }); say @s.elems;
