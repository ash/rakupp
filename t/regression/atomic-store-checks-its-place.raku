# `$x ⚛= "a"` and `cas` put a Str in a compiled `my Int $x`, and in the elements
# of an `Int @a` and in `has Int $!n` everywhere: they take what `=` takes.
use Test;
plan 15;
sub refused(&store) { my $r = True; try { store(); $r = False }; $r }
my Int $x = 5;
ok refused({ $x ⚛= "a" }), 'a Str is refused by a my Int'; is $x, 5, '…which keeps its value';
{ my Int $y = 5; try { $y ⚛= "a" }; is $y, 5, 'in a block' }
sub f { my Int $y = 5; try { $y ⚛= "a" }; try { cas($y, 5, "b") }; try { cas($y, { "c" }) }; $y }
is f(), 5, 'in a routine, with cas too';
my Int @a = 1, 2; my Int %h = k => 1;
ok refused({ @a[0] ⚛= "a" }), 'an element of an Int @a refuses it'; is @a, "1 2", '…and is kept';
try { @a[5] ⚛= "a" }; is @a.elems, 2, 'a refused element does not make the array longer';
ok refused({ cas(%h<k>, 1, "b") }), 'cas into an element of an Int %h'; is %h<k>, 1, '…which is kept';
class C { has Int $!n = 5; method go($v) { try { $!n ⚛= $v }; $!n } }
is C.new.go("a"), 5, 'an attribute refuses it'; is C.new.go(7), 7, '…and takes an Int';
$x ⚛= Nil; ok $x === Int, 'a Nil leaves the type object';
my $d is default(42) = 1; $d ⚛= Nil; is $d, 42, '…or the default';
my $u = 1; $u ⚛= "any"; is $u, "any", 'an untyped variable takes anything';
my Int $n = 0; await (^4).map: { start { for ^200 { cas $n, { $_ + 1 } } } };
is $n, 800, 'cas from four threads loses nothing';
