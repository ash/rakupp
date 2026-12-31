# Regression: `is-prime`, `expmod` and `.base` went one base-1e9 long division
# per bit or per digit: `(2**1279 - 1).is-prime` took 484 ms, `expmod` of
# 2048-bit numbers 133 ms, and `(3**80_000).base(16)` 3.2 s (Rakudo: 22, 1.9 and
# 15 ms). They run on binary words now (src/NumTheory.cpp).
#
# Three wrong answers went with them:
#   - `is-prime` tried twelve fixed bases, and 318665857834031151167461, which
#     is composite, passes all twelve: it was called a prime.
#   - a big number that was not an Int went through int64 or a double: the prime
#     2**127 - 1 as a Str or a whole Rat was "not prime", and `expmod` answered
#     for another number.
#   - `.Int` and `.UInt` of a Rat past 2**63 were 9223372036854775807.
#
# Contract: exit 0 + last line PASS. Passes under both engines (Rakudo 2026.12).

my $fails = 0;
sub check(Str $desc, $got, $want) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "not ok - $desc: got {$got.raku.substr(0, 90)}, want {$want.raku.substr(0, 90)}" }
}

# --- primality ---------------------------------------------------------------

# the least composites that pass the first 1, 2, 3, … prime bases (OEIS A014233)
my @fool = 2047, 1373653, 25326001, 3215031751, 2152302898747, 3474749660383, 341550071728321,
           3825123056546413051, 318665857834031151167461, 3317044064679887385961981;
check 'composites that pass the first prime bases', @fool.grep(*.is-prime).elems, 0;

# (6k + 1)(12k + 1)(18k + 1) with all three prime is a Carmichael number: it
# passes the Fermat test to every base prime to it
my @car = (1..4000).map(* * 6).grep({ ($_ + 1 & 2*$_ + 1 & 3*$_ + 1).is-prime }).map({ ($_ + 1) * (2*$_ + 1) * (3*$_ + 1) });
check 'Carmichael numbers are composite', (@car.elems > 20, @car.grep(*.is-prime).elems), (True, 0);

my @sieve = True xx 20_000;
@sieve[0, 1] = False, False;
for 2 .. 141 -> $i { if @sieve[$i] { my $j = $i * $i; while $j < 20_000 { @sieve[$j] = False; $j += $i } } }
check 'is-prime agrees with a sieve to 20000', (^20_000).grep({ .is-prime != @sieve[$_] }).elems, 0;

check 'the primes on each side of 2**32', (2**32 - 40 .. 2**32 + 40).grep(*.is-prime).List,
      (4294967279, 4294967291, 4294967311);
check 'the primes on each side of 2**63', (2**63 - 60 .. 2**63 + 60).grep(*.is-prime).List,
      (2**63 - 25, 2**63 + 29);
check 'the primes on each side of 2**64', (2**64 - 60 .. 2**64 + 60).grep(*.is-prime).List,
      (2**64 - 59, 2**64 + 13, 2**64 + 37, 2**64 + 51);
check 'Mersenne exponents to 1300', (2..1300).grep({ .is-prime && (2**$_ - 1).is-prime }).List,
      (2, 3, 5, 7, 13, 17, 19, 31, 61, 89, 107, 127, 521, 607, 1279);
my $p = 2**521 - 1;
my $q = 2**607 - 1;
check 'products and squares of big primes', ($p * $q, $p * $p, $q ** 3).map(*.is-prime).List, (False, False, False);
check 'negative, zero, one', (-7, -(2**127 - 1), 0, 1).map(*.is-prime).List, (False, False, False, False);

my $m = 2**127 - 1;
check 'a big prime as a Str',    $m.Str.is-prime, True;
check 'a big prime as a Rat',    ($m / 1).is-prime, True;
check 'a big prime as a FatRat', FatRat.new($m, 1).is-prime, True;
check 'half of one is none',     ($m / 2).is-prime, False;
check 'a Num of 2**67 is even',  (2e0 ** 67).is-prime, False;

# --- modular powers ----------------------------------------------------------

# Fermat: a**(p-1) is 1 mod p, and a**p is a
check 'Fermat, 521 bits', (expmod(3, $p - 1, $p), expmod(12345, $p, $p)), (1, 12345);
check 'Fermat, 61 bits', (expmod(3, 2**61 - 2, 2**61 - 1), expmod(-3, 2**61 - 1, 2**61 - 1)), (1, 2**61 - 4);

# exponents add, whatever the modulus: odd, even, a power of two, one word or more
my @mod = 2, 3, 4, 1000, 2**32, 2**63, 2**64 - 1, 2**64, 2**64 + 1, 6 * 2**64, 10**30, 2**200, 3 * 2**200,
          $p, $p * 2**64, $p * 2**130, 10**100;
my @bad;
for @mod -> $n {
    for 2, 7, -5, 10**25 + 1, -(3**100), $p + 2 -> $a {
        my ($e, $f) = 3**50 + 1, 2**70 + 5;
        my $r = expmod($a, $e, $n) * expmod($a, $f, $n) % $n;
        @bad.push: "$a mod $n" unless $r == expmod($a, $e + $f, $n) && 0 <= $r < $n;
        @bad.push: "$a**9 mod $n" unless expmod($a, 9, $n) == $a ** 9 % $n;
    }
}
check 'exponents add, for every kind of modulus', @bad.List, ();
# every length from 2 to 40 words: products are summed four at a time, and what
# is left over differs from length to length
my @long;
for 2 .. 40 -> $words {
    for 2**(64 * $words) - 59, 2**(64 * $words - 1) + 9, 3**(40 * $words) -> $n {
        my $a = 7**(23 * $words) + $words;
        @long.push: $words unless expmod($a, 5, $n) == $a ** 5 % $n
                               && expmod($n - 1, 2**70 + 1, $n) == $n - 1;
    }
}
check 'a modulus of 2 to 40 words', @long.List, ();
check 'exponent 0 and 1', (expmod(5, 0, 1), expmod(5, 0, 2**70), expmod(2**70 + 3, 1, 2**70), expmod(5, 3, 1)), (1, 1, 3, 0);
check 'expmod takes a Str, a Rat and a Num whole',
      (expmod($m.Str, 3, 1000003), expmod(3, $m.Str, 1000003), expmod($m / 1, 2, 1000003), expmod(1e30, 3, 1000003)),
      (expmod($m, 3, 1000003), expmod(3, $m, 1000003), expmod($m, 2, 1000003), expmod(1e30.Int, 3, 1000003));

# --- digits ------------------------------------------------------------------

my $x = 3**5000 + 1;
for 2 .. 36 -> $b {
    my $s = $x.base($b);
    @bad.push: "base $b" unless $s.parse-base($b) == $x && (-$x).base($b) eq "-$s" && !$s.starts-with('0');
}
check '.base there and back', @bad.List, ();
check 'digits that straddle words', ((2**200 + 2**63 + 2**64).base(8), (2**65).base(32), (2**64 - 1).base(4)),
      ('4000000000000000000000000000000000000000000003000000000000000000000', '10000000000000', '3' x 32);
check 'digits asked for after the point', ((2**70).base(16, 2), 255.base(16, 1), 5.base(2, 0), 0.base(2, 2)),
      ('400000000000000000.00', 'FF.0', '101', '0.00');
check 'sprintf %x %X %o %b', sprintf('%x %X %o %b', 2**70 + 10, -(2**70) - 10, 2**66, 2**65),
      '40000000000000000a -40000000000000000A 10000000000000000000000 1' ~ '0' x 65;

# --- a Rat past 2**63 --------------------------------------------------------

check '.Int of a big Rat', ((2**70 / 3).Int, (-(2**70) / 3).Int, FatRat.new(2**80, 3).Int, (2**63 / 1).Int),
      (2**70 div 3, -(2**70 div 3), 2**80 div 3, 2**63);
check '.UInt too, and of a Str', ((2**70 / 3).UInt, '1180591620717411303424'.UInt), (2**70 div 3, 2**70);

# --- a method on the topic, in a loop that runs as a kernel ------------------

my $c = 0;
for 1 .. 5000 { $c++ if .is-prime }
my $d = 0;
for -30 .. 30 { $d += .abs; $d += 100 if .is-prime; $d += .sign * 7 }
check '.is-prime, .abs and .sign on the topic', ($c, $d), (669, 1930);

say $fails ?? 'FAIL' !! 'PASS';
