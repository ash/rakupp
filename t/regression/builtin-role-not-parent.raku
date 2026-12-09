# Issue #293: a built-in role named in a class's first `does` became the
# class's parent. It showed in `.^mro`, and `nextwith` in `method new` went
# to the role, which has no `new`. It is now composed, as a user role is.
# Siblings: t/siblings/families/builtin-role-not-parent.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

class C does Associative { has %.h; method new(*%a) { nextwith(h => %a) } }
check C.new(a => 1).h, {a => 1}, 'nextwith in new goes past the role';
check C.^mro.map(*.^name).List, <C Any Mu>, 'Associative is not in .^mro';
check C.^roles.map(*.^name).List, ('Associative',), 'it is in .^roles';
check C ~~ Associative, True, 'C ~~ Associative';
check C.does(Associative), True, 'C.does(Associative)';

class D does Positional does Iterable { method AT-POS($i) { $i * 2 } }
check D.^mro.map(*.^name).List, <D Any Mu>, 'two built-in roles';
my @a := D.new;
check @a[5], 10, 'binds to an @ variable and answers AT-POS';

class S does Stringy { }
check S.^mro.map(*.^name).List, <S Any Mu>, 'Stringy';
class M does Real { has $.v; method Bridge { $!v.Num } }
check M.^mro.map(*.^name).List, <M Any Mu>, 'Real';
check M.new(v => 2) + 1, 3e0, 'a Real still does arithmetic';

class P { method p { "p" } }
class K does Positional is P { }
check K.^mro.map(*.^name).List, <K P Any Mu>, 'the `is` parent is the parent';
check K.new.p, 'p', 'and its methods are inherited';

class C2 is C { }
check C2.^mro.map(*.^name).List, <C2 C Any Mu>, 'a subclass';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
