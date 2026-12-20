# Found by the laws of S02-types

## Rakudo: x++ and x-- on a native num return a rounded value, not the old one
law S02-types/native-num.raku#5. `my num $b = 0.1e0; say $b++` prints 0.10000000000000009 on Rakudo, 0.1 on Raku++.
Right is 0.1: postfix ++ returns the value before the increment (docs.raku.org). Rakudo computes (x + 1) - 1; -0e0++ also gives 0e0.

## Rakudo: asinh(-0e0) is 0, not -0
law S02-types/native-num.raku#25. `say asinh(-0e0)` prints 0 on Rakudo, -0 on Raku++. Roast (num.t 699, marked todo for Rakudo) asks for -0.

## Raku++: asinh of a large negative number is +Inf
law S02-types/native-num.raku#25, S32-trig/hyperbolic.raku#45, #46. `say asinh(-1e200)` prints -Inf on Rakudo, Inf on Raku++. asinh is odd, and Roast (num.t 698) asks for -Inf.

## Raku++: X::Numeric::CannotConvert has no .source (nor .target)
law S02-types/native-num.raku#29. `try Inf.Int; say $!.source` prints Inf on Rakudo; Raku++ says No such method 'source'.

## Raku++: Rat.new with a denominator over 64 bits gives a Num
law S02-types/native-num.raku#37. `say Rat.new(60199004975124378101, 10**20).^name` is Rat on Rakudo, Num on Raku++; so `Rat.new(6019900497512437810, 10**19) < Rat.new(60199004975124378101, 10**20)` is False there.

## Raku++: Num.new of a Complex off the real line gives NaN
law S02-types/native-num.raku#49. `say Num.new(1+1i)` throws X::Numeric::Real on Rakudo, prints NaN on Raku++. Should throw, as (1+1i).Num does.

## Rakudo: a uint64 (or uint) attribute shows values from 2**63 up as negative
law S02-types/native-int.raku#14. `class A { has uint64 $.x }; say A.new(x => 2**64-1).x` prints -1 on Rakudo, 18446744073709551615 on Raku++. Roast (native.t 205, marked todo for MoarVM) asks for the latter.

## Rakudo: a named uint64 parameter does the same
law S02-types/native-int.raku#19. `say (-> uint64 :$x { $x })(:x(2**64-1))` prints -1 on Rakudo, 18446744073709551615 on Raku++; by position Rakudo is right too.

## Raku++: str does not smartmatch Stringy
law S02-types/native-int.raku#32. `say str ~~ Stringy` prints True on Rakudo, False on Raku++ (str.^does(Stringy) is True on both). Roast (native.t 479) says str does Stringy.

## Raku++: the bounds of a range from -Inf are the smallest Int
law S02-types/range-more.raku#9. `say (-Inf..Inf).bounds` prints (-Inf Inf) on Rakudo, (-9223372036854775808 Inf) on Raku++; .min is -Inf on both.

## Raku++: roll from a range of Ints over 64 bits is outside the range, and roll(*) gives nothing
law S02-types/range-more.raku#35, #36. `my $r = 2**64 .. 2**65-1; say $r.roll ~~ $r; say $r.roll(*).head(2).elems` prints True, 2 on Rakudo, False, 0 on Raku++. pick(42) and roll(42) give numbers outside the range as well. Roast (range.t 276-282) asks for this.

## Rakudo: a string used in a regex is no longer eqv to the same string
law S02-types/whatever-more.raku#30. `my $s = "ab"; "abc" ~~ /<$s>/; say $s eqv "a" ~ "b"` prints False on Rakudo, True on Raku++. Rakudo keeps the compiled regex by mixing a role into the string itself, so .WHICH becomes Str+{Match::CachedCompiledRegex}|ab; when the string is a literal, every later use of that literal in the file is changed too. Matching must not change its operand.

## Raku++: the signature of a starred expression has no parameters
law S02-types/whatever-more.raku#10. `my $f = * + *; say $f.signature.params.elems` prints 2 on Rakudo, 0 on Raku++ (.arity is right).

## Raku++: infix:<+>(*, 42) makes a block
law S02-types/whatever-more.raku#17. `my $f = infix:<+>(*, 42); say $f.^name` dies on Rakudo, prints WhateverCode on Raku++. Only the operator in its place curries, not a call by name (&infix:<+>(*, 42) is right on both; Roast whatever.t 237 asks for that form).

## Raku++: `x ~~ (*)` makes a block when x is a literal or a name without a sigil
law S02-types/whatever-more.raku#35. `my \v = 42; say v ~~ (*)` prints True on Rakudo, WhateverCode.new on Raku++; `say 42 ~~ (*)` too. With a $ variable on the left Raku++ is right. A star alone on the right of ~~ matches anything (Roast whatever.t 388).

## Raku++: `* =:= $g` compares values, not containers
law S02-types/whatever-more.raku#39. `my $f = 1; my $g = 1; say (* =:= $g)($f)` prints False on Rakudo, True on Raku++; `$f =:= $g` is False on both. (Also S02-types/whatever-more.raku#23.)

## Rakudo: a Capture does neither Positional nor Associative
law S02-types/types-more.raku#24, #25 (and S02-types/subset.raku, the law on Capture). `say Capture ~~ Positional, Capture ~~ Associative` prints FalseFalse on Rakudo, TrueTrue on Raku++. Roast (sigils-and-types.t 30, 42, marked todo for Rakudo) asks for True. (Also S02-types/subset.raku#26.)

## Raku++: a Regex object does not .does(Callable)
law S02-types/types-more.raku#26. `say /a/.does(Callable)` prints True on Rakudo, False on Raku++; `/a/ ~~ Callable` is True on both.

## Raku++: `is T` on a role's attribute ignores the type the role was given
law S02-types/types-more.raku#30, #31. `my role R[::T] { has @.a is T }; my class C does R[Array[Int]] {}; say C.new.a.^name` prints Array[Int] on Rakudo, Array on Raku++; `has %.h is Hash[V,K]` gives Hash instead of Hash[Int,Str]. Roast (is-type.t 79-122) asks for the typed one. (Also S02-types/type-cases.raku#42 (has @.a is Array[T]).)

## Raku++: a subset without a name does not parse
law S02-types/types-more.raku#35. `my $S = do { my subset :: of Int where * > 3 }; say 5 ~~ $S` prints True on Rakudo; Raku++ says "Undeclared routine: where".

## Raku++: .Stringy of a type object does not warn
law S02-types/undefined-more.raku#11. `my $t = Int; my $s = $t.Stringy` gives "" on both, with a warning (use of an uninitialized value in string context) on Rakudo only; ~$t warns on both.

## Raku++: an instance of Mu matches Any
law S02-types/undefined-more.raku#16. `say Mu.new ~~ Any` prints False on Rakudo, True on Raku++ (`Mu ~~ Any` is False on both).

## Raku++: an object made by a parameterized SetHash, BagHash ... is not of that very type
law S02-types/quanthash.raku#1, #6. `my $P = Bag.^parameterize(Str); my %q := $P.new; say %q.isa($P), %q.WHAT === $P` prints TrueTrue on Rakudo, FalseFalse on Raku++, though both have the name Bag[Str]. Roast (quanthash.t 45, 52, 68, 75) checks it with isa-ok.

## Rakudo: an index that is Inf or NaN is an X::Numeric::CannotConvert; Raku++: its X::Item does not say which index
law S02-types/arrays-more.raku#20. `my @a = 1 .. *; @a[Inf] = "dog"` throws X::Numeric::CannotConvert on Rakudo and X::Item without an .index on Raku++. Roast (array.t 347, 350, marked todo for Rakudo) asks for X::Item with index => Inf and aggregate => Array.

## Raku++: an array element that was also put in a List or a Capture is read wrongly afterwards
law S02-types/capture-more.raku#13, #21, S02-types/lists-more.raku#24. `my @n = 0, 5; my $c = (@n[0], 1); say Blob.new(@n).list` prints (0 5) on Rakudo, (3 5) on Raku++; after `my $c = \(|@n)` utf8.new(@n) is (3 3). The same cause breaks an array used as a hash key: `my $l = [1, 2]; my $u = (7, $l[0]); my %h = "1 2" => 5; say %h{$[|$l]}` prints 5 on Rakudo, (Any) on Raku++. It looks as if the element has become a container of its own and the reader takes the container for the value.

## Raku++: a hash slice by a slipped list takes the list for one key
law S02-types/lists-more.raku#46. `my %h; %h{|<a b>} = 3, 4; say %h` prints {a => 3, b => 4} on Rakudo, {a b => (3 4)} on Raku++; reading %h{|$k} misses the keys too. @a[|$k] is right.

## Raku++: |%h in a method call adds pairs to a push
law S02-types/lists-more.raku#47. `my @b = 0, 1; my %h = a => 1; @b.push: |%h; say @b` prints [0 1] on Rakudo, where a slipped hash is named arguments, [0 1 a => 1] on Raku++.

## Raku++: grep with a regex that names a parameter of the block around it finds nothing
law S02-types/lists-more.raku#45. `my &f = -> $w { ($w,).grep(/$w/).List }; say f("a")` prints (a) on Rakudo, () on Raku++; .first with the same regex is right, and so is the same grep outside a block.

## Raku++: a sub without a signature accepts named arguments
law S02-types/blocks.raku#11. `say (sub { 1 })(foo => 2)` dies on Rakudo (Unexpected named argument), prints 1 on Raku++; a bare block refuses on both.

## Raku++: .assuming does not see the topic of a block
law S02-types/blocks.raku#12. `my $f = { 1 + $_ }.assuming(1); say $f()` prints 2 on Rakudo; on Raku++ it dies (Too many positionals passed; expected 0 arguments but got 1).

## Raku++: a call inside a starred expression is made once, when the expression is made
Law: the last one of S02-types/whatever.raku (added 2026-12-20)
Program: `my $n = 0; sub another { ++$n }; say (^4).map(* + another()).List`
Rakudo: (1 3 5 7). Raku++: (1 2 3 4). Right: Rakudo: the whole expression is the body of the block, so it runs at every call.
