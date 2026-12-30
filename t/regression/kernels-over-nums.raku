# Regression: shapes of numerical loop that the loop kernels refused, so each
# ran statement by statement (docs/dev/plans/NUMERIC-KERNELS-PLAN.md, N3):
# an array of Nums filled by `.push`, a hash of Nums, rows of Nums, a sieve
# storing False, `rand`, `my num @m[R;C]`, `my Num $x` in the body. `[+]`,
# `[min]` and `[max]` now fold as `.sum`, `.min` and `.max` do, and `».log`,
# `».floor` and their like are hyper kernels.
#
# What could go wrong, and is checked here:
#   - a kernel that gives up late puts back every element it wrote, a Num, a
#     Bool or a hole, and the loop then runs again from its start;
#   - …and draws the same random numbers again: `srand` stays reproducible;
#   - an Int `+=` on an element that is a Num must not add to the Num's bits.
#
# Wrong answers fixed on the way: `[max] 0, 0e0, 0.0` was 0.0 and is 0 (the
# first of equals), `0e0 max -0e0` was -0e0, `[+] (-0e0,)` was 0e0, and a
# `my num @a`'s `.max` was NaN whenever it held one.
#
# Contract: exit 0 + last line PASS. Passes under both engines (Rakudo 2026.12).

my $fails = 0;
sub check(Str $desc, $got, $want) {
    if $got.raku eq $want.raku { say "ok - $desc" }
    else { $fails++; say "not ok - $desc: got {$got.raku.substr(0, 90)}, want {$want.raku.substr(0, 90)}" }
}
constant LATE = 9223372036854775807;   # an Int variable leaves int64 at i > 40: the kernel gives up there

# --- a late end puts everything back -------------------------------------------

{
    my @a; @a.push($_ * 1e0) for ^50;
    my $k = 0;
    for ^50 -> $i { @a[$i] += 1e0; @a[$i] *= 2e0; @a[$i]--; @a.push($i * 1e0); $k = LATE + $i - 40 }
    check 'pushed Nums', (@a[0], @a[49], @a.elems, $k), (1e0, 99e0, 100, LATE + 9);
}
{
    my @a = (^50).map(* * 1e0);
    my $k = 0;
    for ^50 -> $i { @a[$i] = @a[$i] / 2e0; @a[$i]++; $k = LATE + $i - 40 }
    check 'Nums in words', (@a[0], @a[49]), (1e0, 25.5e0);
}
{
    my @b = True xx 50;
    my $k = 0;
    for ^50 -> $i { @b[$i] = !@b[$i]; $k = LATE + $i - 40 }
    check 'Bools', (@b.sum, @b[0], @b[49]), (0, False, False);
}
{
    my %h = a => 1e0;
    my $k = 0;
    for ^50 -> $i { %h{$i % 5} += 0.5e0; %h<a> *= 1.5e0 if $i < 2; $k = LATE + $i - 40 }
    check 'a hash of Nums', (%h.elems, %h<0>, %h<a>), (6, 5e0, 2.25e0);
}
{
    my num @m[40;30];
    my $k = 0;
    for ^40 -> $i { for ^30 -> $j { @m[$i;$j] += 1e0 + $j; $k = LATE + $i * $j - 1100 } }
    my $s = 0e0;
    for ^40 -> $i { for ^30 -> $j { $s += @m[$i;$j] } }
    check 'a shaped array', $s, 18600e0;
}

# --- elements of other kinds among them ------------------------------------------

{
    my @a = 1, 2, 3e0, True, "4";
    for ^5 -> $i { @a[$i] += 1 }
    check 'an Int += on a Num, a Bool and a Str', @a.List, (2, 3, 4e0, 2, 5);
    my @q; @q[3] = 1e0;
    for ^4 -> $i { @q[$i] += 2 }
    check '…and on holes before a Num', @q.List, (2, 2, 2, 3e0);
}
{
    my @g = [1e0, 2e0], [3e0, 4e0];
    my @row := @g[0];
    my $t = 0e0;
    for ^4 -> $i { @row[$i % 2] += 1e0; $t += @g[0][$i % 2] }
    check 'a row read while another name stores into it', ($t, @g[0][0], @g[0][1]), (12e0, 3e0, 4e0);
}
{
    my @a = (^60).map(-> $i { [ (^60).map(-> $j { ($i * $j % 7) * 0.5e0 }) ] });
    my ($by-loop, $by-list) = 0e0, 0e0;
    for ^60 -> $i { for ^60 -> $k { $by-loop += @a[$i][$k] * @a[$k][$i] } }
    $by-list = [+] (^60).map(-> $i { [+] (^60).map(-> $k { @a[$i][$k] * @a[$k][$i] }) });
    check 'a product of rows of Nums', $by-loop, $by-list;
}

# --- min, max and the reductions ------------------------------------------------

{
    my @n = 3e0, -1e0, 7e0, 7e0, 0e0;
    check 'the folds of Nums', (([+] @n), ([max] @n), ([min] @n), @n.max, @n.min), (16e0, 7e0, -1e0, 7e0, -1e0);
    check 'the first of equals', (([max] 0, 0e0, 0.0), ([min] 0.0, 0e0, 0), (0e0 max -0e0), (0 max 0e0)), (0, 0.0, 0e0, 0e0);
    check 'a lone -0e0', (([+] (-0e0,)), (-0e0,).sum), (-0e0, 0e0);
    my num @p = 3e0, NaN, 2e0;
    check 'a native array with a NaN', (@p.max, @p.min), (3e0, 2e0);
    check 'a boxed one', ([3e0, NaN, 2e0].max, [3e0, NaN, 2e0].min), (NaN, 2e0);
    my @big = 2 ** 62, 2 ** 62, 5;
    check 'a sum past a word', ([+] @big), 2 ** 63 + 5;
}

# --- rand ------------------------------------------------------------------------

{
    my $bad = 0;
    for ^2000 { my $x = rand; $bad++ unless 0 <= $x < 1; my $y = 6.rand.Int; $bad++ unless 0 <= $y <= 5 }
    check 'the range rand draws from', $bad, 0;
}
# (Rakudo 2026.12 does not repeat a sequence after `srand`, so these are Raku++'s)
if $*RAKU.compiler.name ne 'rakudo' {
    srand(42); my @loop; for ^20 { @loop.push(rand) }
    srand(42); my @one = rand, rand, rand, rand;
    check 'a loop draws what statements draw', @loop[^4].List, @one.List;

    srand(7); my $big = 1; for 1 .. 70 { $big *= 2 + 3.rand.Int }; my $after = rand;
    srand(7); my $n = 0; for 1 .. 70 { $n += 3.rand.Int }
    check 'a loop that gave up has drawn once', $after, rand;

    srand(3); my @a = 0 xx 9; for ^40 { @a[9.rand.Int] = 1 + 5.rand.Int }
    srand(3); my @b = 0 xx 9; for ^40 { my $i = 9.rand.Int; my $v = 1 + 5.rand.Int; @b[$i] = $v }
    check 'the subscript draws before the value', @a.List, @b.List;

    srand(5); my @m = (^100).map({ rand });
    srand(5); my @l; for ^100 { @l.push(rand) }
    check 'a map draws as a loop does', @m.List, @l.List;
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
