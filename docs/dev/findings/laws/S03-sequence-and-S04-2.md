# Found while rechecking S03-sequence, S03-smartmatch, S04, S05-capture

## Raku++: a sequence that begins with the same object twice counts up
Law: S03-sequence/cases.raku#17
Program: `my class P { has $.n; method succ { P.new(n => $.n + 1) } }; my $o = P.new(n => 5); say ($o, $o ... *).head(4).map(*.n)`
Rakudo: (5 5 5 5). Raku++: (5 5 6 7). Right: a constant sequence, as with (5, 5 ... *), which Raku++ has right for an Int.

## Raku++: a sequence of two objects asks for pred, or goes on in the wrong order
Law: S03-sequence/cases.raku#19
Program: `my class P { has $.n; method succ { P.new(n => ($!n + 1) % 3) }; method pred { P.new(n => ($!n - 1) % 3) }; method ACCEPTS($o) { $o.n == $!n }; method Str { "P$!n" } }; say (P.new(n => 0), P.new(n => 1) ... *).head(6).map(~*)`
Rakudo: (P0 P1 P2 P0 P1 P2). Raku++: (P0 P1 P0 P2 P1 P0); for a class without pred it dies with X::Method::NotFound for pred. Right: succ of the last item, as Roast basic.t wants.

## Raku++: a sequence with a block for the next item and a number as its end is lazy
Law: S03-sequence/cases.raku#18
Program: `say (0, { $_ + 1 } ... 99999).is-lazy`
Rakudo: False. Raku++: True. Right: False: only a sequence without an end is lazy.

## Raku++: a sequence whose end is a block is computed whole at once
Law: beside S03-sequence/cases.raku#18
Program: `my $n = 0; my $t = (0, { $n++; $_ + 1 } ... { $_ >= 50 }); $t.head(2).List; say $n`
Rakudo: 0. Raku++: 50. Right: only what is asked for; an end block that never holds makes Raku++ hang.

## Raku++: a regex in a sigilless variable does not match the keys of a hash
Law: S03-smartmatch/cases.raku#10
Program: `my \r = /oep/; my %h = goep => 1; say ?(r ~~ %h), " ", ?(/oep/ ~~ %h)`
Rakudo: True True. Raku++: False True. Right: True True.

## Raku++: a type variable shared by two parameters is not compared
Law: S03-smartmatch/cases.raku#16
Program: `say :(::T $x, T $y) ~~ :(Str $y, Int $z)`
Rakudo: False. Raku++: True. Right: False, Str and Int are not one type.

## Raku++: a pointy block is a Routine
Law: S04-blocks-and-statements/pointy.raku#2, S02-types/list.raku#43
Program: `my &b = -> $x { 1 }; say &b !~~ Routine, " ", &b ~~ Routine`
Rakudo: True False. Raku++: False True. Right: True False: it is a Block.

## Raku++: try does not catch last, next and redo that have no loop
Law: S04-blocks-and-statements/pointy.raku#22, S04-exceptions/cases.raku#21
Program: `try { last }; say "after ", $!.^name`
Rakudo: after X::ControlFlow. Raku++: the program ends with "last without loop construct". Right: X::ControlFlow is an exception, and try catches it.

## Raku++: take reaches CATCH, not CONTROL, when the CONTROL looks for its class
Law: S04-exceptions/cases.raku#19, S04-exception-handlers/control.raku#2
Program: `{ take 1; CONTROL { when CX::Take { say "caught" } }; CATCH { default { say "CATCH ", .^name } } }`
Rakudo: caught. Raku++: CATCH X::ControlFlow. With a default in CONTROL and no CATCH it is CX::Take. emit and done break the same law. Right: caught.

## Raku++: two CONTROL blocks in one block are accepted
Law: S04-exceptions/cases.raku#18
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL "do { CONTROL {}; CONTROL { } }; 1") // $!.^name`
Rakudo: X::Phaser::Multiple. Raku++: 1. Right: X::Phaser::Multiple, as Raku++ gives for two CATCH blocks.

## Raku++: Failure.new with a value loses the value
Law: S04-exceptions/cases.raku#4
Program: `say Failure.new(42).exception.payload.raku`
Rakudo: 42. Raku++: "Failed". Right: 42.

## Raku++: .handled keeps what is assigned to it
Law: S04-exceptions/cases.raku#9
Program: `my $f = Failure.new("x"); $f.handled = 1; say $f.handled.raku`
Rakudo: Bool::True. Raku++: 1. Right: a Bool.

## Raku++: a constant as the type of a parameter takes any value
Law: S04-declarations/cases.raku#19
Program: `constant C = 5; sub f(C $x) { "taken" }; say f(5); say (try f(6)) // "refused"`
Rakudo: taken, refused. Raku++: taken, taken. Right: refused for 6. The finding on constants as parameters in S04-and-S06.md is another form, f(pi).

## Raku++: in an EVAL a routine cannot see a variable declared after the call
Law: S04-declarations/cases.raku#3, S02-names-vars/programs.raku#16
Program: `use MONKEY-SEE-NO-EVAL; say EVAL q[my $r = late(); my $x; sub late { $x.defined }; $r]`
Rakudo: False. Raku++: X::Undeclared for $x. The same text as a program prints False. Right: False.

## Raku++: the loops at the top of an EVAL are not sunk
Law: S04-statements/cases.raku#29
Program: `use MONKEY-SEE-NO-EVAL; say EVAL q[my $i = 0; for 1 { ^2 .map: { $i++ } }; $i]`
Rakudo: 2. Raku++: 0; also a Failure in the last statement of such a loop is not thrown. As a program, or inside do { }, it is right. Right: 2.

## Raku++: in an EVAL a CHECK runs before a BEGIN that follows it
Law: S04-phasers/cases.raku#5, S04-phasers/compile-time.raku#1
Program: `use MONKEY-SEE-NO-EVAL; say EVAL q[my $s; BEGIN { $s ~= "b1 " }; CHECK { $s ~= "c " }; BEGIN { $s ~= "b2 " }; $s]`
Rakudo: b1 b2 c. Raku++: b1 c b2. As a program it is right. Right: b1 b2 c. Not the trait will check of S04-and-S06.md.

## Raku++: in an EVAL a block with a placeholder before a modifier is refused
Law: S04-statement-modifiers/cases.raku#10
Program: `use MONKEY-SEE-NO-EVAL; say EVAL q[my $a; { $a = $^x } given 69; $a]`
Rakudo: 69. Raku++: X::Placeholder::Mainline. As a program it prints 69. @_ in the block of an if in an EVAL goes wrong in the same way. Right: 69.

## Raku++: given and for after one statement are accepted
Law: S04-statement-modifiers/cases.raku#2
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL "1 given 1 for 1; 2") // $!.^name`
Rakudo: X::Syntax::Confused. Raku++: 2. Right: X::Syntax::Confused.

## Raku++: after a false PRE in a sub, LEAVE and POST still fire
Law: S04-phasers/block-phasers.raku#22
Program: `my sub f { PRE { print "pre "; 0 }; LEAVE { print "leave " }; POST { print "post "; 1 }; print "body " }; try f()`
Rakudo: pre. Raku++: pre leave post. In a bare block it is right. Right: pre.

## Raku++: let in a loop loses what earlier rounds kept
Law: S04-blocks-and-statements/let.raku#9
Program: `my $v = 0; for (1, Any, 2) -> $r { let $v = $v + 1; $r }; say $v`
Rakudo: 2. Raku++: 1. Right: 2: a round that fails restores the value from before that round.

## Raku++: let and temp on a hash with is default(Nil) lose a key that holds the default
Law: S04-blocks-and-statements/let.raku#12, temp.raku#18
Program: `(my %h is default(Nil))<a> = Nil; { let %h; Nil }; say %h.elems`
Rakudo: 1. Raku++: 0. Right: 1.

## Raku++: a subclass of Int made without a value adds as a Num
Law: S04-blocks-and-statements/temp.raku#19
Program: `my class V is Int { method foo { 1 } }; my $b = V.new; say ($b + 1).raku`
Rakudo: 1. Raku++: 1e0. Right: 1, an Int.

## Raku++: a list alias inside a repeated list alias leaves an empty list outside
Law: S05-capture/cases.raku#16
Program: `my $m = "  a b" ~~ m/@<c>=( @<s>=[\s+] (\S+))+/; say $m.hash.keys.sort`
Rakudo: (c). Raku++: (c s). Right: (c): the inner name belongs to the matches in c.

## Raku++: a lazy block gives the block and not its value
Law: beside S04-statements/leave-and-lazy.raku#2
Program: `my $v := lazy { 42 }; say $v.^name`
Rakudo: has no lazy blocks. Raku++: Block. Right: Int: the block runs when its value is asked for (Roast lazy.t).

## Raku++: a sub that ends in a loop gives a List
Law: beside S04-statements/programs.raku#7
Program: `sub f($x) { my $z; do +$z while ++$z < $x }; say f(5).^name`
Rakudo: Seq. Raku++: List. Right: Seq; Roast while.t:153 asks for it, but is-deeply does not tell the two apart.

## Rakudo: use variables :D breaks a plain declaration
Law: S04-declarations/cases.raku#6
Program: `use variables :D; my $x = 1; say $x`
Rakudo: "Cannot iterate over a NQPMu type object" at compile time. Raku++: 1. Right: 1.

## Rakudo: state in a my multi goes on when the block is entered again
Law: beside S04-declarations/cases.raku
Program: `for ^2 { my multi f() { state $n = 0; ++$n }; my sub g() { state $n = 0; ++$n }; f(); g(); say f(), g() }`
Rakudo: 22, 42. Raku++: 22, 22. Right: 22, 22: a my multi is made anew each time, as a my sub is.

## Rakudo: $ with a very high number dies after a match
Law: S05-capture/captures.raku#23
Program: `"a" ~~ /(a)/; use MONKEY-SEE-NO-EVAL; say (try { EVAL("\$" ~ 1 x 25); "lives" }) // $!.message`
Rakudo: "Cannot unbox 80 bit wide bigint into native integer". Raku++: lives. Right: lives; without a match before it Rakudo lives too (Roast dot.t:117).

## Rakudo: a failing POST replaces the exception that ended the block
Law: S04-phasers/cases.raku#19
Program: `try { POST { 0 }; die "foo" }; say $!.message`
Rakudo: Postcondition '{ 0 }' failed. Raku++: foo. Right: foo (Roast pre-post.t:173, todo on Rakudo).

## Both: $! of a try that is over is seen in LEAVE and POST
Law: S04-phasers/cases.raku#12, #18
Program: `{ LEAVE { say defined($!) }; try { die "x" } }`
Rakudo: True. Raku++: True. Right: False: the block itself ended well (Roast enter-leave.t:125, pre-post.t:162, todo on Rakudo).

## Both: temp on a key that was not there leaves the key
Law: S04-blocks-and-statements/temp.raku#8
Program: `my %h = a => 1; { temp %h<new> = 5 }; say %h.elems`
Rakudo: 2. Raku++: 2. Right: 1: what was not there before is not there after.
