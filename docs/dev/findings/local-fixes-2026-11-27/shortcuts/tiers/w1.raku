sub a($x) { abs($x) }
sub s($x) { sign($x) + 0 }
sub el(@a) { elems(@a) }
my $h = &abs.wrap(-> $x { 42 });
my $h2 = &sign.wrap(-> $x { 43 });
my $h3 = &elems.wrap(-> $x { 44 });
say a(-3); say s(-3); say el([1,2]);
