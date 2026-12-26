# `$junction.map: { … }` ran the block for each part and answered a Junction; it is
# a Seq of one, and the block gets the junction whole. `$junction[0]` read the list
# the junction keeps its parts in, where it is a junction of each part's element.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
my @a = 1, 2; my @b = 1, 2; my @c = 1, 3;
my $calls = 0;
my $s = (1, 2, 3).all.map({ $calls++; $_ });
check 'a Seq', $s.^name, 'Seq';
check 'not run yet', $calls, 0;
check 'of one', $s.elems, 1;
check 'one call', $calls, 1;
check 'pairs', so((@a Z @b).all.map({ .[0] == .[1] })), True;
check 'other pairs', (@a Z @c).any.map({ .[0] == .[1] }).raku, '(any(any(Bool::True, Bool::False), any(Bool::False, Bool::False)),).Seq';
my $j = ([1, 2], [3, 4]).any;
check 'a position', $j[0].raku, 'any(1, 3)';
check 'the last', $j[*-1].raku, 'any(2, 4)';
check 'a slice', $j[0, 1].raku, '(any(1, 3), any(2, 4))';
my $h = ({ a => 1, b => 2 }, { a => 3, b => 4 }).all;
check 'keys', $h<a b>.raku, 'all((1, 2), (3, 4))';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
