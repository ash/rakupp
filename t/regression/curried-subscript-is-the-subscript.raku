# A subscript written on a Whatever is the subscript: `*.[2]` answers what
# `-> $x { $x[2] }` answers, whatever it is handed.
#
# It was a subscript of its own, written out inside evalIndex, that read one
# position or one key straight from an Array's or a Hash's storage. When a
# map's result became a list whose block has not run yet (f9f31192) it read
# nothing there:
#
#     (*.[2])((10, 11, 12).map(* + 0))        # Nil; 12 on Rakudo
#
# and Math::NIntegrate, which takes a column of its rule tables with
# `@g.map(*.[$i])`, failed five of its test files. The copy also dropped
# adverbs, had no zen slice and read its index once, when it was written.
#
# Two parts. The first holds the answers that were wrong. The second holds
# the curried form to the block form over every kind of value and subscript
# here, which is what keeps its shortcut (one literal position or key of a
# plain Array or Hash) honest: a value the shortcut must not take answers
# differently the day it does. (Rakudo 2026.11 agrees on all of the second
# part but one: `*.[0, 0]` of a native array is a native array there, and the
# block's is a List.)
# Contract: exit 0 + last line PASS.
my @fail;
sub show(&c) {
    my $r = try c();
    return "died: $!.^name()" if $!;
    return "failed: {$r.exception.^name}" if $r ~~ Failure;   # (asking marks it handled)
    (try $r.raku) // "a {$r.^name}"
}
sub is-raku($what, &c, $want) { my $got = show(&c); @fail.push("$what: got $got, want $want") unless $got eq $want }

# ---- 1. what was wrong
is-raku 'an unread map',        { (*.[2])((10, 11, 12).map(* + 0)) },            '12';
is-raku 'an unread grep',       { (*.[1])((10, 11, 12).grep(* > 10)) },          '12';
is-raku 'a gather',             { (*.[1])(gather { take 5; take 6 }) },          '6';
is-raku 'an endless map',       { (*.[3])((1..*).map(* * 2)) },                  '8';
is-raku 'a slice of a map',     { (*.[1, 2])((10, 11, 12).map(* + 0)) },         '$(11, 12)';
is-raku 'from the end',         { (*.[*-1])((10, 11, 12).map(* + 0)) },          '12';
is-raku 'after a method',       { (*.list.[2])((10, 11, 12).map(* + 0)) },       '12';
is-raku 'in arithmetic',        { (*.[2] + 1)((10, 11, 12).map(* + 0)) },        '13';
is-raku 'two in a row',         { (*.[1].[0])(((1, 2), (3, 4)).map({ $_ })) },   '3';
{   # Math::NIntegrate's shape: rows that are maps, one read already, a column taken
    my @w = [10, 11, 12], [20, 21, 22];
    my @g = @w.map({ $_.map(* + 0) });
    my $first = @g[0][1];
    is-raku 'a column of rows that are maps', { @g.map(*.[2]).List }, '$(12, 22)';
}
{   # the block runs as far as the answer, and no further
    my @ran;
    my $s = (1, 2, 3, 4).map({ @ran.push($_); $_ * 10 });
    is-raku 'reads as far as it needs', { ((*.[1])($s), @ran.List) }, '$(20, (1, 2))';
}
{   # the index is the subscript's own expression, read at each call
    my $i = 0; my &f = *.[$i]; $i = 2;
    is-raku 'the index as it is at the call', { f(<a b c d>) }, '"c"';
    my $j = 0; my &g = *.[$j++];
    is-raku 'an index that steps', { (g(<a b c d>), g(<a b c d>), $j) }, '$("a", "b", 2)';
}
{
    my @a = 10, 11, 12;
    is-raku ':exists',  { ((*.[2]:exists)(@a), (*.[7]:exists)(@a)) }, '$(Bool::True, Bool::False)';
    is-raku ':!exists', { (*.[7]:!exists)(@a) },                      'Bool::True';
    is-raku ':kv',      { (*.[1]:kv)(@a) },                           '$(1, 11)';
    is-raku ':p',       { (*.[1]:p)(@a) },                            '1 => 11';
    is-raku 'a zen slice',       { (*.[])(@a) },                      '$[10, 11, 12]';
    is-raku 'the whole slice',   { (*.[*])(@a) },                     '$(10, 11, 12)';
    my @d is default(7) = 1, 2;
    is-raku 'is default',        { (*.[5])(@d) },                     '7';
    my %h = a => 1, b => 2;
    is-raku 'a key :delete',     { ((*.<a>:delete)(%h), %h.keys.sort.List) }, '$(1, ("b",))';
    is-raku 'a key :exists',     { ((*.<b>:exists)(%h), (*.<z>:exists)(%h)) }, '$(Bool::True, Bool::False)';
    is-raku 'every value',       { (*.{*})({ a => 1 }).List },        '$(1,)';
    is-raku 'a zen slice of a hash', { (*.{})({ a => 1 }) },          '${:a(1)}';
    is-raku 'a Buf',             { (*.[1])(Buf.new(1, 2, 3)) },       '2';
    is-raku 'a Set',             { ((*.<a>)(set <a b>), (*.<z>)(set <a b>)) }, '$(Bool::True, Bool::False)';
    my &w = *.[1];
    is-raku 'it is a WhateverCode', { &w.^name },                     '"WhateverCode"';
}

# ---- 2. the curried form against the block form
class Pos { method AT-POS($i) { "pos$i" }; method elems { 3 } }
class Key { method AT-KEY($k) { "key$k" } }
my Int @typed = 10, 11, 12;
my int @native = 10, 11, 12;
my @default is default(7) = 1, 2;
my @shaped[3] = 10, 11, 12;
my %typed{Int} = 1 => 'x', 2 => 'y';
my Str %of-str = a => 'x', b => 'y';
my %defaulted is default(9) = a => 1;
my $bound = 5; my @with-bound = 1, 2, 3; @with-bound[1] := $bound;
my @makers =
    'array of ints'      => { [10, 11, 12, 13] },
    'array of strs'      => { ['a', 'b', 'c', 'd'] },
    'array of arrays'    => { [[1, 2], [3, 4], [5, 6], [7, 8]] },
    'array of lists'     => { [(1, 2), (3, 4), (5, 6), (7, 8)] },
    'array of hashes'    => { [{ a => 1 }, { b => 2 }, { a => 3 }, { z => 4 }] },
    'array of maps'      => { [(1, 2).map(* + 1), (3, 4).map(* + 1), (5, 6).map(* + 1), (7, 8).map(* + 1)] },
    'array of mixed'     => { [1, 'b', 2.5, 3e0, 4i, Any, Int, Nil, (1 => 2), True] },
    'array with a hole'  => { my @a; @a[0] = 1; @a[3] = 4; @a },
    'array, bound slot'  => { @with-bound },
    'itemized array'     => { $[10, 11, 12, 13] },
    'one-element array'  => { [42] },
    'empty array'        => { [] },
    'typed array'        => { @typed },
    'native array'       => { @native },
    'default array'      => { @default },
    'shaped array'       => { @shaped },
    'list'               => { (10, 11, 12, 13) },
    'list of lists'      => { ((1, 2), (3, 4), (5, 6), (7, 8)) },
    'empty list'         => { () },
    'range'              => { 10..20 },
    'endless range'      => { 10..* },
    'map'                => { (10, 11, 12, 13).map(* + 0) },
    'grep'               => { (10, 11, 12, 13).grep(* > 0) },
    'map of a map'       => { (10, 11, 12, 13).map(* + 0).map(* + 0) },
    'gather'             => { gather { take 10; take 11; take 12; take 13 } },
    'endless map'        => { (10..*).map(* + 0) },
    'cached map'         => { (10, 11, 12, 13).map(* + 0).cache },
    'reversed'           => { (13, 12, 11, 10).reverse },
    'sorted'             => { (13, 12, 11, 10).sort },
    'words'              => { 'a b c d'.words },
    'comb'               => { 'abcd'.comb },
    'buf'                => { Buf.new(10, 11, 12, 13) },
    'blob'               => { Blob.new(10, 11, 12, 13) },
    'str'                => { 'abcd' },
    'int'                => { 42 },
    'rat'                => { 2.5 },
    'pair'               => sub { a => 1 },      # (braces alone around a pair are a Hash)
    'undefined'          => { Any },
    'type object'        => { Int },
    'match'              => { 'ab12' ~~ / $<a>=(\w) (\w) (\d) (\d) /; $/ },
    'object with AT-POS' => { Pos.new },
    'object with AT-KEY' => { Key.new },
    'hash'               => { %( a => 1, b => 2, c => 3 ) },
    'hash of arrays'     => { %( a => [1, 2], b => [3, 4] ) },
    'hash of hashes'     => { %( a => { x => 1 }, b => { y => 2 } ) },
    'hash of maps'       => { %( a => (1, 2).map(* + 1), b => (3, 4).map(* + 1) ) },
    'hash of undefined'  => { %( a => Any, b => Int ) },
    'itemized hash'      => { ${ a => 1, b => 2 } },
    'empty hash'         => { %() },
    'object-keyed hash'  => sub { %typed },      # (…and so are braces around a hash)
    'typed hash'         => sub { %of-str },
    'default hash'       => sub { %defaulted },
    'Map'                => { Map.new((a => 1, b => 2)) },
    'Set'                => { set <a> },         # (one element: Rakudo's order of two is not fixed)
    'Bag'                => { bag <a a> },
    'Mix'                => { (a => 1.5).Mix },
    'SetHash'            => { SetHash.new(<a>) },
    'hash made by a map' => { (a => 1, b => 2).map({ $_ }).Hash },
    'pairs of a hash'    => { %( a => 1 ).pairs.head },
;
my @forms =
    '[0]'          => (*.[0],          { $_[0] }),
    '[1]'          => (*.[1],          { $_[1] }),
    '[3]'          => (*.[3],          { $_[3] }),
    '[9]'          => (*.[9],          { $_[9] }),
    '[0, 0]'       => (*.[0, 0],       { $_[0, 0] }),
    '[1..2]'       => (*.[1..2],       { $_[1..2] }),
    '[*-1]'        => (*.[*-1],        { $_[*-1] }),
    '[0]:exists'   => (*.[0]:exists,   { $_[0]:exists }),
    '[9]:exists'   => (*.[9]:exists,   { $_[9]:exists }),
    '[1]:kv'       => (*.[1]:kv,       { $_[1]:kv }),
    '[1]:p'        => (*.[1]:p,        { $_[1]:p }),
    '[1].raku'     => (*.[1].raku,     { $_[1].raku }),
    '[0][0]'       => (*.[0].[0],      { $_[0][0] }),
    '<a>'          => (*.<a>,          { $_<a> }),
    '<b>'          => (*.<b>,          { $_<b> }),
    '<z>'          => (*.<z>,          { $_<z> }),
    '<a b>'        => (*.<a b>,        { $_<a b> }),
    '<a>:exists'   => (*.<a>:exists,   { $_<a>:exists }),
    '<z>:exists'   => (*.<z>:exists,   { $_<z>:exists }),
    '<a>:p'        => (*.<a>:p,        { $_<a>:p }),
    '<a>:kv'       => (*.<a>:kv,       { $_<a>:kv }),
    "\{'a'}"       => (*.{'a'},        { $_{'a'} }),
    '<a>[0]'       => (*.<a>[0],       { $_<a>[0] }),
    '<a><x>'       => (*.<a><x>,       { $_<a><x> }),
    '<a>.raku'     => (*.<a>.raku,     { $_<a>.raku }),
    '{1}'          => (*.{1},          { $_{1} }),
;
my $compared = 0;
for @makers -> $maker {
    my &make = $maker.value;
    for @forms -> $form {
        my ($curried, $block) = $form.value;
        my $a = show({ $curried(make()) });
        my $b = show({ $block(make()) });
        $compared++;
        @fail.push("{$maker.key} {$form.key}: curried $a, block $b") unless $a eq $b;
    }
}
@fail.push("compared $compared, expected {@makers.elems * @forms.elems}") unless $compared == @makers.elems * @forms.elems;

.say for @fail;
say @fail ?? "FAIL" !! "PASS";
exit @fail ?? 1 !! 0;
