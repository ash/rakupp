# R5: a five-way `|` searched for through 20 KB, 20 times.
my $s = ("calf " x 4_000) ~ "feed"; my $n = 0;
for ^20 { $n++ if $s ~~ / checkout | login | admin | report | feed / }
say $n;
