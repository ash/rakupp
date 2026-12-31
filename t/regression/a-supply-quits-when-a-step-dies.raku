# Regression: code given to a Supply's combinator died out of the `.tap`, or out
# of the Supplier's `emit`, where it is that Supply's quit. Only `.map`, `.grep`
# and `.do` did quit, and not on a Supplier (src/Builtins.cpp applyTapChain,
# src/SupplySteps.cpp supplyListRuns, 2026-12-30):
#
#     Supply.from-list(3, 1, 2).min({ $_ == 1 ?? die('x') !! $_ })
#         .tap({ .say }, quit => { say "quit: {.message}" });
#     # was: died with x, nothing said; now 3, then quit: x
#
# And `.squish(:with)` of a Supply compared with the last value it had kept, not
# with the one just before.
#
# Expectations checked against Rakudo 2026.12, which says `done` after a list-made
# `.map` has quit; here nothing follows a quit. The siblings are in
# t/siblings/families/a-supply-quits-when-a-step-dies.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub tapped($s, &feed = {;}) {
    my @r;
    $s.tap({ @r.push(.gist) }, done => { @r.push('done') }, quit => { @r.push('quit ' ~ .message) });
    feed();
    CATCH { default { @r.push('THREW ' ~ .message); return @r.join(' ') } }
    @r.join(' ')
}
my &b = { $_ == 1 ?? die('x') !! $_ };

my %want = min => '3 quit x', max => '3 quit x', sort => 'quit x',
           map => '3 quit x', minmax => '3..3 quit x';
for %want.keys.sort -> $m {
    ck tapped(Supply.from-list(3, 1)."$m"(&b)), %want{$m}, "list-made .$m";
    my $p = Supplier.new;
    ck tapped($p.Supply."$m"(&b), { $p.emit($_) for 3, 1, 5; $p.done }), %want{$m}, "a Supplier's .$m";
    ck tapped((supply { emit $_ for 3, 1, 5 })."$m"(&b)), %want{$m}, "a supply block's .$m";
}
sub s { Supply.from-list(3, 1, 2) }
ck tapped(s.unique(as => &b)), '3 quit x', '.unique(:as)';
ck tapped(s.squish(as => &b)), '3 quit x', '.squish(:as)';
ck tapped(s.reduce(-> $a, $b { die 'x' })), 'quit x', '.reduce';
ck tapped(s.produce({ die 'x' if $^b == 2; $^a + $^b })), '3 4 quit x', '.produce';
ck tapped(s.classify({ $_ == 2 ?? die('x') !! 'k' }).map(*.key)), 'k quit x', '.classify';
ck tapped(s.zip(s, with => -> $a, $b { die 'x' if $a == 1; $a + $b })), '6 quit x', '.zip(:with)';
ck tapped(s.min(&b).map(* * 10)), '30 quit x', 'a step after it';
ck tapped(s.min(&b).sort), 'quit x', 'a sort after it has nothing to say';
ck tapped(s.min(&b).head(1)), '3 done', 'a head that had enough before it';

sub f { fail 'boo' }
ck tapped(Supply.from-list(1, f(), 0).sort), 'quit boo', 'a Failure in a sort';
ck tapped(Supply.from-list(1, f(), 0).minmax), '1..1 quit boo', 'a Failure in a minmax';
ck tapped(Supply.from-list(1, f(), 0).min), '1 0 done', '.min passes over one';

my @r;
react { whenever s.min(&b) { @r.push($_); QUIT { default { @r.push('QUIT ' ~ .message) } } } }
ck @r.join(' '), '3 QUIT x', 'a QUIT phaser hears of it';
@r = ();
react { whenever (supply { emit $_ for 3, 1, 5 }).min(&b) { @r.push($_); QUIT { default { @r.push('QUIT ' ~ .message) } } } }
ck @r.join(' '), '3 QUIT x', 'and of a supply block it is over';

my $p = Supplier.new;
my @a; my @b;
$p.Supply.map(&b).tap({ @a.push($_) }, quit => { @a.push('quit') });
$p.Supply.tap({ @b.push($_) });
$p.emit($_) for 3, 1, 5;
ck "@a[] | @b[]", '3 quit | 3 1 5', 'the other taps go on';

ck tapped(Supply.from-list(3, 1, 1, 2).squish(with => { $^a - $^b == 2 })), '3 1 2 done', '.squish(:with) asks of the one before';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
