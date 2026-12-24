# Regression guard: private methods, multis and subs compiled in place in a
# loop kernel (src/IntKernel.cpp: objMethodOf, pickCand, subCall, objCont).
#
# A loop whose body called `self!p(…)`, a multi method, a sub taking a Str or
# an `is rw` parameter, or a method reading `@!a[…]` ran on the tree walk, at
# 3 to 9 times Rakudo's time. What such a call answers is held against Rakudo
# in t/siblings/families/kernel-calls-in-place.txt. Here is what that gate
# cannot see: that those loops do compile, that a routine wrapped after the
# loop was compiled is called wrapped (Rakudo inlines and misses it), and that
# a string kept while it grows is not copied whole on every pass.

my @fail;

# --- the loops compile
my %loops =
    private-method => 'class K { method !p($a) { $a + 1 }; method m($a) { self!p($a) } }; my $k = K.new; my $t = 0; for ^50 -> $i { $t += $k.m($i) }; say $t',
    multi-method   => 'class K { multi method m(Int $a) { 1 }; multi method m(Str $a) { 2 } }; my $k = K.new; my $t = 0; for ^50 -> $i { $t += $k.m($i) }; say $t',
    operator       => 'multi infix:<gcd>(Rat:D $a, Rat:D $b) { 0.5 }; my $t = 0; for 1..50 -> $i { $t += $i gcd 12 }; say $t',
    str-sub        => 'sub f(Str $s) { $s.chars }; my $s = "abc"; my $t = 0; for ^50 -> $i { $t += f($s) }; say $t',
    rw-sub         => 'use nqp; sub f(str $s, int $p is rw --> Nil) { nqp::while(nqp::iseq_i(nqp::ordat($s, $p), 32), ++$p) }; my str $s = "   x"; my int $p = 0; my int $n = 0; while $n < 50 { f($s, $p); $n = $n + 1 }; say $p',
    list-attribute => 'class K { has @!a = 1, 2, 3; method m($a) { @!a[$a] } }; my $k = K.new; my $t = 0; for ^50 -> $i { $t += $k.m(1) }; say $t',
    unset-variable => 'class K { has $.a }; my $t; for ^50 -> $i { $t = K.new(a => $i) }; say $t.a';
my %want = private-method => 1275, multi-method => 50, operator => 163, str-sub => 150, rw-sub => 3, list-attribute => 100, unset-variable => 49;
for %loops.sort -> (:key($name), :value($code)) {
    my $p = run $*EXECUTABLE, '-e', $code, :out, :err, :env(%(|%*ENV, RAKUPP_KERNEL_TRACE => '1', RAKUPP_NO_KERNELS => ''));
    my $out = $p.out.slurp(:close).trim;
    my $err = $p.err.slurp(:close);
    @fail.push("$name answered $out, want %want{$name}") if $out ne ~%want{$name};
    @fail.push("$name was not compiled: $err") unless $err.contains(' compiled (') && !$err.contains('bailed');
}

# --- a routine wrapped between two runs of one loop
{
    sub f(Str $s) { $s.chars }
    my $s = 'abc';
    my $t = 0;
    for ^2 -> $r {
        for ^300 -> $i { $t += f($s) }
        &f.wrap(-> $x { callsame() + 100 }) if $r == 0;
    }
    @fail.push("a wrapped sub: $t") if $t != 31800;
}
{
    class W { multi method m(Int $a) { 1 } }
    my $k = W.new;
    my $t = 0;
    for ^2 -> $r {
        for ^300 -> $i { $t += $k.m($i) }
        W.^lookup('m').candidates[0].wrap(-> |c { 100 }) if $r == 0;
    }
    @fail.push("a wrapped candidate: $t") if $t != 30300;
}

# --- a string kept while it grows: the bytes copied grew with the square of
# the passes (100 GB for these), where sharing the text copies next to nothing
{
    my $s = '';
    my $k = '';
    my $t0 = now;
    for ^200_000 { $k = $s; $s ~= 'abcde' }
    my $took = now - $t0;
    @fail.push("a kept string: {$s.chars} {$k.chars}") if $s.chars != 1_000_000 || $k.chars != 999_995;
    @fail.push("a kept string took $took s") if $took > 1;
}

if @fail { .say for @fail.map('FAIL: ' ~ *); exit 1 }
say 'PASS';
