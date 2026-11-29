# Writes the map-runs-as-it-is-read family: a `map` or `grep` block runs when
# its result is read, one element at a time, whatever the source is and
# whoever reads it.
#
#   rakupp t/siblings/gen/map-as-read.raku    # rewrites ../families/map-runs-as-it-is-read.txt
#
# After changing it, regenerate the references:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo map-runs-as-it-is-read
#
# One probe per reader (the rows). Its lines are the sources. Each line is the
# order in which things ran: `m0` is the map block seeing 0, `g0` a grep
# block, `n0` a second map, `b0` the loop body, `x` a statement between the
# call and the read.

my $setup = 'my @a = 0, 1, 2; my $r = ^3; my $l = (0, 1, 2);'
          ~ ' sub g { gather { take $_ for ^3 } };'
          ~ ' sub t(&c) { my @o; try c(@o); say $! ?? "died: $!.^name()" !! @o.join(" ") };';
my @sources = '(^3)', '$r', '@a', '(0, 1, 2)', '$l', '(0, 1, 2).Seq', 'g()', '@a.keys', '"012".comb', '@a.sort';

# In a reader, X is the source, MAP a map that records `m`, GREP a grep that
# records `g` and BODY a loop body that records `b`.
my %part = MAP  => '.map({ @o.push: "m$_"; $_ })',
           GREP => '.grep({ @o.push: "g$_"; True })',
           BODY => '{ @o.push: "b$_" }';
my @readers =
    # a `for` loop over the call
    'for-map'              => 'for XMAP BODY',
    'for-grep'             => 'for XGREP BODY',
    'for-map-map'          => 'for XMAP.map({ @o.push: "n$_"; $_ }) BODY',
    'for-map-grep'         => 'for XMAPGREP BODY',
    'for-grep-map'         => 'for XGREPMAP BODY',
    'statement-for-map'    => '@o.push("b$_") for XMAP',
    'statement-for-grep'   => '@o.push("b$_") for XGREP',
    'for-map-sub'          => 'for map({ @o.push: "m$_"; $_ }, X) BODY',
    'for-grep-sub'         => 'for grep({ @o.push: "g$_"; True }, X) BODY',
    'for-map-colon'        => 'for X.map: { @o.push: "m$_"; $_ } BODY',
    'for-map-pointy'       => 'for X.map(-> $v { @o.push: "m$v"; $v }) BODY',
    'for-map-two-at-once'  => 'for X.map(-> $v, $w? { @o.push: "m$v"; $v }) BODY',
    'for-map-whatever'     => 'for X.map(*.Int + 1) BODY',
    'for-map-slip'         => 'for X.map({ @o.push: "m$_"; slip $_, $_ }) BODY',
    'for-flatmap'          => 'for X.flatmap({ @o.push: "m$_"; $_ }) BODY',
    'for-two-parameters'   => 'for XMAP -> $v, $w? { @o.push: "b$v" }',
    'for-named-parameter'  => 'for XMAP -> $v { @o.push: "b$v" }',
    'for-last-in-body'     => 'for XMAP { @o.push: "b$_"; last }',
    'for-last-in-block'    => 'for X.map({ @o.push: "m$_"; last if $_ == 1; $_ }) BODY',
    'for-next-in-block'    => 'for X.map({ @o.push: "m$_"; next if $_ == 1; $_ }) BODY',
    # a view of the call, read by a `for`
    'for-map-head'         => 'for XMAP.head(2) BODY',
    'for-map-skip'         => 'for XMAP.skip(1) BODY',
    'for-map-kv'           => 'for XMAP.kv -> $k, $v { @o.push: "b$v" }',
    'for-map-pairs'        => 'for XMAP.pairs { @o.push: "b" ~ .value }',
    'for-map-list'         => 'for XMAP.list BODY',
    'for-map-cache'        => 'for XMAP.cache BODY',
    'for-map-seq'          => 'for XMAP.Seq BODY',
    'for-map-flat'         => 'for XMAP.flat BODY',
    'for-map-squish'       => 'for XMAP.squish BODY',
    'for-map-unique'       => 'for XMAP.unique BODY',
    'for-map-rotor'        => 'for XMAP.rotor(2, :partial) { @o.push: "b$_[0]" }',
    'for-map-batch'        => 'for XMAP.batch(2) { @o.push: "b$_[0]" }',
    'for-lazy-map'         => 'for lazy XMAP BODY',
    # …and the readers that read it all at once
    'for-map-eager'        => 'for XMAP.eager BODY',
    'for-eager-map'        => 'for eager XMAP BODY',
    'for-map-reverse'      => 'for XMAP.reverse BODY',
    'for-map-sort'         => 'for XMAP.sort BODY',
    # held, then read
    'held-then-for'        => 'my $s = XMAP; @o.push: "x"; for $s<> BODY',
    'held-then-list'       => 'my $s = XMAP; @o.push: "x"; for $s.list BODY',
    'bound-then-elems'     => 'my $s := XMAP; @o.push: "x"; $s.elems',
    'returned-then-for'    => 'sub f(\v) { vMAP }; for f(X) BODY',
    'never-read'           => 'my $s = XMAP; @o.push: "x"',
    # the readers that stop early
    'first'                => 'XMAP.first(* == 1)',
    'first-of-grep'        => 'XGREP.first(* == 1)',
    'head-sunk'            => 'XMAP.head(1).sink',
    'index-zero'           => 'XMAP[0]',
    'index-of-grep'        => 'XGREP[1]',
    'pull-one'             => 'my $i = XMAP.iterator; $i.pull-one; @o.push: "x"; $i.pull-one',
    'zip-with-shorter'     => 'for XMAP Z (7, 8) { @o.push: "b$_[0]" }',
    # …and the ones that read to the end
    'assigned-to-array'    => 'my @b = XMAP; @o.push: "x"',
    'elems'                => 'my $n = XMAP.elems; @o.push: "x"',
    'join'                 => 'my $j = XMAP.join; @o.push: "x"',
    'tail'                 => 'XMAP.tail',
    'sunk-statement'       => 'XMAP; @o.push: "x"',
    'sum'                  => 'my $n = X.map({ @o.push: "m$_"; +$_ }).sum; @o.push: "x"',
    'hash-from-map'        => 'my %h = X.map({ @o.push: "m$_"; $_ => 1 }); @o.push: "x"',
    'passed-to-slurpy'     => 'sub f(*@v) { @o.push: "f" }; f(XMAP)',
    'interpolated'         => 'my $t = "{XMAP}"; @o.push: "x"';

my $out = q:to/HEAD/;
    # A `map` or `grep` block runs when its result is read, one element at a
    # time, whatever the source is and whoever reads it: `for @a.map({…})`
    # runs the block and then the body for each element, as
    # `for (^3).map({…})` does, and `.first` or `[0]` runs it only as far as
    # the answer. One probe a reader; its lines are the sources, in the order
    #   (^3)  $r (a Range)  @a  (0, 1, 2)  $l (a List)  (0, 1, 2).Seq
    #   g() (a gather)  @a.keys  "012".comb  @a.sort
    # each as the order things ran in: `m0` the map block seeing 0, `g0` a
    # grep block, `n0` a second map, `b0` the loop body, `x` a statement
    # between the call and the read.
    # GENERALISE-PLAN phase 4. Generated by t/siblings/gen/map-as-read.raku;
    # edit that, not this file.
    HEAD
for @readers -> (:key($name), :value($code)) {
    $out ~= "=== $name\n$setup"
          ~ @sources.map(-> $src { ' t -> @o { ' ~ $code.subst(/MAP|GREP|BODY/, { %part{~$/} }, :g).subst('X', $src, :g) ~ ' };' }).join
          ~ "\n";
}
$*PROGRAM.parent.parent.add('families/map-runs-as-it-is-read.txt').spurt: $out;
say "map-runs-as-it-is-read  {+@readers}";
