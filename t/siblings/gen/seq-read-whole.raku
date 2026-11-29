# Writes the seq-read-to-its-end family: whatever reads a Seq whole reads all
# of it, however many elements it has and whatever produces them.
#
#   rakupp t/siblings/gen/seq-read-whole.raku    # rewrites ../families/seq-read-to-its-end.txt
#
# After changing it, regenerate the references (slow: Rakudo makes a million
# elements a line):
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo seq-read-to-its-end
#
# One probe per reader (the rows). Its lines are the sources, each of
# 1,000,010 elements: ten more than the million a reader used to stop at.

my $setup = 'my \N = 1_000_010;'
          ~ ' sub t(&c) { my $r = try c(); say $! ?? "died: $!.^name()" !! $r ~~ Failure ?? "failed: " ~ $r.exception.^name !! $r.gist.substr(0, 40) };'
          ~ ' class It does Iterator { has $.i = 0; method pull-one { ++$!i > N ?? IterationEnd !! $!i } };';
my @sources =
    '(gather { take $_ for 1..N })',
    'Seq.new(It.new)',
    '(1, { $_ + 1 } ... N)',
    '(1..*).head(N)',
    # …and two over an endless source that end themselves: lazy, by Rakudo's count
    '(1..*).map({ last if $_ > N; $_ })',
    '(1..*).toggle(* <= N)';

# In a reader, X is the source.
my @readers =
    'elems'            => 'X.elems',
    'numeric'          => '+X',
    'Int'              => 'X.Int',
    'end'              => 'X.end',
    'Bool'             => 'so X',
    'for'              => 'my $n = 0; for X { $n++ }; $n',
    'assigned'         => 'my @b = X; +@b',
    'List'             => 'X.List.elems',
    'Array'            => 'X.Array.elems',
    'eager'            => 'X.eager.elems',
    'cache'            => 'X.cache.elems',
    'list'             => 'X.list.elems',
    'Slip'             => 'X.Slip.elems',
    'slip-in-a-list'   => '(|X, 0).elems',
    'at-list'          => '@(X).elems',
    'flat-in-a-list'   => '(X,).flat.elems',
    'flat-sub'         => 'flat(X).elems',
    'push-all'         => 'my @x; X.iterator.push-all(@x); +@x',
    'seq-new'          => 'Seq.new(X.iterator).elems',
    # a parameter
    'slurpy'           => 'sub f(*@a) { +@a }; f(X)',
    'slurpy-plus'      => 'sub f(+@a) { +@a }; f(X)',
    'array-parameter'  => 'sub f(@a) { +@a }; f(X)',
    'capture'          => 'sub f(|c) { +c[0] }; f(X)',
    # a set, a hash
    'Set'              => 'X.Set.elems',
    'Bag'              => 'X.Bag.elems',
    'Mix'              => 'X.Mix.elems',
    'SetHash'          => 'X.SetHash.elems',
    'element-of'       => 'N ∈ X',
    'contains'         => 'X ∋ N',
    'union'            => '(X ∪ (0,)).elems',
    'Hash'             => 'X.map({ $_ => 1 }).Hash.elems',
    'classify'         => 'X.classify(* %% 2).elems',
    'categorize'       => 'X.categorize(* %% 2).elems',
    # one answer from all of it
    'sum'              => 'X.sum',
    'max'              => 'X.max',
    'min'              => 'X.min',
    'minmax'           => 'X.minmax.max',
    'reduce'           => 'X.reduce(&[+])',
    'reduce-op'        => '[+] X',
    'join'             => 'X.join.chars',
    'Str'              => 'X.Str.chars',
    'interpolated'     => '"{X}".chars',
    'raku'             => 'X.raku.chars',
    'any'              => 'so X.any == N',
    'first'            => 'X.first(* == N)',
    'first-from-end'   => 'X.first(* > 0, :end)',
    'tail'             => 'X.tail',
    'tail-three'       => 'X.tail(3).join(",")',
    'index'            => 'X[N - 1]',
    'skip-then-head'   => 'X.skip(N - 1).head(1)',
    'head-all-but'     => 'X.head(*-1).elems',
    'skip-all-but'     => 'X.skip(*-1).head',
    # a list made of all of it
    'reverse'          => 'X.reverse.head(1)',
    'sort'             => 'X.sort.tail(1)',
    'pick-all'         => 'X.pick(*).elems',
    'hyper-method'     => '(X».succ).elems',
    'hyper-operator'   => '(X »+» 1).elems',
    'zip'              => '(X Z X).elems',
    # …and a Seq made of it, read whole
    'unique'           => 'X.unique.elems',
    'squish'           => 'X.squish.elems',
    'repeated'         => 'X.repeated.elems',
    'grep'             => 'X.grep(* > 0).elems',
    'map'              => 'X.map(* + 1).elems',
    'pairs'            => 'X.pairs.elems',
    'kv'               => 'X.kv.elems',
    'keys'             => 'X.keys.elems',
    'values'           => 'X.values.elems',
    'antipairs'        => 'X.antipairs.elems',
    'rotor'            => 'X.rotor(2).elems',
    'batch'            => 'X.batch(2).elems',
    'flat'             => 'X.flat.elems',
    'produce'          => 'X.produce(&[+]).tail',
    'toggle'           => 'X.toggle(* > 0).elems',
    'skip'             => 'X.skip(5).elems';

my $out = q:to/HEAD/;
    # Whatever reads a Seq whole reads all of it: `gather {…}.Set` holds every
    # element the gather took, as `gather {…}.elems` counts every one. One
    # probe a reader; its lines are the sources, each of 1,000,010 elements
    # (ten more than the million a reader used to stop at), in the order
    #   a gather    a Seq over an Iterator    a sequence with a generator
    #   the head of an endless Range
    #   a map over an endless Range that ends itself    a toggle over one
    # The last two are lazy by Rakudo's count: a reader that needs the end
    # refuses them.
    # GENERALISE-PLAN phase 4, the opt-out list. Generated by
    # t/siblings/gen/seq-read-whole.raku; edit that, not this file.
    HEAD
for @readers -> (:key($name), :value($code)) {
    $out ~= "=== $name\n$setup"
          ~ @sources.map(-> $src { ' t { ' ~ $code.subst('X', $src, :g) ~ ' };' }).join
          ~ "\n";
}
$*PROGRAM.parent.parent.add('families/seq-read-to-its-end.txt').spurt: $out;
say "seq-read-to-its-end  {+@readers}";
