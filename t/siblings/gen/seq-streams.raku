# Writes the seq-producer-reads-as-it-goes family: a method, routine or
# operator that answers a Seq reads its source when the Seq is read, one
# element at a time, whatever produces the source.
#
#   rakupp t/siblings/gen/seq-streams.raku    # rewrites ../families/seq-producer-reads-as-it-goes.txt
#
# After changing it, regenerate the references:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo seq-producer-reads-as-it-goes
#
# One probe per producer (the rows). Its lines are the sources. Each line is
# the order in which things ran: `s0` is the source producing 0, `b…` the loop
# body with what it was handed, `c0` a callback of the producer seeing 0, `x`
# a statement between two reads.

my $setup = 'my @a = 0, 1, 2;'
          ~ ' sub t(&c) { my @o; try c(@o); say $! ?? "died: $!.^name()" !! @o.join(" ") };'
          ~ ' class It does Iterator { has @.o; has $.i = 0; method pull-one { return IterationEnd if $!i > 2; @!o.push: "s$!i"; $!i++ } };';
my @sources =
    '@a.map({ @o.push: "s$_"; $_ })',
    '(^3).map({ @o.push: "s$_"; $_ })',
    '(0, 1, 2).grep({ @o.push: "s$_"; True })',
    '(gather { for ^3 { @o.push: "s$_"; take $_ } })',
    'Seq.new(It.new(:@o))',
    '(0..*).map({ last if $_ > 2; @o.push: "s$_"; $_ })';

# In a producer, SRC is the source and BODY a loop body that records what it
# was handed.
my $body = '{ @o.push: "b" ~ .gist }';
my @producers =
    # methods that answer a Seq of the same elements, or of some of them
    'values'            => 'for SRC.values BODY',
    'Seq'               => 'for SRC.Seq BODY',
    'lazy'              => 'for SRC.lazy BODY',
    'lazy-prefix'       => 'for lazy SRC BODY',
    'cache'             => 'for SRC.cache BODY',
    'list'              => 'for SRC.list BODY',
    'List'              => 'for SRC.List BODY',
    'Slip'              => 'for SRC.Slip BODY',
    'slip-prefix'       => 'for |SRC BODY',
    'head'              => 'for SRC.head(2) BODY',
    'head-all-but'      => 'for SRC.head(*-1) BODY',
    'skip'              => 'for SRC.skip(1) BODY',
    'skip-head'         => 'for SRC.skip(1).head(1) BODY',
    'slice'             => 'for SRC.slice(0, 1) BODY',
    'unique'            => 'for SRC.unique BODY',
    'unique-as'         => 'for SRC.unique(:as({ @o.push: "c$_"; $_ })) BODY',
    'unique-with'       => 'for SRC.unique(:with({ @o.push: "c$^a$^b"; $^a == $^b })) BODY',
    'squish'            => 'for SRC.squish BODY',
    'squish-as'         => 'for SRC.squish(:as({ @o.push: "c$_"; $_ })) BODY',
    'squish-with'       => 'for SRC.squish(:with({ @o.push: "c$^a$^b"; $^a == $^b })) BODY',
    'repeated'          => 'for SRC.map({ $_ div 2 }).repeated BODY',
    'toggle'            => 'for SRC.toggle({ @o.push: "c$_"; $_ < 5 }) BODY',
    'toggle-off'        => 'for SRC.toggle(:off, { @o.push: "c$_"; $_ > 0 }) BODY',
    'grep-k'            => 'for SRC.grep(* >= 0, :k) BODY',
    'grep-kv'           => 'for SRC.grep(* >= 0, :kv) -> $k, $v { @o.push: "b$v" }',
    'grep-p'            => 'for SRC.grep(* >= 0, :p) BODY',
    'grep-type'         => 'for SRC.grep(Int) BODY',
    'grep-regex'        => 'for SRC.grep(/\d/) BODY',
    'grep-two-at-once'  => 'for SRC.grep(-> $v, $w? { @o.push: "c$v"; True }) BODY',
    # …of other elements, made from them
    'map-two-at-once'   => 'for SRC.map(-> $v, $w? { @o.push: "c$v"; $v }) BODY',
    'flatmap'           => 'for SRC.flatmap({ @o.push: "c$_"; $_, $_ }) BODY',
    'produce'           => 'for SRC.produce({ @o.push: "c$^a$^b"; $^a + $^b }) BODY',
    'produce-op'        => 'for SRC.produce(&[+]) BODY',
    'triangle-reduce'   => 'for [\+] SRC BODY',
    'kv'                => 'for SRC.kv -> $k, $v { @o.push: "b$v" }',
    'pairs'             => 'for SRC.pairs BODY',
    'antipairs'         => 'for SRC.antipairs BODY',
    'keys'              => 'for SRC.keys BODY',
    'flat'              => 'for SRC.flat BODY',
    'rotor'             => 'for SRC.rotor(2, :partial) BODY',
    'rotor-overlap'     => 'for SRC.rotor(2 => -1) BODY',
    'batch'             => 'for SRC.batch(2) BODY',
    'pairup'            => 'for SRC.pairup BODY',
    'snip'              => 'for SRC.snip(* < 1) BODY',
    # the routine forms
    'map-sub'           => 'for map({ @o.push: "c$_"; $_ }, SRC) BODY',
    'grep-sub'          => 'for grep({ @o.push: "c$_"; True }, SRC) BODY',
    'first-sub'         => 'first({ @o.push: "c$_"; $_ == 1 }, SRC)',
    'head-sub'          => 'for head(2, SRC) BODY',
    'flat-sub'          => 'for flat(SRC) BODY',
    'flat-sub-two'      => 'for flat(SRC, 9) BODY',
    'unique-sub'        => 'for unique(SRC) BODY',
    'squish-sub'        => 'for squish(SRC) BODY',
    'repeated-sub'      => 'for repeated(SRC) BODY',
    'produce-sub'       => 'for produce(&[+], SRC) BODY',
    'pairs-sub'         => 'for pairs(SRC) BODY',
    'kv-sub'            => 'for kv(SRC) -> $k, $v { @o.push: "b$v" }',
    'keys-sub'          => 'for keys(SRC) BODY',
    'values-sub'        => 'for values(SRC) BODY',
    'rotor-sub'         => 'for rotor(2, SRC, :partial) BODY',
    'slip-sub'          => 'for slip(SRC) BODY',
    # the operators that take two lists
    'zip'               => 'for SRC Z (7, 8, 9) BODY',
    'zip-shorter-right' => 'for SRC Z (7, 8) BODY',
    'zip-shorter-left'  => 'for (7, 8) Z SRC BODY',
    'zip-two-sources'   => 'for SRC Z @a.map({ @o.push: "r$_"; $_ }) BODY',
    'zip-with-op'       => 'for SRC Z+ (10, 20, 30) BODY',
    'zip-sub'           => 'for zip(SRC, (7, 8, 9)) BODY',
    'roundrobin'        => 'for roundrobin(SRC, (7, 8)) BODY',
    'cross'             => 'for SRC X (7, 8) BODY',
    'cross-sub'         => 'for cross(SRC, (7, 8)) BODY',
    'sequence'          => 'for (SRC ... 4) BODY',
    'comma'             => 'for (SRC, 9) BODY',
    'hyper'             => 'for SRC».succ BODY',
    # one view of another
    'unique-head'       => 'for SRC.unique.head(2) BODY',
    'squish-skip'       => 'for SRC.squish.skip(1) BODY',
    'toggle-kv'         => 'for SRC.toggle(* < 5).kv -> $k, $v { @o.push: "b$v" }',
    'produce-pairs'     => 'for SRC.produce(&[+]).pairs BODY',
    'values-map'        => 'for SRC.values.map({ @o.push: "c$_"; $_ }) BODY',
    'unique-grep'       => 'for SRC.unique.grep({ @o.push: "c$_"; True }) BODY',
    'zip-map'           => 'for (SRC Z (7, 8, 9)).map({ @o.push: "c$_[0]"; $_ }) BODY',
    'pairs-unique'      => 'for SRC.pairs.unique BODY',
    # read by something other than a loop
    'unique-first'      => 'SRC.unique.first(* == 1)',
    'squish-index'      => 'SRC.squish[1]',
    'toggle-head-sunk'  => 'SRC.toggle(* < 5).head(1).sink',
    'produce-pull-one'  => 'my $i = SRC.produce(&[+]).iterator; $i.pull-one; @o.push: "x"; $i.pull-one',
    'squish-pull-one'   => 'my $i = SRC.squish.iterator; $i.pull-one; @o.push: "x"; $i.pull-one',
    'unique-then-last'  => 'for SRC.unique { @o.push: "b$_"; last }',
    'zip-then-last'     => 'for SRC Z (7, 8, 9) { @o.push: "b$_[0]"; last }',
    'held-then-for'     => 'my $s = SRC.unique; @o.push: "x"; for $s<> BODY',
    'never-read'        => 'my $s = SRC.squish; @o.push: "x"',
    # …and the producers that need all of it first
    'reverse'           => 'for SRC.reverse BODY',
    'sort'              => 'for SRC.sort BODY',
    'tail'              => 'for SRC.tail(2) BODY',
    'eager'             => 'for SRC.eager BODY',
    'Array'             => 'for SRC.Array BODY',
    'rotate'            => 'for SRC.rotate BODY',
    'pick-all'          => 'for SRC.pick(*).sort BODY',
    'combinations'      => 'for SRC.combinations(1) BODY',
    'deepmap'           => 'for SRC.deepmap({ $_ }) BODY',
    'duckmap'           => 'for SRC.duckmap(-> Int $v { $v }) BODY',
    'nodemap'           => 'for SRC.nodemap({ $_ }) BODY',
    'classify'          => 'for SRC.classify(* %% 2).sort BODY',
    'assigned'          => 'my @b = SRC.unique; @o.push: "x"',
    'sunk'              => 'SRC.toggle({ @o.push: "c$_"; True }); @o.push: "x"',
    'elems'             => 'my $n = SRC.squish.elems; @o.push: "x$n"';

my $out = q:to/HEAD/;
    # A method, routine or operator that answers a Seq reads its source when
    # the Seq is read, one element at a time: `for $src.unique {…}` runs the
    # source and then the body for each element, as `for $src.map({…}) {…}`
    # does, whatever produces the source. One probe a producer; its lines
    # are the sources, in the order
    #   a map over an Array    a map over a Range    a grep over a List
    #   a gather    a Seq over an Iterator    a map over an endless Range that ends itself
    # each as the order things ran in: `s0` the source producing 0, `b…`
    # the loop body with what it was handed, `c0` a callback of the producer,
    # `r0` a second source, `x` a statement between two reads.
    # GENERALISE-PLAN phase 4, the opt-out list. Generated by
    # t/siblings/gen/seq-streams.raku; edit that, not this file.
    HEAD
for @producers -> (:key($name), :value($code)) {
    $out ~= "=== $name\n$setup"
          ~ @sources.map(-> $src { ' t -> @o { ' ~ $code.subst('BODY', $body, :g).subst('SRC', $src, :g) ~ ' };' }).join
          ~ "\n";
}
$*PROGRAM.parent.parent.add('families/seq-producer-reads-as-it-goes.txt').spurt: $out;
say "seq-producer-reads-as-it-goes  {+@producers}";
