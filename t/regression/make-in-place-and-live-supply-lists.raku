# Regression: what a rule `make`s is there while the match goes on, and the list
# of a live supply waits for its values. The siblings are in t/siblings/families
# (a-make-in-a-rule-runs-where-it-stands, a-live-supply-s-list-waits-for-its-values,
# awaiting-a-supply-that-quits-says-so).

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

my $seen;
grammar G {
    token TOP { <n> {} <p($<n>.made)> }
    token n { \d { make +$/ } }
    token p($x) { { $seen = $x } . ** {$x} }
}
ck so(G.parse: '3abc'), True, 'a made value as an argument';
ck $seen, 3, 'and it is the value';
grammar H { token TOP { <n> <?{ $<n>.made == 3 }> . }; token n { \d { make +$/ } } }
ck (so(H.parse: '3a'), so(H.parse: '4a')), (True, False), 'in an assertion';
grammar D { token TOP { \d { die 'boo'; make 1 } } }
try D.parse: '3';
ck $!.?message, 'boo', 'a block that dies leaves the parse';

sub late(*@v) { my $s = Supplier.new; start { sleep .1; $s.emit($_) for @v }; $s.Supply }
ck late(1, 2, 3).head(2).list.List, (1, 2), 'the list of a live supply';
ck late(1, 2, 3).head(2).map(* * 10).list.List, (10, 20), 'a step after .head sees its last value';
try await late(1).map({ die 'md' });
ck ($! ~~ X::Await::Died, $!.message), (True, 'md'), 'await says that it was awaited';

say $fails ?? "FAIL ($fails)" !! "PASS";
exit $fails ?? 1 !! 0;
