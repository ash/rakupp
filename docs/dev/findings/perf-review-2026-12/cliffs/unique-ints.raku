# L6: the distinct values of 300,000 Ints.
my @a = (^300_000).map: { ($_ * 7919) % 100_003 };
say @a.unique.elems;
