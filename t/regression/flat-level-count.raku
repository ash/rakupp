# `.flat`'s level count says how deep it opens: `.flat(1)` opens the
# elements and nothing inside them. The count was read only beside
# `:hammer`, so `.map({ … .map({ %(…) }) }).flat(1)` gave each Hash back as
# its pairs (ML::SparseMatrixRecommender builds its long-form rows that way).
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

my $l = ((1, (2, (3, (4,)))), (5, (6,)));
ck $l.flat(0).raku, '((1, (2, (3, (4,)))), (5, (6,))).Seq', 'no level opens nothing';
ck $l.flat(1).raku, '(1, (2, (3, (4,))), 5, (6,)).Seq', 'one level';
ck $l.flat(2).raku, '(1, 2, (3, (4,)), 5, 6).Seq', 'two levels';
ck $l.flat(9).raku, '(1, 2, 3, 4, 5, 6).Seq', 'more levels than there are';
ck $l.flat(*).raku, '(1, 2, 3, 4, 5, 6).Seq', '* is every level';
ck $l.flat(Inf).raku, '(1, 2, 3, 4, 5, 6).Seq', '…and so is Inf';
ck $l.flat("2").raku, '(1, 2, (3, (4,)), 5, 6).Seq', 'the count is its .Int';

# the report: rows of Hashes, one list of them per tag
my @long = <x y>.map(-> $t { (1, 2).map({ %( id => $_, v => $t ) }) }).flat(1);
ck @long.elems, 4, 'a Seq of Seqs of Hashes opens to the Hashes';
ck @long.map(*.^name).unique.List, ('Hash',), '…which stay Hashes';
ck (({a => 1},), ({b => 2},)).flat(2).raku, '(:a(1), :b(2)).Seq', 'a second level opens them';

ck ((1..2, (3..4,)), 5..6).flat(1).raku, '(1..2, (3..4,), 5, 6).Seq', 'a Range is a level too';
ck ($(1, (2,)), (3, (4,))).flat(1).raku, '($(1, (2,)), 3, (4,)).Seq', 'an item stays whole at any count';

# an Array's elements are containers: only :hammer opens them, a count deep
my @a = [1, [2, [3]]], [4, [5]];
ck @a.flat(1).raku, '($[1, [2, [3]]], $[4, [5]]).Seq', 'an Array without :hammer';
ck @a.flat(1, :hammer).raku, '(1, $[2, [3]], 4, $[5]).Seq', ':hammer, one level';
ck @a.flat(2, :hammer).raku, '(1, 2, $[3], 4, 5).Seq', ':hammer, two levels';
ck ([1, {a => 1}],).flat(2, :hammer).raku, '(1, :a(1)).Seq', ':hammer counts a Hash as a level';

# what the count leaves whole is not read
my $ran = 0;
my $s = (1, 2).map({ (gather { $ran++; take 1 }, 3) }).flat(1);
ck $s.elems, 4, 'a gather below the count is one element';
ck $ran, 0, '…and is not run';

say "PASS";
