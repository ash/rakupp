# A natively compiled program declares its enums to the runtime, as the
# interpreter's `enum` statement does. Compiled, the members were C++ statics
# and the type a bare type object with no table: `E.keys` was empty, `E.enums`
# no method, `E(1)` an undefined routine, `a.succ` the Int 1, and `my E $x = 1`
# was accepted. t/run.raku also builds this file with --exe and runs the binary.
# Every line answers the same under Rakudo 2026.11.

my @fail;
sub ck($got, $want, $desc) { @fail.push: "$desc — got {$got.raku}, want {$want.raku}" unless $got eqv $want }

enum E <a b c>;
enum F <m n>;

# the type object answers from the table
ck E.keys.sort.List, <a b c>, 'keys';
ck E.values.sort.List, (0, 1, 2), 'values';
ck E.pairs.sort.raku, '(:a(0), :b(1), :c(2)).Seq', 'pairs';
ck E.kv.elems, 6, 'kv';
ck E.antipairs.sort.raku, '(0 => "a", 1 => "b", 2 => "c").Seq', 'antipairs';
ck E.invert.sort.raku, '(0 => "a", 1 => "b", 2 => "c").Seq', 'invert';
ck E.enums.sort.raku, '(:a(0), :b(1), :c(2)).Seq', 'enums';
ck E.enums.^name, 'Map', 'enums is a Map';
ck E.pick(*).sort.raku, '(E::a, E::b, E::c).Seq', 'pick(*)';
ck E.roll(4).elems, 4, 'roll';
ck F.keys.sort.List, <m n>, 'a second enum keeps its own table';

# …wherever the type is asked
my $t = E;
ck $t.keys.elems, 3, 'the type held in a variable';
sub names($ty) { $ty.keys.sort.List }
ck names(E), <a b c>, 'passed to a sub';
sub inside { E.enums.elems }
ck inside(), 3, 'asked inside a sub';
class C { method n { E.values.sum } }
ck C.new.n, 3, 'asked inside a method';
ck "{E.keys.sort}", 'a b c', 'in a string';

# the type called is the member with that value
ck E(1).raku, 'E::b', 'E(1)';
ck E(c).raku, 'E::c', 'E(member)';
ck F(0).raku, 'F::m', 'the other enum';
ck E(7).defined, False, 'no member has that value';

# a member knows its enum
ck a.succ.raku, 'E::b', 'succ';
ck c.pred.raku, 'E::b', 'pred';
ck b.enums.elems, 3, 'a member answers enums too';
ck b.pair.raku, ':b(1)', 'pair';
ck b.WHAT.raku, 'E', 'WHAT';
ck (c, a, b).sort.raku, '(E::a, E::b, E::c).Seq', 'members sort';

# …and the type is one
ck a ~~ E, True, 'a member is an E';
ck 1 ~~ E, False, 'an Int is not';
ck n ~~ E, False, 'a member of another enum is not';
ck E ~~ Int, True, 'the enum is an Int';
my E $x = b;
ck $x.raku, 'E::b', 'a typed variable';
my $one = 1;
ck (try { my E $bad = $one; 1 }).defined, False, 'a typed variable refuses an Int';
sub f(E $e) { $e.key }
ck f(c), 'c', 'a typed parameter';

if @fail { note "FAILED: $_" for @fail; say 'FAIL' } else { say 'PASS' }
