# Found while rechecking S02-types, S03-binding, S03-buf, S03-feeds, S03-junctions

## Raku++: .isa(Junction) is False for a junction
Law: S03-junctions/operators.raku#19
Program: `say any(1, 2).isa(Junction)`
Rakudo: True Raku++: False Right: True; any(1, 2).WHAT is Junction and any(1, 2) ~~ Junction is True on both, and Roast (misc.t 15) asks it with isa-ok.

## Raku++: set, bag and mix take the itemized lists of a list apart
Law: S02-types/quanthash-cases.raku#1
Program: `my $l = ($(1, 2), $(3, 4)); say set($l.list).elems; say Set.new($l.list).elems`
Rakudo: 2 and 2 Raku++: 4 and 2 Right: 2 and 2; one argument is iterated once, its items are the elements (Roast, set.t 421-424), and Raku++ does so itself in Set.new.

## Raku++: a hyper operator with a Set on one side does not refuse
Law: S02-types/quanthash-cases-2.raku#43
Program: `my $s = set(1, 2); say (try $s «+» [3, 4]).raku; say (try $s »+« set(3, 4)).raku`
Rakudo: Any and Any (it throws) Raku++: Set.new(1,2) and a Set of four Right: an exception in all five forms (Roast, set.t 228-232); a set has no order to pair the elements by.

## Rakudo: SetHash.new.grabpairs is a Pair with Nil for a key
Law: S02-types/quanthash-cases-2.raku#47, S02-types/set-views.raku#45 (Set.new.pickpairs gives it too)
Program: `say SetHash.new.grabpairs.raku, BagHash.new.grabpairs.raku, MixHash.new.grabpairs.raku`
Rakudo: (Nil) => Bool::True, Nil, Nil Raku++: Nil, Nil, Nil Right: Nil for all three; there is nothing to grab.

## Both: rolling or picking -Inf times
Law: S02-types/quanthash-cases-2.raku#48
Program: `say (try <a b>.Bag.roll(-Inf)[^3]).raku; say <a b>.Set.roll(-Inf).raku`
Rakudo: X::Numeric::CannotConvert for a Bag, ().Seq for a Set Raku++: an endless list from .roll and every key from .pick, for a Set as well (only an empty one gives nothing), as if it were Inf Right: ().Seq for both; less than nothing is nothing, as -1 gives and as Roast asks of a Set (set.t 264).

## Raku++: a list that holds a variable is not identical to itself
Law: S02-types/hash-cases.raku#26
Program: `my $a = 42; my $l = ($a,); say $l === $l; my $c = \($a); say $c.Capture === $c`
Rakudo: True and True Raku++: False and False Right: True and True; a value is always === itself, and Capture.Capture gives the capture back (Roast, capture.t 212). With a literal in the place of $a Raku++ says True.

## Raku++: `if => 3` by EVAL is not a pair
Law: S02-types/hash-cases.raku#11
Program: `use MONKEY-SEE-NO-EVAL; my %h = EVAL "if => 3"; say %h.raku`
Rakudo: {:if(3)} Raku++: X::Syntax::InfixInTermPosition; the same for unless, for, while and return, and `sub => 3` gives a Callable Right: the pair; a name before => is always a key, and `my %h = if => 3` works in Raku++ itself. The fault is at the beginning of a statement.

## Raku++: binding to an element of a missing key puts the key in at once
Law: S02-types/list-cases.raku#32
Program: `my ($j, $k) = <a b>; my %g; my $c := %g{$j}{$k}; say %g.elems; my @g; my $i = 1; my $d := @g[$i][0]; say @g.elems`
Rakudo: 0 and 0 Raku++: 1 and 2 Right: 0 and 0 until something is assigned through $c (Roast, autovivification.t); with both keys written as <a><b> Raku++ says 0 too.

## Raku++: an array with a star among its dimensions has no room
Law: S02-types/list-cases.raku#48
Program: `my @md[*;*;2]; @md[0;0;0] = "foo"; say @md[0;0;0]`
Rakudo: foo Raku++: Index 0 for dimension 1 out of range (must be 0..-1) Right: foo; a star dimension grows (Roast, multi_dimensional_array.t 35-40, still marked skip for Rakudo, which can do it now).

## Raku++: a list takes the value of a variable at once, not the variable
Law: S02-types/list-cases.raku#50
Program: `my $b = 1; my @s = $b, $b++, $b; say @s`
Rakudo: [2 1 2] Raku++: [1 1 2] Right: [2 1 2]; the comma makes a List of the containers, and the assignment reads them when all its parts have run.

## Both: binding to a negative index given in a variable
Law: S02-types/list-cases.raku#15
Program: `my @arr = <a b c>; my $i = -2; { @arr[$i] := 42; CATCH { default { say .^name } } }`
Rakudo: X::OutOfRange Raku++: X::OutOfRange Right: X::Subscript::Negative (Roast, array.t 265, marked todo for Rakudo).

## Raku++: an anonymous sub does not check what `returns` says
Law: S02-types/type-cases.raku#16
Program: `my &f = sub (Bool $p) returns Str { $p ?? "ok" !! -1 }; say (try f(False)).raku`
Rakudo: Nil (it throws X::TypeCheck::Return) Raku++: -1 Right: the exception; a named sub with the same line throws in Raku++.

## Raku++: a Stash is not a Hash
Law: S02-types/type-cases.raku#19, S02-types/which.raku#11
Program: `say Stash.new ~~ Hash`
Rakudo: True Raku++: False Right: True; class Stash is Hash in the docs.

## Rakudo: a state variable that `is BagHash` in a loop dies on the second turn
Law: S02-types/type-cases.raku#23, S02-types/subset.raku#30
Program: `sub t() { my $g; for ^2 { state %h is BagHash; %h<a>++; $g = %h<a> }; $g }; say t()`
Rakudo: X::Multi::NoMatch, no STORE for BagHash:U Raku++: 2 Right: 2 (Roast, is-type.t 45-47, marked skip for Rakudo).

## Rakudo: the sum of two objects of a class that is a BagHash loses the class
Law: S02-types/quanthash-cases-2.raku#52
Program: `class MyBagHash is BagHash { }; my $x = MyBagHash.new("a"); say ($x (+) $x).^name; say ($x (|) $x).^name`
Rakudo: BagHash and MyBagHash Raku++: MyBagHash and MyBagHash Right: MyBagHash both times; a class that is a Bag keeps its name in Rakudo too (Roast, bag.t 625).

## Both: an array fed back into itself does not end up with the result alone
Law: S03-feeds/basic.raku#10, #19 and, for Rakudo, #20
Program: `my @d = 1, 2, 5; @d <== eager grep { $_ % 2 } <== @d; say @d.raku`
Rakudo: [1, 2, 5, 1, 5] Raku++: [().Seq, [1, 2, 5]] Right: [1, 5] (Roast, basic.t 66-72, marked todo for Rakudo); `eager` takes the source before the array is filled.

## Both: what is fed fills an optional parameter
Law: S03-feeds/basic.raku#7
Program: `sub f($k, $n = "none", *@r) { "$k, $n, @r[]" }; say ((1, 2) ==> f(9))`
Rakudo: 9, 1 2, and an empty @r Raku++: the same Right: the fed list goes to the slurpy, and $n keeps its default; a feed appends to the slurpy arguments of the call.

## Both: a feed into an array runs its whole source at once
Law: S03-feeds/basic.raku#16
Program: `my $calls = 0; my @o <== gather for 1 .. 10 { $calls++; .take }; say $calls`
Rakudo: 10 Raku++: 10 Right: nothing is taken before an element is asked for, then one call for the first (Roast, basic.t 119-123, marked todo for Rakudo).

## Raku++: sort puts an element that is bound to a variable in the wrong place
Law: S03-binding/binding.raku#39
Program: `my @a = "x", "y", "z"; my $u = "q"; @a[1] := $u; $u = "À"; say @a.sort`
Rakudo: (x z À) Raku++: (À x z) Right: (x z À), which Raku++ gives too when the same strings are not bound; the values of a hash do the same.

## Raku++: a % variable can be bound to what is no hash
Law: S03-binding/binding.raku#43, S02-types/subset.raku#27
Program: `my %h := 1; say "accepted"`
Rakudo: X::TypeCheck::Binding Raku++: accepted Right: the exception, as Raku++ itself gives for `my @a := 1`.

## Raku++: variables bound together in a list do not follow what they are bound to
Law: S03-binding/binding.raku#49
Program: `my ($a, $b); my $c = "c"; ($a, $b) := ($c, $c); $c = "d"; say "$a $b"`
Rakudo: does not compile, "Cannot use bind operator with this left-hand side" Raku++: c c Right: d d (Roast, S03-binding, 80-85, marked skip for Rakudo); := binds containers.

## Rakudo: := with a list of names or a signature before it
Law: S03-binding/binding.raku#49, #50
Program: `my ($a, $b) = 1, 2; ($a, $b) := ($b, $a); say "$a $b"`
Rakudo: does not compile, X::Bind Raku++: 2 1 Right: 2 1; `:(:$a) := (:a<foo>)` dies in Rakudo as well (Roast, S03-binding, 64-68 and 129-132, marked skip for Rakudo).
