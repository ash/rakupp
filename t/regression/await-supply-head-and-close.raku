# Regression: two reports from nats.raku about waiting on a supply.
#   #412 `await $supplier.Supply.head` never ended while the source was alive
#   #416 `await supply { …; CLOSE { … } }` never ran the CLOSE phaser
# The siblings are in t/siblings/families (waiting-on-a-supply-waits-for-its-own-tap,
# a-supply-block-s-close-runs-whoever-reads-it).

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

# each wait is bounded, so that one that hangs fails instead
sub soon(&code) {
    my $p = start { code() };
    await Promise.anyof($p, Promise.in(20));
    $p.status ~~ Kept ?? $p.result !! "no answer: {$p.status}"
}

my $in = Supplier.new;
my $stop = False;
my $feed = start { until $stop { sleep .01; $in.emit: 1 } }
ck soon({ await $in.Supply.head }), 1, 'await .head of a live supply';
ck soon({ $in.Supply.map(* + 1).head(3).wait }), 2, '.wait for .head(3) after a .map';
my $n = 0;
my $endless = supply { whenever $in.Supply { emit ++$n }; CLOSE { $n = -1 } };
ck soon({ await $endless.head(4) }), 4, 'await .head of a block that does not end';
ck $n, -1, '…whose CLOSE has run';
$stop = True;
await $feed;

my @log;
my $s = supply { whenever Promise.in(.01) { emit 5; done }; CLOSE { @log.push: 'closed' } };
ck (await $s), 5, 'await a block that calls done';
ck @log.elems, 1, '…and its CLOSE ran, once';
ck $s.list.List, (5,), '.list of it';
ck @log.elems, 2, '…ran it too';
ck (await supply { emit 1; CLOSE { @log.push: 'end' } }), 1, 'a block that just ends';
ck @log.tail, 'end', '…runs it as well';
try await supply { whenever Promise.in(.01) { die 'oops' }; CLOSE { @log.push: 'died' } };
ck $!.message, 'oops', 'a die in a whenever is thrown';
ck @log.tail, 'died', '…after CLOSE';

say $fails ?? "FAIL ($fails)" !! "PASS";
exit $fails ?? 1 !! 0;
