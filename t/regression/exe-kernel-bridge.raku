# Regression: a program compiled with --exe hands its plain loops to the
# interpreter's loop kernels (src/codegen/KernelBridge.cpp), as the
# interpreter does with its own. The kernel sees only what the bridge gives
# it, so a loop must keep its native code whenever the kernel's view would
# differ from the program's: a sub the program declares under a built-in's
# name, a sub declared twice (exe-kernel-bridge-own-op.raku has an operator). A program sub
# the loop calls goes to the kernel as a twin, with the top-level constants it
# reads; statement-modifier loops, `.map`/`.grep` chains and method calls are
# bridged too. Each answer here is the interpreter's.
#
# Contract: exit 0 + last line PASS. Runs unchanged under Rakudo.
my @fail;
sub ck($got, $want, $what) { @fail.push("$what: got {$got.raku}") unless $got eqv $want }

constant K = 3;
constant DEBUG = False;
sub tripled(Int $x) { if DEBUG { note "tripled($x)" }; $x * K + 1 }
sub dist($x, $y) { return $x - $y if $x > $y; $y - $x }
sub huge($x) { $x * 4611686018427387904 }
sub bumped($x is copy) { $x += 5; $x * 2 }
sub picky(Int $x) { die "seven" if $x == 7; $x }
sub step($x) { $x + 1 }
sub abs($x) { 42 }

sub case1 { my $s = 0; for ^1000 -> $i { $s += tripled($i) mod 7 }; $s }
ck case1(), 2998, 'a loop calls a sub that reads constants';
sub case2 { my $s = 0; for ^1000 -> $i { $s += dist($i, 500) }; $s }
ck case2(), 250000, '…a sub with a `return`';
sub case3 { my $s = 0; for ^10 -> $i { $s += huge($i) }; $s }
ck case3(), 207525870829232455680, '…a sub whose Int outgrows 64 bits';
sub case4 { my $s = 0; for ^100 -> $i { $s += bumped($i) }; $s }
ck case4(), 10900, '…a sub with an `is copy` parameter';
sub dies-part-way {
    my $s = 0;
    try { for ^10 -> $i { $s += picky($i) } }
    ($s, $!.message)
}
ck dies-part-way(), (21, 'seven'), '…a sub that dies part way';
sub case5 { my $s = 0; for ^10 -> $i { $s += abs($i) }; $s }
ck case5(), 420, 'a sub named as a built-in is the program\'s';
sub inner-step {
    my $s = 0;
    {
        sub step($x) { $x + 1000 }
        for ^10 -> $i { $s += step($i) }
    }
    $s
}
ck inner-step(), 10045, 'an inner sub of the same name is the one called';
sub case6 { my $s = 0; for ^10 -> $i { $s += step($i) }; $s }
ck case6(), 55, '…and the outer one outside it';
sub while-calls { my $n = 0; my $acc = 0; while $n < 300 { $acc += tripled($n) + dist($n, 7); $n++ }; $acc }
ck while-calls(), 177656, 'a while loop calls subs';

sub case7 { my $s = 0; $s += $_ for ^10; $s }
ck case7(), 45, 'a statement-modifier loop';
$_ = 42;
sub case8 { my $s = 0; $s += $_ * 2 for 1..5; $s }
ck case8(), 30, '…reads its own $_';
ck $_, 42, '…and leaves the outer one as it was';
sub case9 { my $str = ''; $str ~= $_ for ^12; $str }
ck case9(), '01234567891011', '…appends Ints to a string';
sub case10 { my $big = 0; $big += $_ * 9223372036854775807 for ^3; $big }
ck case10(), 27670116110564327421, '…outgrows 64 bits';

# an inner loop's variable is its own: the bridge once asked for it outside
sub nested { my $s = 0; for ^50 -> $i { for ^20 -> $j { $s += $i * $j } }; $s }
ck nested(), 232750, 'a for loop in a for loop';
sub shadowed { my $x = 5; my $s = 0; for ^50 -> $i { $s += $x; for ^20 -> $x { $s += $x } }; $s }
ck shadowed(), 9750, '…whose variable shadows one the outer loop reads';

ck (^10).map(* * 2).sum, 90, 'a .map chain summed';
ck (1..20).grep(* %% 3).map(* + 1).sum, 69, 'a .grep/.map chain summed';
my @b = (^5).map(* * 3);
ck @b, [0, 3, 6, 9, 12], 'a .map chain stored';

class P {
    has $.x;
    has $.y;
    method len2 { $!x * $!x + $!y * $!y }
    method shifted($d) { P.new(x => $!x + $d, y => $!y) }
}
sub objects { my $s = 0; for ^100 -> $i { my $p = P.new(x => $i, y => 2); $s += $p.shifted(1).len2 }; $s }
ck objects(), 338750, 'a loop builds objects and calls their methods';

if @fail { .say for @fail; exit 1 }
say 'PASS';
