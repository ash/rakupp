# `[*]` over a plain Int Range — a factorial, `[*] 1..$n` — is answered from
# the endpoints by a balanced product tree (BigInt::rangeProduct), as `[+]`,
# `[min]` and `[max]` already were. Folding the range left to right is a
# running product whose cost is the square of the answer's length: 100000!
# took 1.4 s, and the tree takes a tenth of a second.
#
# The answer must be the fold's, exactly: the same Int, the same sign, 1 for an
# empty range, 0 for one that holds 0. The method and sub forms of reduce take
# the same road, and a user's `infix:<*>` is still the one called.
# Contract: exit 0 + last line PASS.
my @fail;
sub is-it($got, $want, $what) { @fail.push("$what: got {$got.raku}, want {$want.raku}") unless $got eqv $want }

# the fold done by hand, which the tree must agree with
sub walk(Int $lo, Int $hi) { my $p = 1; $p = $p * $_ for $lo .. $hi; $p }

is-it([*](1..20), 2432902008176640000, '20!');
is-it([*](1..21), 51090942171709440000, '21!, past int64');
is-it(([*] 1..25).WHAT, Int, 'an Int, not a Num');
for 1, 23, 24, 25, 47, 48, 49, 100, 1000, 5678 -> $n {
    is-it(([*] 1..$n), walk(1, $n), "1..$n");
}
is-it(([*] 17..4000), walk(17, 4000), '17..4000, not from 1');
is-it(([*] 1..^30), walk(1, 29), 'excluded end');
is-it(([*] 1^..30), walk(2, 30), 'excluded start');
is-it(([*] ^10), 0, '^10 holds 0');
is-it(([*] -3..3), 0, 'a range across 0');
is-it(([*] 5..1), 1, 'empty: the identity');
is-it(([*] 1..^1), 1, 'empty by exclusion');
is-it(([*] 7..7), 7, 'one element');
is-it(([*] -5..-1), -120, 'five negatives: negative');
is-it(([*] -4..-1), 24, 'four negatives: positive');
is-it(([*] -60..-30), walk(-60, -30), 'negatives past int64');
is-it(([×] 1..30), walk(1, 30), 'the × spelling');
is-it(([*] 1000..1000 + 25), walk(1000, 1025), 'a leaf of exactly 26 numbers');

# the other spellings of the same question
is-it((1..30).reduce(&[*]), walk(1, 30), '.reduce(&[*])');
is-it((1..30).reduce(&infix:<*>), walk(1, 30), '.reduce(&infix:<*>)');
is-it((reduce &[*], 1..30), walk(1, 30), 'reduce &[*], RANGE');
is-it((1..10**12).reduce(&[+]), 500000000000500000000000, '.reduce(&[+]) by Gauss');
is-it((reduce &[+], 1..10**12), 500000000000500000000000, 'reduce &[+], RANGE by Gauss');
is-it((1..10).reduce(&[min]), 1, '.reduce(&[min])');
is-it((5..1).reduce(&[*]), 1, '.reduce over an empty range');

# what is not this question stays the fold
is-it(([\*] 1..5).List, (1, 2, 6, 24, 120), 'the scan');
is-it((produce &[*], 1..5).List, (1, 2, 6, 24, 120), 'produce');
is-it(([*] 1.5..4), 13.125, 'a Rat range');
is-it((reduce { $^a * $^b }, 1..6), 720, 'a block');
{
    sub infix:<*>($, $) { 'mine' }
    is-it(([*] 1..4), 'mine', "a user's infix:<*> in scope");
}
my &other = do { sub infix:<*>($, $) { 7 }; &infix:<*> };
is-it((1..4).reduce(&other), 7, "a user's infix:<*> passed by name");

# the point of it: a big factorial, which a walk would take seconds over
my $t = now;
my $big = [*] 1..100000;
is-it($big.chars, 456574, '100000! has 456574 digits');
@fail.push("100000! took {now - $t} s") if now - $t > 1.5;

# Ranges this long run their top halves on several threads. A walk would take
# seconds here, so the answers are checked by theorems instead. Wilson: for a
# prime p, (p-1)! leaves p-1 modulo p.
is-it(([*] 1..100002) % 100003, 100002, "Wilson's theorem at 100003");
is-it(([*] 1..200002) % 200003, 200002, "Wilson's theorem at 200003");
# a slice of the factorial, split at different points than the whole
is-it(([*] 1..60000) * [*](60001..150000), [*](1..150000), '60000! times 60001..150000 is 150000!');
is-it(([*] -100002..-1), $big * [*](100001..100002), 'an even count of negatives');
is-it(([*] -100001..-1), -($big * 100001), 'an odd count of negatives');

# From 2000 on, 1..n is a factorial and goes by prime swing; 2..n is the same
# product by the range tree, so the two check each other across the boundary
# and at powers of two, where the swing's halving lands exactly
for 1999, 2000, 2001, 4095, 4096, 4097, 65537 -> $n {
    is-it(([*] 1..$n), [*](2..$n), "$n! by prime swing matches the tree");
}
is-it(([*] 1..1000002) % 1000003, 1000002, "Wilson's theorem at 1000003");
# A square is one transform where a product of two numbers is two
my $sq = [*] 1..300000;
is-it($sq * $sq, ($sq + 1) * ($sq - 1) + 1, 'a large square, by the difference of squares');
is-it((3 ** 2_000_000) % 1000000007, expmod(3, 2_000_000, 1000000007), '3 ** 2000000 by repeated squaring');

if @fail { .say for @fail; say 'FAIL' } else { say 'PASS' }
