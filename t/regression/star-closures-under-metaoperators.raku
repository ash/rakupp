# A `*` written on either side of a metaoperator makes the whole expression a
# WhateverCode, whatever the operator is. `X~~`, `Rxx` and `R,` computed with
# the star itself, so calling the result died. The left star of `* R- *` takes
# the first argument (--target=js gave it the second).
my $fails = 0;
sub ck($got, $want, $what) {
    return if $got eqv $want;
    $fails++;
    say "FAIL $what: got {$got.raku}, wanted {$want.raku}";
}
ck (* R- *)(1, 2), 1, 'R-';
ck (* R- * R- *)(1, 2, 3), 0, 'a chain of R-';
ck (* R~ 'a')('b'), 'ab', 'R~';
ck (* R&& 5)(3), 3, 'R&&';
ck (* X+ 1)((1, 2)).List, (2, 3), 'X+';
ck ((1, 2) X+ *)(3).List, (4, 5), 'X+ with the star on the right';
ck ((1, 5) X~~ (* > 1))(2).List, (True, True), 'X~~';
ck ((1, 2) Z* *)((3, 4)).List, (3, 8), 'Z*';
ck ((1, 2) »+» *)((3, 4)).List, (4, 6), '»+»';
sub f($x) { $x eq 'b' }
ck <a b>.grep(* ~~ &f).List, ('b',), 'a bare ~~ with a sub on the right';
my %h = %(a => * + 1);
ck %h<a>(2), 3, 'a pair holds the closure';
say $fails ?? "$fails failed" !! 'PASS';
exit $fails ?? 1 !! 0;
