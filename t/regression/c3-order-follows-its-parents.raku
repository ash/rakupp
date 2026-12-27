# Regression: the C3 order of a class of several parents is kept between method
# lookups (src/InterpreterCalls.cpp, c3Order), and a parent that comes or goes
# after the first lookup is seen by the next one, at any depth.
#
# Rakudo refuses a parent for a composed class, so under it the test passes
# without running. Contract: exit 0 + last line PASS.
use MONKEY-TYPING;
unless $*RAKU.compiler.name eq 'Raku++' { say 'PASS'; exit 0 }

my @fail;
sub check($what, $got, $want) { @fail.push("$what: got {$got.raku}, expected {$want.raku}") unless $got eqv $want }

class G  { method g { 'g' } }
class A  { method a { 'a' } }
class B  { method b { 'b' } }
class D  { method d { 'd' }; method b { 'd-b' } }
class E  { method e { 'e' } }
class C  is A is B { }
class CC is C is G { }

my $o = C.new;
my $oo = CC.new;
check 'before', ($o.a, $o.b, $o.can('d').elems, $oo.b, $oo.g, $oo.can('e').elems), ('a', 'b', 0, 'b', 'g', 0);

C.^add_parent(D);
check 'a parent of the class', ($o.d, $o.b), ('d', 'b');
check 'a parent of its child\'s parent', ($oo.d, $oo.b, $oo.g), ('d', 'b', 'g');

B.^add_parent(E);
check 'a parent of a parent', ($o.e, $oo.e), ('e', 'e');
check 'the mro says the same', CC.^mro.map(*.^name).List, <CC C A B E D G Any Mu>.List;

EVAL 'use MONKEY-TYPING; augment class E { method late { "late" } }';
check 'a method of a far parent', ($o.late, $oo.late), ('late', 'late');

# many classes of two parents, made and dropped: no order outlives its class
my $sum = 0;
for ^200 -> $n {
    my $c = EVAL "my class X \{ method m \{ $n \} \}; my class Y \{ \}; my class Z is Y is X \{ \}; Z.new";
    $sum += $c.m + $c.m;
}
check 'classes made at run time', $sum, 39800;

.say for @fail;
say @fail ?? 'FAIL' !! 'PASS';
exit @fail ?? 1 !! 0;
