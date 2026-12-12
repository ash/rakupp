# L5: two arrays of 50,000 Nums compared with eqv, 20 times.
my @a = (^50_000).map: * + 0.5e0; my @b = (^50_000).map: * + 0.5e0; my $t = 0;
$t++ if @a eqv @b for ^20;
say $t;
