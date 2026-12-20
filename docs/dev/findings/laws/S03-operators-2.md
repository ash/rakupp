# Found while rechecking S03-metaops, S03-operators, S32-list and the rest of S03

## Raku++: a method call with `with` behind it changes a copy of a buffer
Law: none (met while writing S03-operators/buf-rules.raku#1, which names the variable)
Program: `my $a = Buf.allocate(10); .reallocate(12) with $a; say $a.elems`
Rakudo: `12`. Raku++: `10`. Right: Rakudo. $_ is the object in $a; with `$a.reallocate(12)` and with `given` Raku++ changes it too.

## Raku++: a variable in a list is read too early
Law: none (met while writing S03-operators/programs.raku#2, which counts down first)
Program: `my $i = 3; say ($i, --$i).raku`
Rakudo: `(2, 2)`. Raku++: `(3, 2)`. Right: Rakudo. The list holds the variable itself, and it is 2 by the time the list is written.

## Raku++: !/ is two terms in a row
Law: S03-operators/number-rules.raku#4
Program: `try EVAL '3 !/ 4'; say $!.^name`
Rakudo: `X::Syntax::CannotMeta`. Raku++: `X::Syntax::Confused`. Right: Rakudo. `!+`, `!*`, `!%` and `!div` are X::Syntax::CannotMeta on Raku++ as well.

## Rakudo: .= WHAT finds no method
Law: S03-operators/cases.raku#6
Program: `my $b = "a_string"; $b .= WHAT; say $b.raku`
Rakudo: dies, "No such method '' for string 'a_string'". Raku++: `Str`. Right: Raku++. Roast (inplace.t:36-39) states it and skips it on Rakudo.

## Rakudo: a superscript exponent does not bind as ** does
Law: S03-operators/programs.raku#7 and #8
Program: `say 2²**3; my $i = 2; say (try EVAL '++$i²') // $!.^name`
Rakudo: `64` and X::Syntax::NonAssociative. Raku++: `256` and `9`. Right: Raku++. Roast (precedence.t:222-227) states both and leaves them out on Rakudo.

## Rakudo: ff works out its right side when it is off
Law: S03-operators/flip-flop.raku#10 (an older law) and S03-operators/evaluation.raku#7
Program: `my $r = 0; for 3, 3, 3 { my $x = ($_ == 2 ff do { $r++; $_ == 2 }) }; say $r`
Rakudo: `3`. Raku++: `0`. Right: Raku++. While the left side is false there is no end to look for; fff does it right on both. Roast (flip-flop.t:132) counts the same over A B A B A, 2 and not 5, and is skipped on Rakudo.

## Raku++: a minus before a type object gives an Int, whatever the type
Law: S03-operators/on-paper.raku#17
Program: `say (quietly -Num).raku, ' ', (quietly -Rat).raku`
Rakudo: `-0e0 0.0` (a Num and a Rat). Raku++: `0 0` (Ints). Right: Rakudo. A type object counts as nought of its own kind.

## Raku++: two variables that hold one array are =:=
Law: S03-operators/same-or-not.raku#8
Program: `my $v = [1, 2]; my $foo = $v; my $copy = $foo; say $foo =:= $copy`
Rakudo: `False`. Raku++: `True`. Right: Rakudo. They are two containers; with a number or a string in them Raku++ says False too.

## Raku++: [Z] over one list in a variable does not take it apart
Law: none (met while writing S03-metaops/one-by-one.raku#4, which takes the list out of its item)
Program: `my $s = ((1, 2), (3, 4)); say [Z]($s)`
Rakudo: `((1 3) (2 4))`. Raku++: `(((1 2)) ((3 4)))`. Right: Rakudo, which takes the one argument of a reduction as the list; `[+]($s)` is 4 on both.

## Raku++: ?&= on a variable with nothing in it
Law: none (S03-operators/true-or-false.raku#3 leaves the undefined left side out)
Program: `my $q; $q ?&= 1; say $q`
Rakudo: `True`. Raku++: `False`. Right: Rakudo. An undefined variable starts from what the operator gives over nothing, and [?&]() is True.

## Rakudo: a shift by a negative amount of 64 or more
Law: S03-operators/bit.raku#16 (an older law)
Program: `say -15 +< -66`
Rakudo: `-4`. Raku++: `-1`. Right: Raku++. A shift to the left by -66 is one to the right by 66, and `-15 +> 66` is -1 on both.

## Raku++: %h<-> does not parse
Law: S03-operators/composition.raku#11 (met while writing S03-metaops/one-by-one.raku#8, which says %op{'-'})
Program: `my %h = '-' => 1; say %h<->`
Rakudo: `1`. Raku++: `Parse error: Missing block`; `%h<-> = 1` gives `expected parameter variable (got '=')`. Right: Rakudo. Directly after a variable `<->` is a subscript with the key `-`, not the arrow of a block. `my %h = '==' => 5; say %h<==>` is a parse error too (taken for a feed).

## Raku++: a real number and a complex one with <
Law: none (met while writing S03-metaops/one-by-one.raku#8)
Program: `my $r = try { so 5e0 < 4.3i }; say $r // $!.^name`
Rakudo: `False`. Raku++: `X::Numeric::Real`. Right: not settled. `4.3i` has no real value to compare, which speaks for an exception; Rakudo compares without one.

## Raku++: the triangle of % does not parse
Law: S03-metaops/one-by-one.raku#10
Program: `say [\%] 13, 7, 4`
Rakudo: `(13 6 2)`. Raku++: `Parse error: Two terms in a row`; with a list in brackets or a method call behind it, `[\%] @l.list`, it runs and gives the list unchanged, `13 7 4`. Right: Rakudo. `[\mod] 13, 7, 4` is right on both.

## Raku++: a range from a large integer to a fraction does not know its ends, and can fill the memory
Law: S03-operators/minmax.raku#17, #21 (and #16, which no longer asks for the ends of such a range when it starts below -2**62)
Program: `my $r = 2**65 .. 2**65 + 1/2; say $r.max, ' ', $r.bounds`
Rakudo: `36893488147419103232.5 (36893488147419103232 36893488147419103232.5)`. Raku++: `Inf (9223372036854775807 Inf)`. Right: Rakudo. The ends are known without making the elements.
From a large negative integer up to a fraction the same question, `say (-2**70 .. 1/2).min` (also .max, .bounds, .excludes-min), takes 2 GB in half a second and goes on until it is stopped; already from -2**63 + 1, not from -2**62. A child process that gives up after some seconds would fill the memory first, so no law asks for it; #21 asks for the way up, which is the same fault without the danger.
With the operator a million elements are made: `my $r = (1/2 minmax -2**70); say $r.max` gives -1180591620717410303425, and not 0.5.

## Raku++: minmax of a list with a large integer ends at infinity
Law: S03-operators/minmax.raku#16
Program: `say (3, -2**70).minmax.raku`
Rakudo: `-1180591620717411303424..3`. Raku++: `-Inf..3`. Right: Rakudo. The Range goes from the least to the greatest of the list; .min and .max of the same list are right.

## Raku++: an element of a range of large integers is cut to 64 bits
Law: S03-operators/range.raku#12 (#24 is the endless one, see S03-operators.md, "an endless range from a great number overflows")
Program: `say (2**70 .. 2**70 + 5)[2]`
Rakudo: `1180591620717411303426`. Raku++: `-9223372036854775807`. Right: Rakudo.

## Both: ::= is not there
Law: S03-binding/read-only.raku#1-#9
Program: `my $y = 5; my $x ::= $y; say $x`
Rakudo: `"::=" not yet implemented. Sorry.` Raku++: a parse error. Right: `5`, and $x cannot be assigned to afterwards, because Roast (S03-binding/ro.t, closure.t) says so; it is skipped on Rakudo.

## Both: an attribute of the class itself, our $.x, cannot be reached as $!x
Law: S03-binding/class-attributes.raku#1
Program: `my class K { our $.x; method set($v) { $!x = $v } }; K.set(3); say K.x`
Rakudo, Raku++: `Attribute $!x not declared in class K`. Right: `3`, because Roast (S03-binding/attributes.t:46) binds it this way; it is skipped on Rakudo. Besides, Rakudo does not take `our $.x is rw`, which Raku++ does.

## Both: the double feeds ==>> and <<== are not there
Law: S03-feeds/double.raku#1, #2 and #4
Program: `my @a = 1, 3; my @b = 2; @a ==>> @b; say @b`
Rakudo: `==>> feed operator not yet implemented. Sorry.` Raku++: a parse error. Right: `[2 1 3]`, because Roast (S03-feeds/basic.t:87) says so; it is skipped on Rakudo.

## Both: a feed into * is not there
Law: S03-feeds/double.raku#3 and #4
Program: `my @d = 1, 2; @d ==> *; say @(*)`
Rakudo: `Only routine calls or variables that can '.append' may appear on either side of feed operators.` Raku++: `Target is not assignable`. Right: `(1 2)`, because Roast (S03-feeds/basic.t:101-109) reads the values back from @(*); it is skipped on Rakudo.

## Both: a feed inside the parentheses of a call is not there
Law: S03-feeds/double.raku#5
Program: `say "abc".trans(<== 'a' => 'A')`
Rakudo: `Unable to parse expression in argument list`. Raku++: `Two terms in a row`. Right: `Abc`, because Roast (S05-transliteration/trans.t:206) says so; it is skipped on Rakudo.

## Both: ~< and ~> are not there
Law: S03-operators/more-operators.raku#1, #2, #3
Program: `say ("a" ~< 8).raku`
Rakudo: `infix:«~<» not yet implemented. Sorry.` Raku++: `no such operator is defined`. Right: `"a\0"`, because Roast (S03-operators/assign.t:514-528) shifts text by bits; it is skipped on Rakudo.

## Both: !%% 0 gives an answer
Law: S03-operators/more-operators.raku#5
Program: `my $r = 9 !%% 0; say $r`
Rakudo, Raku++: `True`. (Inside `try` Rakudo does throw, as %% then throws at once.) Right: the failure X::Numeric::DivideByZero, as for `9 %% 0`, because Roast (S03-operators/is-divisible-by.t:37) says so; it is todo on Rakudo. The `!` reads the Failure as False and so silences it.

## Both: a text is compared with a type object
Law: S03-operators/more-operators.raku#6
Program: `say (try { so "cat" gt Str }) // "refused"`
Rakudo, Raku++: `True`, with a warning. Right: `refused`, because Roast (S03-operators/misc.t:132) says so; it is todo on Rakudo. `Int < 0` is refused on both.

## Both: a flip-flop on the right of ~~ is not kept as one
Law: S03-operators/more-operators.raku#7
Program: `say <A B C B A>.grep(-> $a { $a ~~ ("B" fff "B") })`
Rakudo, Raku++: `()`. Right: `(B C B)`, because Roast (S03-operators/flip-flop.t:148) says so; it is skipped on Rakudo. `.grep({ "B" fff "B" })` is right on both.

## Both: a hyper = is accepted
Law: S03-operators/more-operators.raku#8
Program: `say (try { EVAL 'my @a; @a >>[=]>> (1, 2, 3)'; "accepted" }) // "refused"`
Rakudo, Raku++: `accepted`, and the array stays empty. Right: `refused`, because Roast (S03-metaops/hyper.t:926) says so; it is todo on Rakudo.

## Both: f |<< LIST passes nothing
Law: S03-operators/more-operators.raku#9
Program: `my @l = <a x y z>; say (join |<< @l).raku`
Rakudo, Raku++: `""`. Right: `"xayaz"`, because Roast (S02-literals/listquote.t:14) says so; it is todo on Rakudo.

## Both: \:bar with a pair after it
Law: S03-operators/more-operators.raku#10
Program: `sub f($s, :$x) { say $s.raku, $x }; f(\:bar :x(1))`
Rakudo: `You can't adverb \:bar`. Raku++: `Too few positionals passed`. Right: a Capture with the pair, and 1, because Roast (S03-operators/adverbial-modifiers.t:170) says so; it is skipped on Rakudo. `\(:bar)` is right on both.

## Both: a sequence does not ask the cmp and eqv that the program declares
Law: S03-sequence/own-order.raku#1, #2, #3, #5, #6
Program: `class A { has $.v; method succ { A.new(v => -($!v + 1)) }; method Str { "A$!v" } }; multi infix:<cmp>(A $x, A $y) { abs($x.v) cmp abs($y.v) }; multi infix:<eqv>(A $x, A $y) { abs($x.v) eqv abs($y.v) }; say (A.new(v => 1) ... A.new(v => 2)).head(4).join(" ")`
Rakudo: `A1 A-2 A1 A-2`. Raku++: `A1`. Right: `A1 A-2`, because Roast (S03-sequence/nonnumeric.t:7-30 and :69-90) uses the operators of the place where the sequence is written; both blocks are skipped on Rakudo.

## Both: a geometric sequence that starts below zero is empty
Law: S03-sequence/basic.raku#17
Program: `say (-1, -2, -4 ... -8).List; say (-1, -2, -4 ... *)[^4]`
Rakudo, Raku++: `()` and `(-1 -2 -4 -8)`. Right: `(-1 -2 -4 -8)` twice. For a ratio above 1 the terms are taken to grow, so the first one, -1, counts as past the end -8; below zero they fall. No test of Roast has such a sequence.

## Raku++: a falling sequence of large integers stops after two terms
Law: S03-sequence/basic.raku#5, #6, #9, #10
Program: `say (2**70, 2**70 - 1 ... 2**70 - 3).elems`
Rakudo: `4`. Raku++: `2`. Right: Rakudo. Already from 10**18; rising sequences are right.

## Raku++: three terms of a sequence of large integers are read as a geometric one
Law: S03-sequence/basic.raku#7
Program: `say (268675205992711278, 268675205992711279, 268675205992711280 ... *)[3]`
Rakudo: `268675205992711281`. Raku++: `268675205992711281.0000000000000000037`. Right: Rakudo. The differences are exactly 1; the ratios are equal only when they are rounded to a Num.

## Raku++: a geometric sequence with a negative ratio below 1 never ends
Law: S03-sequence/basic.raku#12 and #16
Program: `say (1, -0.5, 0.25 ... -0.125).List`
Rakudo: `(1 -0.5 0.25 -0.125)`. Raku++: `(...)`, a list without an end. Right: Rakudo. `(1, -2, 4 ... -8)` is right.

## Raku++: a sequence is worked out although a given term is the end
Law: S03-sequence/basic.raku#25
Program: `say (1, 1, 2 ... 2).List`
Rakudo: `(1 1 2)`. Raku++: dies, `Unable to deduce arithmetic or geometric sequence from: 1,1,2`. Right: Rakudo. The end is among the given terms, so there is nothing to deduce.

## Raku++: what is bound to a parameter can be assigned to
Law: S03-binding/binding.raku#17 and #26
Program: `-> $v { my @a = 1, 2; @a[0] := $v; say (try { @a[0] = 1; "assigned" }) // "refused" }(7)`
Rakudo: `refused`. Raku++: `assigned`. Right: Rakudo. $v is read-only, and so is everything bound to it; the same with `%h<a> := $v` and `my $x := $v`. `@a[0] := 7` is right.

## Raku++: what is bound to a hash value is lost when the key is deleted
Law: S03-binding/binding.raku#25
Program: `my %h = a => 1; my $e := %h<a>; %h<a>:delete; say $e.raku`
Rakudo: `1`. Raku++: `Any`. Right: Rakudo. $e is the container itself, which deleting the key leaves alone.

## Raku++: one array bound into two places is not =:= between them
Law: S03-binding/binding.raku#28
Program: `my @i = 1, 2; my @o; @o[0] := @i; @o[1] := @i; say @o[0] =:= @o[1], ' ', @o[1] =:= @i`
Rakudo: `True True`. Raku++: `False True`. Right: Rakudo.

## Raku++: binding to an is rw accessor gives a copy
Law: S03-binding/binding.raku#33
Program: `my class H { has $.value is rw }; my $o = H.new(value => 1); my $c := $o.value; $c = 5; say $o.value`
Rakudo: `5`. Raku++: `1`. Right: Rakudo. The accessor returns the container of the attribute.

## Raku++: ($p += 3) is not the variable when it is bound
Law: S03-operators/assign.raku#5
Program: `my $p = 2; my $r := ($p += 3); say $r =:= $p`
Rakudo: `True`. Raku++: `False`. Right: Rakudo. An assignment returns its left side; `($p += 3) =:= $p` without the binding is True on both.

## Raku++: hyper += on a hash or on one value
Law: S03-metaops/hyper.raku#18
Program: `my %a = a => 1; %a »+=» 5; say %a`
Rakudo: `{a => 6}`. Raku++: dies, `Unsupported operator '+='`. Right: Rakudo. `my $w = 5; my $x = $w »+=» 2` dies the same way; `%a»++` and arrays are right.

## Raku++: a hyper with &[-=] on one value does not assign when its result is used
Law: S03-metaops/hyper.raku#20
Program: `my &minus = &[-=]; my $s = 5; my $t = $s »[&minus]« 2; say "$s $t"`
Rakudo: `3 3`. Raku++: `5 3`. Right: Rakudo. As a statement of its own it does assign on both.

## Raku++: the metaoperator S is not there
Law: S03-metaops/infix.raku#12
Program: `my $a = 2; say [S*] $a, 3, 2`
Rakudo: `12`. Raku++: `Undefined routine 'S'`. Right: Rakudo.

## Raku++: the triangle of => does not parse
Law: S03-metaops/reduce.raku#26
Program: `say ([\=>] 1, 2, 3).List`
Rakudo: `(3 2 => 3 1 => 2 => 3)`. Raku++: `Preceding context expects a term, but found infix => instead`. Right: Rakudo. `[=>]` alone and `[\%]` (above) do not parse either.

## Raku++: [Z] over lists made by map is empty
Law: S03-metaops/zip.raku#12 (probably one cause with the last law of S03-metaops/cross.raku, see S03-metaops.md)
Program: `my @m = [(1, 2).map(* + 0).List, (3, 4).map(* + 0).List]; say ([Z] @m).elems`
Rakudo: `2`. Raku++: `0`. Right: Rakudo. The rows have their elements when they are printed; `my $p = (1, 2).map(* + 0).List; say ($p Z (3, 4) Z (5, 6)).elems` gives 0 too, with two lists it is right.

## Raku++: [x] of one value does not make text of it
Law: S03-operators/precedence.raku#20
Program: `say ([x] 1).raku`
Rakudo: `"1"`. Raku++: `1`. Right: Rakudo. The operator gives a Str, and `[~] 1` is "1" on both.

## Raku++: [%] and [%%] over nothing give Any
Law: S03-operators/precedence.raku#22
Program: `my $r = [%] (); say $r ~~ Failure ?? $r.exception.^name !! $r.raku; $r.so`
Rakudo: `X::NoZeroArgMeaning`. Raku++: `Any`. Right: Rakudo. There is no remainder of nothing; `[/] ()`, `[gcd] ()` and `[x] ()` fail on both.

## Raku++: a range of words goes through all the words between
Law: S03-operators/range.raku#23
Program: `say ("aa" .. "ba").List`
Rakudo: `(aa ba)`. Raku++: 27 words, aa, ab, ac and so on to ba. Right: Rakudo. Between two words of one length each place runs over its own letters (a to b, a to a), as in `("aa" ... "bb")`.

## Raku++: a reduction with a set operator over one list leaves the list
Law: S03-operators/sets.raku#28
Program: `my @s = [[1, 2],]; say ([(|)] @s).^name, ' ', ([(&)] @s).^name, ' ', ([(+)] @s).^name`
Rakudo: `Set Set Bag`. Raku++: `Array Array Array`. Right: Rakudo. `[(|)] [1, 2], [2]` is a Set on both.

## Rakudo: whether a Bag is a strict part of another depends on the order of the keys
Law: S03-operators/sets.raku#25
Program: `say (1 .. 100).grep({ bag("a$_", "a$_", "b$_") (<) bag("a$_", "b$_", "b$_", "b$_") }).elems; say (1 .. 100).grep({ bag("a$_", "b$_") (<) bag("a$_", "a$_", "b$_") }).elems`
Rakudo: about 50 and about 50, another number in every run. Raku++: `0` and `100`. Right: Raku++. The first pair has two of one thing against one, so it is never a part; the second is always one. `(<=)` is right on both.

## Rakudo: a list and a hash with a weight of zero are not (==), though each is (<=) the other
Law: S03-operators/sets-typed.raku#15
Program: `my %h = a => 1, b => 0, d => 1; say <a d> (==) %h, ' ', <a d> (<=) %h, ' ', <a d> (>=) %h, ' ', set(<a d>) (==) %h`
Rakudo: `False True True True`. Raku++: `True True True True`. Right: Raku++. A key with the weight 0 is not in the set.

## Raku++: a routine with one array parameter takes two arguments
Law: S03-smartmatch/signature.raku#1
Program: `say (try { (sub (@a) { @a.raku })(1, 2) }) // "refused"`
Rakudo: `refused`. Raku++: `[1]`. Right: Rakudo. One positional parameter takes one argument; with `%h` or `$x` Raku++ refuses it, and `\(1, 2) ~~ :(@a)` is False on both.

## Raku++: an enumeration does not match Enumeration, Int, Real or Numeric
Law: S03-smartmatch/types.raku#5
Program: `say Order ~~ Enumeration, ' ', Order ~~ Int, ' ', Order ~~ Numeric`
Rakudo: `True True True`. Raku++: `False False False`. Right: Rakudo. Raku++ itself says True to Order.^does(Enumeration).

## Raku++: a Regex is not a Block when it is asked with isa
Law: S03-smartmatch/types.raku#1 and #2
Program: `say /a/ ~~ Block, ' ', so /a/.^isa(Block)`
Rakudo: `True True`. Raku++: `True False`. Right: Rakudo. A Regex is a Method, a Routine and a Block, and ~~ and isa agree.

## Raku++: a WhateverCode is a Block
Law: S03-smartmatch/callable.raku#9
Program: `my &f = * > 3; say &f ~~ Block`
Rakudo: `False`. Raku++: `True`. Right: Rakudo. WhateverCode is a Code and not a Block; Raku++ says False to `WhateverCode ~~ Block`.

## Raku++: a parameter of the type Rat takes a Duration
Law: S03-smartmatch/types.raku#13
Program: `say (try { (-> Rat $v { "taken" })(Duration.new(1)) }) // "refused"`
Rakudo: `refused`. Raku++: `taken`. Right: Rakudo. Duration is no Rat, and `Duration.new(1) ~~ Rat` is False on both.

## Raku++: a text is not matched against a Complex as a number
Law: S03-smartmatch/values.raku#13
Program: `say "3" ~~ Complex.new(3, 0)`
Rakudo: `True`. Raku++: `False`. Right: Rakudo. Against a number the left side is taken as a number; `"3" ~~ 3` is True on both.

## Rakudo: .grep :{ ... } does not parse
Law: S32-list/cases.raku#6
Program: `say (1, 2, 3).grep :{ $_ % 2 }`
Rakudo: `Not allowed to create a block with a colon prefix`. Raku++: `(1 3)`. Right: Raku++, because Roast (S32-list/grep.t:38, grep-k.t:38) says so; it is skipped on Rakudo.

## More laws for entries in other files
- S32-num.md, `0 lcm 0` on Rakudo: S03-operators/gcd-lcm.raku#13.
- S03-metaops.md, write-ubits on Rakudo changes the bits behind the field: S03-buf/read-write-bits.raku#19.
- S03-metaops.md, `1 RR- 3` on Raku++: S03-metaops/reverse.raku#15.
- S03-metaops.md, `Junction ~~ Any` on Raku++: S03-junctions/boolean-context.raku#14.
- S03-metaops.md, a chain of three lists with a grep in it on Raku++: S03-metaops/cross.raku#14 is that last law.
- S03-metaops.md, the end of one part of a sequence twice on Raku++ (S03-sequence/ends.raku#33): S03-sequence/basic.raku#26; `say (8 ... 8 ... 8).List` gives `(8 8)`.
- S03-operators.md, an endless range from a great number on Raku++: S03-operators/range.raku#24.
- S32-list.md, skip(n, "text") with Test loaded on Raku++: S32-list/by-hand.raku#26.
