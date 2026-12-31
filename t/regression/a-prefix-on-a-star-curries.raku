# Regression: compiled, `@c[^(*-1)]` was empty. The `*-1` was a closure
# and `^` made a range of it as if it were a number (0), so a trie built
# from the back of a word (Anton's Trie-creation) had 37 nodes of 348,954, and
# nothing said so (src/Codegen.cpp keyExpr, 2026-12-30). `@c[^*]` was empty too,
# and `@c[+(*-1)]` and `@c[-(1-*)]` were the first element.
#
# Interpreted, the same subscript was one element under an adverb (`:v`, `:k`,
# `:exists`, `:delete`), `^(*/2)` lost its fraction, `-(* + *)` died, and
# `@d[^2] »+=» 1` stored nothing.
#
# Expectations checked against Rakudo 2026.12. The siblings are in
# t/siblings/families/a-prefix-on-a-star-curries.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub but-last(@c) { @c[^(*-1)].join }
sub the-last(@c) { @c[+(*-1)] }
sub depth(@c) { @c ?? 1 + depth(@c[^(*-1)]) !! 0 }

my @c = 1..5;
ck but-last(@c), '1234', '^(*-1) is every element but the last';
ck @c[^*].join, '12345', '^* is every element';
ck @c[^(*/2)].join, '123', '^(*/2) keeps its fraction';
ck the-last(@c), '5', '+(*-1) is the last element';
ck @c[-(1-*)], '5', '-(1-*) too';
ck @c[~(*-1)], '5', '~(*-1) too';
ck depth(@c), 5, 'a recursion over it goes all the way';

my @d = 1..5;
@d[+(*-1)] = 9;
@d[+(*-1)]++;
ck @d.join(' '), '1 2 3 4 10', 'and it is written there';

ck (1, 2, 3, 4).map(-(* + *)).join(' '), '-3 -7', 'two stars under a prefix';
my $k = * - 1;
ck (try { my $r = +$k; 'lived' }) // 'died', 'died', 'a stored WhateverCode has no number';
ck (try { my $r = ^$k; 'lived' }) // 'died', 'died', 'nor a range up to it';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
