# A reduction over an Int Range is over the range that was written, whatever
# the size of its ends.
#
# Two things went wrong at the edge of int64. A range whose end is a BigInt
# was folded from its first million elements, so `[+] 1..10**30` answered
# 500000500000 and `[max] 1..10**30` answered 1000000. And an end from 9e18
# up, which the range's integer field holds, was read as the mark of an
# endless range, so `[+] 1..(2**63-1)` answered Inf and the range rendered as
# `1..Inf`.
#
# Now such a range carries the ends it was written with, a reduction answers
# `+`, `-`, min and max from them, and a short range near the edge is walked
# element by element. What cannot be answered is refused: a product too large
# to exist, and an operator that would have to visit every element (Rakudo
# walks those without returning, so those checks run on Raku++ only).
# Contract: exit 0 + last line PASS.
my @fail;
sub is-it($got, $want, $what) { @fail.push("$what: got {$got.raku}, want {$want.raku}") unless $got eqv $want }
sub gauss(Int $lo, Int $hi) { ($hi - $lo + 1) * ($lo + $hi) div 2 }

my \N = 10**30;        # past int64: the end is a BigInt
my \M = 2**63 - 1;     # the largest int64, which is also the endless mark
my \L = -2**63;        # the smallest

# `[+]`: Gauss, from the ends
is-it(([+] 1..N), gauss(1, N), '[+] 1..10**30');
is-it(([+] 1..N), 500000000000000000000000000000500000000000000000000000000000, '[+] 1..10**30, the digits');
is-it(([+] 1..10**19), gauss(1, 10**19), '[+] 1..10**19');
is-it(([+] 1..2**63), gauss(1, 2**63), '[+] 1..2**63');
is-it(([+] 1..M), gauss(1, M), '[+] 1..(2**63-1)');
is-it(([+] 1..M), 42535295865117307928310139910543638528, '[+] 1..(2**63-1), the digits');
is-it(([+] 1..(M - 1)), gauss(1, M - 1), '[+] 1..(2**63-2)');
is-it(([+] 1..9000000000000000000), gauss(1, 9000000000000000000), '[+] 1..9e18, where the mark began');
is-it(([+] 1..8999999999999999999), gauss(1, 8999999999999999999), '[+] 1..(9e18 - 1), below it');
is-it(([+] 1..^N), gauss(1, N - 1), 'an excluded BigInt end');
is-it(([+] 1^..N), gauss(2, N), 'an excluded start');
is-it(([+] 1..^M), gauss(1, M - 1), 'an excluded end at the edge');
is-it(([+] 0^..^M), gauss(1, M - 1), 'both excluded');
is-it(([+] -N..N), 0, 'two BigInt ends');
is-it(([+] L..5), gauss(L, 5), 'the smallest int64 as a start');
is-it(([+] (L + 1)..5), gauss(L + 1, 5), 'one above it');
is-it(([+] L..M), L, 'all of int64');
is-it(([+] N..1), 0, 'empty: the identity');
is-it(([+] M..1), 0, 'empty at the edge');
is-it(([+] 1..N).WHAT, Int, 'an Int, not a Num');
is-it(([+] ^N), gauss(0, N - 1), '[+] ^10**30');
is-it(([+] ^M), gauss(0, M - 1), '[+] ^(2**63-1)');
{
    my $n = N;
    is-it(([+] 1..$n), gauss(1, N), 'the end in a variable');
}

# min and max: the ends
is-it(([max] 1..N), N, '[max] 1..10**30');
is-it(([min] 1..N), 1, '[min] 1..10**30');
is-it(([max] 1..^N), N - 1, '[max], an excluded end');
is-it(([min] 1^..N), 2, '[min], an excluded start');
is-it(([max] 1..M), M, '[max] 1..(2**63-1)');
is-it(([max] 1..(M - 1)), M - 1, '[max] 1..(2**63-2)');
is-it(([min] L..5), L, '[min] from the smallest int64');
is-it(([max] L..5), 5, '[max] of the same');

# the methods that answer from the ends
is-it((1..N).sum, gauss(1, N), '.sum, a BigInt end');
is-it((1..M).sum, gauss(1, M), '.sum at the edge');
is-it((1..(M - 1)).sum, gauss(1, M - 1), '.sum below the edge');
is-it((L..5).sum, gauss(L, 5), '.sum from the smallest int64');
is-it((1..M).max, M, '.max');
is-it((1..M).min, 1, '.min');
is-it((L..5).min, L, '.min, the smallest int64');
is-it((1..M).elems, M, '.elems');
is-it((1..(M - 1)).elems, M - 1, '.elems below the edge');
is-it((1..N).elems, N, '.elems, a BigInt end');
is-it((1..M).infinite, False, 'not infinite');
is-it((1..(M - 1)).infinite, False, 'nor below the edge');
is-it((L..5).infinite, False, 'nor from the smallest int64');
is-it((1..Inf).infinite, True, '1..Inf still is');
is-it((1..*).infinite, True, 'and 1..*');
is-it((1..M).raku, '1..9223372036854775807', '.raku');
is-it((1..M).gist, '1..9223372036854775807', '.gist');
is-it((L..5).raku, '-9223372036854775808..5', '.raku, the smallest int64');
is-it((2**63 ~~ 1..M), False, '2**63 is not in 1..(2**63-1)');
is-it((M ~~ 1..M), True, 'its end is');
is-it((M ~~ 1..^M), False, 'unless excluded');
is-it((N ~~ 1..(M - 1)), False, 'nor is 10**30');

# a short range near the edge is walked, element by element
is-it(((M - 2)..M).elems, 3, 'three elements');
is-it(([+] (M - 2)..M), 3 * M - 3, '[+] of them');
is-it(([+] (M - 2)..(M - 1)), 2 * M - 3, '[+] of two, below the edge');
is-it(([+] M..M), M, 'one element');
is-it(([*] (M - 2)..M), (M - 2) * (M - 1) * M, '[*]');
is-it(([-] (M - 2)..M), -M - 1, '[-]');
is-it(([~] (M - 2)..M), '922337203685477580592233720368547758069223372036854775807', '[~]');
is-it(([<] (M - 2)..M), True, '[<]');
is-it(([\+] (M - 2)..M).list, (M - 2, 2 * M - 3, 3 * M - 3), 'the scan form');
is-it(((M - 2)..M).reduce(&[+]), 3 * M - 3, '.reduce(&[+])');
is-it(((M - 2)..M).reduce(&[max]), M, '.reduce(&[max])');
is-it(((M - 2)..M).reduce(* + *), 3 * M - 3, '.reduce with a block');
is-it((reduce &[+], (M - 2)..M), 3 * M - 3, 'reduce &[+]');
is-it((reduce { $^a + $^b }, (M - 2)..M), 3 * M - 3, 'reduce with a block');
is-it(([+] N..N + 2), 3 * N + 3, 'two BigInt ends, three elements');
is-it(([*] N..N + 2), N * (N + 1) * (N + 2), 'their product');
{
    my @seen;
    @seen.push($_) for (M - 2)..M;
    is-it(@seen.List, (M - 2, M - 1, M), 'a for loop up to 2**63-1');
}
{
    # a user's operator is the one called, on a range short enough to walk
    my \near = (M - 2)..M;
    sub infix:<+>($a, $b) { $a max $b }
    is-it(([+] near), M, "a user's infix:<+> folds it");
}

# the reduce as a Callable asks the same question
is-it((&prefix:<[+]>(1..N)), gauss(1, N), '&prefix:<[+]>');
is-it((&prefix:<[max]>(1..M)), M, '&prefix:<[max]>');

# shifted or scaled, the ends move as the Ints they are
is-it(((1..N) + 5).raku, (6..N + 5).raku, '(1..10**30) + 5');
is-it(((1..M) + 5).max, M + 5, '(1..(2**63-1)) + 5');
is-it((5 + (1..N)).max, N + 5, '5 + (1..10**30)');
is-it(((1..M) * 1).max, M, '(1..(2**63-1)) * 1');
is-it((2 * (1..M)).max, 2 * M, '2 * (1..(2**63-1))');
is-it(([+] 1..N, 5).max, N + 5, '[+] 1..10**30, 5 is the shifted range');
is-it(((1..*) + 5).max, Inf, 'an endless range stays endless');
is-it(((L..5).min, (L..5).elems, (L..5).infinite), (L, 6 - L, False), 'the smallest int64 as a start');

# and in numeric context the range is its count, not a prefix's
is-it(+(1..M), M, '+(1..(2**63-1))');
is-it(+(1..N), N, '+(1..10**30)');
is-it(+(1..^N), N - 1, 'an excluded end');
is-it((1..N).Numeric, N, '.Numeric');

# an endless range is still endless
is-it(([+] 1..Inf), Inf, '[+] 1..Inf');
is-it(([+] 1..*), Inf, '[+] 1..*');
is-it(([max] 1..*), Inf, '[max] 1..*');
is-it(([min] 5..Inf), 5, '[min] 5..Inf');
is-it((1..*).sum, Inf, '(1..*).sum');
is-it(([+] -Inf..0), -Inf, '[+] -Inf..0');

# What Rakudo walks without returning: answered from the ends where they
# decide it, refused where they do not.
if $*RAKU.compiler.name eq 'Raku++' {
    sub dies-as(&code, Str $type, $what) {
        my $got = 'nothing';
        { code(); CATCH { default { $got = .^name } } }
        @fail.push("$what: died as $got, want $type") unless $got eq $type;
    }
    is-it((1..N).reduce(&[+]), gauss(1, N), '.reduce(&[+]) over 10**30 elements');
    is-it((reduce &[+], 1..N), gauss(1, N), 'reduce &[+] over them');
    is-it((1..M).reduce(&[max]), M, '.reduce(&[max]) at the edge');
    is-it(([-] 1..N), 2 - gauss(1, N), '[-] 1..10**30');
    is-it(([-] 1..M), 2 - gauss(1, M), '[-] 1..(2**63-1)');
    is-it(([*] -3..N), 0, '[*] over a range that holds 0');
    is-it(([*] L..M), 0, '[*] over all of int64');
    dies-as({ [*] 1..N }, 'X::Numeric::Overflow', '[*] 1..10**30');
    dies-as({ [~] 1..N }, 'X::Cannot::Lazy', '[~] 1..10**30');
    dies-as({ [~] 1..M }, 'X::Cannot::Lazy', '[~] 1..(2**63-1)');
    dies-as({ (1..N).reduce(* + *) }, 'X::Cannot::Lazy', '.reduce with a block over 10**30 elements');
    dies-as({ reduce { $^a + $^b }, 1..N }, 'X::Cannot::Lazy', 'reduce with a block over them');
    dies-as({ sub infix:<+>($a, $b) { $a max $b }; (1..N).reduce(&infix:<+>) }, 'X::Cannot::Lazy',
            "a user's operator over them");
}

if @fail { .say for @fail; say 'FAIL' } else { say 'PASS' }
