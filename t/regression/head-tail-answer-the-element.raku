# `.head` and `.tail` with no count answer one element, as it is: a List
# element came back a Seq, `(1, (5,)).tail` was `(5,).Seq`. The mark that
# makes `.head(2)`, `.sort` or `.keys` a Seq went by the method's name alone,
# so it also fell on what a user's method of such a name returns.
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

ck (1, (5,)).tail.raku, '(5,)', 'tail of a List whose last element is a List';
ck ((5,), 1).head.raku, '(5,)', 'head, the same';
ck (1, (5, 6)).tail.^name, 'List', 'the element is a List';
my @a = (5,), (6,);
ck @a.tail.^name, 'List', 'an Array element';
ck (1, 2).map({ ($_, $_) }).tail.raku, '(2, 2)', 'the end of a map';
ck (1, (5,)).reverse.head.raku, '(5,)', 'the head of a reverse';
ck ((1, (2, (3,))),).tail.tail.raku, '(2, (3,))', 'twice';
ck (1, (5,).Seq).tail.raku, '(5,).Seq', 'an element that is a Seq stays one';

# with a count the answer is a Seq of elements
ck (1, (5,)).tail(1).raku, '((5,),).Seq', 'tail(1)';
ck ((5,), 1).head(1).raku, '((5,),).Seq', 'head(1)';
ck (1, 2, 3).head(2).^name, 'Seq', 'head(2)';

# what a user's method returns is the user's
class C {
    method head { (1, 2) }
    method keys { (3, 4) }
    method sort { (5, 6) }
    method values { (7, 8).Seq }
}
ck C.new.head.raku, '(1, 2)', 'a user method named head';
ck C.new.keys.raku, '(3, 4)', '…named keys';
ck C.new.sort.raku, '(5, 6)', '…named sort';
ck C.sort.raku, '(5, 6)', '…called on the type object';
ck C.new.values.raku, '(7, 8).Seq', 'a Seq it returns stays a Seq';

# the built-in families are still Seqs
ck (3, 1, 2).sort.^name, 'Seq', 'sort';
ck (1, 2).keys.^name, 'Seq', 'keys';
ck (1, 2, 3).skip.^name, 'Seq', 'skip';

say "PASS";
