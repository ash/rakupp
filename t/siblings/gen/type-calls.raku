# Writes the type-call-is-one-rule family: `T(args)` is one rule for every type
# and every way of asking.
#
#   rakupp t/siblings/gen/type-calls.raku    # rewrites ../families/type-call-is-one-rule.txt
#
# After changing it, regenerate the references:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo type-call-is-one-rule
#
# One probe per type (the rows). Its lines are the ways of asking for the
# coercion, each as the way, then the type of the answer and its gist, or the
# exception (an impossible coercion says why).

my $setup = q:to/SETUP/.lines.join(' ');
    my @two = 1, 2; my @none;
    sub t($w, &c) {
        my $r = try c();
        say $w, ' => ', $! ?? 'died ' ~ $!.^name ~ ($! ~~ X::Coerce::Impossible ?? ': ' ~ $!.message !! '')
            !! $r ~~ Failure ?? 'Failure ' ~ $r.exception.^name
            !! $r.^name ~ ' ' ~ ($r.defined ?? (try $r.gist.subst(/\d ** 9..*/, 'ID', :g).substr(0, 24)) // '?' !! 'undef')
    };
    SETUP

# In a way of asking, TT is the type.
my @ways =
    't q[T(5)], { TT(5) }',
    't q[T("7")], { TT("7") }',
    't q[T(1, 2)], { TT(1, 2) }',
    't q[T(|@two)], { TT(|@two) }',
    't q[T(|@none)], { TT(|@none) }',
    't q[T(5, :x)], { TT(5, :x) }',
    't q[T(:x)], { TT(:x) }',
    't q[T(Any)], { TT(Any) }',
    't q[$t(5)], { my $t = TT; $t(5) }',
    't q[$t("7")], { my $t = TT; $t("7") }',
    't q[$t(1, 2)], { my $t = TT; $t(1, 2) }',
    't q[$t()], { my $t = TT; $t() }',
    't q[T.(5)], { TT.(5) }',
    't q[T() $x], { (sub (TT() $x) { $x })(5) }',
    't q[T(Str) $x], { (sub (TT(Str) $x) { $x })("7") }',
    't q[my T() $v], { my TT() $v = 5; $v }',
    't q[--> T()], { (sub (--> TT()) { 5 })() }',
    't q[T().^coerce], { TT().^coerce(5) }';

my @types =
    # the scalars
    'Str' => '', 'Int' => '', 'Num' => '', 'Rat' => '', 'Bool' => '', 'Complex' => '', 'FatRat' => '',
    'Numeric' => '', 'Real' => '', 'Stringy' => '', 'Cool' => '', 'Any' => '', 'Mu' => '', 'UInt' => '',
    # time and versions
    'Duration' => '', 'Instant' => '', 'Date' => '', 'DateTime' => '', 'Version' => '',
    # lists and hashes
    'List' => '', 'Array' => '', 'Seq' => '', 'Slip' => '', 'Capture' => '', 'Range' => '', 'Pair' => '',
    'Hash' => '', 'Map' => '', 'Set' => '', 'SetHash' => '', 'Bag' => '', 'BagHash' => '', 'Mix' => '',
    'Array[Int]' => '', 'Hash[Int]' => '',
    # bytes and code points
    'Blob' => '', 'Buf' => '', 'utf8' => '', 'buf8' => '', 'blob16' => '', 'Blob[uint16]' => '', 'Uni' => '',
    # what has no coercion to it
    'IO::Path' => '', 'IO::Handle' => '', 'Positional' => '', 'Callable' => '', 'Exception' => '',
    'X::AdHoc' => '', 'Promise' => '', 'Supply' => '', 'Channel' => '', 'Match' => '', 'Whatever' => '',
    # what answers a call itself
    'Order' => '', 'Signal' => '', 'Junction' => '', 'Code' => '', 'Failure' => '',
    # natives and allomorphs
    'int' => '', 'num' => '', 'str' => '', 'uint8' => '', 'IntStr' => '', 'Allomorph' => '',
    # a user's types
    'Plain'       => 'class Plain { has $.v };',
    'WithCoerce'  => 'class WithCoerce { has $.v; method COERCE($x) { self.new(v => "co " ~ $x.raku) } };',
    'MultiCoerce' => 'class MultiCoerce { has $.v; multi method COERCE(Int $x) { self.new(v => "int") }; multi method COERCE(List $x) { self.new(v => "list") } };',
    'SubCoerce'   => 'class SubCoerce { has $.v; submethod COERCE($x) { self.new(v => "sub " ~ $x.raku) } };',
    'NewOne'      => 'class NewOne { has $.v; method new($v) { self.bless(:$v) } };',
    'NewTwo'      => 'class NewTwo { has $.v; method new($a, $b) { self.bless(v => "$a-$b") } };',
    'NewSlurpy'   => 'class NewSlurpy { has $.v; method new(*@a) { self.bless(v => @a.join("+")) } };',
    'NewMulti'    => 'class NewMulti { has $.v; multi method new(Int $x) { self.bless(v => "int") }; multi method new(@x) { self.bless(v => "list") } };',
    'CallMe'      => 'class CallMe { method CALL-ME(|c) { "call-me " ~ c.list.raku ~ " " ~ c.hash.keys.sort } };',
    'CallMeAndCoerce' => 'class CallMeAndCoerce { method CALL-ME(|c) { "call-me " ~ c.list.raku ~ " " ~ c.hash.keys.sort }; method COERCE($x) { "coerce" } };',
    'CoerceWrong' => 'class CoerceWrong { method COERCE($x) { "a Str" } };',
    'CoerceDies'  => 'class CoerceDies { method COERCE($x) { die "no" } };',
    'Child'       => 'class Base { has $.v; method COERCE($x) { self.new(v => "co " ~ $x.raku) } }; class Child is Base { };',
    'MyInt'       => 'class MyInt is Int { };',
    'MyStr'       => 'class MyStr is Str { };',
    'MyList'      => 'class MyList is List { };',
    'MyHash'      => 'class MyHash is Hash { };',
    'RolePlain'   => 'role RolePlain { has $.v };',
    'RoleCoerce'  => 'role RoleCoerce { has $.v; method COERCE($x) { self.new(v => "co " ~ $x.raku) } };',
    'Par[Int]'    => 'role Par[::T] { has $.v; method COERCE($x) { self.new(v => T.^name ~ " " ~ $x.raku) } };',
    'Even'        => 'subset Even of Int where * %% 2;',
    'SubOfCoerce' => 'class Base { has $.v; method COERCE($x) { self.new(v => "co " ~ $x.raku) } }; subset SubOfCoerce of Base where *.v.chars > 2;',
    'Col'         => 'enum Col <red green blue>;',
    'Gram'        => 'grammar Gram { token TOP { \d+ } };',
    'Outer::Inner' => 'class Outer { class Inner { has $.v; method COERCE($x) { self.new(v => "co " ~ $x.raku) } } };',
    'Alias'       => 'class Plain2 { has $.v; method COERCE($x) { self.new(v => "co " ~ $x.raku) } }; my constant Alias = Plain2;';

# The argument has a method of the type's name: it answers first, and what it
# answers has to be of the type. SRC is the argument.
my $sources = q:to/SRC/.lines.join(' ');
    class Target { has $.v; method COERCE($x) { self.new(v => "COERCE") } };
    class Has { method Target { Target.new(v => "its own") }; method Int { 42 }; method Str { "s" };
                method Date { Date.new(2020, 1, 2) }; method List { (7, 8) }; method Hash { %(a => 1) };
                method Version { "not a Version" }; method Set { set 3 }; method Blob { Blob.new(9) } };
    class Lacks { };
    class Fallback { method FALLBACK($n, |c) { "fallback $n" } };
    SRC
my @src-ways =
    't q[T(SRC)], { TT(SRC) }',
    't q[T(SRC, SRC)], { TT(SRC, SRC) }',
    't q[$t(SRC)], { my $t = TT; $t(SRC) }',
    't q[T() $x], { (sub (TT() $x) { $x })(SRC) }',
    't q[my T() $v], { my TT() $v = SRC; $v }',
    't q[--> T()], { (sub (--> TT()) { SRC })() }',
    't q[T().^coerce], { TT().^coerce(SRC) }';
my @src-types = <Target Int Str Date List Hash Version Set Blob Num>;
my @srcs = 'has-the-method' => 'Has.new', 'lacks-it' => 'Lacks.new', 'has-a-fallback' => 'Fallback.new',
           'a-type-object' => 'Has';

my $out = q:to/HEAD/;
    # `T(args)` is one rule for every type: a `CALL-ME` of the type answers; a
    # name with nothing in its parentheses, or a type, is the coercion type;
    # one positional argument is coerced, several are coerced as the List of
    # them, and a named one refuses. To coerce a value is to give it back when
    # it is of the type already, else to ask the value for a method of the
    # type's name, else the type's COERCE, else the type's constructor.
    # One probe a type; its lines are the ways of asking, in the order
    #   T(5)   T("7")   T(1, 2)   T(|@two)   T(|@none)   T(5, :x)   T(:x)   T(Any)
    #   a type held in a variable: $t(5)  $t("7")  $t(1, 2)  $t()      T.(5)
    #   a T() parameter   a T(Str) parameter   a T() variable   a --> T() routine
    #   T().^coerce
    # each as the type of the answer and its gist, or the exception.
    # The `arg-…` probes are the other half: an argument that has a method of
    # the type's name, lacks one, or has a FALLBACK, against ten types.
    # GENERALISE-PLAN phase 4, the opt-out list. Generated by
    # t/siblings/gen/type-calls.raku; edit that, not this file.
    HEAD
for @types -> (:key($type), :value($decl)) {
    my $name = $type.subst(/<-[\w]>+/, '-', :g).subst(/'-' $/, '');
    $out ~= "=== $name\n$setup $decl" ~ @ways.map({ ' ' ~ .subst('TT', $type, :g) ~ ';' }).join ~ "\n";
}
for @srcs -> (:key($name), :value($src)) {
    $out ~= "=== arg-$name\n$setup $sources";
    for @src-types -> $type {
        $out ~= " say q[--- $type];"
              ~ @src-ways.map({ ' ' ~ .subst('TT', $type, :g).subst('SRC', $src, :g) ~ ';' }).join;
    }
    $out ~= "\n";
}
$*PROGRAM.parent.parent.add('families/type-call-is-one-rule.txt').spurt: $out;
say "type-call-is-one-rule  {+@types + @srcs}";
