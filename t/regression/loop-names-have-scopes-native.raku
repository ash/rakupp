# Regression: compiled, a loop hands the variables it reads from outside to the
# interpreter's loop kernel, or keeps them in an unboxed lane, and both took a
# name bound inside the loop for one of those: `for ^2 -> $y { for ^3 -> $x {
# $s += $x } }` named a C++ local nothing declared, so `--exe` fell back to a
# bundled interpreter. The answers stayed right, and only the speed was lost, so
# this file's point is that it builds natively (t/run.raku checks that it does).
# More shapes: t/siblings/families/a-loop-s-names-have-scopes.txt. Every answer
# below is Rakudo 2026.11's. Contract: exit 0 + last line PASS.
my @fail;
sub check($what, $got, $want) { @fail.push("$what: got $got, want $want") unless $got eq $want }

{   # nested pointy for
    my $s = 0; for ^20 -> $y { for ^30 -> $x { $s += $x * $y } };
    check 'nested pointy for', ($s).join, '82650';
}
{   # a shaped array filled
    my @g[2;3]; my $c = 0; for ^2 -> $y { for ^3 -> $x { $c++; @g[$y;$x] = $c } };
    check 'a shaped array filled', (@g[1;2], @g[0;1]).join, '62';
}
{   # three deep
    my $s = 0; for ^9 -> $a { for ^8 -> $b { for ^7 -> $c { $s += $a * $b + $c } } };
    check 'three deep', ($s).join, '8568';
}
{   # a typed parameter
    my $s = 0; for ^20 -> int $y { for ^30 -> int $x { $s += $x + $y } };
    check 'a typed parameter', ($s).join, '14400';
}
{   # the topic inside
    my $s = 0; for ^20 -> $y { for ^30 { $s += $_ * $y } };
    check 'the topic inside', ($s).join, '82650';
}
{   # the topic outside and inside
    my $s = 0; for ^20 { for ^3 { $s += $_ }; $s += 100 * $_ };
    check 'the topic outside and inside', ($s).join, '19060';
}
{   # a modifier for inside
    my $s = 0; for ^20 -> $y { $s += $_ * $y for ^30 };
    check 'a modifier for inside', ($s).join, '82650';
}
{   # inside a while
    my $s = 0; my $i = 0; while $i < 20 { for ^30 -> $q { $s += $q }; $i++ };
    check 'inside a while', ($s, ' ', $i).join, '8700 20';
}
{   # inside a loop
    my $s = 0; loop (my $i = 0; $i < 20; $i++) { for ^30 -> $q { $s += $q * $i } };
    check 'inside a loop', ($s).join, '82650';
}
{   # inside a repeat
    my $s = 0; my $i = 0; repeat { for ^30 -> $q { $s += $q }; $i++ } while $i < 20;
    check 'inside a repeat', ($s).join, '8700';
}
{   # an if that binds
    my $s = 0; for ^20 -> $y { if $y -> $z { $s += $z } };
    check 'an if that binds', ($s).join, '190';
}
{   # a given that binds
    my $s = 0; for ^20 -> $y { given $y -> $z { $s += $z } };
    check 'a given that binds', ($s).join, '190';
}
{   # a with that binds
    my $s = 0; for ^20 -> $y { with $y -> $z { $s += $z } };
    check 'a with that binds', ($s).join, '190';
}
{   # an outer of the name before
    my $r = 5; my $s = 0; for ^20 -> $y { $s += $r; for ^3 -> $r { $s += $r } };
    check 'an outer of the name before', ($s, ' ', $r).join, '160 5';
}
{   # an outer of the name after
    my $r = 5; my $s = 0; for ^20 -> $y { for ^3 -> $r { $s += $r }; $s += $r };
    check 'an outer of the name after', ($s, ' ', $r).join, '160 5';
}
{   # an outer written after
    my $r = 5; my $s = 0; for ^20 -> $y { for ^3 -> $r { $s += $r }; $r++ };
    check 'an outer written after', ($s, ' ', $r).join, '60 25';
}
{   # a my in an if
    my $s = 0; my $n = 7; for ^20 -> $y { if $y > 3 { my $n = 1; $s += $n }; $s += $n };
    check 'a my in an if', ($s, ' ', $n).join, '156 7';
}
{   # a my in an if the outer written
    my $s = 0; my $n = 7; for ^20 -> $y { if $y > 3 { my $n = 1; $s += $n }; $n += 2 };
    check 'a my in an if the outer written', ($s, ' ', $n).join, '16 47';
}
{   # a my in an else
    my $s = 0; my $n = 7; for ^20 -> $y { if $y > 3 { $s += $n } else { my $n = 1; $s += $n } };
    check 'a my in an else', ($s).join, '116';
}
{   # a my in an inner loop
    my $s = 0; my $n = 7; my $i = 0; while $i < 20 { for ^3 -> $q { my $n = $q; $s += $n }; $s += $n; $i++ };
    check 'a my in an inner loop', ($s).join, '200';
}
{   # the same name in two scopes
    my $s = 0; for ^20 -> $y { for ^3 -> $q { $s += $q }; for ^4 -> $q { $s += 2 * $q } };
    check 'the same name in two scopes', ($s).join, '300';
}
{   # a float
    my $s = 0e0; my $n = 7e0; for ^20 -> $y { if $y > 3 { my $n = 1e0; $s += $n }; $s += $n };
    check 'a float', ($s).join, '156';
}
{   # a string
    my $s = ''; my $n = 'a'; for ^5 -> $y { if $y > 3 { my $n = 'b'; $s ~= $n }; $s ~= $n };
    check 'a string', ($s).join, 'aaaaba';
}
{   # in a sub
    sub f($n) { my $s = 0; for ^$n -> $y { for ^$n -> $x { $s += $x * $y } }; $s };
    check 'in a sub', (f(20), ' ', f(3)).join, '36100 9';
}
{   # an array filled
    my @a; for ^5 -> $y { for ^4 -> $x { @a[$y * 4 + $x] = $x * $y } };
    check 'an array filled', (@a.sum, ' ', @a.elems).join, '60 20';
}
{   # a chain with the name outside
    my $x = 3; my $s = (^10).map(-> $y { $y * $x }).grep(-> $x { $x %% 2 }).sum;
    check 'a chain with the name outside', ($s).join, '60';
}
{   # a loop beside it of the name
    my $s = 0; for ^20 -> $x { $s += $x }; for ^20 -> $y { for ^3 -> $x { $s += $x } };
    check 'a loop beside it of the name', ($s).join, '250';
}
class Looper { has $.k = 2; method f($n) { my $s = 0; for ^$n -> $y { for ^$n -> $x { $s += $x * $y } }; $s * $!k } };
check 'in a method', (Looper.new.f(20)).join, '72200';

if @fail { .say for @fail; say "FAIL"; exit 1 }
say "PASS";
