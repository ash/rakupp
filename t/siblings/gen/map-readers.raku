# Writes the map-result-readers family: what a `map` or `grep` answers is a
# list to EVERY reader. The block has not run when the reader gets it, so a
# reader that looks at the elements where they are stored sees none.
#
#   rakupp t/siblings/gen/map-readers.raku    # rewrites ../families/map-result-readers.txt
#
# After changing it, regenerate the references:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo map-result-readers
#
# One probe per reader. Its lines are the same reader given
#   @a.map(* + 1)    (3, 1, 2).grep(* > 1)    a routine's returned map
#   a map held in a variable    a map of a map
# each as the reader's answer, .raku, or the exception.

my $setup = 'my @a = 3, 1, 2; sub rm { @a.map({ $_ * 2 }) };'
          ~ ' sub t(&c) { my $r = try c(); say $! ?? "died: $!.^name()" !! $r.raku };';
my @sources = '@a.map(* + 1)', '(3, 1, 2).grep(* > 1)', 'rm()', '(do { my $held = @a.map(* + 3); $held<> })', '@a.map(* + 1).map(* * 2)';

# methods called on the result: `M` is the result
my @methods = qw{
    elems end Bool so not Int Numeric Str gist raku join sum min max minmax sort reverse
    List Array Seq list cache eager flat Slip Set Bag Mix SetHash BagHash keys values kv pairs
    antipairs head tail first unique squish repeated rotor(2) batch(2) rotate pick(*).sort
    roll(0) combinations(2) permutations.elems produce(&[+]) reduce(&[+]) classify(*%%2)
    categorize(*%%2) first(*>3) grep(*>3) map(*+1) head(2) tail(2) skip skip(1) minpairs maxpairs
    is-lazy defined WHAT.^name iterator.pull-one any.so all.so one.so none.so
    Capture.elems sum.Str chrs.chars fmt('%d') pairup.elems toggle(*>1) snip(*>3) Supply.list
    tree.elems invert.elems push(1) pop AT-POS(1) EXISTS-POS(1) ACCEPTS((4,2,3)) item.elems
    lazy.elems hyper.map(*+1).sort race.grep(*>3).sort deepmap(*+1) nodemap(*+1) duckmap(*+1) flatmap(*+1)
    max(:k) min(:p) sort(-*) reverse.head antipairs.elems Hash.elems rotor(2,:partial) head(*-1) tail(*-1)
};
# expressions over the result
my @uses =
    'index-0'            => 'M[0]',
    'index-last'         => 'M[*-1]',
    'slice'              => 'M[0, 1]',
    'index-past-end'     => 'M[9]',
    'index-evaluated-once' => 'my $i = 0; my $v = M[$i++]; "$v $i"',
    'await-promises'     => '(await M.map(-> $v { start { $v } })).elems',
    'at-param-is-list'   => 'sub f(@v) { @v.^name }; f(M)',
    'numeric'            => '+M',
    'boolean'            => '?M',
    'negated'            => '!M',
    'stringified'        => '~M',
    'interpolated'       => '"{M}"',
    'flattened'          => '|M, 9',
    'in-a-list'          => '(M, 9).elems',
    'in-an-array'        => '[M].elems',
    'array-of-one'       => '[M,].elems',
    'hash-of-pairs'      => 'my %h = M.map({ $_ => 1 }); %h.elems',
    'assign-array'       => 'my @b = M; @b',
    'assign-scalar'      => 'my $x = M; $x.elems',
    'bind-array'         => 'my @b := M.List; @b.elems',
    'list-assign'        => 'my ($x, $y) = M; "$x $y"',
    'push-onto'          => 'my @b; @b.push: M; @b.elems',
    'append-onto'        => 'my @b; @b.append: M; @b.elems',
    'unshift-onto'       => 'my @b; @b.unshift: M; @b.elems',
    'prepend-onto'       => 'my @b; @b.prepend: M; @b.elems',
    'splice-in'          => 'my @b = 7, 8; @b.splice(1, 0, M); @b',
    'equals-number'      => 'M == 3',
    'eqv-list'           => 'M.List eqv M.List',
    'smartmatch'         => '(4, 2, 3) ~~ M',
    'string-repeat'      => 'M x 2',
    'list-repeat'        => '(M xx 2).elems',
    'zip'                => '(M Z (7, 8, 9)).elems',
    'zip-plus'           => 'M Z+ (7, 8, 9)',
    'cross'              => '(M X (7, 8)).elems',
    'hyper-plus'         => 'M »+» 1',
    'hyper-method'       => '(M)».succ',
    'hyper-prefix'       => '-« M',
    'reduce-plus'        => '[+] M',
    'reduce-triangle'    => '[\+] M',
    'reduce-max'         => '[max] M',
    'set-union'          => '(M (|) (9,)).elems',
    'set-elem'           => '4 (elem) M',
    'junction-any'       => 'so 4 == any(M)',
    'junction-all'       => 'so all(M) > 0',
    'sub-elems'          => 'elems M',
    'sub-sum'            => 'sum M',
    'sub-join'           => 'join ",", M',
    'sub-sort'           => 'sort M',
    'sub-reverse'        => 'reverse M',
    'sub-min'            => 'min M',
    'sub-max'            => 'max M',
    'sub-flat'           => 'flat M, 9',
    'sub-first'          => 'first * > 3, M',
    'sub-grep'           => 'grep * > 3, M',
    'sub-map'            => 'map * + 1, M',
    'sub-unique'         => 'unique M',
    'sub-head'           => 'head 2, M',
    'sub-tail'           => 'tail 2, M',
    'sub-zip'            => 'zip(M, (7, 8, 9)).elems',
    'sub-cross'          => 'cross(M, (7, 8)).elems',
    'sub-roundrobin'     => 'roundrobin(M, (7, 8)).elems',
    'sub-pick'           => 'pick(*, M).sort',
    'sub-reduce'         => 'reduce &[+], M',
    'sub-produce'        => 'produce &[+], M',
    'sub-classify'       => 'classify(* %% 2, M).elems',
    'sub-push'           => 'my @b; push @b, M; @b.elems',
    'sub-append'         => 'my @b; append @b, M; @b.elems',
    'sub-say'            => 'my $o = ""; { my $*OUT = (my class :: { method print(*@a) { $o ~= @a.join }; method flush { } }).new; say M }; $o',
    'sub-put'            => 'my $o = ""; { my $*OUT = (my class :: { method print(*@a) { $o ~= @a.join }; method flush { } }).new; put M }; $o',
    'sub-sprintf'        => 'sprintf "%d-%d", M',
    'sub-item'           => 'item(M).elems',
    'sub-list'           => 'list(M).elems',
    'sub-eager'          => 'eager M',
    'sub-lazy'           => '(lazy M).elems',
    'sub-cache'          => 'cache(M).elems',
    'sub-slip'           => 'slip(M).elems',
    'sub-set'            => 'set(M).elems',
    'sub-bag'            => 'bag(M).elems',
    'sub-any'            => 'so any(M) == 4',
    'sub-so'             => 'so M',
    'sub-not'            => 'not M',
    'sub-defined'        => 'defined M',
    'positional-param'   => 'sub f(@v) { @v.elems }; f(M)',
    'scalar-param'       => 'sub f($v) { $v.elems }; f(M)',
    'raw-param'          => 'sub f(\v) { v.elems }; f(M)',
    'slurpy-param'       => 'sub f(*@v) { @v.elems }; f(M)',
    'slurpy-after-one'   => 'sub f($a, *@v) { @v.elems }; f(0, M)',
    'plus-slurpy'        => 'sub f(+@v) { @v.elems }; f(M)',
    'plus-sigilless'     => 'sub f(+v) { v.elems }; f(M)',
    'nonflat-slurpy'     => 'sub f(**@v) { @v[0].elems }; f(M)',
    'capture-param'      => 'sub f(|c) { c[0].elems }; f(M)',
    'copy-param'         => 'sub f(@v is copy) { @v.elems }; f(M)',
    'unpacked-param'     => 'sub f([$a, *@r]) { "$a @r[]" }; f(M)',
    'iterable-typed'     => 'sub f(Iterable $v) { $v.elems }; f(M)',
    'positional-typed'   => 'sub f(Positional $v) { $v.elems }; f(M.List)',
    'named-arg'          => 'sub f(:@v) { @v.elems }; f(v => M)',
    'flattened-arg'      => 'sub f(*@v) { @v.elems }; f(|M)',
    'returned'           => 'sub f(\v) { v }; f(M).elems',
    'returned-list'      => 'sub f(\v) { return v, 9 }; f(M).elems',
    'method-arg'         => 'my class C { method m(@v) { @v.elems } }; C.m(M)',
    'new-attribute'      => 'my class C { has @.v }; C.new(v => M).v.elems',
    'attribute-assign'   => 'my class C { has @.v is rw }; my $o = C.new; $o.v = M; $o.v.elems',
    'for-count'          => 'my $n = 0; for M { $n++ }; $n',
    'for-pairs'          => 'my $n = 0; for M -> $x, $y? { $n++ }; $n',
    'statement-for'      => 'my $n = 0; $n++ for M; $n',
    'given-topic'        => 'given M { .elems }',
    'with-topic'         => 'with M { .elems }',
    'if-true'            => 'if M { "t" } else { "f" }',
    'while-pop'          => 'my @b = M; my $n = 0; while @b { @b.pop; $n++ }; $n',
    'ternary'            => 'M ?? "t" !! "f"',
    'defined-or'         => '(M // 9).elems',
    'gather-take'        => '(gather { take $_ for M }).elems',
    'take-whole'         => '(gather { take M }).elems',
    'do-for'             => '(do for M { $_ }).elems',
    'hyper-for'          => 'my @r; hyper for M { @r.push: $_ }; @r.elems',
    'str-method-words'   => 'M.Str.words.elems',
    'to-json-like'       => 'M.map(*.Str).join("|")',
    'sort-by'            => 'M.sort({ $^b <=> $^a })',
    'min-by'             => 'M.min(-*)',
    'first-index'        => 'M.first(* > 3, :k)',
    'grep-index'         => 'M.grep(* > 3, :k)',
    'elems-twice'        => 'my $s = M; $s.elems + $s.elems',
    'cached-reuse'       => 'my $s = M.cache; $s.elems + $s[0]',
    'seq-consumed'       => 'my $s = M; my @x = $s<>; my @y = $s<>; @y.elems',
    'array-element'      => 'my @b; @b[0] = M; @b[0].elems',
    'hash-element'       => 'my %h; %h<k> = M; %h<k>.elems',
    'pair-value'         => '(k => M).value.elems',
    'itemized'           => '$(M).elems',
    'decont'             => 'my $s = M; $s<>.elems',
    'at-key'             => 'M.Hash.elems',
    # handed to a constructor
    'buf-new'            => 'Buf.new(M).elems',
    'blob-new'           => 'Blob.new(M).list',
    'array-new'          => 'Array.new(M)',
    'list-new'           => 'List.new(M).elems',
    'set-new'            => 'Set.new(M).elems',
    'bag-new'            => 'Bag.new(M).elems',
    'mix-new'            => 'Mix.new(M).elems',
    'sethash-new'        => 'SetHash.new(M).elems',
    'map-new'            => 'Map.new(M.map({ $_ => 1 })).elems',
    'hash-new'           => 'Hash.new(M.map({ $_ => 1 })).elems',
    'hash-from-pairs'    => '%(M.map({ $_ => 1 })).elems',
    'capture-literal'    => '\(M).elems',
    'pair-new'           => 'Pair.new("k", M).value.elems',
    # as a subscript
    'slice-a-list-by'    => '(10, 20, 30, 40, 50, 60, 70, 80)[M]',
    'slice-an-array-by'  => 'my @b = 10, 20, 30, 40, 50, 60, 70, 80; @b[M]',
    'slice-a-hash-by'    => 'my %h = 1..8 Z=> "a".."h"; %h{M}',
    'slice-assign'       => 'my @b = 0 xx 8; @b[M] = 1 xx 3; @b',
    'slice-delete'       => 'my %h = 1..8 Z=> "a".."h"; %h{M}:delete; %h.elems',
    'slice-exists'       => 'my %h = 1..8 Z=> "a".."h"; %h{M}:exists',
    'slice-of-a-string'  => '"abcdefgh".comb[M]',
    # more routines
    'sub-keys'           => 'keys M',
    'sub-values'         => 'values M',
    'sub-kv'             => 'kv M',
    'sub-pairs'          => 'pairs M',
    'sub-end'            => 'end M',
    'sub-squish'         => 'squish M',
    'sub-repeated'       => 'repeated M',
    'sub-combinations'   => 'combinations(M, 2).elems',
    'sub-permutations'   => 'permutations(M).elems',
    'sub-categorize'     => 'categorize(* %% 2, M).elems',
    'sub-roll'           => 'roll(0, M)',
    'sub-splice'         => 'my @b = 7, 8; splice @b, 1, 0, M; @b',
    'sub-unshift'        => 'my @b; unshift @b, M; @b.elems',
    'sub-prepend'        => 'my @b; prepend @b, M; @b.elems',
    'sub-chrs'           => 'chrs(M.map(* + 60))',
    'sub-none'           => 'so none(M) > 9',
    'sub-one'            => 'so one(M) == 4',
    'sub-minmax'         => 'minmax M',
    'sub-die-payload'    => 'try { die M }; $!.payload.elems',
    'sub-return-value'   => 'sub f(\v) { return v }; f(M).elems',
    'sub-printf'         => 'sprintf("%s|%s|%s", |M)',
    'sub-is-prime-map'   => 'M.map(*.is-prime)',
    # more methods given it as an argument
    'hash-push'          => 'my %h; %h.push: M.map({ "k" => $_ }); %h<k>.elems',
    'hash-append'        => 'my %h; %h.append: M.map({ "k" => $_ }); %h<k>.elems',
    'grep-by-membership' => '(1, 2, 3, 4).grep(* (elem) M)',
    'first-by-any'       => '(1, 2, 3, 4).first(* == any(M))',
    'join-of-strs'       => 'M.map(*.Str).join("-")',
    'str-trans'          => '"4-2-3".trans(M.map(*.Str) => "x")',
    'substr-args'        => '"abcdefgh".substr(|M.head(2))',
    'array-assign-pos'   => 'my @b; @b.ASSIGN-POS(0, M); @b[0].elems',
    'supply-from-list'   => 'Supply.from-list(M).list',
    'channel-like'       => 'my @r; M.Supply.tap({ @r.push: $_ }); @r',
    # more operators
    'infix-cmp'          => 'M cmp (4, 2, 3)',
    'infix-eqv-self'     => 'M eqv M',
    'infix-eq'           => 'M eq "4 2 3"',
    'infix-concat'       => 'M ~ "x"',
    'two-in-a-list'      => '(|M, |M).elems',
    'infix-min'          => '(M min (1, 2)).elems',
    'infix-subset'       => '(4, 2) (<=) M',
    'infix-intersect'    => '(M (&) (4, 9)).elems',
    'infix-andthen'      => '(M andthen .elems)',
    'infix-orelse'       => '(M orelse 0).elems',
    'infix-does'         => 'M ~~ Seq',
    'infix-positional'   => 'M ~~ Positional',
    'infix-iterable'     => 'M ~~ Iterable',
    'reduce-min'         => '[min] M',
    'reduce-concat'      => '[~] M',
    'reduce-comma'       => '([,] M).elems',
    'cross-product'      => '(M X* (1, 10)).elems',
    'zip-with-pairs'     => '(M Z=> <a b c>).elems',
    'sequence-seed'      => '(|M ... 9).elems';

my $out = q:to/HEAD/;
    # What a `map` or `grep` answers is a list to EVERY reader: a method, an
    # operator, a routine, a parameter, a loop. Its block has not run when the
    # reader gets it. One probe a reader; its lines are the reader given
    #   @a.map(* + 1)   (3, 1, 2).grep(* > 1)   a routine's returned map
    #   a map held in a variable   a map of a map
    # each as the answer's .raku, or the exception raised.
    # GENERALISE-PLAN phase 4. Generated by t/siblings/gen/map-readers.raku;
    # edit that, not this file.
    HEAD
sub probe($name, $code) {
    $out ~= "=== $name\n$setup"
          ~ @sources.map(-> $src { ' t { ' ~ $code.subst(/ << M >> /, $src, :g) ~ ' };' }).join
          ~ "\n";
}
for @methods -> $m {
    probe 'method-' ~ $m.subst(/<-[\w-]>+/, '-', :g).subst(/'-' $/, ''), "(M).$m";
}
probe .key, .value for @uses;
$*PROGRAM.parent.parent.add('families/map-result-readers.txt').spurt: $out;
say "map-result-readers  {@methods + @uses}";
