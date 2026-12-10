# A Num's negation in a kernel is its sign bit flipped on the bit pattern
# (rk_st_neg): `-x` as a floating-point operation is an XOR with a 16-byte
# constant on x86-64, which older Clangs put in a section of its own, and a
# code buffer holds no constants. The bit flip has to answer as the
# interpreter's negation does for every Num, the signed zeros, the infinities
# and NaN included. atan2(0e0, $x) tells a -0 from a 0.
my @in = 1.5e0, -2.25e0, 0e0, -0e0, Inf, -Inf, NaN, 1e308, 5e-324;
for @in -> $v {
    my $x = $v; my $s = 0e0; my $i = 0;
    while $i < 3 { $x = -$x; $s = $s + $x; $i = $i + 1 }
    say "$v: $x $s ", atan2(0e0, $x);
}
my $n = 0.5e0; my $acc = 0e0;
for 1 .. 10 -> $k { $n = -$n * 1.5e0; $acc = $acc - -$n }
say "$n $acc";
