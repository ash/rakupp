# L12: the first key of a hash.
my %h = (^4_000).map: { "k$_" => 1 }; my $t = 0;
$t++ if %h.keys.head.defined for ^4_000;
say $t;
