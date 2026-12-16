# The product of two big Ints of unequal length. Below the transform the longer
# one is cut into slices as long as the shorter (mulMag in BigInt.cpp), and the
# slice left over is multiplied at its own length. Padded with zeros to a whole
# slice it cost a whole one: 1,001 limbs of 9 digits by 1,000 took twice as long
# as 1,000 by 1,000.
#
# The products are checked against residues modulo small primes, against the
# operands after division, and against the same product put together from pieces
# too short for any slicing.
# Contract: exit 0 + last line PASS.
my @fail;
my $seed = 2026;
sub number(Int $limbs, Str $kind) {   # $limbs limbs of 9 digits, the top one not zero
    return 10 ** (9 * $limbs) - 1 if $kind eq 'nines';
    my $s = '';
    for ^$limbs {
        $seed = ($seed * 1103515245 + 12345) % 2147483648;
        my $zero = $kind eq 'sparse' && $seed % 4 && $_;
        $s ~= $zero ?? '000000000' !! (100_000_000 + $seed % 900_000_000).Str;
    }
    $s.Int
}
sub check(Int $a, Int $b, Str $what) {
    my $p = $a * $b;
    @fail.push("$what: not the same both ways round") unless $b * $a == $p;
    for 1_000_000_007, 998_244_353, 4_294_967_291 -> $m {
        @fail.push("$what: mod $m") unless $p % $m == ($a % $m) * ($b % $m) % $m;
    }
    @fail.push("$what: div") unless $p div $b == $a && $p % $b == 0;
    my ($sum, $shift) = 0, 0;
    for $b.abs.Str.flip.comb(450) -> $piece {   # 50 limbs at a time
        $sum += $a * $piece.flip.Int * 10 ** $shift;
        $shift += 450;
    }
    @fail.push("$what: pieces") unless $sum * $b.sign == $p;
}

# a leftover of one limb, of most of a slice, around the two thirds where it is
# padded after all, and leftovers that leave leftovers of their own
for 96, 100, 137, 300 -> $n {
    for 1, 2, $n div 10, $n div 2, 2 * $n div 3 - 1, 2 * $n div 3, 2 * $n div 3 + 1, $n - 1 -> $k {
        check number($n + $k, 'any'), number($n, 'any'), "{$n + $k} x $n";
        check number(2 * $n + $k, 'any'), number($n, 'any'), "{2 * $n + $k} x $n";
    }
}
for <nines sparse any> X <nines sparse> -> ($x, $y) {
    check number(331, $x), number(200, $y), "331 $x x 200 $y";
    check number(1001, $x), number(1000, $y), "1001 $x x 1000 $y";
}
check -number(701, 'any'), number(500, 'any'), 'a negative longer operand';
check number(701, 'any'), -number(500, 'any'), 'a negative shorter operand';

# converting to binary and back multiplies uneven parts too
for 1001, 1234, 2999 -> $n {
    my $x = number($n, 'any');
    @fail.push("$n limbs: +& with a mask") unless ($x +& (2 ** 40_000 - 1)) == $x % 2 ** 40_000;
    @fail.push("$n limbs: +^ twice") unless (($x +^ (2 ** 9_000 + 1)) +^ (2 ** 9_000 + 1)) == $x;
}

# One limb more must not cost a whole slice more: 2.0 times before, about 1.05
# now. The best of interleaved rounds, and several goes, for a loaded machine.
my ($a, $a1, $b) = number(1000, 'any'), number(1001, 'any'), number(1000, 'any');
my $ratio = Inf;
for ^6 {
    my ($even, $uneven) = Inf, Inf;
    my $r;
    for ^40 {
        my $t0 = now; $r = $a * $b for ^20;
        my $t1 = now; $r = $a1 * $b for ^20;
        my $t2 = now;
        $even min= $t1 - $t0; $uneven min= $t2 - $t1;
    }
    $ratio min= $uneven / $even;
    last if $ratio < 1.5;
}
@fail.push("1001 x 1000 limbs cost {$ratio.fmt('%.2f')} times 1000 x 1000") unless $ratio < 1.5;

.say for @fail;
say @fail ?? 'FAIL' !! 'PASS';
exit @fail ?? 1 !! 0;
