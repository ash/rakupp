# Regression: dividing big Ints and writing them in a base that is not ten were
# quadratic, and slow by a large factor besides: 40,000 digits `div` 20,000 took
# 54 ms (Rakudo: 5.9) and `(7**40_000).base(7)`-sized work seconds. Both go by
# halves on the fast multiply now (src/BigInt.cpp, src/NumTheory.cpp).
#
# Wrong answers that went with them:
#   - `(2**200).polymod(2**64 xx *)`: a divisor past int64 in an endless list
#     was cut to int64, so every remainder was wrong. `(2**63 - 1).polymod(2**63)`
#     answered (0, 1).
#   - `:2<111…1.1>` with 70 digits was -0.5: the literal ran in a long long.
#   - `.base` without a digit count gave one digit too few for a denominator past
#     base**6 (`(1/3**39).base(10)`), and kept a zero at the end.
#   - `:10(":40<11>")` read base 40 inside the string; there is no such base.
#
# Contract: exit 0 + last line PASS. Passes under both engines (Rakudo 2026.12).

my $fails = 0;
sub check(Str $desc, $got, $want) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "not ok - $desc: got {$got.raku.substr(0, 90)}, want {$want.raku.substr(0, 90)}" }
}

# --- division ----------------------------------------------------------------

# a = q·b + r, over the sizes where the method changes (limbs of nine digits)
my @bad;
for 1, 2, 5, 11, 12, 13, 24, 25, 48, 49, 97, 200, 1000 -> $n {
    for 0, 1, 2, 3, 12, 13, 60, $n -> $more {
        my $b = 7 ** ($n * 32 div 3) + 1;
        my $q = 10 ** (9 * $more) - 1;          # all nines: the estimate's worst case
        for 0, 1, $b - 1 -> $r {
            my $a = $q * $b + $r;
            @bad.push("$n/$more") unless $a div $b == $q && $a % $b == $r && $a mod $b == $r
                                      && (-$a) div $b == ($r ?? -$q - 1 !! -$q);
        }
    }
}
check 'q·b + r divides back', @bad.elems, 0;
check 'carries run to the end', (10**5000 - 1 + 1 == 10**5000, 10**5000 - 1 - (10**5000 - 2), (10**5000 - 1).chars),
      (True, 1, 5000);

{
    my $x = 2**70; my $y = $x; $x = $x + 1; $y = $y * 2;
    my $z = $x - $x; $x = $x - 2**70;
    check 'assigning a big Int keeps the other name', ($x, $y, $z), (1, 2**71, 0);
}
check 'a right shift is a floor division', (100, 700, 3000, 9000).grep({ (-(3**6000)) +> $_ != (-(3**6000)) div 2**$_ }).elems, 0;

# --- digits ------------------------------------------------------------------

my $n = 3**4000 + 12345;
check 'every base there and back', (2..36).grep({ $n.base($_).parse-base($_) != $n }).elems, 0;
check 'a power in its own base', (2..36).grep({ ($_ ** 700).base($_) ne '1' ~ '0' x 700 }).elems, 0;

check 'the default count of digits',
      ((1/3**39).base(10), (1/100001).base(2), (1/127).base(2), (355/2**40).base(7), (999999999/1000000000).base(10)),
      ('0.00000000000000000025', '0.000000000000000011', '0.0000001', '0.0000000000043166', '0.999999999');
check 'a Num ends when nothing is left of it', (0.1e0.base(10), 1e-5.base(10), 1.1e0.base(10), 1e-10.base(10)),
      ('0.1', '0.00001', '1.10000000', '0.00000000');
check 'a small negative keeps its sign', ((-1e-10).base(10), (-1/1000).base(10, 2)), ('-0.00000000', '-0.00');
check 'a count asked for keeps them', ((1/8).base(10, 7), FatRat.new(1, 3**60).base(3, 62)),
      ('0.1250000', '0.' ~ '0' x 59 ~ '100');

# --- polymod past a machine word ---------------------------------------------

check 'an endless list of big divisors', (2**200).polymod(2**64 xx *).List, (0, 0, 0, 256);
check 'a small number under a big divisor', (5.polymod(2**64 xx *).List, (2**63 - 1).polymod(2**63).List), ((5,), (2**63 - 1, 0));

# --- radix literals and strings ----------------------------------------------

check 'a long literal with a point', :2<1111111111111111111111111111111111111111111111111111111111111111111111.1>, (2**71 - 1) / 2;
check 'a word and a half', :16<ffffffffffffffff.8>, 18446744073709551615.5;
check 'no base over 36 in a string', (try { :10(":40<11>").Int }) // 'none', 'none';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
