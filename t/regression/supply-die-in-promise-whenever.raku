# Regression: a `die` in a supply block's whenever over a Promise breaks
# the await of that supply every time, not most of the time.
#
# `await supply { whenever Promise.in(.001) { die 'B' } }` was Kept about
# once in 150 runs (RakuLaws S17-promise/failures.raku, "starts that wait on
# a supply that dies"). The dying delivery sets the supply's `done` before
# it tells the quit handler, and the drain behind `await` stopped waiting on
# `done`, so now and then it read "finished, no quit" first. The drain now
# waits out a delivery still running (drainSupplyBlock, BuiltinsSupply.cpp).
# 300 rounds of a hundred starts: the old build failed within 40 rounds.

my $bad = 0;
for ^300 -> $round {
    my @all = (^100).map: -> $i { start { await supply { whenever Promise.in(.001) { $i %% 2 ?? die('B') !! done } } } };
    try { await @all };
    await Promise.allof(@all);
    for @all.kv -> $i, $p {
        next if $p.status === ($i %% 2 ?? Broken !! Kept);
        $bad++;
        say "FAIL: round $round, start $i is {$p.status}";
    }
    last if $bad;
}
exit 1 if $bad;
say 'PASS';
