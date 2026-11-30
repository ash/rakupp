# π by Machin's formula,
#     π = 16·atan(1/5) − 4·atan(1/239),
# with each arctangent summed as its series until a term drops below the
# precision asked for. It is written the way the arithmetic reads, on plain
# `1 / $n`, and it says nothing about what kind of number that is. So it is
# the program to try `--rat` on, because the three answers differ:
#
#     rakupp tools/bench/pi.raku 40             3.1415926535897936   a Num
#     rakupp --rat=num tools/bench/pi.raku 40   3.141592653589794    a Num
#     rakupp --rat=fat tools/bench/pi.raku 40   forty digits, exact
#     rakupp --rat=compare tools/bench/pi.raku 40                    all three
#
# As written, the series starts in exact Rats; its third term needs a
# denominator past 64 bits, the result of that is a Num, and sixteen digits
# are all there are from then on. `--rat=num` is a Num from the first
# division. `--rat=fat` keeps every term exact, which is what the digits need.
#
# As a benchmark it is run with `--rat=fat` (tools/run-bench.raku), and what it
# times then is exact arithmetic on operands that keep growing: about seven
# hundred terms for atan(1/5) at a thousand digits, each a multiply, a divide
# and an add of fractions whose parts run past a thousand digits, with a gcd
# behind every one. rats.raku is the other end of the same type, 200k Rats that
# fit in a word. The digit count is the first argument.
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
# An exact result is printed to every digit asked for, on one line, so it can
# be checked against a table. A Num is printed as it is: it holds about
# sixteen digits, and an expansion to a thousand would be mostly invention.
if $pi ~~ Num { say $pi }
else          { say "3.", ($pi * 10 ** $digits).floor.Str.substr(1) }
say $pi.^name, ", $digits digits asked for";
