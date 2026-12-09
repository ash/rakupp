# A class that composes Setty, Baggy or Mixy is built from positionals and
# holds them. 5f7b4bd1 (#293) composed the role and lost its storage, so
# `C.new(<a a b>)` died X::Constructor::Positional (S02-types/baggy.t).
# Siblings: t/siblings/families/quanthash-role-storage.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

class B does Baggy { }
class S does Setty { }
class M does Mixy  { }
for B, S, M -> $c {
    check $c.new(<a a b>).elems, 2, "{$c.^name}.new takes the elements";
    check $c.^mro.map(*.^name).List, ($c.^name, 'Any', 'Mu'), "{$c.^name}: the role is not in .^mro";
}
role R1 does Baggy { }
role R2 does R1 { }
class T does R2 { }
check T.new(<a a b>).elems, 2, 'through two roles';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
