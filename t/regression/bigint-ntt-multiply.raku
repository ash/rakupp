# Multiplying two Ints of more than 1,500 limbs (13,500 digits) goes through a
# number-theoretic transform: three primes, a pointwise product, and the
# Chinese remainder theorem back to base-1e9 limbs (nttMulMag in BigInt.cpp).
# Karatsuba below that. The transform's answer must be the exact product, at
# every size across the switch and at the extremes of a limb.
#
# Checked against what does not use it: the residue modulo small primes
# (division by one limb), division back by a factor, and the same product built
# from pieces short enough for Karatsuba.
# Contract: exit 0 + last line PASS.
my @fail;
sub check(Int $a, Int $b, Str $what) {
    my $p = $a * $b;
    for 1_000_000_007, 998_244_353, 999_999_937, 4_294_967_291 -> $m {
        @fail.push("$what: mod $m") unless $p % $m == ($a % $m) * ($b % $m) % $m;
    }
    @fail.push("$what: div") unless $p div $b == $a && $p % $b == 0;
    # $b in pieces of 1,000 digits: each partial product is under the switch
    my $s = $b.abs.Str; my $sum = 0; my $shift = 0;
    for $s.flip.comb(1000) -> $chunk {
        $sum += $a * $chunk.flip.Int * 10 ** $shift;
        $shift += 1000;
    }
    @fail.push("$what: pieces") unless $sum * $b.sign == $p;
}
my $seed = 12345;
sub digits(Int $n) {   # a deterministic pseudo-random number of $n digits
    my @d = (1..9).pick;
    for 2..$n { $seed = ($seed * 1103515245 + 12345) % 2147483648; @d.push($seed % 10) }
    @d.join.Int
}
for 13_400, 13_510, 18_000, 60_000 -> $n {
    check(digits($n), digits($n), "$n x $n digits");
}
check(digits(100_000), digits(14_000), 'unbalanced');
check(digits(14_000), -digits(30_000), 'a negative factor');
check(10 ** 100_000 - 1, 10 ** 100_000 - 1, 'every limb 999999999');
check(10 ** 50_000 + 1, 10 ** 60_000 - 1, 'sparse times full');
@fail.push('squares') unless (10 ** 40_000 - 1) ** 2 == 10 ** 80_000 - 2 * 10 ** 40_000 + 1;
@fail.push('100000!') unless ([*] 1..100_000).chars == 456574;
@fail.push('2**1000000') unless (2 ** 1_000_000).Str.substr(0, 10) eq '9900656229';

if @fail { .say for @fail; say 'FAIL' } else { say 'PASS' }
