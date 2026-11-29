# Regression (GENERALISE-PLAN phase 4, the opt-out list: "Seq streaming and the
# 1,000,000 drain cap"). Two rules that used to hold for the members that had
# asked for them, and now hold unless a member says otherwise.
#
# 1. A Seq made of a list reads that list when it is read itself. `.map` and
#    `.grep` did; `.unique`, `.squish`, `.repeated`, `.toggle`, `.produce`,
#    `.head(*-1)`, `.slice`, `Z`, `X` and the routine forms read their source
#    whole first, so `for $src.unique {…}` ran the source to its end before the
#    first iteration, and `.kv`, `.pairs`, `.flat` and `.rotor` streamed over
#    some kinds of source and not others.
#
# 2. Whatever reads a list whole reads all of it. A gather read by `.Set`,
#    `∈`, a slurpy parameter, a hyper operator or string interpolation stopped
#    at 1,000,000 elements without a word, an endless Range handed 10,000 to
#    any method without an arm for it, and `[1..1_000_010]` was one element.
#
# Runs clean under Rakudo too (a few seconds there: it makes a million elements
# six times). The families t/siblings/families/seq-producer-reads-as-it-goes.txt
# and seq-read-to-its-end.txt hold the full tables.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}
my @o;
sub order(&c) { @o = (); c(); @o.join(' ') }
my @a = 0, 1, 2;
my &b = { @o.push: "b$_" };
class It does Iterator { has $.i = 0; method pull-one { return IterationEnd if $!i > 2; @o.push: "s$!i"; $!i++ } }

# ---- a view reads its source as it is read, whatever produces the source
for 'a map over an Array'  => { @a.map({ @o.push: "s$_"; $_ }) },
    'a map over a Range'   => { (^3).map({ @o.push: "s$_"; $_ }) },
    'a grep over a List'   => { (0, 1, 2).grep({ @o.push: "s$_"; True }) },
    'a gather'             => { gather { for ^3 { @o.push: "s$_"; take $_ } } },
    'a Seq over an Iterator' => { Seq.new(It.new) },
    'an endless map that ends itself' => { (0..*).map({ last if $_ > 2; @o.push: "s$_"; $_ }) }
    -> (:key($name), :value(&src)) {
    ck order({ for src().unique { b($_) } }),            's0 b0 s1 b1 s2 b2', "$name: .unique";
    ck order({ for src().squish { b($_) } }),            's0 b0 s1 b1 s2 b2', "$name: .squish";
    ck order({ for src().toggle(* < 5) { b($_) } }),     's0 b0 s1 b1 s2 b2', "$name: .toggle";
    ck order({ for src().values { b($_) } }),            's0 b0 s1 b1 s2 b2', "$name: .values";
    ck order({ for src().kv -> $k, $v { b($v) } }),      's0 b0 s1 b1 s2 b2', "$name: .kv";
    ck order({ for src().flat { b($_) } }),              's0 b0 s1 b1 s2 b2', "$name: .flat";
    ck order({ for src().head(2) { b($_) } }),           's0 b0 s1 b1',       "$name: .head(2)";
    ck order({ for src().head(*-1) { b($_) } }),         's0 s1 b0 s2 b1',    "$name: .head(*-1)";
    ck order({ for src().slice(0, 1) { b($_) } }),       's0 b0 s1 b1',       "$name: .slice";
    ck order({ for src().grep(Int) { b($_) } }),         's0 b0 s1 b1 s2 b2', "$name: .grep(Int)";
    ck order({ for src().grep(* >= 0, :k) { b($_) } }),  's0 b0 s1 b1 s2 b2', "$name: .grep(:k)";
    ck order({ for src().map(-> $v, $w? { $v }) { b($_) } }), 's0 s1 b0 s2 b2', "$name: .map, two at a time";
    ck order({ for src().flatmap({ $_, $_ }) { b($_) } }), 's0 b0 b0 s1 b1 b1 s2 b2 b2', "$name: .flatmap";
    ck order({ for src() Z (7, 8, 9) { b($_[0]) } }),    's0 b0 s1 b1 s2 b2', "$name: Z";
    ck order({ for src() Z (7, 8) { b($_[0]) } }),       's0 b0 s1 b1 s2',    "$name: Z reads every side before it ends";
    ck order({ for src() X (7, 8) { b($_[0]) } }),       's0 b0 s1 b0 b1 s2 b1 b2 b2', "$name: X reads its left side one ahead";
    ck order({ for unique(src()) { b($_) } }),           's0 b0 s1 b1 s2 b2', "$name: unique()";
    ck order({ for head(2, src()) { b($_) } }),          's0 b0 s1 b1',       "$name: head()";
    ck order({ first(* == 1, src()) }),                  's0 s1',             "$name: first()";
    ck order({ for src().unique.head(2) { b($_) } }),    's0 b0 s1 b1',       "$name: a view of a view";
    ck order({ src().squish[1] }),                       's0 s1',             "$name: an index reads that far";
    ck order({ my $s = src().unique; @o.push: 'x'; for $s<> { b($_) } }), 'x s0 b0 s1 b1 s2 b2', "$name: held, then read";
    # (a view of a lazy list is lazy, and an Array assigned one reads nothing yet)
    ck order({ my @c = src().unique; @o.push: 'x' }), $name.starts-with('an endless') ?? 'x' !! 's0 s1 s2 x',
       "$name: list assignment reads it whole, unless it is lazy";
}

# ---- the callbacks of a view run as it is read, over a plain list too
ck order({ for @a.unique(:as({ @o.push: "c$_"; $_ })) { b($_) } }), 'c0 b0 c1 b1 c2 b2', '.unique(:as)';
ck order({ for @a.squish(:with({ @o.push: "c$^a$^b"; $^a == $^b })) { b($_) } }), 'b0 c01 b1 c12 b2', '.squish(:with)';
ck order({ for @a.toggle({ @o.push: "c$_"; $_ < 5 }) { b($_) } }), 'c0 b0 c1 b1 c2 b2', '.toggle';
ck order({ for @a.toggle(:off, { @o.push: "c$_"; $_ > 0 }) { b($_) } }), 'c0 c1 b1 b2', '.toggle(:off)';
ck order({ for @a.produce({ @o.push: "c$^a$^b"; $^a + $^b }) { b($_) } }), 'c01 b0 c12 b1 b3', '.produce runs one ahead';
ck (2, 3, 4, 5).produce({ last if $^a > 7; $^a + $^b }).List, (2, 5), '…so `last` drops the value it was called with';
ck (1, 2, 2, 3, 3, 3).repeated.List, (2, 3, 3), '.repeated';
ck (1, 1, 2, 2, 1).squish.List, (1, 2, 1), '.squish';
ck (<a b c d e>).toggle(* ne 'c', * eq 'e').List, <a b e>, '.toggle with two conditions';
ck (1, 2, 3).unique.WHAT, Seq, '.unique of a List is a Seq';

# ---- over an endless source
ck (1..*).toggle(* <= 20_000).elems, 20_000, 'a toggle over an endless Range ends where it says';
ck (1..*).unique.head(3).List, (1, 2, 3), '.unique of an endless Range';
ck (1..*).produce(&[+]).head(4).List, (1, 3, 6, 10), '.produce of one';
ck (1..*).squish[12_000], 12_001, '.squish of one, indexed';
ck ((1..*) Z (1..*).map(* * 2)).head(2).List, ((1, 2), (2, 4)), 'Z of two endless sides';
{
    sub grep-div(@v, $n) { gather for @v { take $_ if $_ %% $n } }
    my \evens = grep-div((1 ... *), 2);
    ck grep-div(evens, 3)[^4].List, (6, 12, 18, 24), 'an endless gather bound to an @ parameter is not read there';
}

# ---- read to the end: ten more than the million a reader used to stop at
my \N = 1_000_010;
sub g { gather { take $_ for 1..N } }
ck g().Set.elems, N, 'a Set of a gather';
ck (N ∈ g()), True, '∈ a gather';
ck (g()».succ).elems, N, 'a hyper method call over one';
ck (sub (*@v) { +@v })(g()), N, 'a slurpy parameter';
ck "{g()}".chars, 6_888_975, 'interpolated';
ck g().pick(*).elems, N, '.pick(*) of one';
ck [1..N].elems, N, 'a Range of that many in an array composer';
ck [1^..5].elems, 4, '…and one that leaves its first element out';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
