# Found by the laws of S07, S10-S14, S19, S22, S24, S26, S29

## Raku++: an attribute without a twigil does not hide an outer variable of its name
Law: S12-attributes/inside.raku#19
`my $z = 'outer'; my class C { has int $z = 5; method get { $z } }; say C.new.get`
Rakudo: 5. Raku++: outer. `has $z` declares the lexical alias $z in the class body, so methods see the attribute.

## Raku++: an array or hash attribute read in a sub inside the class is accepted
Law: S12-attributes/inside.raku#28
`EVAL 'class C9 { has @.a; sub f { @.a } }'`
Rakudo: X::Syntax::NoSelf. Raku++: compiles (it refuses the same with $.a). There is no self in a sub.

## Raku++: two lexical roles of one name in two subs or blocks share one pun
Law: S12-attributes/inside.raku#5
`sub a(\t) { my role S[::T] { has T $.pub }; S[t].new.pub }; a(Int); sub b(\t) { my role S[::T] { has T @.a }; S[t].new.a.elems }; say b(Int)`
Rakudo: 0. Raku++: No such method 'a' for invocant of type 'Spun...'. The second S is another role.

## Rakudo and Raku++: a whole array or hash attribute that is not rw can be assigned through its accessor
Law: S12-attributes/inside.raku#15, S12-attributes/more.raku#25
`class L { has @.a }; my $l = L.new; $l.a = 4, 5; say $l.a`
Both: [4 5]. Roast (S12-attributes/instance.t:105,380,381) says it dies; marked todo for Rakudo.

## Raku++: X::Attribute::Required names an array attribute with $
Law: S12-class/inside.raku#2
`class C1 { has @.a is required }; try C1.new; say $!.name`
Rakudo: @!a. Raku++: $!a. The attribute is declared with @.

## Raku++: an attribute without a twigil gets an accessor
Law: S12-class/inside.raku#5
`class C2 { has $x }; say ?C2.can('x')`
Rakudo: False, and C2.new.x is X::Method::NotFound. Raku++: True, and the call gives Any. Only `.` makes an accessor.

## Raku++: a type object can be put into a native array
Law: S12-class/inside.raku#7
`my int @n; @n = 1, Any; say @n.raku`
Rakudo: X::AdHoc, cannot unbox a type object. Raku++: array[int].new(1, Any). A native element is always a number.

## Raku++: $?CLASS in a role method is the class of the invocant, not the class that does the role
Law: S12-class/inside.raku#10
`role T { method c { $?CLASS } }; class TA does T { }; class TC is TA { }; say TC.c.^name`
Rakudo: TA. Raku++: TC.

## Rakudo: a class cannot complete a stubbed package
Law: S12-class/inside.raku#12
`package PK { ... }; class PK { }; say 1`
Rakudo: X::Package::Stubbed. Raku++: 1. Roast (S12-class/stubs.t:17) wants it to work; todo for Rakudo.

## Rakudo and Raku++: the gist of an anonymous class is not ()
Law: S12-class/inside.raku#19
`say class { }.gist`
Both: (<anon|1>). Roast (S12-class/anonymous.t:13) says (); todo for Rakudo.

## Raku++: a submethod Bool is inherited
Law: S12-methods/dispatch.raku#41
`class SM { submethod Bool { True } }; class SMK is SM {}; say (SMK || 42).raku`
Rakudo: 42. Raku++: SMK. A submethod belongs to its own class only.

## Raku++: .^parents(:local) of a class that is Mu gives Any
Law: S12-introspection/more.raku#8
`class M is Mu { }; say M.^parents(:local).raku`
Rakudo: (Mu,). Raku++: (Any,).

## Raku++: Hash[T,K] is not the type of a hash declared with T and {K}
Law: S12-introspection/more.raku#1
`my \t = Int; my Int %k{Str}; say Hash[t,Str] === %k.WHAT`
Rakudo: True. Raku++: False.

## Raku++: the arguments of a parametrised child of Hash are lost
Law: S12-introspection/more.raku#3
`class H is Hash { }; say H[Int,Str].new.^name`
Rakudo: H[Int,Str]. Raku++: H.

## Raku++: Regex is not a Method or a Routine
Law: S12-methods/calling.raku#27
`say ((/ a /).WHAT ~~ Method, Regex ~~ Routine)`
Rakudo: (True True). Raku++: (False False).

## Raku++: E::<a> in an EVAL is read as a placeholder parameter
Law: S12-enums/enums.raku#37
`use MONKEY; say EVAL 'my enum E (a => 1); E::<a>.value'`
Rakudo: 1. Raku++: X::Placeholder::Mainline, "placeholder parameter E::a".

## Rakudo and Raku++: a value that does an enum has no writable method of its name
Law: S12-enums/enums.raku#43
`my enum Dax <Su Mo Tu>; my $x = 4; $x does Dax; $x.Dax = Tu; say $x.Dax`
Rakudo: X::Assignment::RO, immutable 'Dax' type object. Raku++: no such method 'Dax'. Roast (S12-enums/thorough.t:60-61, skipped for Rakudo) wants Tu.

## Raku++: enum values named q are read as quotes after +
Law: none (found by a program of S12-enums/enums.raku, which uses other names now)
`my enum Aq <p q r>; say (+q, +r,)`
Rakudo: (1 2). Raku++: X::Str::Numeric, the text between the commas is a string.

## Raku++: `is` with a role on a variable does not mix the role in
Law: S12-traits/traits.raku#8
`role cool { has $.is_cool = 42 }; my $a is cool; say $a.is_cool`
Rakudo: 42. Raku++: X::Method::NotFound for Any.

## Raku++: two roles with a submethod BUILD mixed in at once do not conflict
Law: none (6.d only: 6.e changes it)
`role R1 { submethod BUILD { } }; role R2 { submethod BUILD { } }; my $p = class { }.new; $p does (R1, R2); say 1`
Rakudo: X::Role::Unresolved::Method. Raku++: 1.

## Rakudo: an array of a subset type is refused by a parameter of that type
Law: S12-subset/where.raku#13
`subset PInt of Int where { $_ > 0 }; my PInt @a = 2, 3; sub f(PInt @a) { 1 }; say f(@a)`
Rakudo: X::TypeCheck::Binding::Parameter. Raku++: 1. Roast (S12-subset/subtypes.t:271) wants it accepted; todo for Rakudo.

## Raku++: a plain array is accepted by a parameter of a subset type
Law: S12-subset/where.raku#13
`subset PInt of Int where { $_ > 0 }; sub f(PInt @a) { 1 }; say f([1, 'x'])`
Rakudo: X::TypeCheck::Binding::Parameter. Raku++: 1. The array holds a Str and is not declared PInt.

## Rakudo: a hash of Foo:D is refused by a parameter Foo:D %f, where Foo is a subset
Law: S12-subset/where.raku#14
`subset Foo of Int; my Foo:D %h; sub a(Foo:D %f) { 2 }; say a %h`
Rakudo: X::TypeCheck::Binding::Parameter. Raku++: 2. Roast (S12-subset/subtypes.t:723) wants 2; todo for Rakudo.

## Raku++: T.new in a role is not of type T when T is itself a role with arguments
Law: S14-roles/arguments.raku#15
`role Con[::T] { method own(T $v) { 'ok' }; method go { self.own(T.new) } }; say Con[Con[Int]].new.go`
Rakudo: ok. Raku++: X::TypeCheck::Binding::Parameter, expected T but got Con: the pun has lost its [Int].

## Raku++: the element type of an attribute `has Node[T] @!c` is not checked for its arguments
Law: S14-roles/arguments.raku#17
`role Node[::T] { has Node[T] @!c handles <ASSIGN-POS elems> }; my $n = Node[Int].new; $n[0] = Node[Str].new; say 1`
Rakudo: X::TypeCheck::Assignment. Raku++: 1.

(The pod below is written as one line; \n is a line end. Run as `EVAL "\n...\n\$=pod"`.)

## Raku++: an indented =end code ends a =begin code block
Law: S26-documentation/shapes.raku#3
`=begin code\n    foo\n    =begin code\n    =end code\n    bar\n=end code`
Rakudo: all four inner lines are the text. Raku++: the text ends after "    =begin code". Roast: 04-code.t:164.

## Raku++: indented text in a named block that is not pod is a code block
Law: S26-documentation/shapes.raku#1, S26-documentation/samples.raku#6
`=begin pod\n\n=begin Foo\n    some text\n=end Foo\n\n=end pod`
Rakudo: Foo holds a Para. Raku++: Foo holds a Code. Roast: 04-code.t:44-45, 138-152.

## Raku++: a table whose columns are divided only by + is one column
Law: S26-documentation/shapes.raku#7, S26-documentation/tables.raku#2
`=begin table\nab + cd\nef +\ngh + ij\n=end table`
Rakudo: ("ab","cd"), ("ef",""), ("gh","ij"). Raku++: ("ab + cd"), ("ef +"), ("gh + ij"). With a | in another row it works.

## Raku++: blank lines do not divide the rows of a table with | columns
Law: S26-documentation/shapes.raku#9
`=begin table\nHhhh | Hhhh\n=====+=====\naa   | bb\n\ncc   | dd\nee   | ff\n=end table`
Rakudo: ("aa","bb"), ("cc ee","dd ff"). Raku++: three rows. With columns of spaces it gives the two rows.

## Rakudo: a tic-tac-toe board whose first row starts with two empty cells is refused
Law: S26-documentation/tables.raku#13 (one empty first cell is enough: `=begin table\n   | b\nc  | d\n=end table`); the board itself is in none (left out of shapes.raku#8: Roast has no such table)
`=begin table\n      |   | X\n   ---+---+---\n    X | O |  \n   ---+---+---\n    X | O | X\n=end table`
Rakudo: "Table has a mixture of visible and invisible column-separator types". Raku++: the three rows. With the first row second it works.

## Rakudo: pod with a hash of bare keys as an option cannot be EVALed
Law: S26-documentation/configuration.raku#17 (quoted keys do the same); not options.raku#6 (options.raku#6 writes it to a file, where it works)
`=begin table :k1{a => 1}\nfoo\n=end table`
Rakudo: "Cannot find method 'context' on object of type NQPMu". Raku++: {a => 1}.

## Raku++: q{abc} as the value of a pod option is not read as a quote
Law: S26-documentation/options.raku#2
`=begin table :k1(q{abc})\nfoo\n=end table`
Rakudo: "abc". Raku++: the text "q{abc}". Q[abc] works.

## Raku++: a declarator comment in « » is lost
Law: S26-documentation/why-more.raku#2
`#|«one two»\nsub f { }\nsay &f.WHY` (a file of three lines)
Rakudo: one two. Raku++: no WHY. The forms with ( [ { < work.

## Raku++: a role group in one block is the group of that name in an earlier block
Law: S26-documentation/why-more.raku#8
Two blocks, each with `my role Box { }` and `my role Box[::T] { }` under comments of its own (AAA in the first, BBB in the second), each giving (Box, Box.^candidates[0]) to the same `.map({ ~.WHY })`; the program is tmp/S07-hyperrace/z4.raku
Rakudo: AAA AAA, then BBB BBB. Raku++: AAA AAA, then AAA BBB. Box.WHY written inside the block is right. Probably one cause with S12-attributes/inside.raku#5.

## Rakudo and Raku++: a comment on the line after the parameters is of the sub, not of the last parameter
Law: S26-documentation/why-more.raku#12
`sub six(Str $p1, Str $p2) {\n#= for p2\n}\n(&six.WHY, &six.signature.params[1].WHY)`
Rakudo: (for p2 Nil). Raku++: (Nil Nil). Roast (wacky.t:76-79) wants (Nil, for p2); todo for Rakudo.

## Raku++: the quotes ‹ › do not delimit Q
Law: none (S24-testing/functions.raku uses Q[ ])
`say Q‹abc›`
Rakudo: abc. Raku++: X::Comp::FailGoal, the closing one is not found.

## Raku++: `my package A::B { }` does not make A
Law: none (S10-packages/basic.raku#18 declares it without my, which works)
`my package Aq::Bq { }; say Aq.gist`
Rakudo: (Aq). Raku++: Undeclared name 'Aq'.

## Raku++: a type imported in a block is still known after the block
Law: S11-modules/export.raku#19, S11-modules/files.raku#4
`my module Tz { class Emq is export { } }; { import Tz; }; my Emq $x; say 1`
Rakudo: Type 'Emq' is not declared. Raku++: 1. Imported subs do end with the block.

## Raku++: [$slip] takes the slip in a scalar apart
Law: S07-slip/slip.raku#17
`my $s = slip <a b c>; say [$s].elems`
Rakudo: 1. Raku++: 3. A container is one item.

## Rakudo: sprintf with explicit indices is not safe in threads
Law: S07-hyperrace/basics.raku#30
`say (^100).race(:batch(1)).map({ sprintf '%1$s %2$s', 5, 42 }).elems`
Rakudo: X::Str::Sprintf::Directives::Count, "directives specify 0 arguments", in 9 or 10 of 10 runs; one after another it never fails, nor does '%s %s'. Raku++: 100. Roast has this test (S07-hyperrace/basics.t:192, "explicit indices") but writes '%s %s' there, so it passes.

## Rakudo: the iterators of Num and Rat ranges have no count-only
Law: S07-iterators/range-iterator.raku#19
`say (1.5 .. 4).iterator.count-only`
Rakudo: X::Method::NotFound. Raku++: 3. Roast asks for it (range-iterator.t:21,34,47) and skips it for Rakudo.

## Rakudo and Raku++: -/h is refused
Law: S19-command-line-options/dash-n-p-i.raku#8
`raku -/h -e 'say q[hi]'`
Rakudo: "Grouped options '-/h' contain '/'". Raku++: "Illegal option -/h". Roast (04-negation.t:13) wants hi; todo for Rakudo.

## Raku++: code in EVAL has no declarator comments
Law: S26-documentation/why.raku#5, #6, #7, #8 (older laws)
`EVAL "#| one\nsub f \{ \}\n\&f.WHY"`
Rakudo: one. Raku++: Nil. The same lines in a file work, so the laws of why-more.raku run a file.

## Raku++: .^parents(:tree) puts the parents of a class with two parents beside it, not in a list of their own
Law: S12-introspection/more.raku#6, #7
`class A { }; class B is A { }; class B2 { }; class C is A is B2 { }; class D is B is C { }; say D.^parents(:tree).raku`
Rakudo: ([B, [A, [Any, [Mu]]]], [C, ([A, [Any, [Mu]]], [B2, [Any, [Mu]]])]). Raku++: ([B, [A, [Any, [Mu]]]], [C, [A, [Any, [Mu]]], [B2, [Any, [Mu]]]]).

## Raku++: a role with an optional parameter accepts a ::T in its arguments
Law: S14-roles/arguments.raku#5
`role PZ[$x, $y?] { }; class CZ does PZ[Int, ::T] { }; say 1`
Rakudo: No such symbol 'T'. Raku++: 1 (it refuses a ::T that stands alone).

## Raku++: an enum value that is 0 accepts the type object of its enum
Law: S12-enums/enums.raku#35
`enum Day <Sun Mon>; my \e = Sun.WHAT; say Sun.ACCEPTS(e)`
Rakudo: False. Raku++: True (False when Day is written directly, and for Mon).

## Raku++: an object of a child of Str with an attribute and no value is its .raku or its address as a string
Law: S13-type-casting/methods.raku#12
`class S is Str { has $.a }; say S.new.Str eq ''; say S.new.chars; say S.new ~ 'z'`
Rakudo: True, 0, z. Raku++: False, 15, S<481036799920>z. Without the attribute it is right.

## Raku++: a routine of Test is found by & in a program that does not use Test
Law: none (S10-packages/basic.raku#22 calls is-deeply instead, which is refused as it should be)
`use MONKEY; say EVAL '&is-deeply.defined'`
Rakudo: X::Undeclared::Symbols. Raku++: True.
