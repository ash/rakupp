# Regression (GENERALISE-PLAN phase 4, "the source is lazy"): a `map` or `grep`
# block runs when its result is READ, whatever the source and whoever reads.
# It ran where the call stood for every source but four shapes: a literal
# Range under `for`, a map under `.first`/`.head`, a routine's last statement,
# and a block that `return`s. `for @a.map({…}) {…}` printed `m0 m1 m2 b0 b1 b2`
# where Rakudo prints `m0 b0 m1 b1 m2 b2`, and `my $s = @a.map({…})` ran the
# block before anything read `$s`.
#
# The second half checks the readers that want the whole list: each used to be
# handed one that was all there, and now has to ask for it.
#
# Runs clean under Rakudo too. The families t/siblings/families/
# map-runs-as-it-is-read.txt and map-result-readers.txt hold the full tables.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}
sub order(&c) { my @o; c(@o); @o.join(' ') }

my @a = 0, 1, 2;
my $r = ^3;
my $l = (0, 1, 2);
sub g { gather { take $_ for ^3 } }

# ---- the block runs as the loop reads, for every source
for '(^3)' => { (^3) }, '$r' => { $r }, '@a' => { @a }, 'a List' => { (0, 1, 2) }, '$l' => { $l },
    'a Seq' => { (0, 1, 2).Seq }, 'a gather' => { g() }, '.keys' => { @a.keys }, '.sort' => { @a.sort } -> (:key($name), :value(&src)) {
    ck order(-> @o { for src().map({ @o.push: "m$_"; $_ }) { @o.push: "b$_" } }),
       'm0 b0 m1 b1 m2 b2', "for {$name}.map";
    ck order(-> @o { for src().grep({ @o.push: "g$_"; True }) { @o.push: "b$_" } }),
       'g0 b0 g1 b1 g2 b2', "for {$name}.grep";
}
ck order(-> @o { @o.push("b$_") for @a.map({ @o.push: "m$_"; $_ }) }), 'm0 b0 m1 b1 m2 b2', 'a statement-modifier for';
ck order(-> @o { for map({ @o.push: "m$_"; $_ }, @a) { @o.push: "b$_" } }), 'm0 b0 m1 b1 m2 b2', 'the sub form, an Array';
ck order(-> @o { for map({ @o.push: "m$_"; $_ }, (0, 1, 2)) { @o.push: "b$_" } }), 'm0 b0 m1 b1 m2 b2', 'the sub form, a List';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).map({ @o.push: "n$_"; $_ }) { @o.push: "b$_" } }),
   'm0 n0 b0 m1 n1 b1 m2 n2 b2', 'a map of a map';
ck order(-> @o { for @a.map(-> $v, $w? { @o.push: "m$v"; $v }) { @o.push: "b$_" } }), 'm0 b0 m2 b2', 'two at a time';
ck order(-> @o { for @a.map({ @o.push: "m$_"; slip $_, $_ }) { @o.push: "b$_" } }), 'm0 b0 b0 m1 b1 b1 m2 b2 b2', 'a Slip';
ck order(-> @o { for @a.flatmap({ @o.push: "m$_"; $_ }) { @o.push: "b$_" } }), 'm0 b0 m1 b1 m2 b2', 'flatmap';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }) { @o.push: "b$_"; last } }), 'm0 b0', 'last in the body stops the map';

# ---- the views of a map read as they go
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).head(2) { @o.push: "b$_" } }), 'm0 b0 m1 b1', '.head';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).skip(1) { @o.push: "b$_" } }), 'm0 m1 b1 m2 b2', '.skip';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).kv -> $k, $v { @o.push: "b$v" } }), 'm0 b0 m1 b1 m2 b2', '.kv';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).pairs { @o.push: "b" ~ .value } }), 'm0 b0 m1 b1 m2 b2', '.pairs';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).list { @o.push: "b$_" } }), 'm0 b0 m1 b1 m2 b2', '.list';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).cache { @o.push: "b$_" } }), 'm0 b0 m1 b1 m2 b2', '.cache';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).flat { @o.push: "b$_" } }), 'm0 b0 m1 b1 m2 b2', '.flat';
ck order(-> @o { for @a.map({ @o.push: "m$_"; $_ }).rotor(2, :partial) { @o.push: "b$_[0]" } }), 'm0 m1 b0 m2 b2', '.rotor';

# ---- held, and read later, or never
ck order(-> @o { my $s = @a.map({ @o.push: "m$_"; $_ }); @o.push: 'x'; for $s<> { @o.push: "b$_" } }),
   'x m0 b0 m1 b1 m2 b2', 'held in a variable, then looped over';
ck order(-> @o { my $s = @a.map({ @o.push: "m$_"; $_ }); @o.push: 'x'; for $s.list { @o.push: "b$_" } }),
   'x m0 b0 m1 b1 m2 b2', '…through .list';
ck order(-> @o { my $s = @a.map({ @o.push: "m$_"; $_ }); @o.push: 'x' }), 'x', 'never read: the block never runs';
ck order(-> @o { sub f(\v) { v.map({ @o.push: "m$_"; $_ }) }; for f(@a) { @o.push: "b$_" } }),
   'm0 b0 m1 b1 m2 b2', 'returned by a routine';

# ---- the readers that stop early run the block that far
ck order(-> @o { @a.map({ @o.push: "m$_"; $_ }).first(* == 1) }), 'm0 m1', '.first';
ck order(-> @o { @a.map({ @o.push: "m$_"; $_ })[0] }), 'm0', '[0]';
ck order(-> @o { @a.grep({ @o.push: "g$_"; True })[1] }), 'g0 g1', '[1] of a grep';
ck order(-> @o { my $i = @a.map({ @o.push: "m$_"; $_ }).iterator; $i.pull-one; @o.push: 'x'; $i.pull-one }),
   'm0 x m1', 'an iterator';

# ---- the readers that want it all get it all
ck order(-> @o { my @b = @a.map({ @o.push: "m$_"; $_ }); @o.push: 'x' }), 'm0 m1 m2 x', 'list assignment';
ck order(-> @o { @a.map({ @o.push: "m$_"; $_ }); @o.push: 'x' }), 'm0 m1 m2 x', 'a sunk statement';
ck order(-> @o { (0, 1, 2).map({ @o.push: "m$_"; $_ }); (0, 1, 2).map({ @o.push: "n$_"; $_ }); @o.push: 'x' }),
   'm0 m1 m2 n0 n1 n2 x', 'two sunk statements in a row';
ck order(-> @o { @a.grep({ @o.push: "g$_"; True }); @o.push: 'x' }), 'g0 g1 g2 x', 'a sunk grep';
ck order(-> @o { sub f(*@v) { @o.push: 'f' }; f(@a.map({ @o.push: "m$_"; $_ })) }), 'm0 m1 m2 f', 'a slurpy parameter';
{
    my @f = <c a b>;
    @f = @f.grep({ $_ ne 'a' });
    ck @f, [<c b>], 'an array assigned a grep of itself';
    @f = @f.map({ $_ ~ '!' });
    ck @f, [<c! b!>], '…and a map of itself';
    my @n = 1, 2, 3;
    @n.map({ $_++ });
    ck @n, [2, 3, 4], 'a sunk map writes the elements through $_';
    ck (1 .. 16).grep({ last if $_ %% 5; $_ %% 2 }).join('|'), '2|4', 'last in a grep ends it for every reader';
    ck (^3_000_000).grep(* == 2_999_999).elems, 1, 'a grep that matches once in three million';
    ck @n.map(* + 1).skip(*-1).List, (5,), '.skip(*-1)';
    ck @n.map(* + 1).AT-POS(1), 4, '.AT-POS';
    ck @n.map(* + 1).Slip.raku, 'slip(3, 4, 5)', '.Slip';
    ck (1, 2).map({ (10, 20).map(* + $_).Slip }).List, (11, 21, 12, 22), 'a Slip of a map, spread by a map';
    ck ((1, 2, 3).map(* + 1)».succ).List, (3, 4, 5), 'a hyper method call';
    sub postfix:<!!>($n) { $n * 2 }
    ck (@n.map({ $_ })»!!).List, (4, 6, 8), 'a hyper postfix';
    sub plus(+@v) { @v }
    ck plus((1, 2, 3).grep({ $_ })).WHAT, List, '+@a makes a List of it';
    sub unpack([$p?, *@r]) { "$p|@r[]" }
    ck unpack(@n.grep(* > 2)), '3|4', 'a sub-signature unpacks it';
    my @ro = sub (*@c) { my @ret = @c.map: { $_ }; @ret[0] ~= '!'; @ret }('a', 'b');
    ck @ro, ['a!', 'b'], 'an array assigned a map holds containers of its own';
    my @seen;
    Supply.from-list(flat(1 .. 3, 'a' .. 'c')).grep(Int).tap({ @seen.push: $_ });
    ck @seen, [1, 2, 3], 'Supply.grep with a type';
    ck @n.map(* + 1).is-lazy, False, 'a map over a list is not lazy';
    { my $i = 0; my $s = @n.map(* + 1); my $v = $s[$i++]; ck "$v $i", '3 1', 'an index into a held map is evaluated once' }
    { constant @w = (^4).map: { $_ * 2 }; my $i = 0; my $v = @w[$i++ % @w.elems]; ck "$v $i", '0 1', '…and into a constant list made of one' }
    ck (@n.map(* + 1) cmp (3, 4, 5)), Same, 'cmp reads it';
    ck (10, 20, 30, 40, 50, 60)[@n.map(* + 1)].List, (40, 50, 60), 'a slice by a map';
    ck (10, 20, 30)[(1, 5).map({ $_ })].List, (20, Nil), '…which is no lazy index: a missing element is Nil';
    multi at(@x where @x ~~ List:D) { @x.^name }
    ck at((1, 2).map({ $_ })), 'List', 'an @ parameter binds the List of it';
    ck (await (^3).map: -> $w { start { $w * 2 } }).List, (0, 2, 4), 'await takes a map of Promises';
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
