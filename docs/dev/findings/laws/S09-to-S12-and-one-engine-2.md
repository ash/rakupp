# Found while rechecking S09-S12, and what one engine or neither has

## Raku++: push grows a shaped native array
Law: S09-typed-arrays/native-shaped.raku#30
Program: `my int @b := array[int].new(:shape(2), 1, 2); say (try { @b.push(42); "accepted" }) // $!.^name; say (try { @b.append(42); "accepted" }) // $!.^name`
Rakudo: X::IllegalOnFixedDimensionArray twice  Raku++: accepted, X::IllegalOnFixedDimensionArray  Right: both refused (Roast native-shape1-int.t:126). `my int @a[4]; @a.push(42)` gives an array of 5 there.

## Raku++: --> Positional of Int is not checked
Law: S09-typed-arrays/arrays.raku#27
Program: `sub f(--> Positional of Int) { my @a = 1, 2; @a }; say (try { f(); "accepted" }) // $!.^name`
Rakudo: X::TypeCheck::Return  Raku++: accepted  Right: refused. `returns Positional of Int` and `--> Positional[Int]` do check there.

## Raku++: my @a is Array[Int] makes a plain array
Law: S09-typed-arrays/arrays.raku#2, #21
Program: `my @c is Array[Int]; say @c.of; say (try { @c[0] = "x"; "accepted" }) // $!.^name`
Rakudo: (Int), X::TypeCheck::Assignment  Raku++: (Mu), accepted  Right: the variable is the type that stands after `is`.

## Raku++: binding a value of another type to an element of Hash[Int, Any]
Law: S09-typed-arrays/hashes.raku#15
Program: `my %h := Hash[Int, Any].new; my $v = "b"; say (try { %h<a> := $v; "accepted" }) // $!.^name`
Rakudo: X::TypeCheck::Binding::Parameter  Raku++: accepted  Right: refused (Roast hashes.t:136). A literal "b" is refused, and so is the variable when the hash is declared `my Int %h`.

## Rakudo: a place of a native str array that was never written is null, not the empty string
Law: S09-typed-arrays/native.raku#3, #4, native-more.raku#4, native-shaped.raku#1
Program: `my str @s; @s[1] = "x"; say (try { (@s[0] eq "").Str }) // $!.message`
Rakudo: equal requires a concrete string, but got null  Raku++: True  Right: True; Roast native-str.t:34 and 53 say so (skipped for Rakudo). Also `my str @q[2]; say @q.gist` is [] there and [ ] after `@q = ()`.

## Rakudo: a declaration with an endless num range says nothing
Law: none (the laws use the form of Roast, a plain assignment, which is refused)
Program: `my num @a = 0e0..Inf; say @a.elems`
Rakudo: 0  Raku++: X::Cannot::Lazy  Right: X::Cannot::Lazy, as `@a = 0e0..Inf` gives on Rakudo; the Failure of STORE is lost. `my num @a; @a.splice(0, 0, (-Inf .. 0e0))` runs for ever on Rakudo.

## Both: the type of the values of a hash declared with a key type only is Any
Law: S09-typed-arrays/hashes.raku#18
Program: `my %h{Int}; say %h.of`
Rakudo: (Any)  Raku++: (Any)  Right: (Mu), Roast hashes.t:52 (todo for Rakudo).

(In the programs below M.rakumod is a file in the directory given with -I; its text stands before the program.)

## Rakudo: rotate on an empty native array
Law: none (native-more.raku#2 rotates arrays that are not empty); and S09-typed-arrays/native.raku#6
Program: `say (try array[int].new.rotate(1)) // $!.message`
Rakudo: Modulation by zero  Raku++: ()  Right: an empty list, as `[].rotate(1)` gives.

## Rakudo: a coercive return type judges a value by the value of that type returned before it
Law: S12-coercion/more.raku#6, #17, S12-coercion/coercion.raku#18
Program: `subset SmallVal of Rat where { .abs < 0.5 }; sub f($x --> SmallVal:D()) { $x }; for 0.2, 1.3 { say (try f($_)) // $!.^name }`
Rakudo: 0.2, 1.3  Raku++: 0.2, X::Coerce::Impossible  Right: the second. `f(1.3)` alone is refused on Rakudo, also in Roast coercion-return.t:98; once a Rat has passed, every Rat does. The other way round as well: with `sub s($x --> Str(Numeric:D)) { $x }`, after `try s(Int)` has been refused, `s(42)` is X::TypeCheck::Return too, where it gives 42 otherwise. Probably the check is remembered for the type alone.

## Rakudo: a class required in a block is a stub again when a class further down in its name is required
Law: S11-modules/require.raku#15
Program: Cool/Utils.rakumod `unit module Cool::Utils;`, Cool/Cat.rakumod `class Cool::Cat { method meow { "meow" } }`, Cool/Cat/Goes/Splat.rakumod `class Cool::Cat::Goes::Splat { }`: `require Cool::Utils; { require Cool::Cat; require Cool::Cat::Goes::Splat; say (try Cool::Cat.new.meow) // $!.message }`
Rakudo: You cannot create an instance of this type (Cool::Cat)  Raku++: meow  Right: meow (Roast S11-modules/require.t:156). Without the first require, or without the block, it works on Rakudo too.

## Both: a push that is refused leaves the values before the refused one
Law: S12-attributes/more.raku#8
Program: `my Int @a = 5; try @a.push: 1, [2, 3]; say @a.raku`
Rakudo: Array[Int].new(5, 1)  Raku++: the same  Right: Roast (S12-attributes/instance.t:476) wants the array unchanged, and fails there. Both engines break the law for this value.

## Both: a name mixed in as a member of an enum is not found by given/when, ~~ or .does
Law: S12-enums/more.raku#4, S12-enums/enums.raku#28, S12-enums/more.raku#11
Program: `enum Day <Sun Mon Tue>; my $x = "Today" but Mon; say $x ~~ Day, $x ~~ Mon, $x.does(Day)`
Rakudo: False three times  Raku++: the same  Right: True three times, Roast S12-enums/basic.t:31-45 (todo for Rakudo, rakudo#1296).

## Both: a member of an enum can be mixed into a class
Law: S12-enums/more.raku#7
Program: `enum Day <Sun Mon>; class A { }; say (try { (A but Mon).gist; "accepted" }) // $!.^name`
Rakudo: accepted  Raku++: accepted  Right: refused, Roast S12-enums/thorough.t:110 (todo).

## Both: the error for a class missing in a package does not say its whole name
Law: S12-class/more.raku#4
Program: `try EVAL "NoSuch::Subclass.new()"; say $!.message`
Rakudo: Could not find symbol '&Subclass' in 'GLOBAL::NoSuch'  Raku++: the same  Right: a message with NoSuch::Subclass in it, Roast S12-class/instantiate.t:32 (todo).

## Both: the container of a sized array attribute does not know the size
Law: S12-introspection/details.raku#14
Program: `class C { has @.a[2] }; say C.^attributes[0].container.shape`
Rakudo: (*)  Raku++: (*)  Right: (2), Roast S12-introspection/attributes.t:109 (todo).

## Raku++: a default of an attribute above 2**63 - 1 is cut
Law: S12-attributes/more.raku#6
Program: `class K { has $.t = 9223372036854775808 }; say K.new.t`
Rakudo: 9223372036854775808  Raku++: 9223372036854775807  Right: the first. A literal as the only default is cut; `my $x = 9223372036854775808`, a parameter default, and a class with a second default that is an expression are right.

## Raku++: a private attribute of a type object can be read
Law: S12-attributes/more.raku#12
Program: `class C { has $!a; method m { $!a } }; say (try { C.m; "accepted" }) // "dies"`
Rakudo: dies  Raku++: accepted  Right: dies (Roast instance.t:547): a type object has no attributes.

## Raku++: @.v in a sub of a class is accepted
Law: S12-class/more.raku#14
Program: `try EVAL 'class C { has $.v; sub bomb { @.v } }'; say $!.^name`
Rakudo: X::Syntax::NoSelf  Raku++: Nil  Right: the first; `$.v` there is refused on both.

## Raku++: a stub used before its definition, inside EVAL
Law: S12-class/cases.raku#1, S10-packages/basic.raku#38
Program: `say (try EVAL 'class NF::B { ... }; my $r = NF::B.new.a; class NF::B { has $.a = 42 }; $r') // $!.message`
Rakudo: 42  Raku++: No such method 'a' for invocant of type 'NF::B'  Right: 42, as the same text gives as a program.

## Raku++: $*COERCION-TYPE keeps its first value
Law: S12-coercion/more.raku#2
Program: `class C1 { has $.t; multi method new(::?CLASS:U: Date:D $b) { self.new: :t($*COERCION-TYPE) } }; my C1(Any) $x = Date.today; my C1(Date) $y = Date.today; say $x.t.^name, " ", $y.t.^name`
Rakudo: C1(Any) C1(Date)  Raku++: C1(Any) C1(Any)  Right: the first.

## Raku++: a return type that is a subset of a coercion type does not convert
Law: S12-coercion/more.raku#5
Program: `subset Long of Str:D(Numeric) where *.chars > 3; sub g($x --> Long) { $x }; say g(12345).^name`
Rakudo: Str  Raku++: Int  Right: Str. The condition is asked, the conversion is not done.

## Raku++: code and signatures list no methods
Law: S12-introspection/details.raku#17
Program: `say Sub.^methods.elems > 0, { $^a }.^methods.elems > 0, :(Int).^methods.elems > 0`
Rakudo: True three times  Raku++: False three times  Right: the first.

## Raku++: modules used by a used module are seen in the program
Law: S10-packages/files.raku#4
Program: Ten.rakumod `class Ten { method foo { 5 } }`, Baz.rakumod `use Ten; unit module Baz;`: `use Baz; say Ten.foo`
Rakudo: Undeclared name Ten  Raku++: 5  Right: refused; use is lexical.

## Raku++: a my package in a block is reached by its long name after the block
Law: S10-packages/files.raku#2
Program: `{ my package PkgIn { our sub f { 3 } } }; say (try PkgIn::f()) // "dies"`
Rakudo: dies  Raku++: 3  Right: dies.

## Raku++: a sub of a module declared further down is not found in EVAL
Law: S10-packages/basic.raku#29
Program: `say (try { EVAL 'Later::bar(); module Later { our sub bar { 5 } }; 1' }) // $!.message`
Rakudo: 1  Raku++: Undefined routine 'Later::bar'  Right: 1, the module is there when the text is compiled.

## Raku++: a variable of an undeclared long type name is accepted in EVAL
Law: S10-packages/basic.raku#30
Program: `say (try { EVAL 'my Xa::Yb $x; "accepted"' }) // $!.^name`
Rakudo: X::Comp::Group  Raku++: accepted  Right: refused.

## Raku++: &foo of a name that use did not bring is no compile-time error
Law: S11-modules/files.raku#1
Program: M.rakumod `sub foo is export(:a) { 1 }; sub bar is export(:b) { 2 }`: `use M :a; say "running"; &bar`
Rakudo: refused when compiled  Raku++: running, and &bar is undefined  Right: the first.

## Raku++: &foo.VAR of a sub handed on by sub EXPORT through a Map
Law: S11-modules/files.raku#7
Program: the two files ElvVars and ElvOwn of the law, then `use ElvOwn; &foo.VAR.^name` in EVAL
Rakudo: Sub  Raku++: dies  Right: Sub. Not reduced to one line: with one exported sub and no Map of another module it works.

## Raku++: Array[Str:D] matches Array[Str:U] and the reverse
Law: S11-modules/files.raku#14
Program: `say Array[Str:D].new("a") ~~ Array[Str:U]; say Array[Str].new("a") ~~ Array[Str:D]`
Rakudo: False False  Raku++: True True  Right: False False. The smiley is dropped.

## Raku++: require of a file imports everything the file exports
Law: S11-modules/require.raku#1
Program: M.rakumod `sub foo is export { "foo" }; sub bar is export { "bar" }`: `{ require "M.rakumod" <&foo>; say (try EVAL "bar()") // "dies" }`
Rakudo: dies  Raku++: bar  Right: dies; only what is named is imported, and nothing when nothing is named.

## Raku++: a constant from require is not known as a term in some places
Law: S11-modules/require.raku#6, #17
Program: M.rakumod `constant three is export = 3;`: `say (try { EVAL 'require M <three>; three ~ three.VAR.^name' }) // $!.message`
Rakudo: 3Int  Raku++: Undefined routine 'three'  Right: the first; `say three` alone works.

## Raku++: a class required inside a method is seen everywhere
Law: S11-modules/require.raku#14
Program: Inner.rakumod `class Inner { }`, Outer.rakumod `class Outer { method load { require Inner; 1 } }`: `require Outer; Outer.load; say ::("Inner") ~~ Failure`
Rakudo: True  Raku++: False  Right: True (Roast S11-modules/require.t:134).

## Raku++: a module that does not compile ends the program, try or not
Law: S11-modules/require.raku#20
Program: M.rakumod `sub x { ; my $ = = ;`: `try { require M; }; say "going on"`
Rakudo: going on  Raku++: ===SORRY!=== and exit  Right: going on; the same for `try { EVAL 'use M;' }`.

## Raku++: a unit declaration inside a block is accepted
Law: S10-packages/basic.raku#16, S10-packages/basic.raku#36
Program: `say (try { EVAL 'my module A { unit module B; 1 }'; "accepted" }) // $!.^name`
Rakudo: X::UnitScope::TooLate  Raku++: accepted  Right: the first. `unit class B;` there is X::Syntax::Confused on Raku++.

## Rakudo: attributes added by augment have no place in the objects
Law: S12-attributes/more.raku#6
Program: `use MONKEY-TYPING; class A { }; augment class A { has $.t = 5 }; say (try A.new.t) // $!.message`
Rakudo: P6opaque: no such attribute '$!t' on type A in a A when trying to get a value  Raku++: 5  Right: 5, Roast S12-attributes/augment-and-initialization.t:32-50 (todo, "Augmentation attributes support is not implemented").

## Raku++: a subset with the name of a role from an earlier EVAL is not declared
Law: S10-packages/basic.raku#5 (its first case is pinned: a law before it makes a role of the same name)
Program: `use MONKEY; EVAL 'my role Beta4 { }; Beta4'; say EVAL("my subset Beta4 of Int; Beta4").^name`
Rakudo: Beta4  Raku++: Undeclared name 'Beta4'  Right: Beta4. An enum in place of the subset works.

## Raku++: import of a tag leaves out the MANDATORY exports
Law: S11-modules/export.raku#1
Program: `use MONKEY; say (try EVAL 'my module M4 { sub f is export(:MANDATORY) { 5 }; sub g is export { 6 } }; import M4 :DEFAULT; f()') // $!.message`
Rakudo: 5  Raku++: Undefined routine 'f'  Right: 5. `import M4;` without a tag brings f.

## Raku++: import of a tag that the module does not have is accepted
Law: S11-modules/export.raku#6
Program: `use MONKEY; try EVAL 'my module M5 { sub f is export(:two) { 5 } }; import M5 :one; 1'; say $!.^name`
Rakudo: X::Import::NoSuchTag+{X::Comp}  Raku++: Nil  Right: the first.

## Raku++: an imported variable is not declared inside EVAL
Law: S11-modules/export.raku#9, #12
Program: `use MONKEY; say (try EVAL 'my module M1 { our $v is export = 5 }; import M1; $v') // $!.message`
Rakudo: 5  Raku++: Variable '$v' is not declared  Right: 5, as the same text gives as a program.

## Rakudo: an exported our sub is not the same object as the sub of the module
Law: S11-modules/export.raku#4
Program: `module M7 { our sub f is export { 5 } }; import M7; say &f === &M7::f`
Rakudo: False  Raku++: True  Right: True, one sub under two names.

## Rakudo: an enum declared Cool cannot hold numbers and strings
Law: S12-enums/enums.raku#23
Program: `use MONKEY; say (try EVAL 'my Cool enum Both (a => 4, b => "z"); (a.value, b.value).raku') // $!.message`
Rakudo: Incompatible MROs in P6opaque rebless for types Int and Both  Raku++: (4, "z")  Right: (4, "z"); the declared type holds both.

## Both: a row in plain brackets is refused by my Array of Int @x
Law: S09-typed-arrays/arrays.raku#25
Program: `my Array of Int @x = [2, 3], [5, 6]; say @x.elems`
Rakudo: Type check failed for an element of @x  Raku++: the same  Right: 2, if Roast is followed (S09-typed-arrays/arrays.t:90,92, todo, "nested typechecks are borked"). Both engines agree, so the test may be what is wrong.

## Raku++: a class of one name in a second EVAL replaces the first
Law: none (found by S12-class/more.raku#19, which gives its classes names of their own now); and S12-class/basic.raku#6
Program: `use MONKEY; my $f = EVAL('my class K { method a { 1 } }; -> { K.new.a }'); my $g = EVAL('my class K { method b { 2 } }; -> { K.new.b }'); say (try $f()) // $!.message`
Rakudo: 1  Raku++: No such method 'a' for invocant of type 'K'  Right: 1, each EVAL has a lexical K of its own. With two blocks in place of the two EVALs it is right.

## Raku++: new and clone set an attribute that is declared without a twigil
Law: S12-attributes/more.raku#21
Program: `class N { has $a = 42; method v { $a } }; say N.new(:a(5)).v, " ", N.new.clone(:a(5)).v`
Rakudo: 42 42  Raku++: 5 5  Right: 42 42; has $a is has $!a, with which Raku++ gives 42 42. Probably one cause with "an attribute without a twigil gets an accessor" in docs/dev/findings/laws/S07-and-S10-to-S29.md.

## Raku++: a class that is Mu has Any in its mro
Law: S12-class/mro.raku#13
Program: `class D is Mu { }; say D.^mro.map(*.^name).join(" "), " ", D ~~ Any`
Rakudo: D Mu False  Raku++: D Any Mu False  Right: the first. Probably one cause with ".^parents(:local) of a class that is Mu gives Any" in docs/dev/findings/laws/S07-and-S10-to-S29.md.

## Raku++: .isa and .^isa do not see the second parent
Law: S12-class/mro.raku#4
Program: `class A { }; class B { }; class C { }; class D is C is B is A { }; say D.^isa(A), " ", D.new.isa(B), " ", D ~~ A`
Rakudo: 1 True True  Raku++: False False True  Right: the first. ~~ is right.

## Raku++: .can gives one method where several parents have it
Law: S12-class/mro.raku#8
Program: `class A { method w { 1 } }; class C { method w { 3 } }; class E is C is A { }; say E.can("w").elems`
Rakudo: 2  Raku++: 1  Right: 2, one for each class of the mro that has it.

## Raku++: .* and .^attributes go through the parents depth first, not by the mro
Law: S12-class/mro.raku#7, #10, S12-introspection/walk.raku#5
Program: `class A { method w { 1 } }; class B is A { }; class G is A { method w { 2 } }; class C { method w { 3 } }; class E is C is B { }; class H is E is G { }; say H.new.*w`
Rakudo: (3 2 1)  Raku++: (3 1 2)  Right: (3 2 1); .^mro itself is right on both. The names of .^attributes come in the same wrong order.

## Raku++: an enum in a package is spoiled by an enum of the same name in another package
Law: S10-packages/basic.raku#33
Program: `{ package Aq { enum T (one => 1) }; package Bq { enum T (one => 2) }; say (Aq::T.gist, Bq::T.gist) }`
Rakudo: ((T) (T))  Raku++: ([one => 1] (T))  Right: the first; Aq::T.raku is wrong too ($[:one(1)]). .enums of both are right, and so are two classes, roles or modules of one name.

## Raku++: an our variable is not known in a package inside its package
Law: S04-declarations/declarations.raku#27
Program: `package N1 { our $v1 = 10; package N2 { say $v1 } }`
Rakudo: 10  Raku++: X::Undeclared: Variable '$v1' is not declared  Right: 10; our makes a lexical name too. In a bare block and in a class inside the package Raku++ gives 10. The same through EVAL '$v1' in N2.

## Raku++: Version is not in the mro of Version
Law: S12-class/mro.raku#17
Program: `say v1.2.^mro; say v1.2.^parents(:all)`
Rakudo: ((Version) (Any) (Mu)) and ((Any) (Mu))  Raku++: ((Any) (Mu)) and ((Mu))  Right: the first; v1.2 ~~ Version is True on both.

# Found while writing laws for what only one engine, or neither, has

## Raku++: INIT in an EVAL runs before BEGIN and CHECK
Law: S04-declarations/will.raku#2, S04-phasers/compile-time.raku#1
Program: `use MONKEY-SEE-NO-EVAL; my @o; EVAL q[INIT @o.push("init"); BEGIN @o.push("begin"); CHECK @o.push("check")]; say @o`
Rakudo: [begin check init]  Raku++: [init begin check]  Right: the first

## Raku++: sleep(*) returns at once
Law: S29-context/die.raku#23, #24
Program: `my $t = now; my $r = try { sleep(*); 1 }; say $r, " ", now - $t < 0.1`
Rakudo: sleeps for ever  Raku++: 1 True  Right: the first

## Raku++: an unknown adverb of a quote is accepted
Law: S15-string-types/one-engine.raku#1 (q:nfd"..." is an ordinary text)
Program: `say q:nonesuch/a/`
Rakudo: Unrecognized adverb: :nonesuch, at compile time  Raku++: a  Right: refused. uniname("A", :nonesuch), A.^methods(:nonesuch) and "ä".encode("UTF-8", "D") are accepted in the same way, where Rakudo refuses the argument.

## Raku++: an assignment to $object!Class::attribute is lost without a word
Law: S12-attributes/one-engine.raku#3
Program: `class B3 { ... }; class A { trusts B3; has $!x = 1; method x { $!x } }; class B3 { method m($a) { $a!A::x = 5 } }; my $a = A.new; B3.new.m($a); say $a.x`
Rakudo: No such private method '!x'  Raku++: 1  Right: 5 by Roast (trusts.t 51); or an error, but not silence

## Raku++: * = 5 makes a WhateverCode
Law: S02-types/more-types.raku#9 holds there, as the variable is not touched
Program: `my $w = (* = 5); say $w.^name`
Rakudo: X::Assignment::RO  Raku++: WhateverCode  Right: Roast wants the assignment to live and to do nothing (whatever.t 133)

## Raku++: a shape of several ranges is (0 0)
Law: none, Roast has only the case of one range (array.t 152)
Program: `my @m[0..3;0..1]; say @m.shape`
Rakudo: (4 2)  Raku++: (0 0)  Right: (4 2), or refused

## Raku++: a slurpy scalar with a type does not parse
Law: S06-signature/block-arguments.raku#1 (Code *$block)
Program: `sub f(Int *$x) { $x }; say f(3)`
Rakudo: 3  Raku++: Parse error at line 1: expected ) (got '*')  Right: 3

## Raku++: a declaration that takes an object apart does not parse
Law: S06-signature/unpack-declaration.raku#1, #2
Program: `class A { has $.x; has $.y }; my (A $p (:$x, :$y)) := \(A.new(:x(1), :y(2))); say ($x, $y)`
Rakudo: (1 2)  Raku++: Parse error at line 1: expected ) (got '(')  Right: (1 2)

## Raku++: hyper operators between two Sets are not refused
Law: S02-types/more-types.raku#6
Program: `say set(1,2) »+« set(3,4)`
Rakudo: an exception  Raku++: Set(1 2 3 4)  Right: an exception (set.t)

## Raku++: a class that does OUR::List gets nothing of the role
Law: S14-roles/one-engine.raku#3
Program: `module M9 { our role List { method foo { 7 } }; our class C does OUR::List { } }; say M9::C.new.foo`
Rakudo: does not compile, OUR::List is not found  Raku++: No such method 'foo'  Right: 7

## Raku++: :: and <commit> in a pattern cut nothing
Law: S05-mass/cut.raku#3, #5, #6, #7, #9, #10
Program: `say "abc" ~~ /[a || ab] :: c/`
Rakudo: :: not yet implemented  Raku++: ｢abc｣  Right: Nil. ::: and <commit> are read over in the same way.

## Raku++: a gather cannot read the array it is bound to
Law: S04-statements/lazy-block.raku#3
Program: `my @a := gather { for 1..3 { take $_; my $s = ~@a[^$_] } }.list; say @a.elems`
Rakudo: 3  Raku++: Cannot pull from a gather while its own block is producing it  Right: 3 (gather.t 236)

## Not there on Rakudo, there on Raku++
Laws: S02-magicals/language.raku ($?RAKU, $?PERL and the texts of $*RAKU and its compiler), S02-names/lookup.raku#28, #29, S04-declarations/will.raku#1, #3, #4, S05-capture/into-variables.raku#3, S05-mass/cut.raku#1, #2, #4, #8 (::, ::: and <commit>), S06-currying/primed-signatures.raku#15, S11-modules/inline-import.raku#2 (multis of one name from two modules), S12-enums/one-engine.raku#2, S13-overloading/one-engine.raku#1-#4 (several signatures for one body), S24-testing/programs.raku#5 (ok with :todo), S29-conversions, S03-operators/grouping.raku#39

## Not there on either, though Roast has tests for it
Laws: S02-magicals/compile-time.raku ($?DISTRO, $?KERNEL, $?VM), S02-literals/data-block.raku ($=DATA), S02-names/more-lookups.raku, S02-types/more-types.raku, S03-binding/read-only.raku (::=), S03-feeds/double.raku (==>> and a feed into *), S03-operators/more-operators.raku (~<, ~>), S03-sequence/own-order.raku, S04-statements/leave-in-full.raku (leave, do with next, last and redo, goto), S04-statements/lazy-block.raku#1, #2, S04-blocks-and-statements/temp-phaser.raku (TEMP; Rakudo says that it will never have it), S04-exceptions/pending.raku, S05-capture/into-variables.raku#1, #2, #4, S05-metasyntax/angle-calls.raku#1-#6 (Raku++ takes the pattern and matches nothing), S05-syntactic-categories/slang.raku#1, S06-advanced/callers.raku (caller.subname, temp wrap, supersede sub), S06-operator-overloading/odd-names.raku, S06-signature/block-arguments.raku (f():{ ... }), S06-signature/return-variable.raku (--> $result, :@x that collects), S09-typed-arrays/lists-of-type.raku, S11-modules/inline-import.raku#1, S12-*/one-engine.raku (supersede, open and closed classes, Parent{ ... }, $o.@c, $o.m(1): 2, :tree and :private, private attributes of a trusting class, EXPORTHOW inside EVAL), S14-roles/one-engine.raku#2, #3, S15-string-types/one-engine.raku#2, #3 (q:nfd; #3 on Rakudo only), S15-unicode-information/one-engine.raku#1-#4 (uniname with :one and :either, the long values of East_Asian_Width), S16-filehandles/one-engine.raku (~~ :M, :C, :A), S16-unfiled/one-engine.raku (getpeername), S24-testing/programs.raku#6 (force_todo), S26-documentation/variables.raku (WHY of variables), S32-container/cat.raku, S32-io/child-secure.raku, S32-num/angles.raku

## Both: $?DISTRO, $?KERNEL and $?VM are not there
Law: S02-magicals/compile-time.raku#1, #2, #3, #4, #5
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL '$?DISTRO.name; 1') // $!.^name; say (try EVAL '$?VM.name; 1') // $!.^name`
Rakudo: X::Undeclared ; X::Undeclared  Raku++: X::Method::NotFound ; X::Method::NotFound  Right: 1 twice: the machine that the program was compiled on (Roast S02-magicals/DISTRO.t, KERNEL.t, VM.t).

## Both: the objects that describe the system have no signature and no description
Law: S02-magicals/compile-time.raku#6, #7
Program: `say (try $*VM.signature).defined, (try $*DISTRO.desc).defined, (try $*KERNEL.signature).defined`
Rakudo and Raku++: FalseTrueFalse  Right: True three times: a Blob and a text (Roast VM.t, DISTRO.t, KERNEL.t; skipped or todo for Rakudo).

## Rakudo: $?RAKU is not there, and $*RAKU has no description and no signature
Law: S02-magicals/language.raku#1, #2, #3, #4, #5, #6
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL '$?RAKU.name') // $!.^name; say (try $*RAKU.desc).defined, (try $*RAKU.compiler.desc).defined`
Rakudo: X::Undeclared ; FalseFalse  Raku++: Raku ; TrueTrue  Right: Raku++ (Roast S02-magicals/PERL.t, RAKU.t).

## Both: $::<name> and $::{"name"} do not stand for $name
Law: S02-names/more-lookups.raku#1, #2
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my $bear = 5; $::<bear>') // $!.^name; say (try EVAL 'my $::<two words> = 6; $::{"two words"}') // $!.^name`
Rakudo: X::Undeclared ; X::Comp::NYI  Raku++: X::Undeclared ; X::Syntax::Variable::IndirectDeclaration  Right: 5 and 6 (Roast S02-names-vars/names.t).

## Both: OUR::c() does not call the sub of the package
Law: S02-names/more-lookups.raku#3
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL q[my enum E <a b c>; EVAL 'our sub c { "sub c" }'; OUR::c()]) // $!.^name`
Rakudo: X::Method::NotFound  Raku++: X::Undeclared::Symbols  Right: sub c (Roast S02-names/our.t:24).

## Both: $?MY::q, a twigil before the name of a pseudo-package, is not there
Law: S02-names/more-lookups.raku#4
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my constant $?q = 5; $?MY::q') // $!.^name`
Rakudo and Raku++: X::Comp::NYI  Right: 5 (Roast S02-names/pseudo-6d.t:125).

## Both: &MY::say does not give a built-in sub
Law: S02-names/more-lookups.raku#5
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL '&MY::say === &say') // $!.^name`
Rakudo and Raku++: False  Right: True (Roast S02-names/pseudo-6d.t:129).

## Both: a package with a computed name is not made by an assignment or a binding
Law: S02-names/more-lookups.raku#6, #7
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL q[my $our = 'OUR'; $::($our)::Lb::x = 5; $OUR::Lb::x]) // $!.^name; say (try EVAL q[my $our = 'OUR'; ::($our)::Lc := class { our $x = 6 }; $::($our)::Lc::x]) // $!.^name`
Rakudo: X::NoSuchSymbol ; X::Bind+{X::Comp}  Raku++: 5 ; X::NoSuchSymbol  Right: 5 and 6 (Roast S02-names/symbolic-deref.t).

## Both: $*DYNAMIC::x, and a binding through DYNAMIC::, are not there
Law: S02-names/more-lookups.raku#8, #9
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my $*x80 = 5; my sub f { $*DYNAMIC::x80 }; f()') // $!.^name; say (try EVAL 'my $*x80 = 5; my $y = 6; $*DYNAMIC::x80 := $y; $*x80') // $!.^name`
Rakudo and Raku++: X::Dynamic::Package ; X::Dynamic::Package  Right: 5 and 6 (Roast S02-names/pseudo-6d.t).

## Both: a sub of GLOBAL is not found as ::("&*name")
Law: S02-names/more-lookups.raku#10
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL q[sub GLOBAL::look-d { 5 }; ::('&*look-d')()]) // $!.^name`
Rakudo: X::NoSuchSymbol  Raku++: X::Method::NotFound  Right: 5 (Roast S02-names/symbolic-deref.t).

## Both: import PROCESS <%ENV> is not there
Law: S02-names/more-lookups.raku#11
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'import PROCESS <%ENV>; %ENV<PATH> eq %*ENV<PATH>') // $!.^name`
Rakudo and Raku++: X::Undeclared  Right: True (Roast S02-magicals/env.t).

## Both: MY:: in a program of the version 6.d does not look outwards
Law: S02-names/more-lookups.raku#12, #13
Program: `use v6.d; my $x = 5; my sub see { MY::.{q[$*k]} }; my $*k = 6; { my $y = 1; say $MY::x, " ", MY::.{q[$x]}, " ", see() }`
Rakudo and Raku++: Nil Nil Nil  Right: 5 5 6 (Roast S02-names/pseudo-6d.t).

## Both: the types Bit, Integral, Matcher, Ordering, KeyExtractor, Comparator, OrderingPair, complex, rat, bit, buf and num16 are not there
Law: S02-types/more-types.raku#1, #2
Program: `use MONKEY-SEE-NO-EVAL; for <Bit Matcher Ordering complex rat bit num16> { print $_, " ", ((try EVAL "my $_ \$x; 1") // $!.^name), "; " }`
Rakudo and Raku++: Bit X::Comp::Group; Matcher X::Comp::Group; Ordering X::Comp::Group; complex X::Comp::Group; rat X::Comp::Group; bit X::Comp::Group; num16 X::Comp::Group;  Right: 1 for each (Roast S02-types/declare.t, whose lines for them are todo or in comments).

## Both: the hyper operators do not go into a Set
Law: S02-types/more-types.raku#3, #4, #5
Program: `use MONKEY-SEE-NO-EVAL; my $s = set(1, 2); say (try $s »+» 1) // $!.^name; say (try -« $s) // $!.^name; say (try $s».pred) // $!.^name`
Rakudo: Set(1 2) ; Set(1 2) ; Set()  Raku++: Set(1 2) ; Set(1 2) ; X::Method::NotFound  Right: Set(2 3), Set(-1 -2), Set(0 1) (Roast S02-types/set.t).

## Both: Nil does not stand for a missing optional argument
Law: S02-types/more-types.raku#7
Program: `my \n = Nil; sub f($x = 123) { $x }; say (try f(n)) // $!.^name; sub g(Int $x?) { $x }; say (try g(n)) // $!.^name`
Rakudo and Raku++: Nil ; X::TypeCheck::Binding::Parameter  Right: 123 and (Int) (Roast S02-types/nil.t, todo).

## Both: Nil cannot be given to a native num
Law: S02-types/more-types.raku#8
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my num $x = Nil; $x ~~ Num') // $!.^name`
Rakudo and Raku++: X::AdHoc  Right: True, with NaN in it (Roast S02-types/nil.t).

## Rakudo: * = 5 is not an assignment to nothing
Law: S02-types/more-types.raku#9
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my $w = 5; * = $w; $w') // $!.^name`
Rakudo: X::Assignment::RO  Raku++: 5  Right: 5 (Roast S02-types/whatever.t).

## Both: .encode does not take the name of a normalization form
Law: S02-types/more-types.raku#10
Program: `say (try "\c[LATIN SMALL LETTER A WITH DIAERESIS]".encode("UTF-8", "D")) // $!.^name`
Rakudo: X::AdHoc  Raku++: utf8:0x<C3 A4>  Right: utf8:0x<61 CC 88> (Roast S32-str/encode.t).

## Both: a Buf has no method EVAL
Law: S02-types/more-types.raku#11
Program: `say (try "1 + 2".encode("UTF-8").EVAL) // $!.^name`
Rakudo and Raku++: X::Method::NotFound  Right: 3 (Roast S29-context/eval.t).

## Both: `is DEPRECATED` on a class is not there
Law: S02-types/more-types.raku#12
Program: `use MONKEY-SEE-NO-EVAL; my $r = try EVAL q[class Old is DEPRECATED("'New.new'") { }; Old.new; Deprecation.report]; say ($r // "none").Str.contains("Old")`
Rakudo and Raku++: False  Right: True (Roast S02-types/isDEPRECATED.t).

## Both: the phaser TEMP and the method TEMP are not there
Law: S04-blocks-and-statements/temp-phaser.raku#1, #2
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my $n = 0; my sub advance { my $c = $n++; TEMP {{ $n = $c }}; $c }; { temp advance() }; $n') // $!.^name; say (try EVAL 'my $h = 0; my class W is Int { method TEMP { $h++; { $h++ } } }; my $a = W.new; { temp $a }; $h') // $!.^name`
Rakudo: (a warning: The TEMP phaser will never be implemented) X::Localizer::NoContainer ; 0  Raku++: X::Assignment::RO ; 0  Right: 0 and 2 (Roast S04-blocks-and-statements/temp.t); Rakudo says that it will not be there.

## Both: the block of `my $v will enter { }` cannot name its own variable
Law: S04-declarations/will.raku#5, #6
Program: `use MONKEY-SEE-NO-EVAL; for 'my $s = ""; { my $v will enter { $s ~= "e" if $_ === $v }; 1 }; $s', 'my $s = ""; for ^2 { my $j will first { $s ~= "a" if $_ === $j; 1 }; 1 }; $s', 'my $s = ""; { my $v will leave { $s ~= "l" if $_ === $v }; 1 }; $s' { say (try EVAL $_) // $!.^name }`
Rakudo: X::Syntax::Variable::Initializer ; X::Syntax::Variable::Initializer ; X::Syntax::Variable::Initializer  Raku++: X::Undeclared ; X::Undeclared ; l  Right: e, a, l (Roast S04-declarations/will.t).

## Both: $!.pending, and .handled of what is no Failure, are not there
Law: S04-exceptions/pending.raku#1, #2, #3, #4
Program: `try { die "x" }; say (try $!.pending.elems) // "no method"; say (try 42.handled) // "no method"`
Rakudo and Raku++: no method ; no method  Right: 0 and True (Roast S04-exceptions/pending.t).

## Both: leave is not there, as a statement with a value and as a method of a block, a routine and a label
Law: S04-statements/leave-in-full.raku#1, #2, #3, #4, #5, #6
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my $b = { leave 42; 23 }; $b()') // $!.^name; say (try EVAL 'my $b = { &?BLOCK.leave(42); 23 }; $b()') // $!.^name; say (try EVAL 'my $s = sub () { &?ROUTINE.leave(42); 23 }; $s()') // $!.^name; say (try EVAL 'my @s = 41, do { leave; 23 }, 43; @s') // $!.^name`
Rakudo: X::NYI ; X::Method::NotFound ; X::NYI ; X::NYI  Raku++: 42 ; X::Method::NotFound ; X::Method::NotFound ; libc++abi: terminating due to uncaught exception of type rakupp::LeaveEx  Right: 42 three times, and [41 43] (Roast S04-statements/leave.t).

## Both: next, last and redo do not work in a do block, which is a loop of one round
Law: S04-statements/leave-in-full.raku#7, #8, #9, #10
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my $i = 0; my $r = do { $i++; next; $i-- }; $i') // $!.^name; say (try EVAL 'my $i = 0; do { $i++; redo if $i < 3; $i-- }; $i') // $!.^name`
Rakudo and Raku++: X::ControlFlow ; X::ControlFlow  Right: 1 and 2 (Roast S04-statements/do.t).

## Both: goto is not there
Law: S04-statements/leave-in-full.raku#11
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'our $x = 1; goto SKIP5; $x = 0; SKIP5: $x') // $!.^name`
Rakudo and Raku++: X::Undeclared::Symbols  Right: 1 (Roast S04-statements/goto.t).

## Both: &sub.nextwith does not go to another sub in place of this one
Law: S04-statements/leave-in-full.raku#12, S04-statements/cases.raku#28
Program: `sub moose { callframe(1).line }; sub foo { &moose.nextwith(); say "not here" }` and, on the next line, `say (try foo()) // $!.^name`
Rakudo: X::Method::NotFound  Raku++: 1  Right: 2 (Roast S04-statements/goto.t).

## Both: @a.values of an array of a type has no type
Law: S09-typed-arrays/lists-of-type.raku#1
Program: `my Int @a = 1, 2; say @a.values.VAR.of`
Rakudo: No such method 'of' for invocant of type 'Seq'  Raku++: (Mu)  Right: (Int) (Roast S09-typed-arrays/arrays.t:104).

## Both: supersede class is not there
Law: S12-class/one-engine.raku#1
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'use MONKEY-TYPING; my class Bar { method c { 1 } }; supersede class Bar { method d { 2 } }; Bar.new.d') // $!.^name`
Rakudo: X::Comp::NYI  Raku++: X::Undeclared::Symbols  Right: 2 (Roast S12-class/augment-supersede.t).

## Both: classes that are open or closed (is open, use class :open, use oo :closed :final) are not there
Law: S12-class/one-engine.raku#2, #3, #4
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my class Bar is open { }; augment class Bar { method d { 2 } }; Bar.new.d') // $!.^name; say (try EVAL 'use oo :closed :final; 1') // $!.^name`
Rakudo: X::Syntax::Augment::WithoutMonkeyTyping ; X::CompUnit::UnsatisfiedDependency+{X::Comp}  Raku++: X::Syntax::Augment::WithoutMonkeyTyping ; X::CompUnit::UnsatisfiedDependency  Right: 2 and 1 (Roast S12-class/open_closed.t).

## Both: new does not take attributes for a parent as Parent{ ... }
Law: S12-construction/one-engine.raku#2
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my class P { has $.x }; my class C is P { has $.y }; C.new(y => 4, P{ x => 5 }).x') // $!.^name`
Rakudo: X::Comp::NYI  Raku++: X::Constructor::Positional  Right: 5 (Roast S12-construction/new.t:22).

## Both: a method BUILD, which should be a submethod, is accepted without a word
Law: S12-construction/one-engine.raku#3
Program: `class Foo { method BUILD() { ... } }; print "runs"`
Rakudo and Raku++: runs  Right: runs, and a warning that names BUILD and submethod (Roast S12-construction/BUILD.t).

## Both: a class written C::D inside class C becomes C::D, not C::C::D
Law: S12-construction/one-engine.raku#4
Program: `use MONKEY-SEE-NO-EVAL; EVAL 'our class Lo { class Lo::In { } }'; say (try EVAL 'Lo::Lo::In.new.defined') // $!.^name; say (try EVAL 'Lo::In.new.defined') // $!.^name`
Rakudo and Raku++: X::AdHoc ; True  Right: True, and an exception (Roast S12-construction/new.t:53).

## Both: multi submethods BUILD of several roles are not all run
Law: S12-construction/one-engine.raku#5
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my @ran; my role R1 { multi submethod BUILD() { @ran.push(1) } }; my role R2 { multi submethod BUILD() { @ran.push(2) } }; my class C does R1 does R2 { }; C.new; @ran.sort') // $!.^name`
Rakudo: X::Role::Unresolved::Multi+{X::Comp}  Raku++: X::Role::Unresolved::Multi  Right: (1 2) (Roast S12-methods/submethods.t:73).

## Both: .^attributes(:tree), .^methods(:tree) and .^methods(:private) are not there
Law: S12-introspection/one-engine.raku#1, #2, #3
Program: `my class A { has $.a; method !pa { } }; my class B is A { has $.b }; say (try B.^attributes(:tree).map(*.^name).join(" ")) // $!.message; say (try B.^methods(:tree).grep(Array).elems) // $!.message; say (try A.^methods(:local, :private).map(*.name).grep("!pa").elems) // $!.message`
Rakudo: Unexpected named argument 'tree' passed ; Unexpected named argument 'tree' passed ; Unexpected named argument 'private' passed  Raku++: Attribute Attribute ; 0 ; 0  Right: Attribute Array, 1, 1 (Roast S12-introspection/attributes.t, methods.t).

## Both: the declarators of a module with EXPORTHOW are not used in an EVAL
Law: S12-meta/one-engine.raku#1, #2
Program: `my $d = $*TMPDIR.add("laws-eh-$*PID"); mkdir $d; $d.add("LawSup.rakumod").spurt(q[my package EXPORTHOW { class SUPERSEDE::class is Metamodel::ClassHOW { method tryit($) { "pony" } } }]); say run($*EXECUTABLE, "-I", $d, "-e", q[use MONKEY-SEE-NO-EVAL; use LawSup; print EVAL q<class A { }; A.^tryit>], :out, :err).out.slurp; $d.add("LawSup.rakumod").unlink; try { run "rm", "-r", $d }`
Rakudo and Raku++: (nothing)  Right: pony (Roast S12-meta/exporthow.t).

## Rakudo: a list of a list whose first word begins with a quoted fraction cannot be read: [[<1/3>],]
Law: S02-names-vars/raku-roundtrip.raku#5
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL '[[<1/3>],]') // $!.^name; say (try EVAL '[[1/3],]') // $!.^name`
Rakudo: X::Comp::FailGoal ; [[0.333333]]  Raku++: [[0.333333]] ; [[0.333333]]  Right: both, as [[0.333333]].

## Rakudo: the .raku of a hash in a scalar inside a hash cannot be read back
Law: S02-names-vars/raku-roundtrip.raku#6
Program: `use MONKEY-SEE-NO-EVAL; my $h = {}; my $t = { a => $h }.raku; say $t; say (try EVAL $t) // $!.^name`
Rakudo: {:a(${})} ; X::Obsolete  Raku++: {:a(${})} ; {a => {}}  Right: the second line is {a => {}}; ${} is what .raku writes for an empty hash in a scalar.

## Rakudo: ::('$*IN') and ::("%*ENV") are not the variable
Law: S02-names/programs.raku#36
Program: `say ::('$*IN') === $*IN, " ", ?::("%*ENV")`
Rakudo: False False  Raku++: True True  Right: True True.

## Both: DYNAMIC:: by a name in a variable, or with the variables of the process
Law: S02-names/programs.raku#43
Program: `my $x83 is dynamic = 83; my $dyn = 'DYNAMIC'; say $::($dyn)::x83; say DYNAMIC::<$*IN> === $PROCESS::IN; say ::($dyn)::('$*IN') === $*IN`
Rakudo: 83 ; False ; False  Raku++: Nil ; True ; False  Right: 83, True, True.

## Rakudo: -<19.99> is an allomorph
Law: S02-types/allomorph.raku#3
Program: `say -<19.99> ~~ Str, " ", (-<19.99>).^name`
Rakudo: True RatStr  Raku++: False Rat  Right: False Rat: the minus is an operator, and gives a number.

## Raku++: a multi with Str and one with Int, given <5>
Law: S02-types/allomorph.raku#6
Program: `multi m(Str $) { "Str" }; multi m(Int $) { "Int" }; say (try m(<5>)) // $!.^name`
Rakudo: X::Multi::Ambiguous  Raku++: Str  Right: X::Multi::Ambiguous: <5> is both.

## Raku++: val("1.5") is === to 1.5
Law: S02-types/allomorph.raku#9
Program: `say val("1.5") === 1.5, " ", val("1") === 1`
Rakudo: False False  Raku++: True False  Right: False False: a RatStr and an IntStr are other types.

## Rakudo: a native unsigned number from 2**63 up comes back from a sub as a negative one
Law: S02-types/native.raku#2, #8, #10, #11, #12
Program: `my sub f($v) { my uint64 $x = $v; $x }; say f(18446744073709551614); my sub g($v) { my uint64 $x = $v; $x-- ; $x }; say g(0)`
Rakudo: -2 ; -1  Raku++: 18446744073709551614 ; 18446744073709551615  Right: 18446744073709551614 and 18446744073709551615; $x.Int as the last statement gives it.

## Rakudo: a result of uint32 arithmetic that is below 0, or over 2**63, cannot be stored
Law: S02-types/native.raku#7, #8, #9, #10
Program: `my sub w($p, $q) { my uint32 $x = $p; my uint32 $y = $q; my uint32 $z = $x - $y; $z }; say (try w(0, 4294967294)) // $!.message; my sub m($p) { my uint32 $x = $p; my uint32 $z = $x * $x; $z }; say (try m(4294967294)) // $!.message`
Rakudo: Cannot unbox negative bigint into native unsigned integer ; Cannot unbox negative bigint into native unsigned integer  Raku++: 2 ; 4  Right: 2 and 4, modulo 2**32.

## Raku++: a sum or product of two uint64 that needs more than 64 bits dies
Law: S02-types/native.raku#7, #9
Program: `my uint64 $x = 18446744073709551614; say (try { my uint64 $s = $x + $x; $s }) // $!.message; say (try { my uint64 $s = $x * $x; $s }) // $!.message`
Rakudo: 18446744073709551612 ; 4  Raku++: Cannot unbox 65 bit wide bigint into native integer. Did you mix int and Int or literals? ; Cannot unbox 128 bit wide bigint into native integer. Did you mix int and Int or literals?  Right: 18446744073709551612 and 4, modulo 2**64.

## Both: a uint64 array does not take an Int from 2**63 up
Law: S02-types/native.raku#13
Program: `my $v = 18446744073709551614; say (try { my uint64 @x = $v, $v; @x[0] }) // $!.message; say (try { my uint64 @x; @x.push($v); @x[0] }) // $!.message`
Rakudo: 18446744073709551614 ; Cannot unbox 64 bit wide bigint into native integer. Did you mix int and Int or literals?  Raku++: Cannot unbox 65 bit wide bigint into native integer ; 18446744073709551614  Right: 18446744073709551614 twice: it fits, and a uint64 variable takes it.

## Rakudo: a constant from COMPILING:: cannot be read in another constant
Law: S04-declarations/cases.raku#20
Program: `my constant $c1 = 8224; my constant $c2 = try COMPILING::<$c1>; say $c2`
Rakudo: (Any)  Raku++: 8224  Right: 8224.

## Raku++: the X::Comp::Group of a declaration with two types has no panic
Law: S04-declarations/cases.raku#4
Program: `use MONKEY-SEE-NO-EVAL; try EVAL 'my Int $a of Str is default("z") of Rat'; say $!.^name, " ", (try $!.panic.^name) // "no panic"`
Rakudo: X::Comp::Group X::Syntax::Variable::ConflictingTypes  Raku++: X::Comp::Group no panic  Right: the first: the X::Syntax::Variable::ConflictingTypes is in the group, and Roast looks for it.

## Both: INIT in a block made by EVAL has run before the block is called
Law: S04-phasers/cases.raku#9
Program: `use MONKEY-SEE-NO-EVAL; my $s; my $b; EVAL '$b = { $s ~= "r"; INIT { $s ~= "I" }; $s ~= "R" }'; print $s // "nothing", "; "; $b(); say $s`
Rakudo and Raku++: I; IrR  Right: nothing; IrR. Roast S04-phasers/in-eval.t:39, todo for Rakudo with "not sure".

## Both: several LAST blocks run in the order they are written, and NEXT runs after LEAVE
Law: S04-phasers/loop-phasers.raku#15, #16
Program: `my $s = ""; for ^2 { LAST { $s ~= "L1 " }; LAST { $s ~= "L2 " } }; say $s; $s = ""; for ^2 { NEXT { $s ~= "N" }; LEAVE { $s ~= "V" } }; say $s`
Rakudo and Raku++: L1 L2  ; VNVN  Right: L2 L1 (in the reverse order, as NEXT and LEAVE themselves) and NVNV (Roast S04-phasers/in-loop.t and next.t:110, todo).

## Rakudo: `lazy { }` calls a method lazy on the value of the block
Law: S04-statements/leave-and-lazy.raku#3
Program: `say (try { lazy { 43 }; 1 }) // $!.message`
Rakudo: No such method 'lazy' for invocant of type 'Int'. Did you mean any of ; these: 'any', 'say'?  Raku++: 1  Right: 1: the block is not run before its value is asked for (Roast S04-statements/lazy.t). Raku++ has its own entry, "a lazy block gives the block and not its value".

## Rakudo: leave is not there
Law: S04-statements/leave-and-lazy.raku#1
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my @s; { @s.push(1); leave; @s.push(2) }; @s') // $!.^name`
Rakudo: X::NYI  Raku++: libc++abi: terminating due to uncaught exception of type rakupp::LeaveEx  Right: [1]. Raku++ leaves a block, but `leave` in the outermost block of an EVAL ends the whole program with an uncaught C++ exception (LeaveEx).

## Rakudo: once the code is hot, a shaped array takes rows that are too wide
Law: S09-multidim/assign.raku#1, #2
Program: `my $x = ((95, 61),); my sub f($c, $r, $rows) { my @a[$r; $c]; (try { @a = $rows.list; 1 }) ?? "taken" !! "refused" }; my @r = (^400).map({ f(1, 4, $x) }); say @r.unique`
Rakudo: (refused taken)  Raku++: (refused)  Right: [refused]: the first 180 or so are refused, the rest are taken.

## Rakudo: a native attribute given 0 by new keeps its default
Law: S12-attributes/native.raku#6
Program: `class A { has int $.i = 7; has num $.n = 7e0 }; my $o = A.new(i => 0, n => 0e0); say $o.i, " ", $o.n`
Rakudo: 7 7  Raku++: 0 0  Right: 0 0.

## Raku++: a hash with is default(Nil) gives Any for a deleted key that was never there
Law: S02-names/default-life.raku#6
Program: `my %a is default(Nil); say (%a<z>:delete).raku, " ", %a<z>.raku`
Rakudo: Nil Nil  Raku++: Any Nil  Right: Nil Nil.

## Raku++: OUTER:: looks further than one scope, and OUTER::<x>:exists is True
Law: S02-names/lookup.raku#18
Program: `my $far = 5; { { say OUTER::<$far>:exists } }`
Rakudo: False  Raku++: True  Right: False, the variable is two scopes up.

## Raku++: the operators of CORE:: do not exist
Law: S02-names/lookup.raku#19
Program: `say CORE::{'&infix:<+>'}:exists, " ", CORE::{'&prefix:<->'}:exists, " ", (CORE::{'&infix:<+>'} === &infix:<+>)`
Rakudo: True True True  Raku++: False False True  Right: True True True.

## Raku++: GLOBAL:: has no names of the program
Law: S02-names/lookup.raku#25
Program: `class TopL { }; say GLOBAL::<TopL>:exists, " ", GLOBAL::.keys.grep("TopL"), " ", GLOBAL::.WHAT === Stash`
Rakudo: True (TopL) True  Raku++: False (TopL) False  Right: True (TopL) True.

## Raku++: Bool(T) of a type object is an undefined Bool
Law: S02-types/bool.raku#2
Program: `for Any, Int, Array -> \t { print Bool(t).raku, " " }`
Rakudo: Bool::False Bool::False Bool::False  Raku++: Bool(Any) Bool(Int) Bool(Array)  Right: Bool::False three times, as t.Bool and so t give.

## Raku++: Nil.WHAT is not === to Nil
Law: S02-types/undefined.raku#10
Program: `say Nil.WHAT === Nil, " ", Nil.WHAT =:= Nil`
Rakudo: True True  Raku++: False False  Right: True True.

## Raku++: +Nil does not warn
Law: S02-types/undefined.raku#17
Program: `my $w = 0; { CONTROL { when CX::Warn { $w++; .resume } }; my $x = Nil; my $y = +$x; $y = ~$x }; say $w; my $v = 0; { CONTROL { when CX::Warn { $v++; .resume } }; my $y = +Nil; $y = ~Nil }; say $v`
Rakudo: 2 ; 2  Raku++: 2 ; 1  Right: 2 2.

## Raku++: a version with a dot and an underscore in a row does not parse
Law: S02-types/version.raku#3
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'v1.2.1._.01') // $!.^name`
Rakudo: v1.2.1._.01  Raku++: X::Syntax::Confused  Right: v1.2.1._.01.

## Raku++: `* + $n` keeps the first value of $n
Law: S02-types/whatever.raku#12
Program: `my $n = 1; my &f = * + $n; print f(10), " "; $n = 5; say f(10)`
Rakudo: 11 15  Raku++: 11 11  Right: 11 15, as the block { $_ + $n } gives.

## Raku++: ** + 1 is not called on several elements
Law: S02-types/whatever.raku#19
Program: `my &f = ** + 1; say (try f(1, 2, 3)) // $!.^name`
Rakudo: (2 3 4)  Raku++: X::AdHoc  Right: (2 3 4).

## Raku++: a call inside a starred expression is made once, when the expression is made
Law: S02-types/whatever.raku#21
Program: `my $n = 0; sub another { ++$n }; say (^4).map(* + another()).List`
Rakudo: (1 3 5 7)  Raku++: (1 2 3 4)  Right: (1 3 5 7): the whole expression is the body of the block.

## Raku++: a constant of a block that does not run, `if 0 { }`, is unknown after the block
Law: S04-declarations/constant.raku#4
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'if 0 { constant Lat = 5 }; Lat') // $!.^name; say (try EVAL '{ constant Lau = 5 }; Lau') // $!.^name`
Rakudo: 5 ; 5  Raku++: X::Undeclared::Symbols ; 5  Right: 5 twice: a constant is set as the program is compiled.

## Raku++: a constant in a loop is made again in each round
Law: S04-declarations/constant.raku#5
Program: `my $made = 0; for ^3 { my constant Once = ++$made }; say $made`
Rakudo: 0  Raku++: 3  Right: 0: the constant is made once, as the program is compiled, before the 0 is put into $made. (In an EVAL it is made in each round as well.).

## Raku++: a nameless state array, (@).push, is made again in each round
Law: S04-declarations/state.raku#8
Program: `for ^3 { print (@).push($_).elems, " " }; say ""`
Rakudo: 1 2 3  Raku++: 1 1 1  Right: 1 2 3, as ($)++ counts on.

## Raku++: CONTROL does not see return, nor a next in the same loop body
Law: S04-exception-handlers/control.raku#1, #10
Program: `sub r { CONTROL { default { print .^name, " " } }; return 5 }; r(); for 1, 2 { CONTROL { when CX::Next { print "N " } }; next }; say "end"`
Rakudo: CX::Return N N end  Raku++: end  Right: CX::Return N N end.

## Raku++: a Failure with + in front, as the last thing of a block, is handed on
Law: S04-exceptions/fail.raku#10, #29
Program: `sub g { fail "bad" }; my $f = g(); my &n = -> $x { +$x }; say (try { n($f); 1 }) // "dies"; $f.so`
Rakudo: dies  Raku++: 1  Right: dies.

## Raku++: DELETE-POS of the last cell of nested arrays does not shorten the array
Law: S09-multidim/indexing.raku#10
Program: `my @a = [[1, 2], [3, 4]],; @a.DELETE-POS(0, 0, 1); say @a[0][0].elems, " ", @a.raku`
Rakudo: 1 [[[1], [3, 4]],]  Raku++: 2 [[[1, Any], [3, 4]],]  Right: 1 [[[1], [3, 4]],].

## Raku++: BIND-POS with variables for the indices does not look at the shape
Law: S09-multidim/indexing.raku#3
Program: `my @a[4;4]; my ($i, $j) = 2, 4; say (try { @a.BIND-POS($i, $j, 1); "taken" }) // $!.^name; say @a[3;0].raku`
Rakudo: X::AdHoc ; Any  Raku++: taken ; Any  Right: an exception, as `@a[2;4] := 1` gives.

## Raku++: a write by AT-POS after a delete makes every cell of the row exist
Law: S09-multidim/indexing.raku#1
Program: `my @b[1; 3]; @b[0;0] = 1; @b[0;0]:delete; @b.AT-POS(0, 2) = 60; say (^3).map({ @b[0; $_]:exists })`
Rakudo: (False False True)  Raku++: (True True True)  Right: (False False True).

## Raku++: a slice with an adverb, by a list that nobody has read yet, is empty when the first index is past the end
Law: S09-subscript/slice.raku#6
Program: `my $i = (8, 1).map({ $_ }).List; my @a = <a b c>; my $g = @a[$i.list]:delete; say $g.raku, @a.raku`
Rakudo: $(Any, "b")["a", Any, "c"]  Raku++: $( )["a", "b", "c"]  Right: $(Any, "b")["a", Any, "c"]. With .eager, or an index inside the array, it is right.

## Raku++: an element bound by a slice can be assigned to
Law: S09-subscript/slice.raku#19
Program: `my @c = <a b c d>; my $i = (1, 2); @c[$i.list] := (5, 6); say (try { @c[1] = 7; "assigned" }) // $!.^name`
Rakudo: X::AdHoc  Raku++: assigned  Right: an exception: the element is the value 5, not a container, as after `@c[1] := 5`.

## Raku++: a sigilless name of a type that comes out of a variable, as the type of array[ ] and Hash[ , ]
Law: S09-typed-arrays/native.raku#1, #2, S12-introspection/details.raku#22
Program: `my %t = a => int; my \U = %t<a>; say array[U].^name; my \t = Int; say Hash[t, Str].new.^name; say (try array[U].new(1, 5).List) // $!.message`
Rakudo: array[int] ; Hash[Int,Str] ; (1 5)  Raku++: array[U] ; Array ; Type check failed in assignment; expected U but got Int (1)  Right: array[int], Hash[Int,Str], (1 5).

## Raku++: the BEGIN blocks of nested modules run from the inside out
Law: S11-modules/module.raku#2
Program: `my @o; module A { BEGIN @o.push("A"); module B { BEGIN @o.push("B") } }; say @o`
Rakudo: [A B]  Raku++: [B A]  Right: [A B]: each as soon as it is parsed.

## Raku++: $?PACKAGE is the inner module, when a module has the name of the module around it
Law: S11-modules/module.raku#5
Program: `module Cz { our sub a { $?PACKAGE.^name }; module Cz { our sub b { $?PACKAGE.^name } } }; say Cz::a(), " ", Cz::Cz::b()`
Rakudo: Cz Cz::Cz  Raku++: Cz::Cz Cz::Cz  Right: Cz Cz::Cz.

## Raku++: handles that renames, (:root<sqrt>), on a method is ignored
Law: S12-attributes/delegation.raku#13
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'class D { method half handles (:root<sqrt>) { 8 } }; D.new.root') // $!.^name`
Rakudo: 2.8284271247461903  Raku++: X::Method::NotFound  Right: 2.8284271247461903.

## Raku++: .Str of a type object does not warn
Law: S12-class/basic.raku#2
Program: `my class Pl { }; my $w = 0; { CONTROL { when CX::Warn { $w++; .resume } }; my $s = Pl.Str; $s = Array.Str }; say $w`
Rakudo: 2  Raku++: 0  Right: 2 warnings, as ~Pl gives one.

## Raku++: a class declared inside a class, or in an earlier EVAL, is known by its short name in an EVAL
Law: S12-class/basic.raku#8, #11
Program: `use MONKEY-SEE-NO-EVAL; say (try EVAL 'my class Outer2 { class ZzH { } }; ZzH.new.defined') // $!.^name; EVAL 'my class ZzK { }; 1'; say (try { EVAL 'my class CK is ZzK { }'; "accepted" }) // $!.^name`
Rakudo: X::Undeclared::Symbols ; X::Inheritance::UnknownParent  Raku++: True ; accepted  Right: X::Undeclared::Symbols and X::Inheritance::UnknownParent.

## Raku++: new without a required attribute runs the defaults that read it before it complains
Law: S12-class/basic.raku#18
Program: `class S { has Int:D $.x is required; has Int:D $.y = do { self.x + 1 } }; say (try S.new) // $!.^name`
Rakudo: X::Attribute::Required  Raku++: X::Numeric::Uninitialized  Right: X::Attribute::Required.

## Raku++: a method put into Any by augment is missing in a class of one's own, and hides the method of a later class
Law: S12-class/open.raku#5, #6
Program: `use MONKEY-TYPING; class Mine { }; augment class Any { method law-any { "any" } }; class Quiet { method law-any { "own" } }; say (try Mine.new.law-any) // $!.^name; say Quiet.law-any, " ", 5.law-any`
Rakudo: any ; own any  Raku++: X::Method::NotFound ; any any  Right: any, own any.

## Raku++: .^methods(:local) lists names that .^can and .^find_method deny
Law: S12-introspection/introspection.raku#12
Program: `for Int, Str, List -> \t { print t.^methods(:local).map(*.name).unique.grep({ !t.^can($_) }).sort.head(9), "; " }`
Rakudo: ; ; ;  Raku++: Range expmod sqrt-rem; subst-mutate trans; from to;  Right: nothing between the ; signs.

## Raku++: .^find_method and .^lookup do not find an inherited method of Mu in a class of one's own
Law: S12-introspection/introspection.raku#13
Program: `class D3 { }; say D3.^find_method("gist").defined, " ", D3.^lookup("gist").defined, " ", D3.^find_method("new").defined`
Rakudo: True True True  Raku++: False False False  Right: True True True.

## Raku++: two types made by new_type with one name are one type
Law: S12-meta/classhow.raku#2
Program: `my $a = Metamodel::ClassHOW.new_type(:name<Tn>); $a.^compose; my $b = Metamodel::ClassHOW.new_type(:name<Tn>); $b.^compose; say $a === $b`
Rakudo: False  Raku++: True  Right: False.

## Raku++: .gist of a type after set_name has the old name
Law: S12-meta/classhow.raku#5
Program: `my $a = Metamodel::ClassHOW.new_type(:name<Old>); $a.^set_name("New"); $a.^compose; say $a.^name, " ", $a.gist`
Rakudo: New (New)  Raku++: New (Old)  Right: New (New).

## Raku++: a method ^info cannot be called on an instance
Law: S12-meta/classhow.raku#6
Program: `my class Mt { method ^info(\type, $v) { (type.^name, $v) } }; say Mt.^info(5), " ", (try Mt.new.^info(5)) // $!.message`
Rakudo: (Mt 5) (Mt 5)  Raku++: (Mt 5) Too few positionals passed; expected 3 arguments but got 2  Right: (Mt 5) (Mt 5).

## Raku++: $!p outside a class is accepted, and %!p is another error
Law: S12-traits/cases.raku#3
Program: `use MONKEY-SEE-NO-EVAL; say (try { EVAL '$!p = 1'; "accepted" }) // $!.^name; say (try { EVAL '%!p = 1'; "accepted" }) // $!.^name`
Rakudo: X::Syntax::NoSelf ; X::Syntax::NoSelf  Raku++: accepted ; X::Hash::Store::OddNumber  Right: X::Syntax::NoSelf twice.

## Raku++: my ($a) := \($x) gives a variable that can be assigned to
Law: S02-names-vars/signature.raku#10
Program: `my $q = 5; my ($c) := \($q); say (try { $c = 9; "assigned" }) // $!.^name; say $q`
Rakudo: X::AdHoc ; 5  Raku++: assigned ; 9  Right: an exception, and 5: a parameter is read-only.

## Raku++: $DYNAMIC::x and $LEXICAL::x throw when there is no such variable
Law: S02-names/pseudo-packages.raku#22
Program: `use MONKEY-SEE-NO-EVAL; for <DYNAMIC CALLER::DYNAMIC LEXICAL> { print $_, " ", ((try { (EVAL '$' ~ $_ ~ '::Tr').raku }) // $!.^name), "; " }`
Rakudo: DYNAMIC Nil; CALLER::DYNAMIC Nil; LEXICAL Nil;  Raku++: DYNAMIC X::Undeclared; CALLER::DYNAMIC X::NoSuchSymbol; LEXICAL X::Undeclared;  Right: Nil for each.

## Raku++: a method and callsame go through the parents depth first, not by the mro
Law: S12-class/mro.raku#5, #6, #15
Program: `class H0 { method who { 0 } }; class H1 is H0 { method who { 1 } }; class H2 is H0 { }; class H4 is H2 is H1 { }; say H4.^mro.map(*.^name), " ", H4.new.who, " ", H4.who`
Rakudo: (H4 H2 H1 H0 Any Mu) 1 1  Raku++: (H4 H2 H1 H0 Any Mu) 0 0  Right: 1 1: H1 comes before H0 in the mro.

## Raku++: in an EVAL, BEGIN and CHECK in a loop or a sub run when the code runs
Law: S04-phasers/compile-time.raku#2, #3, #4
Program: `use MONKEY-SEE-NO-EVAL; for 'for ^3 { BEGIN { $c++ } }', 'for ^0 { BEGIN { $c++ } }', 'sub z { CHECK { $c++ } }' { print (EVAL 'my $c; ' ~ $_ ~ '; $c') // "nothing", " " }`
Rakudo: 1 1 1  Raku++: 3 nothing nothing  Right: 1 1 1: once, when the text is compiled. As a program it is right.
