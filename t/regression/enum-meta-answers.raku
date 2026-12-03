# An enum's metaobject answers for the enum: `E.^elems` counts its members
# (it was 1), `E.^isa(Int)` holds as `E.^mro` says (it was False), `E.^roles`
# is a list (it was no method), `E.^can("key")` finds Enumeration's method,
# and a member or a core enum answers alike.
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

enum E <a b c>;
enum S (s1 => "one", s2 => "two");

ck E.^elems, 3, 'E.^elems';
ck S.^elems, 2, 'an enum of pairs';
ck a.^elems, 3, 'asked of a member';
ck a.WHAT.^elems, 3, 'asked of the type by name';
ck Bool.^elems, 2, 'Bool';
ck Order.^elems, 3, 'Order';
ck E.elems, 1, 'the type object is one item';

ck so E.^isa(Int), True, 'E.^isa(Int)';
ck so E.^isa(Cool), True, 'E.^isa(Cool)';
ck so E.^isa(Str), False, 'E.^isa(Str)';
ck so S.^isa(Str), True, 'a Str enum';
ck so a.^isa(E), True, 'a member is an E';
ck so Order.^isa(Int), True, 'Order.^isa(Int)';

ck E.^does(Enumeration), True, 'E.^does(Enumeration)';
ck a.does(Enumeration), True, 'a.does(Enumeration)';
ck E.does(Enumeration), True, 'E.does(Enumeration)';
ck Less.does(Enumeration), True, 'Less.does(Enumeration)';
ck True.does(Enumeration), False, 'Bool is stored natively';
ck E.^does(Positional), False, 'not Positional';
ck E.^does(Real), True, 'its value type is Real';
ck 5.does(Enumeration), False, 'an Int is no enum';

ck E.^mro.map(*.^name).List, <E Int Cool Any Mu>, 'E.^mro';
ck Order.^mro.map(*.^name).List, <Order Int Cool Any Mu>, 'Order.^mro';
ck E.^parents.map(*.^name).List, ('Int',), 'E.^parents';
ck S.^parents(:all).map(*.^name).List, <Str Cool Any Mu>, 'S.^parents(:all)';
ck E.^roles.elems, 0, 'E.^roles';

ck so E.^can("key"), True, 'E.^can("key")';
ck so E.^can("nosuch"), False, 'E.^can("nosuch")';
ck E.^find_method("value").defined, True, 'E.^find_method';
ck E.^methods(:local).map(*.name).sort.join(' '),
   'ACCEPTS CALL-ME COERCE Int Numeric Real Str WHICH clone enums gist key kv new pair pick pred raku roll succ value',
   'E.^methods(:local)';
ck E.^methods.first(*.name eq "key")(b), 'b', 'a method object is callable';
ck so E.^methods.map(*.name).grep("abs"), True, 'the value type follows';

ck a.HOW.^name, 'Perl6::Metamodel::EnumHOW', 'a member is made by EnumHOW';
ck Less.HOW.^name, 'Perl6::Metamodel::EnumHOW', 'a core member';

# a class is asked as before
class C { has $.x; method m { } }
ck so C.^isa(Any), True, 'a class';
ck C.^does(Enumeration), False, 'a class is no enum';

say "PASS";
