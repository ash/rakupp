# Regression guard: calls inside bodies compiled in place in a loop kernel
# (src/IntKernel.cpp: subCall, bindArg, multiBodies, compileMulti).
#
# A loop ran on the tree walk, at 1.4 to 3.7 times Rakudo's time, when a sub
# it called called another, read a variable of the program, took an `@a`, a
# named or a defaulted parameter, when a method pushed to `@!a`, and when a
# multi was chosen by a literal or a `where`. What such calls answer is held
# against Rakudo in t/siblings/families/kernel-calls-in-calls.txt. Here is
# what that gate cannot see: that the loops do compile, and that a sub whose
# own kernel failed while a loop compiled it in place can still be called.

my @fail;

my %loops =
    nested       => ('sub g(Str $s) { $s.chars }; sub f(Str $s) { g($s) + 1 }; my $s = "abc"; my $t = 0; for ^50 -> $i { $t += f($s) }; say $t', 200),
    outer-read   => ('my $k = 3; sub f($x) { $x * $k }; my $t = 0; for ^50 -> $i { $t += f($i) }; say $t', 3675),
    outer-write  => ('my $n = 0; sub f($x) { $n += $x }; for ^50 -> $i { f($i) }; say $n', 1225),
    array        => ('sub f(@a, $i) { @a[$i] }; my @x = 1, 2, 3; my $t = 0; for ^50 -> $i { $t += f(@x, 1) }; say $t', 100),
    named        => ('sub f($x, :$by = 2) { $x * $by }; my $t = 0; for ^50 -> $i { $t += f($i) + f($i, by => 3) }; say $t', 6125),
    default      => ('sub f($x, $y = $x + 1) { $y }; my $t = 0; for ^50 -> $i { $t += f($i) }; say $t', 1275),
    stack        => ('class S { has @!a; method push($x) { @!a.push($x) }; method pop { @!a.pop } }; my $s = S.new; my $t = 0; for ^50 -> $i { $s.push($i); $t += $s.pop }; say $t', 1225),
    literal      => ('multi f(0) { 1 }; multi f(Int $n) { $n * f($n - 1) }; my $t = 0; for ^50 -> $i { $t += f(5) }; say $t', 6000),
    where        => ('class K { multi method m(Int $x where * > 0) { $x }; multi method m(Int $x) { 0 } }; my $k = K.new; my $t = 0; for ^50 -> $i { $t += $k.m($i % 3) }; say $t', 49);
for %loops.sort -> (:key($name), :value(($code, $want))) {
    my $p = run $*EXECUTABLE, '-e', $code, :out, :err, :env(%(|%*ENV, RAKUPP_KERNEL_TRACE => '1', RAKUPP_NO_KERNELS => ''));
    my $out = $p.out.slurp(:close).trim;
    my $err = $p.err.slurp(:close);
    @fail.push("$name answered $out, want $want") if $out ne ~$want;
    @fail.push("$name was not compiled: $err") unless $err.contains('kernel: loop at line 1 compiled (') && !$err.contains('bailed');
}

# --- a sub with no kernel of its own, compiled in place first: this crashed
{
    sub f($x) { $x.chars }
    my $s = 'abc';
    my $t = 0;
    for ^300 -> $i { $t += f($s) }
    @fail.push("a sub with no kernel of its own: $t, {f(12)}") if $t != 900 || f(12) != 2;
}

# --- a nested routine wrapped after the loop was compiled
{
    sub g(Str $s) { $s.chars }
    sub f(Str $s) { g($s) }
    my $s = 'abc';
    my $t = 0;
    for ^2 -> $r {
        for ^300 -> $i { $t += f($s) }
        &g.wrap(-> $x { callsame() + 100 }) if $r == 0;
    }
    @fail.push("a wrapped sub inside another: $t") if $t != 31800;
}
{
    multi f(0) { 1 }
    multi f(Int $n) { 1 + f($n - 1) }
    my $t = 0;
    for ^2 -> $r {
        for ^300 -> $i { $t += f(3) }
        &f.candidates[0].wrap(-> $n { 100 }) if $r == 0;
    }
    @fail.push("a wrapped candidate of a recursive multi: $t") if $t != 1200 + 300 * 103;
}

if @fail { .say for @fail.map('FAIL: ' ~ *); exit 1 }
say 'PASS';
