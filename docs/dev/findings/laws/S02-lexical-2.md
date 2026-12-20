# Found while rechecking S02-lexical-conventions, S02-literals, S02-names, S02-magicals

## Raku++: an unspace with a comment in angle brackets, before a method, is not read
Law: S02-lexical-conventions/programs.raku#1
Program: `say "A"\#`< b >.lc`
Rakudo: `a` Raku++: prints `A` and then "No such method 'lc' for invocant of type 'Any'". Right: `a`. With ( ) it is `a` there too; « » fails like < >.

## Raku++: pod in an unspace ends the statement when its = is itself followed by an unspace
Law: S02-lexical-conventions/programs.raku#10
Program: `sub foo($x = "a") { $x }; say foo\` and then the lines `=\`, `=comment blah`, an empty line, `    .uc`
Rakudo: `A` Raku++: "No such method 'uc' for invocant of type 'Any'". Right: `A`, as Roast unspace.t:107-164 says (skipped for Rakudo, though these forms work there). `=begin`/`=end comment` and `=for comment` fail in the same way.

## Rakudo: pod inside pod markers in an unspace is not read
Law: S02-lexical-conventions/programs.raku#10
Program: the same with `=\`, `=for nested pod`, `blah`, an empty line, `    .uc`
Rakudo: "Undeclared routines: blah, for" Raku++: fails too, for the cause above. Right: `A`, as Roast unspace.t says (skipped).

## Raku++: a regex that stands as a statement in the mainline of an EVAL does not match
Law: S02-literals/programs.raku#7
Program: `use MONKEY; say EVAL(q[$_ = "abc"; /a./; ~$/])`
Rakudo: `ab` Raku++: "Use of Nil in string context" and an empty line. Right: `ab`: a regex in sink context matches against $_ (Roast quoting.t:560-563). In a sub, and in a program file, Raku++ does it.

## Rakudo: a negative exponent in a radix literal is refused
Law: S02-literals/programs.raku#15, S02-literals/radix.raku#22
Program: `say :16<dead_beef*16**-1>`
Rakudo: "Malformed radix number" Raku++: `233495534.9375` Right: `233495534.9375`, as Roast radix.t:140 says (skipped for Rakudo).

## Raku++: a sub named method or submethod cannot be called
Law: S02-names-vars/programs.raku#11
Program: `sub method { 1 }; say method()`
Rakudo: `1` Raku++: `sub { ... }`, an anonymous method. Right: `1`: with parentheses right after it, it is a call (Roast names.t:94). `use MONKEY; say EVAL q[sub enum { 1 }; enum()]` gives an empty Map instead of 1 as well, though in a program file enum() is right.

## Raku++: a wrong default of a typed array or hash names the wrong expected type
Law: S02-names/default-life.raku#7
Program: `use MONKEY; try { EVAL q[my Int @a is default("foo")]; CATCH { default { say .expected } } }`
Rakudo: `(Array[Int])` Raku++: `(Array[Int][Int])` Right: `(Array[Int])` (Roast is_default.t:398-413). The same for Hash[Int].

## Rakudo: is default on a native hash does not say that a native variable takes none
Law: S02-names/default-life.raku#10
Program: `my int %a is default(42)`
Rakudo: "Default value '42' will never bind to a variable of type Hash[int]". Raku++: X::Comp::Trait::NotOnNative. Right: X::Comp::Trait::NotOnNative with subtype default (Roast is_default.t:436, todo).

## Raku++: X::Undeclared has no suggestions
Law: S02-names/programs.raku#33
Program: `use MONKEY; try { EVAL q[no strict; class Foo { }; { use strict; $foo = 10; }]; CATCH { default { say .suggestions } } }`
Rakudo: `[Foo]` Raku++: `[]` Right: `[Foo]` (Roast strict.t:19).

## Rakudo: after no strict, a variable declared with my is empty once a variable was made by its first use
Law: S02-names/programs.raku#45
Program: `no strict; $h = 42; my $r = 5; say $r`
Rakudo: "Redeclaration of symbol '$r'" as a warning, then "assign requires a concrete object (got a VMNull type object instead)". Raku++: `5` Right: `5`.

## Rakudo: no strict does not hold in an EVAL inside it
Law: S02-names/programs.raku#34
Program: `use MONKEY; no strict; say EVAL(q[$bar])`
Rakudo: "Variable '$bar' is not declared" Raku++: `(Any)` Right: `(Any)` (Roast strict.t:24, skipped for Rakudo).

## Rakudo: a variable cannot be bound through ::, LEXICAL::, DYNAMIC::, nor through MY:: from an inner block
Law: S02-names/programs.raku#2, #5, #38, #44
Program: `my $y = 2; my $x = 1; { ::<$x> := $y }; say $x`
Rakudo: "This case of binding is not yet implemented" Raku++: `2` Right: `2` (Roast pseudo-6d.t:30, skipped). `{ $MY::z := $y }` is "Lexical with name '$z' does not exist in this frame", `DYNAMIC::<$*PV> := 5` is "Binding to dynamic variables not yet implemented".

## Both: $DYNAMIC::x in a block does not look at the one who calls the block
Law: S02-names/programs.raku#42
Program: `sub f($g) { my $x81 is dynamic = 81; $g() }; say f({ $DYNAMIC::x81 })`
Rakudo: `Nil` Raku++: "Variable '$x81' is not declared". Right: `81` (Roast pseudo-6d.t:302). Entry 20 of S02-and-S15.md is the same for DYNAMIC::<$v>; that Raku++ refuses the spelling while compiling is new.

## Raku++: $::("CALLER")::y in an inline block is empty inside an EVAL in a sub
Law: S02-names/programs.raku#14
Program: `use MONKEY; sub g($s) { EVAL $s }; say g(q[my $c = "CALLER"; my $y is dynamic = 93; if 1 { $::($c)::y }])`
Rakudo: `93` Raku++: `Nil` Right: `93` (Roast pseudo-6d.t:344). In the mainline, and in an EVAL in the mainline, Raku++ gives 93.
