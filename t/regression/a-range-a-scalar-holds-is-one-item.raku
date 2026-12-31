# Regression: a Range in a `$` was read as its elements: `[+] $r`, `flat 0, $r`,
# `@w[@o[0]]`, `$r Z …`, and compiled `my @a = $r` too. Itemizing covered an
# Array and a Hash only (src/Value.h itemizeScalar and elementItem, 2026-12-30).
# A `$!x` read handed out no item, an array's either. And `@w[$_] = 7, 8` with a
# list in `$_` put it all into one element (listNamed; compiled, keyMayHoldList).
#
# Every line here compiles natively, so the binary runs the fixed code.
# Expectations checked against Rakudo 2026.12.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub elems-of($r) { my @a = $r; @a.elems }
sub turns($r) { my $n = 0; for $r { $n++ }; $n }
sub at($r) { my @w = 0, 1, 2, 3, 4, 5; @w[$r] = 9; @w.join(' ') }
class A {
    has $.r = 1..3;
    has $.l = [1, 2, 3];
    method r-elems { my @a = $!r; @a.elems }
    method l-elems { my @a = $!l; @a.elems }
    method r-turns { my $n = 0; for $!r { $n++ }; $n }
}
ck elems-of(1..3), '1', 'a parameter';
ck turns(1..3), '1', 'a parameter, in a for';
ck at(1..3), '0 1 2 9 4 5', 'a parameter, as a key to store at';
ck A.new.r-elems, '1', 'an attribute';
ck A.new.l-elems, '1', 'an attribute with an array';
ck A.new.r-turns, '1', 'an attribute, in a for';
my @o = 1..3, 7;
my %h = r => 1..3;
my @e = @o[0];
my @v = %h<r>;
ck @e.elems, '1', 'an element';
ck @v.elems, '1', 'a value of a hash';
my @w = 0, 1, 2, 3, 4, 5;
ck @w[@o[0]].join(' '), '3', 'an element, as a key';
ck @w[%h<r>].join(' '), '3', 'a value of a hash, as a key';
my $r = 1..3;
ck ([+] $r), '3', 'a reduction';
ck ($r Z 7..9).elems, '1', 'Z';
ck ($r X 1..2).elems, '2', 'X';
my $x = [1, 2];
ck ($x xx 2).flat.elems, '4', 'xx repeats the value';
if 1..3 -> $p { my @a = $p; ck @a.elems, '1', 'a pointy if' }

for 1..2, 3..4 { @w[$_] = 7, 8 }
ck @w.join(' '), '0 7 8 7 8 5', 'a slice named by the topic';
my \k = 1..2;
@w[k] = 1, 2;
ck @w.join(' '), '0 1 2 7 8 5', 'a slice named by a sigilless name';
my $q := 3..4;
@w[$q] = 3, 4;
ck @w.join(' '), '0 1 2 3 4 5', 'a slice named by a bound name';
for 1, 2 { @w[$_] = $_ * 10 }
ck @w.join(' '), '0 10 20 3 4 5', 'one element, as ever';

say $fails ?? "$fails FAILED" !! 'PASS';
exit $fails ?? 1 !! 0;
