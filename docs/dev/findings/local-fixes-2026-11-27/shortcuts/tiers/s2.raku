sub neg($n) { -$n }
sub tw($n) { $n * 2 }
say neg(5); say tw(5);
{ my sub prefix:<->($x) { 99 }; say neg(5); say -5 }
{ sub infix:<*>($a, $b) { 77 }; say tw(5); say 2 * 2 }
say neg(5); say tw(5);
my $t = 0; for 1..300 { $t = $t + tw($_) }; say $t;
