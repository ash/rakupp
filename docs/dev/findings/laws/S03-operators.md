# Found by the laws of S03-operators

## Raku++: .pred of the smallest word throws instead of failing
Law: S03-operators/autoincrement-words.raku#2
Program: `my $t = "AAA".pred; say $t ~~ Failure; $t.so`
Rakudo: True. Raku++: dies, "Decrement out of range". Right: a Failure, as `--$s` already gives on both (Roast autoincrement-range.t:19).

## Raku++: succ and pred of the type object Bool are numbers
Law: S03-operators/autoincrement-words.raku#7
Program: `say Bool.pred.raku, Bool.succ.raku`
Rakudo: Bool::FalseBool::True. Raku++: -11. Right: Bools; an undefined Bool steps as False, as `++` and `--` do on both.

## Raku++: a Pair whose key is a Rat with denominator zero dies as it is made
Law: S03-operators/arith-edges.raku#36
Program: `my $p = Rat.new(-1,0) => 5; say $p.value`
Rakudo: 5. Raku++: X::Numeric::DivideByZero, "when coercing Rational to Str". Right: a Pair keeps its key as it is; nothing asked for its text.

## Rakudo: (^) changes its left operand
Law: S03-operators/sets-typed.raku#23
Program: `my $m = (b => -1).Mix; my $r = $m (^) set(); say $m.raku, $r.raku`
Rakudo: ("b"=>1).Mix("b"=>1).Mix. Raku++: ("b"=>-1).Mix("b"=>1).Mix. Right: the Raku++ one: a Mix is immutable, and an operator does not write into its operand.

## Rakudo: (-) with an empty Set first writes into the one shared empty Mix
Law: S03-operators/sets-typed.raku#24
Program: `my $m = <a b>.Mix; say infix:<(-)>(set(), $m, $m).raku for 1, 2; say mix().raku`
Rakudo: -2 of each, then -4 of each, and mix() is then ("a"=>-4,"b"=>-4).Mix. Raku++: -2 of each both times, and mix() is mix(). Right: the Raku++ one: the same question has the same answer, and an empty Mix is empty.

## Rakudo: (<) on Bags depends on the order of the hash
Law: S03-operators/sets-typed.raku#22, S02-types/bag.raku#37
Program: `for ^5 { print <a b>.Set (<) (a => 2, b => 1).Bag, " " }`
Rakudo: False False True True True (changes from run to run). Raku++: True five times. Right: True: every count on the left is no larger, and one is smaller. Also wrong the other way: (a => 2, b => 1).Bag (<) (a => 3, c => 1).Bag is sometimes True, though b is not on the right at all.

## Rakudo: (&) of two hashes keeps a key whose value is false
Law: S03-operators/sets-typed.raku#21
Program: `say ({ a => 0, b => 1 } (&) { a => "x", b => 2 }).keys.sort`
Rakudo: (a b). Raku++: (b). Right: (b): a hash made into a Set has only the keys with a true value, and { a => 0, b => 1 }.Set has only b.

## Raku++: a slice with a slipped subscript is taken as one element
Law: S03-operators/assign-forms.raku#18
Program: `my @a; @a[|(1, 0)] = 5, 6; say @a.raku`
Rakudo: [6, 5]. Raku++: [Any, Any, (5, 6)]. Right: [6, 5], as for @a[1, 0].

## Raku++: a list assignment to one variable in parentheses works out the whole right side
Law: S03-operators/assign-forms.raku#29
Program: `my $n = 0; my $x; ($x,) = (1 .. 1000).map({ $n++; $_ }); say $n`
Rakudo: 1. Raku++: 1000. Right: 1: no more is taken from a lazy list than there are variables. The same for my ($x) = ...

## Raku++: (^) of a BagHash or a MixHash gives the immutable kind
Law: S03-operators/sets-typed.raku#2
Program: `say (<a b>.BagHash (^) <b c>).^name, " ", (<a b>.MixHash (^) <b c>).^name`
Rakudo: BagHash MixHash. Raku++: Bag Mix. Right: the kind of the left operand, as the other set operators give on both engines.

## Raku++: a key is found in a list that holds a Pair with that key
Law: S03-operators/sets-typed.raku#17
Program: `my $p = d => 2; say "d" (elem) (d => 2,), " ", $p (elem) (d => 2,)`
Rakudo: False True. Raku++: True False. Right: False True: the elements of a list are its values, and here that is the Pair.

## Raku++: a negated comparison does not chain
Law: S03-operators/compare-edges.raku#23
Program: `say so(1 eq 1 !eq 1), so(3 === 3 !before 2 > 1), so(3 ~~ 2 !after 3)`
Rakudo: FalseTrueFalse. Raku++: TrueFalseTrue. Right: FalseTrueFalse: a op b op c is (a op b) && (b op c), negated or not.

## Raku++: a negated comparison of one thing gives the thing
Law: S03-operators/compare-edges.raku#22
Program: `say infix:<!eq>(42).raku`
Rakudo: Bool::True. Raku++: 42. Right: True, as infix:<eq>(42) is.

## Raku++: a junction of junctions against a one-junction
Law: S03-operators/compare-edges.raku#30
Program: `say so(all((4|5|6) + 3) == one(7|20))`
Rakudo: True. Raku++: False. Right: True: all of one any-junction is that junction, 7 is among its values, and 7 == 7.

## Raku++: a Complex without an imaginary part is === to the Int
Law: S03-operators/compare-edges.raku#37, S09-hashes/objecthash.raku#1 (1+0i as a key is found as 1)
Program: `say 3+0i === 3`
Rakudo: False. Raku++: True. Right: False: === demands the same type.

## Raku++: =:= in a block with a sigilless or raw parameter holds for another variable
Law: S03-operators/compare-edges.raku#45
Program: `my $foo = 1; my $bar = 1; say (-> \p { p =:= $foo })($bar), (-> \p { p =:= $foo })($foo)`
Rakudo: FalseTrue. Raku++: TrueTrue. Right: FalseTrue: $bar is not $foo, though they hold equal values.

## Raku++: Rat.new with a numerator and a denominator of many digits gives a Num
Law: S03-operators/compare-edges.raku#48
Program: `my $r = Rat.new(4000000000000000000000075, 1000000000000000000000019); say $r.^name, $r.nude`
Rakudo: Rat(4000000000000000000000075 1000000000000000000000019). Raku++: dies, no method nude on Num. Right: a Rat: Rat.new keeps the two numbers, whatever their size; only arithmetic may fall back to Num.

## Raku++: bitwise operators on a Num over 63 bits
Law: S03-operators/buf-edges.raku#14
Program: `say +^(2 ** 63).Num, " ", (2 ** 64).Num +< 1, " ", (2 ** 64).Num +> 1`
Rakudo: -9223372036854775809 36893488147419103232 9223372036854775808. Raku++: -9223372036854775808 18446744073709551614 4611686018427387903. Right: the Rakudo one: a whole Num becomes its Int first, and an Int has no limit.

## Raku++: ?| ?& ?^ of one thing give the thing
Law: S03-operators/buf-edges.raku#16
Program: `say infix:<?|>(0).raku, infix:<?&>(1).raku, infix:<?^>("").raku`
Rakudo: Bool::FalseBool::TrueBool::False. Raku++: 01"". Right: Bools: these operators work on Bools.

## Raku++: a regex is not a Method to .isa
Law: S03-operators/buf-edges.raku#17
Program: `say rx/a/.isa(Method)`
Rakudo: True. Raku++: False. Right: True: Regex is a subclass of Method.

## Raku++: the function form of xx with a Whatever gives a closure
Law: S03-operators/buf-edges.raku#25
Program: `my $n = 0; say infix:<xx>({ $n++ }, *)[^4].raku`
Rakudo: (0, 1, 2, 3). Raku++: WhateverCode.new. Right: the Rakudo one: an argument * of a call is the Whatever itself, and here means without an end.

## Raku++: an endless range from a great number overflows
Law: S03-operators/range-edges.raku#5
Program: `say (10 ** 20 .. *)[^3]`
Rakudo: (100000000000000000000 100000000000000000001 100000000000000000002). Raku++: (9223372036854775807 -9223372036854775808 -9223372036854775807). Right: the Rakudo one.

## Raku++: an endless range cuts an end that is not whole
Law: S03-operators/range-edges.raku#3
Program: `say (* .. 2.5).raku, " ", (2.5 ^.. *).min.raku`
Rakudo: -Inf..2.5 2.5. Raku++: -Inf..2 3.5. Right: the ends as they were written.

## Raku++: arithmetic on a range loses a role mixed into it
Law: S03-operators/range-edges.raku#19
Program: `role R { method m { "m" } }; my $r = (2 .. 5) but R; say ($r + 1).?m.raku`
Rakudo: "m". Raku++: Nil. Right: "m": Roast asks it, S03-operators/range.t:286-293.

## Raku++: the sum of a range of whole Rats or Nums is not an Int
Law: S03-operators/range-edges.raku#20
Program: `say (1.0 .. 10.0).sum.raku, " ", (1e0 .. 10e0).sum.raku, " ", (1.0 .. 10.1).sum.raku`
Rakudo: 55 55 55. Raku++: 55.0 55e0 55.0. Right: 55, the Int: Roast, S03-operators/range-int.t:486-490.

## Raku++: [%] of nothing gives Any
Law: S03-operators/grouping.raku#17
Program: `say ([%] ()).^name`
Rakudo: Failure. Raku++: Any. Right: a Failure (X::NoZeroArgMeaning), as Raku++ gives for [/], [+<], [+>] and [~&].

## Raku++: a chain of notandthen goes on past where it should stop
Law: S03-operators/grouping.raku#32
Program: `my @l; my sub t($n, \v) { @l.push($n); v }; my \r = (t(0, 1) notandthen t(1, Int) notandthen t(2, 5)); say r.raku, @l`
Rakudo: Empty[0]. Raku++: 5[0 2]. Right: the Rakudo one: the first is defined, so the answer is Empty and nothing else is worked out. Raku++ skips only the second and works out the third.

## Raku++: for over an array parameter that holds a mapped List runs no times
Law: S04-statement-modifiers/modifiers.raku#34. It is the statement modifier only: `for @p { $n++ }` and `for @p -> $x` run twice. It emptied the model of sets-typed.raku, whose domain now uses .Array.List
Program: `my $p = (1, 2).map(* + 1).List; sub g(@p) { my $n = 0; $n++ for @p; $n }; say g($p)`
Rakudo: 2. Raku++: 0. Right: 2. @p.elems gives 2 on both, and for @$p outside a sub runs twice. An .eager or .Array before .List hides it.

## Observed, in no law
`say (<a>.Set (^) (b => -1).Mix).raku`: Rakudo `("a"=>1,"b"=>1).Mix`, Raku++ `("a"=>1,"b"=>-1).Mix`. Not settled which is right.

## Rakudo: an assignment to ($a, *) gives back the * and not the values
Law: S03-operators/assign-forms.raku#40
Program: `my $a; my @z = (($a, *) = 1, 2, 3); say $a, @z.raku`
Rakudo: 1[1, *]. Raku++: 1[1, 2, 3]. Right: all the values: Roast, S03-operators/assign.t:599, a test marked todo for Rakudo.
