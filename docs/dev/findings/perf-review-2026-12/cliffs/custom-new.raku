# D6: a class with a positional constructor.
class B { has $.x; method new($x) { self.bless(:$x) } }
my $r; for ^300_000 { $r = B.new($_) }
say $r.x;
