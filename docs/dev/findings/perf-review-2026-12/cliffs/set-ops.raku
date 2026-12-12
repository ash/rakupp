# L4: the union and intersection of two 50,000-element sets.
my $a = (^50_000).Set; my $b = (25_000 ..^ 75_000).Set;
say ($a (|) $b).elems, " ", ($a (&) $b).elems;
