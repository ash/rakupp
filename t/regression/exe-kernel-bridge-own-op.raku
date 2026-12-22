# Regression: an operator the program declares keeps a compiled loop that
# uses it out of the interpreter's loop kernel (src/codegen/KernelBridge.cpp).
# The kernel sees the loop's statement and none of the program's routines, so
# it took `$t + $i` for the built-in `+`, and a binary compiled with --exe
# printed 45 where the interpreter printed 7. (Found before it shipped: the
# check was there, its answer was never read.)
#
# Contract: exit 0 + last line PASS. Runs unchanged under Rakudo.
my @fail;
sub ck($got, $want, $what) { @fail.push("$what: got {$got.raku}") unless $got eqv $want }

sub own-plus {
    sub infix:<+>($a, $b) { 7 }
    my $t = 0;
    for ^10 -> $i { $t = $t + $i }
    $t
}
ck own-plus(), 7, 'a for loop uses the program\'s own infix:<+>';
sub own-neg {
    sub prefix:<->($a) { 7 }
    my ($s, $i) = 0, 0;
    while $i < 5 { $s -= -$i; $i++ }
    $s
}
ck own-neg(), -35, 'a while loop uses the program\'s own prefix:<->';

if @fail { .say for @fail; exit 1 }
say 'PASS';
