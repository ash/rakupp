# `.say for @a` over `my @a = lazy 1..3` did nothing, nor did a statement loop
# over an `@v` parameter given a Seq that was held in a variable. The block form
# read the list but lost a write through `$_`. And an `@` parameter of a loop, or
# one with a Seq for its default, could be read only once.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
my @a = lazy 1..3;
my @seen;
@seen.push($_) for @a;
check 'a lazy array', @seen, [1, 2, 3];
my @b = lazy 1..3;
$_ *= 2 for @b;
check 'a write in the statement form', @b[0, 1, 2].List, (2, 4, 6);
my @c = lazy 1..3;
for @c { $_ *= 2 }
check 'a write in the block form', @c[0, 1, 2].List, (2, 4, 6);
sub total(@v) { my $n = 0; $n += $_ for @v; $n += $_ for @v; $n }
my $seq = (3, 4).map(* + 1);
check 'a parameter', total($seq), 18;
my @order;
my @m := (1..2).map({ @order.push("m$_"); $_ }).list;
@order.push("g$_") for @m;
check 'one value a turn', @order, [<m1 g1 m2 g2>];

for 'a', (1, 2, 3).map(* + 1) -> $h, @k {
    check 'a loop parameter', (total(@k), @k.^name), (18, 'List');
    my $n = 0; $n += $_ for @k; $n += $_ for @k;
    check 'read twice', $n, 18;
}
sub dflt(@v = (1, 2).map(* + 1)) { my $n = 0; $n += $_ for @v; $n += $_ for @v; $n }
check 'a default', dflt, 10;

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
