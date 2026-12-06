# Regression: a view of a lazy gather reads as far as it is asked. With no
# coroutines (Raku.js, or `-DRAKUPP_HAVE_CORO=0`) a gather grows by re-running
# its block, so reading one WHOLE asks once whether it ends and stops there if
# it does not. Views of a gather (`.head(4)`, `.kv`, `.map`, `.unique`) carry
# the gather's flag, so they were taken for one: their growth step is a single
# element, not a re-run's batch, and printing one showed its first element.
#
#     my \squares = gather { my $n = 0; loop { take $n ** 2; $n++ } };
#     say squares.head(4).List;
#
#     before:  (0)              (in the WebAssembly build only)
#     now:     (0 1 4 9)        (as Rakudo)
#
# The native build, which runs a gather as a coroutine, always answered right;
# this test guards the answer every build must give. Runs clean under Rakudo.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

my \squares = gather { my $n = 0; loop { take $n ** 2; $n++ } };
ck squares.head(4).List, (0, 1, 4, 9), 'an endless gather: .head(4).List';
my $e = gather { my $n = 0; loop { take $n; $n++ } };
ck $e.map(* * 2).head(5).List, (0, 2, 4, 6, 8), '…a map of one, then .head';
my $p = gather { my $n = 0; loop { take $n; $n++ } };
ck $p.head(3).gist, '(0 1 2)', '…another\'s .head(3) printed';

my $l = lazy gather { take 1; take 2; take 3 };
ck $l.head(2).List, (1, 2), 'a lazy gather: .head(2).List';
my $k = lazy gather { take 1; take 2; take 3 };
ck $k.kv.head(4).List, (0, 1, 1, 2), '….kv.head(4)';
my $u = lazy gather { take 1; take 2; take 2; take 3 };
ck $u.unique.head(3).List, (1, 2, 3), '….unique.head(3)';
my $m = lazy gather { take 1; take 2; take 3 };
ck $m.map(* + 10).eager.List, (11, 12, 13), '….map read whole, eagerly';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
