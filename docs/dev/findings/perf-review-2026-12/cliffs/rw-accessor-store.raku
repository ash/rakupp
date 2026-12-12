# D7: a store through an rw accessor.
class A { has $.x is rw }; my $d = A.new(x => 1);
for ^1_000_000 { $d.x = $_ }
say $d.x;
