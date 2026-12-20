# Found while rechecking S32-exceptions, S32-hash, S32-io, S32-list, sockets

## Raku++: a class or block may have two CONTROL blocks
Law: S32-exceptions/misc.raku#12
Program: `{ CONTROL { }; CONTROL { } }`
Rakudo: X::Phaser::Multiple when it is compiled. Raku++: compiles and runs. Right: Rakudo; a second CATCH is refused by both, and Roast (misc.t) asks for X::Phaser::Multiple.

## Raku++: a variable bound to a list can be assigned to
Law: S32-exceptions/misc.raku#22
Program: `my $x := (1, 2); $x = 3; say $x`
Rakudo: dies, Cannot assign to an immutable value. Raku++: 3. Right: Rakudo; := binds the value itself and leaves no container to assign to. A scalar value bound so is refused by both; `$(1, 2)` and `[3]` are not.

## Raku++: the exception classes lack attributes that Roast and the docs name
Law: S32-exceptions/misc.raku#30, #33, #38, S32-exceptions/compile-errors.raku#17
Program: `say X::OutOfRange.^can("got").elems; { EVAL 'my $0'; CATCH { default { say .what } } }`
Rakudo: 1 and variable. Raku++: 0 and X::Method::NotFound. Right: Rakudo. Missing: X::OutOfRange.got, X::Syntax::KeywordAsFunction.word, X::Parameter::WrongOrder.parameter, X::Syntax::Variable::Numeric.what.

## Raku++: %_ in the mainline or in a do block is an empty hash
Law: S32-exceptions/misc.raku#37
Program: `%_`
Rakudo: X::Placeholder::Mainline (in `do { %_ }`, X::Placeholder::Block). Raku++: {}. Right: Rakudo; @_ and $^x are refused there by both.

## Raku++: a lone [ is X::Syntax::Confused
Law: S32-exceptions/compile-errors.raku#12
Program: `EVAL '['`
Rakudo: X::Comp::FailGoal with dba "array composer" and goal "']'". Raku++: X::Syntax::Confused. Right: Rakudo; `[1,2` gives X::Comp::FailGoal on both.

## Rakudo: :!exists of a path with several levels gives what :exists gives
Law: S32-hash/cases.raku#5
Program: `my %m := { 1 => { 2 => 3 } }; say %m{1;2}:exists, %m{1;2}:!exists, %m{1;9}:!exists`
Rakudo: TrueTrueFalse. Raku++: TrueFalseTrue. Right: Raku++; the negated adverb asks the opposite, as it does for one level, and as Rakudo does it under `use v6.e.PREVIEW` (S32-hash/multislice.raku#4).

## Both: a hash of Cool keys without a type for its values gives Any for a missing key
Law: S32-hash/adverbs.raku#9
Program: `my %c{Cool}; say %c<B>.raku`
Rakudo: Any. Raku++: Any. Right: Mu by Roast (S32-hash/adverbs.t 94, 103, 104, marked todo for Rakudo under its old compiler).

## Raku++: IO::Path.new of two strings takes the first and drops the second
Law: S32-io/path-tables.raku#64
Program: `say IO::Path.new("foo", "bar")`
Rakudo: dies, Cannot resolve caller new. Raku++: "foo".IO. Right: Rakudo; an argument that nothing takes is an error.

## Raku++: the subs head, skip and tail open a Range held by a $ parameter
Law: S32-list/by-hand.raku#23
Program: `sub f($s) { say head(2, $s).raku, " ", tail(2, $s).raku }; f(^3)`
Rakudo: (^3,).Seq (^3,).Seq. Raku++: (0, 1).Seq (1, 2).Seq. Right: Rakudo; what stands in a scalar is one item, and Raku++ does so itself for a List and for `my $r`.

## Raku++: a bind to a signature in full with two named parameters binds nothing
Law: S32-list/by-hand-in-order.raku#36
Program: `my (@even, @odd); :(:@even, :@odd) := { even => [2,4], odd => [1,3] }; say @even, @odd`
Rakudo: [2 4][1 3]. Raku++: [][]. Right: Rakudo (Roast, classify.t).

## Raku++: is assoc<right> on a sub written inside the call is not seen by reduce
Law: S32-list/by-hand-in-order.raku#18
Program: `say (^3).reduce(sub f ($a, $b) is assoc<right> { "T $a ($b)" })`
Rakudo: T 0 (T 1 (2)). Raku++: T T 0 (1) (2). Right: Rakudo; with the sub declared beforehand Raku++ gives this too.

## Raku++: a WhateverCode of two stars as the value of a pair in a hash
Law: none
Program: `my $h = { with => *.Str eq *.Str }; say $h<with>.arity`
Rakudo: 2. Raku++: a parse error; `{ :with(*.Str eq *.Str) }` is a Block and not a Hash. Right: Rakudo.

## Raku++: snip adds an empty piece when nothing is left for the next test
Law: S32-list/snip.raku#3, #8
Program: `use v6.e.PREVIEW; say (1, 2).snip((Int, Str)).raku, " ", ().snip(Int).raku`
Rakudo: ((1, 2),).Seq ().Seq. Raku++: ((1, 2), ()) ((),). Right: Rakudo; there is nothing left to cut. Raku++ also gives a List where Rakudo gives a Seq.

## Raku++: rotor of a Seq drops what is left for * when it is less than the size before
Law: S32-list/by-hand-in-order.raku#24
Program: `say (1..8).map({ $_ }).rotor(3, *).raku`
Rakudo: ((1, 2, 3), (4, 5, 6, 7, 8)).Seq. Raku++: ((1, 2, 3),).Seq. Right: Rakudo; * takes all that is left, and Raku++ does so for a List.

## Rakudo: sorting a List of two by a key turns the List itself round
Law: S32-list/by-hand-in-order.raku#27, S09-multidim/methods.raku#2, #14
Program: `my $k := (1, 2); say $k.sort(-*), $k`
Rakudo: (2 1)(2 1). Raku++: (2 1)(1 2). Right: Raku++; a List does not change. An Array, and a List of three, are not touched by Rakudo.

## Rakudo: produce with a block whose last parameter may be left out loses the last step
Law: S32-list/by-hand-in-order.raku#15
Program: `say (produce -> $a, $b, $c? { $a + $b * ($c // 1) }, 1, 2).raku`
Rakudo: (1,).Seq, while reduce with the same block gives 3. Raku++: (1, 3).Seq. Right: Raku++; the last step of produce is what reduce gives.

## Rakudo: the iterator of a gather dies when it is asked again after its end, so rotor with a gap dies
Law: S32-list/by-hand-in-order.raku#24
Program: `say (gather { .take for 1..8 }).rotor(2 => 1).raku`
Rakudo: dies, continuationreset requires a continuation or a code handle. Raku++: ((1, 2), (4, 5), (7, 8)).Seq. Right: Raku++; (1..8).rotor(2 => 1) gives these. The gap after the last piece skips past the end.

## Rakudo: snip takes the first element of each piece without asking its test
Law: S32-list/snip.raku#4
Program: `use v6.e.PREVIEW; say (5, 0, 0).snip(* < -1).raku, (12,).snip(* < 3).raku`
Rakudo: ((5,), (0, 0)).Seq ((12,),).Seq. Raku++: ((), (5, 0, 0)) ((), (12,)). Right: not Rakudo; with `{ @asked.push($_); $_ < -1 }` for the test it is asked about one 0 only, never about the 5, so a 5 stands in a piece of what is below -1. Raku++ asks about every element and gives an empty piece where the first one fails. Roast has no test that begins with an element its test refuses.

## Raku++: unlink of a list takes the whole list for one name, and removes nothing
Law: S32-io/asked-of-files.raku#4
Program: `.IO.spurt("x") for <a1 a2>; say unlink(<a1 a2>).elems, " ", <a1 a2>.map(*.IO.e)`
Rakudo: 2 (False False). Raku++: 1 (True True). Right: Rakudo; `unlink(*@names)` takes a list, as `unlink("a1", "a2")` does on both.

## Raku++: a socket supply of text takes bytes that are no UTF-8 for latin-1, unless the first byte is bad
Law: S32-io/sockets-async.raku#3
Program: a server `IO::Socket::Async.listen('127.0.0.1', 0).tap(-> $s { $s.Supply.tap({ .raku.say }, done => { say 'done' }, quit => { say 'quit' }) })`, and a client that writes `Buf.new(0xC3, 0x28)` and closes
Rakudo: quit, at once. Raku++: "Ã", "(" and done; for (0x61, 0xFF, 0x62) "aÿ", "b" and done; for (0xFF, 0xFF) it quits. Right: Rakudo; the supply decodes utf-8, and these bytes are none. No data may be made up from them.

## Raku++: nl-in of an IO::Socket::INET cannot be read, and nl-out is not minded by put
Law: S32-io/sockets.raku#18, #20
Program: with `$c` connected to `$a` on 127.0.0.1: `say $c.nl-in; $c.nl-out = '--'; $c.put('a'); say $a.recv.raku`
Rakudo: ["\n", "\r\n"], then "a--". Raku++: nl-in is X::Method::NotFound (to assign it works), then "a\n". Right: Rakudo; both are rw attributes of IO::Socket, and put is documented by nl-out.

## Raku++: :encoding of an IO::Socket::INET is not minded
Law: S32-io/sockets.raku#21
Program: `my $c = IO::Socket::INET.new(:host<127.0.0.1>, :$port, :encoding<latin-1>); $c.print('Ö')`, and the other end reads its bytes
Rakudo: 214. Raku++: 195, 150, and what is received is decoded as utf-8 too. Right: Rakudo.

## Raku++: an IO::Socket::INET that was closed still takes what is written to it
Law: S32-io/sockets.raku#31
Program: `$c.close; say $c.print('x'); say $c.recv.raku; say $c.close`
Rakudo: each of recv, read, print and write dies with "Socket not available", a second close with "Not connected!". Raku++: True, Nil, True. Right: Rakudo; the text is lost and print says True.

## Rakudo: a line separator of twice the same character is missed at the end of what was received
Law: S32-io/sockets.raku#17
Program: the server prints `a♥♥b♥♥` and closes; the client: `$c.nl-in = '♥♥'; say ($c.get, $c.get).raku`
Rakudo: ("a♥♥b", Nil). Raku++: ("a", "b"). Right: Raku++. With `a♥♥b♥♥c♥♥` Rakudo finds all three, and with END for the separator it never misses one.

## Rakudo: the program panics when a tap of listen is closed after the supply of a closed socket was read
Law: S32-io/sockets-async.raku#21 (it leaves its tap open for this reason, and so does not break)
Program: `for ^30 { my $t = IO::Socket::Async.listen('127.0.0.1', 0).tap(-> $ { }); my $c = await IO::Socket::Async.connect('127.0.0.1', await $t.socket-port); $c.close; $c.Supply.list; $t.close }`
Rakudo: MoarVM panic: non-AsyncTask fetched from eventloop active work list. Raku++: the program ends well. Right: no panic. Without `$c.Supply.list` the same loop ends well. The comment in IO-Socket-Async.t tells of a panic after a listener that failed.
