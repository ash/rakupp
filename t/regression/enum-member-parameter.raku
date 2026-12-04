# A parameter written as a bare enum member is a literal: `sub one(a)` takes a
# and nothing else (it took b), and `multi f(a)` is narrower than
# `multi f(E $e)` wherever it is declared (it lost). The name was read as a
# type nothing resolved.
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

enum E <a b c>;

multi f(a) { "first" }
multi f(E $e) { "other {$e.key}" }
ck f(a), 'first', 'the member candidate';
ck f(b), 'other b', 'another member goes to the typed one';

multi n(E $) { "plain" }
multi n(c) { "late literal" }
ck n(c), 'late literal', 'declared after the typed candidate';
ck n(a), 'plain', 'and the rest';

multi o(Int $) { "int" }
multi o(b) { "lit" }
ck o(b), 'lit', 'narrower than Int';
ck o(1), 'int', 'the member is not its value';

multi m(E::c) { "qualified" }
multi m(E $) { "plain" }
ck m(c), 'qualified', 'a qualified member';
ck m(a), 'plain', 'not the others';

enum Colour <red green blue>;
multi name(red) { "R" }
multi name(green) { "G" }
multi name(blue) { "B" }
ck Colour.^enum_value_list.map(&name).join, 'RGB', 'one candidate per member';
ck (red, blue, red, green, red).map(&name).join, 'RBRGR', 'called again and again';

sub one(a) { "ok" }
ck one(a), 'ok', 'a plain sub';
ck (try one(b)) // $!.^name, 'X::TypeCheck::Binding::Parameter', 'refuses another member';
ck (try one(0)) // $!.^name, 'X::TypeCheck::Binding::Parameter', 'and the value';

my &blk = -> b { "blk b" };
ck blk(b), 'blk b', 'a pointy block';
ck (try blk(a)) // $!.^name, 'X::TypeCheck::Binding::Parameter', 'refuses too';

class C {
    multi method m(a) { "ma" }
    multi method m(E $) { "me" }
}
ck C.m(a), 'ma', 'a multi method';
ck C.m(b), 'me', 'its typed candidate';

# members that share a value are still two members
enum T (t1 => 1, t2 => 1, t3 => 2);
multi sv(t1) { "t1" }
multi sv(T $) { "T" }
ck sv(t1), 't1', 't1';
ck sv(t2), 'T', 't2 has the same value and is not t1';

# core enums
multi k(Less) { "less" }
multi k(Order $o) { "order" }
ck k(Less), 'less', 'Less';
ck k(More), 'order', 'More';
multi w(Less) { "<" }
multi w(Same) { "=" }
multi w(More) { ">" }
ck (w(1 <=> 2), w(2 <=> 2), w(3 <=> 2)).join, '<=>', 'the Order of a comparison';

# the signature shows the member
ck &one.signature.raku, ':(E::a)', 'signature.raku';
ck &one.signature.params[0].type.raku, 'E', 'typed by its enum';
ck &one.signature.params[0].constraints.raku, 'all(E::a)', 'constrained to the member';
ck &one.arity, 1, 'arity';

# what was right stays
multi q(E $ where a) { "wa" }
multi q(E $) { "e" }
ck q(a), 'wa', 'a where clause';
sub t(E $e) { $e.key }
ck t(b), 'b', 'typed by the enum';
multi p(1) { "one" }
multi p(Int $) { "int" }
ck p(1), 'one', 'an Int literal';
ck p(b), 'one', 'a member whose value it is matches it';

say "PASS";
