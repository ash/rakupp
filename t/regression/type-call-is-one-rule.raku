# Regression (GENERALISE-PLAN phase 4, the opt-out list: "`Type(args)`
# coercion"). A type applied to arguments is one rule for every type, and the
# same rule whoever asks:
#
#   - the type's CALL-ME answers, with every argument;
#   - with no positional argument there is nothing to coerce;
#   - a named argument beside a positional one is impossible;
#   - one positional is coerced, several are coerced as the List of them;
#   - to coerce: the value itself if it is of the type, else its own method of
#     the type's name, else the type's COERCE, else the type's constructor.
#
# It used to be an arm per family of types, written four times: `Str(1, 2)` was
# "1" (every argument after the first dropped), `Int(5, :x)` was 5, `Hash(a =>
# 1)` built a hash, a class with a `new` of two parameters was called with one,
# and `$t(1, 2)` for a type in a variable went another way than `T(1, 2)`.
#
# Runs clean under Rakudo too. The family
# t/siblings/families/type-call-is-one-rule.txt holds the full table.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}
# what a call answers: its value, or the name of what it died with
sub answer(&c) {
    my $r = try c();
    $! ?? 'died ' ~ $!.^name !! $r ~~ Failure ?? 'Failure ' ~ $r.exception.^name !! $r
}

# ---- several arguments are the List of them
ck Str(1, 2),                  '1 2',            'Str(1, 2)';
ck Int(1, 2, 3),               3,                'Int(1, 2, 3)';
ck Int("a", "b"),              2,                'Int("a", "b")';
ck Hash(1, 2),                 %('1' => 2),      'Hash(1, 2)';
ck Version(1, 2),              v1.2,             'Version(1, 2)';
ck Complex(1, 2),              <2+0i>,           'Complex(1, 2)';
ck Any(1, 2),                  (1, 2),           'Any(1, 2)';
ck Set((1, 2), 3),             set(1, 2, 3),     'Set((1, 2), 3)';
ck Array((1, 2), 3).elems,     2,                'Array((1, 2), 3)';
ck IO::Path("a", "b").basename, 'a b',           'IO::Path("a", "b")';
ck answer({ Date(2020, 1, 2) }), 'died X::Coerce::Impossible', 'Date(2020, 1, 2): a List is no date';
ck answer({ Pair(1, 2) }),       'died X::Coerce::Impossible', 'Pair(1, 2)';
my @two = 1, 2;
ck Int(|@two),                 2,                'Int(|@two)';

# ---- named arguments, and none
my @none;
ck answer({ Int(5, :x) }),     'died X::Coerce::Impossible', 'Int(5, :x)';
ck answer({ Int(:x) }),        'died X::Method::NotFound',   'Int(:x)';
ck answer({ Hash(a => 1) }),   'died X::Method::NotFound',   'Hash(a => 1): a named argument';
ck Hash((a => 1)),             %(a => 1),                    'Hash((a => 1)): a Pair';
ck answer({ Int(|@none) }),    'died X::Method::NotFound',   'Int(|@none)';
ck Int().^name,                'Int(Any)',                   'Int() as written is the coercion type';
ck Int(Str).^name,             'Int(Str)',                   'Int(Str)';

# ---- a user's types
class Plain      { has $.v }
class WithCoerce { has $.v; method COERCE($x) { self.new(v => $x) } }
class NewOne     { has $.v; method new($v) { self.bless(:$v) } }
class NewTwo     { has $.v; method new($a, $b) { self.bless(v => "$a-$b") } }
class NewMulti   { has $.v; multi method new(Int $x) { self.bless(v => 'int') }
                            multi method new(@x)    { self.bless(v => 'list') } }
class CallMe     { method CALL-ME(|c) { c.list.elems ~ '+' ~ c.hash.elems } }
class Wrong      { method COERCE($x) { 'a Str' } }
class MyInt is Int { }
class MyList is List { }
ck WithCoerce(1).v,            1,                'COERCE takes one argument';
ck WithCoerce(1, 2).v,         (1, 2),           '…and the List of two';
ck NewOne(1, 2).v,             (1, 2),           'a `new` of one parameter is given the List';
ck answer({ NewTwo(1, 2) }),   'died X::Coerce::Impossible', 'a `new` of two parameters does not take it';
ck NewMulti(1).v,              'int',            'a multi `new` is picked by the value';
ck NewMulti(1, 2).v,           'list',           '…and by the List';
ck answer({ NewMulti("a") }),  'died X::Coerce::Impossible', '…and no candidate is impossible';
ck answer({ Plain(1) }),       'died X::Coerce::Impossible', 'the default constructor takes no positional';
ck answer({ Plain(:v(1)) }),   'died X::Method::NotFound',   'Plain(:v(1)) is no call to `new`';
ck answer({ Wrong(1) }),       'died X::Coerce::Impossible', 'a COERCE that answers another type';
ck CallMe(1, 2, :x),           '2+1',            'a CALL-ME gets everything';
ck CallMe(|@none),             '0+0',            '…and nothing';
ck CallMe().^name,             'CallMe(Any)',    '…but `CallMe()` as written is the coercion type';
ck MyInt(1, 2).^name,          'MyInt',          'a class of a built-in is built by the constructor it inherits';
ck MyList(5).elems,            1,                'MyList(5)';

# ---- the value's own method goes first, and what it answers has to be of the type
class Has { method Int { 42 }; method Version { 'no Version' }; method WithCoerce { WithCoerce.new(v => 'its own') } }
ck Int(Has.new),               42,               'the method of the type\'s name';
ck WithCoerce(Has.new).v,      'its own',        '…ahead of the type\'s COERCE';
ck answer({ Version(Has.new) }), 'died X::Coerce::Impossible', '…and of the type, or it is impossible';

# ---- a subset coerces to what it refines, and checks
subset Even of Int where * %% 2;
ck Even("56"),                 56,               'Even("56")';
ck Even(1, 2),                 2,                'Even(1, 2)';
ck answer({ Even(5) }),        'died X::Coerce::Impossible', 'Even(5)';
ck Even().^name,               'Even(Any)',      'Even()';

# ---- an enumeration answers by value
enum Col <red green blue>;
ck Col(1),                     green,            'Col(1)';
ck answer({ Col(1, 2) }),      'died X::AdHoc',  'Col(1, 2)';
ck Col().^name,                'Col(Any)',       'Col()';

# ---- a type with parameters
ck Array[Int](1, 2).^name,     'Array[Int]',     'Array[Int](1, 2)';
ck Array[Int](5).elems,        1,                'Array[Int](5)';
ck answer({ Array[Int]("a") }), 'died X::TypeCheck::Assignment', 'Array[Int]("a")';
ck answer({ Hash[Int]({ a => "x" }) }), 'died X::TypeCheck::Assignment', 'Hash[Int]: the values are checked';
ck Hash[Int](Any).^name,       'Hash[Int](Any)', 'Hash[Int](Any)';
ck Blob[uint16](1, 2).^name,   'Blob[uint16]',   'Blob[uint16](1, 2)';

# ---- the constructor is the last route, and one that takes no positional says so
ck Duration(120).^name,        'Duration',       'Duration(120)';
ck Version("1.2"),             v1.2,             'Version("1.2")';
ck Blob(1, 2).elems,           2,                'Blob(1, 2)';
ck answer({ Channel(5) }),     'died X::Coerce::Impossible', 'Channel(5)';
ck answer({ Promise(5) }),     'died X::Coerce::Impossible', 'Promise(5)';
ck answer({ Pair("a") }),      'died X::Coerce::Impossible', 'Pair("a")';
ck answer({ Date(5) }),        'died X::Coerce::Impossible', 'Date(5)';
ck answer({ Instant(5) }),     'died X::Cannot::New',        'Instant(5): the constructor\'s own refusal';
ck answer({ Channel.new(5) }), 'died X::Constructor::Positional', 'Channel.new(5)';
ck answer({ Pair.new(5) }),    'died X::Multi::NoMatch',     'Pair.new(5)';
ck answer({ Range.new(5) }),   'died X::Multi::NoMatch',     'Range.new(5)';
ck answer({ Date.new(5) }),    'died X::Multi::NoMatch',     'Date.new(5)';
ck answer({ Blob.new("a") }),  'died X::TypeCheck',          'Blob.new("a")';

# ---- every way of asking answers the same
sub same-every-way($T, @ways) {
    for 5, "7", (1, 2), "2020-01-02", 1.5 -> $v {
        my @got = @ways.map: -> &c {
            my $a = answer({ c($v) });
            $a ~~ Str && $a.starts-with('died') ?? $a !! $a.^name ~ ' ' ~ $a.gist
        }
        my @odd = @got.grep(* ne @got[0]);
        if @odd { $fails++; say "FAIL: $T\({$v.raku}): {@got.raku}" }
        else    { say "ok - $T\({$v.raku}) is {@got[0].substr(0, 40)} every way" }
    }
}
# the ways: T(x), a type in a variable, T.(x), a T() parameter, a T() variable, a --> T() routine
for <Int Str Num Rat Bool Complex Duration Version Date DateTime List Array Hash Set Bag Blob IO::Path Promise Pair> -> $T {
    same-every-way $T, EVAL qq:to/WAYS/;
        \{ {$T}(\$_) \}, \{ my \$t = {$T}; \$t(\$_) \}, \{ {$T}.(\$_) \},
        \{ (sub ({$T}() \$x) \{ \$x \})(\$_) \}, \{ my {$T}() \$v = \$_; \$v \},
        \{ (sub (\$a --> {$T}()) \{ \$a \})(\$_) \}
        WAYS
}
# (written out for the classes of this file: Rakudo's EVAL does not compile `Plain($_)` for one)
same-every-way 'Plain', ({ Plain($_) }, { my $t = Plain; $t($_) }, { Plain.($_) },
    { (sub (Plain() $x) { $x })($_) }, { my Plain() $v = $_; $v }, { (sub ($a --> Plain()) { $a })($_) });
same-every-way 'WithCoerce', ({ WithCoerce($_) }, { my $t = WithCoerce; $t($_) }, { WithCoerce.($_) },
    { (sub (WithCoerce() $x) { $x })($_) }, { my WithCoerce() $v = $_; $v }, { (sub ($a --> WithCoerce()) { $a })($_) });
same-every-way 'NewTwo', ({ NewTwo($_) }, { my $t = NewTwo; $t($_) }, { NewTwo.($_) },
    { (sub (NewTwo() $x) { $x })($_) }, { my NewTwo() $v = $_; $v }, { (sub ($a --> NewTwo()) { $a })($_) });
same-every-way 'NewMulti', ({ NewMulti($_) }, { my $t = NewMulti; $t($_) }, { NewMulti.($_) },
    { (sub (NewMulti() $x) { $x })($_) }, { my NewMulti() $v = $_; $v }, { (sub ($a --> NewMulti()) { $a })($_) });
same-every-way 'MyInt', ({ MyInt($_) }, { my $t = MyInt; $t($_) }, { MyInt.($_) },
    { (sub (MyInt() $x) { $x })($_) }, { my MyInt() $v = $_; $v }, { (sub ($a --> MyInt()) { $a })($_) });
same-every-way 'Even', ({ Even($_) }, { my $t = Even; $t($_) }, { Even.($_) },
    { (sub (Even() $x) { $x })($_) }, { my Even() $v = $_; $v }, { (sub ($a --> Even()) { $a })($_) });

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
