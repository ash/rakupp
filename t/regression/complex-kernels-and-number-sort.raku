# Regression: a loop over Complex numbers runs in a kernel that holds each one
# as two machine words, and `.sort` puts numbers in order by their bits
# (src/IntKernel.cpp, ComplexOps.cpp, NumSort.cpp, 2026-12-30). Nothing about an
# answer may show either. Every case is one the fast path computes, or one where
# it has to stand aside: a zero divisor, a variable that changes type, a wrapped
# built-in, a class of the program's own called Complex, a NaN, an Int past 2**53
# beside a Num.
#
# Expectations checked against Rakudo 2026.12. Green on both. The last part is
# Raku++'s own: it runs a program with the kernels and with RAKUPP_NO_KERNELS=1,
# and asks RAKUPP_KERNEL_TRACE=1 whether they ran.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}

{
    my $z = 0e0+0e0i; my $c = 0.5e0-0.25e0i;
    for ^10 { $z = $z * $z + $c }
    my $w = 1+2i;
    for ^3 { $w += 1; $w -= 2i; $w *= 1+1i; $w /= 2 }
    ck $w.raku, '<2+0.5i>', 'op= with a Complex and with a Real';
    ck $z.re < 1 && $z.im > -1, True, 'z*z + c';
}
{
    my $s = 0e0; my $z = 3+4i;
    for ^4 { $s += $z.abs + $z.re - $z.im; $z = $z.conj }
    ck $s, 4 * 5 + 4 * 3, '.abs, .re, .im and .conj';
}
{
    my $z = 0i;
    for ^5 -> $i { $z += Complex.new($i, 1/2) + $i\i }
    ck $z, '10+12.5i', 'Complex.new with an Int and a Rat, and postfix i';
}
{
    my @c; @c.push(Complex.new($_, -$_)) for ^4;
    for ^4 -> $i { @c[$i] *= 2; @c[$i + 4] += @c[$i] }
    my $last = 0i;
    for ^2 { $last = @c.pop }
    ck $last, '4-4i', 'an Array of Complexes read, stored, grown and popped';
    ck @c.elems, 6, '…to the length it should have';
    ck @c.sum, '14-14i', '.sum of them';
    ck ([*] 1i, 2i, 3+0i), '-6+0i', '[*] of them';
}
{
    my $z = 1+1i; my $k = 0;
    try { for ^3 -> $i { $k++; $z = $z / (1 - $i) } }
    ck $!.^name, 'X::Multi::NoMatch', 'a zero divisor dies inside the loop';
    ck "$k $z", '2 1+1i', '…with what came before it done';
}
{
    my Complex $z = 0i; my $five = 5;
    try { for ^3 -> $i { $z = $five } }
    ck $!.^name, 'X::TypeCheck::Assignment', 'a typed variable refuses an Int';
}
{
    my $z = 1i;
    for ^3 -> $i { $z = $i == 2 ?? 7 !! $z * 1i }
    ck $z.raku, '7', 'a variable that ends as an Int';
}
{
    my $s = 0; my $wrap = &cos.wrap(-> $x { 100 });
    sub run() { my $t = 0e0; for ^3 -> $i { $t += cos($i) }; $t }
    ck run(), 300, 'a wrapped built-in is called through its wrapper';
    &cos.unwrap($wrap);
    ck run() < 3, True, '…and not after unwrap';
    my $again = &cos.wrap(-> $x { 1 });
    ck run(), 3, '…and again when the loop has run before the wrap';
    &cos.unwrap($again);
}
{
    my class Complex { has $.a; method new($a, $b) { self.bless(a => $a + $b) } }
    my $s = 0;
    for ^3 -> $i { $s += Complex.new($i, 1).a }
    ck $s, 6, "a class of the program's own called Complex";
}
ck (try { 1i + "abc" }) // $!.^name, 'X::Str::Numeric', 'a Str that is no number beside a Complex';
ck (1i + "2").raku, '<2+1i>', '…and one that is';
{
    my class N is Num { method twice { self * 2 } }
    ck N.new(3e0).twice, 6, 'a subclass of Num with a method keeps its value';
}

ck (3e0, -1e0, NaN, 0e0, -0e0, -Inf, 2e0).sort.List.raku, '(-Inf, -1e0, 0e0, -0e0, 2e0, 3e0, NaN)',
   'Nums: equal zeros as they stood, NaN last';
ck (2, 1.5e0, -3, 1e0, 1).sort.List.raku, '(-3, 1e0, 1, 1.5e0, 2)', 'Ints among Nums';
ck (2**53 + 1, 1e0, 2**53).sort, '1 9007199254740992 9007199254740993', 'Ints a Num does not hold';
ck (2**70, 1, -2**70, 5).sort, "{-2**70} 1 5 {2**70}", 'big Ints';
ck (1e0, 3e0, 2e0).sort(-*), '3 2 1', '.sort(-*)';
ck (1e0, 3e0, 2e0).sort({ $^b <=> $^a }), '3 2 1', 'a comparator the other way round';
ck <a b c d>.sort({ %(a => 1e0, b => 0e0, c => 1e0, d => -1e0){$_} }), 'd b a c', 'a block that answers a Num, equal keys in order';
{
    my $x = 7; my @a;
    for ^5000 { $x = ($x * 1103515245 + 12345) % 2147483648; @a.push(($x - 1000000000) / 1024e0) }
    my @s = @a.sort; my @d = @a.sort(-*); my @k = @a.sort(:k);
    ck so([<=] @s), True, 'five thousand Nums ascend';
    ck so([>=] @d), True, '…and descend';
    ck @a[@k].join(',') eq @s.join(','), True, '…and :k names their places';
    ck @s.sum == @a.sum || (@s.sum - @a.sum).abs < 1e-3, True, '…all of them there';
}

if $*RAKU.compiler.name eq 'rakupp' {
    my $prog = $*TMPDIR.add("complex-kernels-{$*PID}.raku");
    $prog.spurt(q:to/END/);
        my $z = 0e0+0e0i; my @c; @c.push(Complex.new($_ / 7e0, -$_)) for ^50;
        for ^50 -> $i { $z = $z * 0.5e0 + @c[$i] / (1+2i); @c[$i] = $z.exp - cis($i); @c[49 - $i] -= $z.conj }
        say $z.raku, @c.raku;
        END
    my $p1 = run $*EXECUTABLE, $prog, :out, :err, :env(|%*ENV, RAKUPP_KERNEL_TRACE => '1');
    my $fast = $p1.out.slurp(:close); my $trace = $p1.err.slurp(:close);
    my $p2 = run $*EXECUTABLE, $prog, :out, :env(|%*ENV, RAKUPP_NO_KERNELS => '1');
    ck $fast, $p2.out.slurp(:close), 'kernels on and off say the same, to the last digit';
    ck so($trace.contains('compiled') && !$trace.contains('declined') && !$trace.contains('bailed')), True, 'and the loops did run as kernels';
    $prog.unlink;
}

say $fails ?? "FAIL ($fails)" !! "PASS";
exit $fails ?? 1 !! 0;
