# π to a thousand digits, in exact fractions: Machin's formula,
#     π = 16·atan(1/5) − 4·atan(1/239),
# with each arctangent summed as its series until a term drops below the
# precision asked for. It is written the way the arithmetic reads, on plain
# `1 / $n`, and the first line is what makes that work: a Rat's denominator
# has 64 bits, the third term of the series needs more, and `$*RAT-OVERFLOW`
# says the result is then a FatRat, where by default it would be a Num and
# the answer sixteen digits. (`rakupp --rat=fat` is that line for a program
# that does not have it.)
#
# What it times is FatRat arithmetic on operands that keep growing: about
# seven hundred terms for atan(1/5), each a multiply, a divide and an add of
# fractions whose parts run to over a thousand digits, with a gcd behind every
# one. rats.raku is the other end of the same type, 200k Rats that fit in a
# word. The digit count is the first argument; the output is the head and the
# tail of the expansion (all of it up to sixty digits), so it stays one line
# while every digit has to be right.
my $*RAT-OVERFLOW = FatRat;

my $digits = (@*ARGS[0] // 1000).Int;
my $eps = 1 / 10 ** ($digits + 5);

# atan(1/n) = 1/n − 1/(3n³) + 1/(5n⁵) − …
sub atan-inv($n) {
    my $x = 1 / $n;
    my $x2 = $x * $x;
    my $power = $x;
    my $sum = $x;
    my $k = 1;
    loop {
        $power = -$power * $x2;
        $k += 2;
        my $term = $power / $k;
        last if $term.abs <= $eps;
        $sum += $term;
    }
    $sum
}

my $pi = 16 * atan-inv(5) - 4 * atan-inv(239);
my $frac = ($pi * 10 ** $digits).floor.Str.substr(1);
my $shown = $frac.chars <= 60 ?? $frac !! $frac.substr(0, 30) ~ "..." ~ $frac.substr($frac.chars - 30);
say $pi.^name, " 3.", $shown, " ($digits digits)";
