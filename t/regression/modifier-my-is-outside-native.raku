# Regression: a statement modifier has no scope of its own, and a block at file
# level has one. Compiled, `my $n = 4 if $y` declared `$n` inside the `if`'s
# braces: a read after it named nothing, so `--exe` fell back to a bundled
# interpreter, or named an outer `$n` and answered with that. And a `my` in a
# `given`, `map`, `gather` or `start` block at file level was stored in the
# file's variable of the name. This file builds natively (t/run.raku checks that
# it does). More shapes: t/siblings/families/a-modifier-s-my-is-outside.txt and
# a-block-s-my-is-its-own.txt. Every answer below is Rakudo 2026.11's.
# Contract: exit 0 + last line PASS.
my @fail;
sub check($what, $got, $want) { @fail.push("$what: got $got, want $want") unless $got eq $want }

my $n = 9;
sub s0($y) { my $n = 4 if $y; $n // 'none' }
check 'if, run', s0(1), '4'; check 'if, not run', s0(0), 'none';
sub s1($y) { my $n = 4 unless $y; $n // 'none' }
check 'unless, run', s1(1), 'none'; check 'unless, not run', s1(0), '4';
sub s2($y) { my @a = 1, 2 if $y; @a.elems }
check 'an array, run', s2(1), '2'; check 'an array, not run', s2(0), '0';
sub s3($y) { my %h = a => 1 if $y; %h.elems }
check 'a hash, run', s3(1), '1'; check 'a hash, not run', s3(0), '0';
sub s4($y) { my $n = 4 if $y; $n += 1; $n }
check 'an op after, run', s4(1), '5'; check 'an op after, not run', s4(0), '1';
sub s5($y) { my int $n = 4 if $y; $n }
check 'a native, run', s5(1), '4'; check 'a native, not run', s5(0), '0';
sub s6($y) { my ($a, $b) = 1, 2 if $y; ($a // 'x') ~ ($b // 'y') }
check 'a list, run', s6(1), '12'; check 'a list, not run', s6(0), 'xy';
sub s7($y) { my $n = 4 if $y; my &g = { $n // 'none' }; g() }
check 'a closure, run', s7(1), '4'; check 'a closure, not run', s7(0), 'none';
sub s8($y) { my $n = 4 if $y; sub g { $n // 'none' }; g() }
check 'an inner sub, run', s8(1), '4'; check 'an inner sub, not run', s8(0), 'none';
sub s9($y) { my $n = 4 if $y; for ^3 { $n++ }; $n }
check 'a loop after, run', s9(1), '7'; check 'a loop after, not run', s9(0), '3';
sub with-it($y) { my $n = $_ + 1 with $y; $n // 'none' }
check 'with', with-it(3), '4'; check 'with, not run', with-it(Int), 'none';
sub under-for { my $n = $_ for 1..3; $n }
check 'for', under-for(), '3';
sub under-while { my $i = 0; my $n = $i++ while $i < 3; $n }
check 'while', under-while(), '2';
sub under-given($y) { my $n = $_ * 2 given $y; $n }
check 'given', under-given(3), '6';
{ my $s = 0; for ^20 -> $y { my $n = 4 if $y > 3; $s += $n // 1 }; check 'in a loop', $s, '68' }
{ my $n = 4 if 0; check 'in a block, not run', $n // 'none', 'none' }
given 1 { my $n = 4; check 'a given block', $n, '4' }
check 'a map block', (1, 2).map({ my $n = $_ * 4; $n }).join(','), '4,8';
check 'a gather block', (gather { my $n = 4; take $n }).join, '4';
check 'a start block', (await start { my $n = 4; $n }), '4';
quietly { my $n = 4; check 'a quietly block', $n, '4' }
check 'the outer one', $n, '9';

if @fail { .say for @fail; say "FAIL"; exit 1 }
say "PASS";
