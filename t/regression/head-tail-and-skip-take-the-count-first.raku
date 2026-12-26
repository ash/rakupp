# `head(2)` is the head of no values, an empty Seq; it answered 2. `skip` as a
# list routine was undeclared unless the program used Test.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
check 'head', head(2).raku, '().Seq';
check 'tail', tail(2).raku, '().Seq';
check 'skip', skip(2).raku, '().Seq';
check 'values', (head(2, 5, 6, 7).List, tail(1, 5, 6).List, skip(1, 5, 6).List), ((5, 6), (6,), (6,));
check 'a list', (head(2, 1..5).List, skip(3, 1..5).List), ((1, 2), (4, 5));

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
