# Found by the laws of S32-list, S32-array, S32-hash, S32-basics, S32-container and S32-scalar

## Raku++: classify-list and categorize-list refuse an unread Seq as lazy
Law: S32-list/classify-list.raku#6
Program: `dd %().classify-list({ "a" }, (1,2).map(*.self))`
Rakudo: {:a($[1, 2])}. Raku++: "Cannot classify-list a lazy list". Right: Rakudo, because a map over a finite list is not lazy.

## Raku++: classify-list takes an endless Range without complaint
Law: S32-list/classify-list.raku#9
Program: `my %x = %().classify-list({;}, (1 .. *)); dd %x`
Rakudo: dies, X::Cannot::Lazy. Raku++: {}. Right: Rakudo, Roast S32-list/classify-list.t asks for X::Cannot::Lazy.

## Raku++: classify and categorize :into a BagHash or MixHash store arrays, not counts
Law: S32-list/classify-list.raku#16
Program: `my %h := BagHash.new; (1,2).classify({ "a" }, :into(%h)); dd %h`
Rakudo: ("a"=>2).BagHash. Raku++: ("a"=>[1, 2]).BagHash. Right: Rakudo, a BagHash holds counts.

## Raku++: pushing to a variable bound to a missing hash element does not make the element
Law: none (found on the way)
Program: `my %h; my $at := %h<a>; $at.push: 5; dd %h`
Rakudo: {:a($[5])}. Raku++: No such method 'push' for invocant of type 'Any'. Right: Rakudo, a bound element autovivifies.

## Raku++: an object hash assigned to a plain hash leaves its internal key names behind
Law: none (found on the way)
Program: `my %o := :{}; %o{True} = 1; %o{5} = 2; my %w = %o; dd %w.keys.sort`
Rakudo: ("5", "True").Seq. Raku++: ("Bool|1", "Int|5").Seq. Right: Rakudo, the keys of a plain hash are the strings of the keys.

## Raku++: assigning to what first :end gives changes the first match, not the last
Law: S32-list/first.raku#26
Program: `my @b = 5,5,1; try { @b.first(* > 3, :end) = 99 }; say @b`
Rakudo: [5 5 1] (refused). Raku++: [99 5 1]. Right: either refuse or change element 1; element 0 was never found.

## Raku++: hyper.grep with an interpolated regex, returned from a block, is empty
Law: S32-list/grep.raku#38
Program: `my $f = -> $n { my @has = ^$n; my $w = "2"; @has.hyper.grep(/$w/).List }; say $f(70).elems`
Rakudo: 16. Raku++: 0. Right: 16, as without hyper.

## Raku++: permutations are all made just to be counted
Law: S32-list/combinations.raku#41
Program: `say +permutations(9)` (and 30, which Roast S32-list/permutations.t asks for; do not run 11 or more)
Rakudo: 362880 at once. Raku++: 362880 after 0.14 s and 228 MB; 12 and more run out of memory. Right: the count is a factorial, nothing has to be made.

## Raku++: a call of a variable `&sub` as `sub(...)` is a parse error
Law: none (found on the way)
Program: `my &sub = { @_.raku }; my @a = 1,2; my $c = \(3); say sub(@a, |$c)`
Rakudo: [1, 2, 3]. Raku++: "Obsolete use of | or \ with sigil on param $c". Right: Rakudo, `name(` is always a call.

## Rakudo: grep with :kv loses a matching value that is a type object, when pulled one at a time
Law: S32-list/grep.raku#24
Program: `my @a = 1, Int, 2; say @a.grep(Int, :kv).head(6).raku`
Rakudo: (0, 1, 1, 2, 2).Seq. Raku++: (0, 1, 1, Int, 2, 2).Seq. Right: Raku++. Grep-KV.pull-one asks isconcrete of the value it holds back, so Int is taken for "nothing held"; push-all is right.

## Rakudo: `last` in a grep test does not end the grep under :k, :kv, :p
Law: S32-list/grep.raku#27, #28
Program: `say (1..16).grep({last if $_ % 5 == 0; $_ % 2 == 0}, :k)`
Rakudo: (1 3 4 5 7 9 11 13 14 15). Raku++: (1 3). Right: Raku++, Roast S32-list/grep-k.t:78 wants (1, 3).

## Rakudo: one combination of one element out of nothing
Law: S32-list/combinations.raku#1, #2, #5, #8, #9, #10 (laws that were there before)
Program: `say (^0).combinations(1).raku`
Rakudo: ((),).Seq. Raku++: ().Seq. Right: Raku++, there is no way to choose 1 of 0.

## Rakudo: Array.tail with a WhateverCode that asks for all the elements dies
Law: S32-list/head-tail.raku#10 (there before)
Program: `my $a = [5,0,0]; say $a.tail(*-0).raku`
Rakudo: "Cannot resolve caller Numeric(WhateverCode:D: )". Raku++: (5, 0, 0).Seq, and a List gives that on Rakudo too. Right: Raku++.

## Rakudo: skip of a Range by a count over 63 bits, and tail of a Range, an Array or one value with a count that is not whole, die on a native integer
Law: none (the laws keep to what Roast asks; head and List.tail take such counts)
Program: `say (^3).skip(2**64).raku` and `say (5..7).tail(1.5).raku`
Rakudo: "Cannot unbox 65 bit wide bigint into native integer", "This type cannot unbox to a native integer: P6opaque, Rat". Raku++: ().Seq, (7,).Seq. Right: Raku++.

## Raku++: there is no sub skip without Test, and with Test loaded skip(n, "text") is taken for Test's
Law: S32-list/head-tail.raku#24
Program: `say skip(1, "x").raku; say skip(0, 5).raku`
Rakudo: ().Seq (5,).Seq. Raku++: Undeclared routine: skip. Right: Rakudo, skip is a core sub (Roast S32-list/skip.t).

## Raku++: minmax of allomorphs gives a List of two, not a Range
Law: S32-list/sort.raku#55
Program: `say (<42 42.0>).minmax.raku`
Rakudo: IntStr.new(42, "42")..RatStr.new(42.0, "42.0"). Raku++: (IntStr.new(42, "42"), RatStr.new(42.0, "42.0")). Right: Rakudo, minmax is a Range. (With 2**70 among plain numbers the Range ends at Inf instead.)

## Raku++: min and max of one value that is not a list ignore :k, :kv, :p
Law: S32-list/sort.raku#53
Program: `say 42.min(:k).raku`
Rakudo: (0,). Raku++: 42. Right: Rakudo, one value is a list of one.

## Raku++: pick and roll of an enum value choose among all values of the enum
Law: S32-list/pick.raku#30, #31
Program: `enum F <a1 b1 c1>; say a1.roll(40).unique.elems`
Rakudo: 1. Raku++: 3. Right: Rakudo, Roast S32-list/pick.t:162-166 and roll.t:139-142.

## Raku++: .raku of a Pair whose key is a long Range of Num does not come to an end
Law: none (found on the way)
Program: `say ((2.5e0 .. 1e10) => 3).raku` (killed after 5 s)
Rakudo: prints 2.5e0..1e10 => 3. Raku++: no answer. Right: Rakudo, nothing has to be counted out.

## Raku++: rotor over an unread Seq with an overlap of two and :partial gives one group too many
Law: S32-list/rotor.raku#27
Program: `say (^8).map(*.self).rotor(3 => -2, :partial).raku`
Rakudo: ... (5, 6, 7), (6, 7)). Raku++: ... (5, 6, 7), (6, 7), (7,)). Right: Rakudo; the same call on (^8) gives that on Raku++ too.

## Raku++: the reduction of one element with one's own chaining operator is the element, not True
Law: S32-list/reduce.raku#31
Program: `sub infix:<bb>($a, $b) is assoc<chain> { $a == $b - 1 }; say ([bb] [5,]).raku`
Rakudo: Bool::True. Raku++: 5. Right: Rakudo, as [<] of one element is True.

## Raku++: an infinite Seq or sequence inside a list is cut short by flat
Law: S32-list/map.raku#46
Program: `say (1, (2 .. *).map(*.self)).flat.head(4).raku; say (1, (2 ... *)).flat.head(4).raku`
Rakudo: (1, 2, 3, 4).Seq twice. Raku++: (1,).Seq and (1, 2).Seq. Right: Rakudo, Roast S32-list/flat.t:28 asks it for a lazy Range inside.

## Raku++: deepmap finds nothing in a list that was not read yet inside an array
Law: none (map.raku makes its nests whole)
Program: `say [9, (1,2).map(*.self).List].deepmap(*+1).raku`
Rakudo: [10, (2, 3)]. Raku++: [10, ()]. Right: Rakudo.

## Raku++: .are does not know a role as the common type
Law: S32-list/join.raku#35
Program: `my role P { }; my class H does P { }; say (P, H.new).are.raku`
Rakudo: P. Raku++: Any. Right: Rakudo, Roast S32-list/are.t:24 says bare roles are supported.

## Rakudo: rotor takes a gap from the wrong place after a group that went back
Law: S32-list/rotor.raku#25
Program: `say (^8).List.rotor(3 => -3, 2 => 1, *).raku`
Rakudo: ((0, 1, 2), (0, 1), (2, 4, 5, 6, 7)). Raku++: ((0, 1, 2), (0, 1), (3, 4, 5, 6, 7)). Right: Raku++, the gap of 1 after (0, 1) leaves 2 out; Rakudo keeps 2 and loses 3.

## Rakudo: the kv and pairs iterators of a List begin to count again after a pull-one
Law: S32-list/seq.raku#38
Program: `my $i = <m n o>.kv.iterator; $i.pull-one; my @g; $i.push-all(@g); say @g.raku`
Rakudo: [0, "n", 1, "o"]. Raku++: ["m", 1, "n", 2, "o"]. Right: Raku++; push-all gives what is left.

## Rakudo: produce of one element with a right associative block calls the block
Law: S32-list/reduce.raku#25 (there before)
Program: `say (42,).produce(sub ($a, $b) is assoc<right> { $a + $b }).raku`
Rakudo: "Too few positionals passed; expected 2 arguments but got 1". Raku++: (42,).Seq. Right: Raku++, as with a left associative block.

## Rakudo: deepmap opens a list or array of one element that is a value of a hash
Law: S32-list/map.raku#53
Program: `say { a => ("bb",) }.deepmap(* ~ "_").raku`
Rakudo: {:a("bb_")}. Raku++: {:a($("bb_",))}. Right: Raku++, Roast S32-list/deepmap.t:24 "deepmap preserves structure"; a list of two stays a list on Rakudo too.

## Rakudo: one hash key with :exists and :!kv or :!p gives 1 or nothing, not the key with the answer
Law: S32-hash/adverbs.raku#6, S32-hash/exists-delete.raku#7 (there before)
Program: `my %h = b => 0; say (%h<b>:exists:!kv).raku; say (%h<b>:!exists:!kv).raku`
Also `:!exists:kv` of a key that is not there: ("x", Bool::True) on Rakudo, () on Raku++ and in a slice.
Rakudo: 1 and (). Raku++: ("b", Bool::True) and ("b", Bool::False). Right: Raku++; a slice of keys and an array index give that on Rakudo too, and so does the same with :delete (Roast S32-hash/delete-adverb.t:91).

## Raku++: assigning a list to a multislice with lists of keys makes an array where a hash is missing
Law: S32-hash/multislice.raku#21, S32-array/multislice.raku#17
Program: `use v6.e.PREVIEW; my %g; %g{<a q>;<a q>;'c'} = 1..4; say %g.raku`
Rakudo: {:a(${:a(${:c(1)}), :q(${:c(2)})}), ...}. Raku++: {:a($[{:c(2)},]), :q($[{:c(4)},])}. Right: Rakudo, because the keys name four paths and the literal path %g<a><a><c> makes hashes; :delete then gives 4 answers for 2 values.

## Raku++: {||$levels} with the list of levels in a scalar uses the first level only
Law: S32-hash/multislice.raku#21, S32-array/multislice.raku#17
Program: `use v6.e.PREVIEW; my %q = a => {c => 1}, b => {c => 2}; my $l := (<a b>, <c>); say %q{||$l}.raku; my @l := (<a b>, <c>); say %q{||@l}.raku`
Rakudo: (1, 2) twice. Raku++: {:c(1)} and (1, 2). Right: the same for both, the || takes the list whatever names it.

## Rakudo: a multislice with a block of indices and single indices beside it gives one element
Law: none (left out of the domain of S32-array/multislice.raku#16, with a comment)
Program: `use v6.e.PREVIEW; my @a = [[1,2,3],],; say @a[0;0;{0,2}].raku; say @a[0;0;(0,2)].raku`
Rakudo: 1 and (1, 3). Raku++: (1, 3) twice. Right: (1, 3), as `@m[*; {0,1}]` gives every element the block names (Roast S32-array/multislice-6e.t:486).

## Raku++: an object hash filled by an element assignment and assigned to a plain hash keeps the type in its keys
Law: none (found while writing S32-array/adverb-model.raku)
Program: `my %h{Int}; %h{3} = 4; my %left = %h; say %left.keys.raku`
Rakudo: ("3",).Seq. Raku++: ("Int|3",).Seq. Right: "3"; with `my %h{Int} = 3 => 4`, Raku++ says so too.

## Raku++: X::Adverb of :delete with two clashing adverbs leaves delete out of nogo
Law: none (the law S32-hash/adverbs.raku#7 asks about clashes without :delete)
Program: `my %h = a => 1; try { my $x = %h<a>:delete:k:v; $x.so; $x.throw }; say $!.nogo`
Rakudo: (delete k v). Raku++: (k v). Right: not settled by Roast or the documentation; noted as a difference.

## Raku++: shift of an array filled from an endless sequence ends after the elements that were written out
Law: S32-array/edges.raku#10
Program: `my @b = 5, 7 ... *; @b.shift; @b.shift; say @b.shift`
Rakudo: 9. Raku++: Nil (and with `5, * + 2 ... *` it dies with "Too few positionals passed"). Right: 9, the sequence goes on; an endless range does shift on (Roast S32-array/shift.t:88).

## Raku++: shift of a hole in a typed array gives Any, not the type object
Law: S32-array/edges.raku#7
Program: `my Int @a = 10, 20, 30; @a[0]:delete; say @a.shift.raku`
Rakudo: Int. Raku++: Any. Right: Int, the default of the array (Roast S32-array/shift.t:95 asks for @a.default).

## Raku++: X::TypeCheck::Splice has no action, and the value instead of its type in got
Law: S32-array/edges.raku#6
Program: `my Int @a = ^3; try splice @a, 0, 0, "foo"; say $!.action; say $!.got.raku`
Rakudo: splice and Str. Raku++: Nil and "foo". Right: Rakudo (Roast S32-array/splice.t:189).

## Raku++: binding to a slice whose keys are in an array makes one key of them all
Law: S32-hash/edges.raku#3
Program: `my %h = a => 1, b => 2; my @k = <a b>; %h{@k} := (7, 8); say %h.raku`
Rakudo: {:a(7), :b(8)}. Raku++: {:a(1), "a b" => $(7, 8), :b(2)}. Right: each key bound to its value, as `%h<a b> := (7, 8)` does on both (Roast S32-hash/slice.t:76).

## Rakudo: the iterator of kv on a hash loses a value after skip-one or pull-one and then push-all
Law: S32-hash/edges.raku#2
Program: `my $i = {a => 1, b => 2}.kv.iterator; $i.pull-one; $i.push-all(my @r); say @r`
Rakudo: the value that belongs to the key already read is missing. Raku++: it comes first. Right: Raku++; the iterator protocol goes on where it was.

## Raku++: no encoding on a Blob
Law: S32-container/buf.raku#31, S32-container/buf.raku#26 (there before)
Program: `say "a".encode.encoding; say Blob.new(1).encoding.raku`
Rakudo: utf-8 and Any. Raku++: No such method 'encoding' (only the type object has it). Right: Rakudo.

## Raku++: an operator applied to each byte of a Blob takes the Blob as a number
Law: S32-container/buf.raku#30 (there before)
Program: `say (Buf.new(1, 2) »+» 1).raku`
Rakudo: adds to each byte. Raku++: 3, the number of elements plus one. Right: each byte (the law says so; S32-container/buf.t:198 hypers a method over a Blob).

## Raku++: roundrobin flattens the lists that are the elements of its lists
Law: S32-container/zip.raku#13 (there before)
Program: `say roundrobin((('a', 3), ('a', -2)), (('b', 2),)).map(*.Slip).List.raku`
Rakudo: (("a", 3), ("b", 2), ("a", -2)). Raku++: ("a", "b", 3, 2, "a", -2). Right: Rakudo, an element that is a list stays one element.

## Raku++: DELETE-POS of the last element does not shorten the array, and the DELETE and AT methods of a typed container give Any for what is missing
Law: S32-basics/subscripts.raku#5, #6, #15 (there before), #26, #27, S09-multidim/indexing.raku#10
Program: `my Int @a = 1, 2, 3; say @a.DELETE-POS(9).raku; @a.DELETE-POS(2); say @a.elems`
Rakudo: Int and 2. Raku++: Any and 3. Right: Rakudo, as `@a[2]:delete` does.

## Raku++: sort of lists of numbers stops sorting after another block has run many times
Law: S32-list/combinations.raku#30 (there before)
Program: lines 1-12, 59-60 and 77-78 of RakuLaws' `S32-list/combinations.raku`, as a file of their own beside `lib/`, with `--seed=7`. With the law of lines 59-60 left out it passes, and no one-line program shows it.
Rakudo: passes. Raku++: `(@b X @a).map(*.reverse.List).sort` gives its elements in the order they came in, on both sides of the comparison. Right: sorted.

## Raku++: Seq of a Seq is another Seq
Law: S32-list/seq.raku#10 (there before)
Program: `my $s = (1, 2).Seq; say $s.Seq === $s`
Rakudo: True. Raku++: False. Right: True, a Seq has nothing to convert.

## Rakudo and Raku++: reduce of one element calls a block that needs two
Law: S32-list/reduce.raku#7 (there before)
Program: `say 42.reduce({ $^a + $^b })`
Rakudo: Too few positionals passed. Raku++: the same. Right: 42, as the law says; both engines agree, so the law itself may be what should be looked at again.

## Raku++: [$_] over a list of lists keeps each list whole
Law: the last one of S32-array/edges.raku (added 2026-12-20)
Program: `for (5, [1, 2], (3, 4)) { print [$_].elems, " " }`
Rakudo: 1 2 2. Raku++: 1 1 1 (the same in a map). Right: Rakudo: $_ is bound to the list itself, not to a scalar, so [ ] takes its elements. With -> $x both give 1 1 1.
