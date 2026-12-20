# Found by the laws of S02-literals, S02-lexical-conventions, S02-lists, S02-magicals, S02-names, S02-names-vars, S02-one-pass-parsing, S15-nfg, S15-unicode-information

1. **Rakudo**, S02-literals/allomorph-use.raku#10. `say <1/-3>.raku`
   Rakudo: `RatStr.new(<-1/3>, "1/-3")`; Raku++: `"1/-3"`. Roast numeric.t:22-23 says a Str (todo on Rakudo, "Unsure of what's acceptable for val()").
2. **Raku++**, S02-literals/allomorph-use.raku#2. `say (|qw[-42 1 2]).raku`
   Rakudo: `slip("-42", "1", "2")`; Raku++: parse error "Unsupported use of a negative -42 subscript". After a prefix `|`, `qw[...]` is taken for a subscripted name; it is a quote.
3. **Raku++**, S02-literals/allomorph-use.raku#4. `say val(<1 2 x>.map(*.Str).List).raku`
   Rakudo: `(IntStr.new(1, "1"), IntStr.new(2, "2"), "x")`; Raku++: `("1", "2", "x")`. val of a List must val each element.
4. **Raku++**, S02-literals/allomorph-use.raku#9. `say <:16<a>/:16<b>>.raku`
   Rakudo: `RatStr.new(<10/11>, ":16<a>/:16<b>")`; Raku++: `":16<a>/:16<b>"` (a plain Str). Roast numeric.t:32-33.
5. **Raku++**, S02-literals/allomorph-use.raku#17. `class B { has $.Numeric; has $.Str }; say val("3+5i").ACCEPTS(B.new(Numeric => 3+5i, Str => "3+5i"))`
   Rakudo: `True`; Raku++: `False`. With an Int, Rat or Num allomorph Raku++ is right; only ComplexStr is not. Roast allomorphic.t:328.
6. **Rakudo**, S02-literals/quote-adverbs.raku#17. `say <<:U(13)>>.raku`
   Rakudo: `(:U, "(13)")`; Raku++: `:U(13)`. Outside the quote Rakudo reads `:U(13)` as one pair, and so it should inside; the same for `:D(...)`. Every other key works.
7. **Raku++**, S02-literals/quote-adverbs.raku#8. `say EVAL("q\n:w\n/a b/").raku`
   Rakudo: `("a", "b")`; Raku++: parse error. A line end between the q, its adverbs and the delimiter is white space like any other (a space or a tab works).
8. **Raku++**, S02-literals/quote-adverbs.raku#9. `our $bar = 5; my @a = 1,2; say q[\q:s{$bar @a[]}]`
   Rakudo: `5 @a[]`; Raku++: `5 1 2`. `\q:s{}` turns on scalars only. Roast quoting.t:154-156.
9. **Raku++**, found beside law 9. `our $bar = 5; say "$OUR::bar"`
   Rakudo: `5`; Raku++: "Variable '$OUR' is not declared". A package-qualified name interpolates as a whole.
10. **Raku++**, S02-literals/quote-adverbs.raku#21. X::Comp::Group has no method `panic` (nor the sorrows around it), so code that asks for it dies with X::Method::NotFound; Test::Laws `exception-of` does. Seen with `EVAL "q\c[SNOWMAN].\c[COMET]"`, whose error is such a group on Raku++ in some contexts.
11. **Raku++**, S02-literals/quote-adverbs.raku#24. `say rx:nth{foo}.raku`
   Rakudo: "Adverb nth not allowed on rx"; Raku++: `rx/:nth foo/`. The same for x, pos, p, c, continue, ov, ex. `rx:x{echo hi}` even runs the shell command on Raku++ and gives "hi\n".
12. **Raku++**, S15-unicode-information/known-values.raku#3. `say "!".uniprop("STerm")`
   Rakudo: `True`; Raku++: not True. STerm is the short name of Sentence_Terminal; unimatch knows it, uniprop does not.
13. **Rakudo**, S02-literals/heredoc-forms.raku#2. `print EVAL "q:to/END/;\n     \tx\n     END\n"` (five spaces, then a tab)
   Rakudo: `   x` (the tab turned into three spaces); Raku++: the tab, then `x`. Only the terminator's indentation is to be taken away; Roast heredocs.t:222-273 (skipped for Rakudo) wants the tab kept.
14. **Rakudo and Raku++**, S02-literals/number-forms.raku#20. `say :2«1.1*:2<10>**:2<10>»`
   Rakudo: "Malformed radix number"; Raku++: `1.5`, dropping the exponent without a word. Roast radix.t:232 (skipped for Rakudo, "Really?!") wants 6.
15. **Raku++**, S02-literals/number-forms.raku#13. `say EVAL "١١.٢٥"`
   Rakudo: `11.25`; Raku++: parse error, expected method name after '.'. A decimal point may be followed by a digit of any script.
16. **Raku++**, S02-literals/number-forms.raku#22. `try EVAL ":2(1i)"; say $!.^name`
   Rakudo: `X::Numeric::Confused`; Raku++: `X::Str::Numeric`. Other numbers in the parentheses give the right error.
17. **Rakudo**, S02-names-vars/names-in-use.raku#26. `say chrs(0x22, 0x30C).raku.EVAL.ords`
   Rakudo: `(34)`; Raku++: `(34 780)`. A quote, a backslash, a sigil or a brace with a combining mark loses the mark in .raku, so the text does not give the value back.
18. **Rakudo and Raku++**, S02-names-vars/names-in-use.raku#33. `class P { }; say EVAL(P.HOW.raku) === P.HOW`
   Rakudo: "Could not find symbol '&ClassHOW' in 'GLOBAL::Perl6::Metamodel'"; Raku++: "No such method 'new' for invocant of type 'Metamodel::ClassHOW'". Roast perl.t:179 (skipped) wants the round trip.
19. **Rakudo and Raku++**, S02-names-vars/names-in-use.raku#24. `class M { method postcircumfix:<[ ]>($x) { "foo$x" } }; my $/ := M.new; say $0.raku`
   Both: `M.new`; right is `"foo0"`. Roast varnames.t:42-43 (todo).
20. **Rakudo and Raku++**, S02-names/pseudo-packages.raku#19. `sub f(&g) { my $v is dynamic = 4; g() }; say f({ DYNAMIC::<$v> })`
   Rakudo: `Nil`; Raku++: `(Any)`; right is 4: DYNAMIC:: looks at the callers of the block. Roast pseudo-6d.t:308-313 (skipped).
21. **Rakudo**, S02-names/pseudo-packages.raku#20. `say DYNAMIC::<$*IN> === $PROCESS::IN`
   Rakudo: `False`; Raku++: `True`. With `$GLOBAL::lg = 4`, `DYNAMIC::<$*lg>` is "No such symbol" on Rakudo and 4 on Raku++. DYNAMIC:: with the twigil must go on to GLOBAL:: and PROCESS::, as $*lg does.
22. **Raku++**, S02-names/pseudo-packages.raku#20. `$GLOBAL::lg = 4; say ::("DYNAMIC")::(q[$*lg])`
   Raku++: `Nil`, though `DYNAMIC::<$*lg>` is 4 there; right is 4 (Rakudo also fails, see 21).
23. **Raku++**, S02-names/pseudo-packages.raku#20. `$GLOBAL::x86 = 86; say $DYNAMIC::x86.defined`
   Rakudo: `False`; Raku++: `True`. Without the twigil the name is an ordinary one and GLOBAL:: is not looked at.
24. **Rakudo**, S02-names/pseudo-packages.raku#26. `say ::(q[%*ENV]).defined; say ::(q[$*PID]).defined`
   Rakudo: `False`, `False`; Raku++: `True`, `True`. Roast symbolic-deref.t:152 (todo).
25. **Rakudo**, S02-lexical-conventions/spacing.raku#29. A # comment bracket set apart by unspace, `foo\#\ ( comment ).lc`, is accepted by Rakudo and refused by Raku++. Nothing may stand between the # and its bracket. Roast unspace.t:77 (todo).
26. **Rakudo**, found beside pseudo-packages.raku#4. `$OUR::Pa::x = 7; $OUR::Pb::x := 8; say OUR::Pa.WHO.<$x>`
   Rakudo: `8`; Raku++: `7`. Two packages made by such assignments share their storage.
27. **Rakudo**, found beside default-forms.raku#11. `my Int $x; try { $x = "a" }; say $!.raku`
   Rakudo: "No such method 'raku' for invocant of type 'ContainerDescriptor'"; Raku++ prints the exception.
28. **Raku++**, S02-literals/pairs-in-use.raku#4. `"aa" ~~ / $<foe>=( $<fum>=(a) ) /; say 1 eqv %<foe>`
   Rakudo: `False`; Raku++: X::Hash::Store::OddNumber. `%<foe>` as the right operand of eqv is read as a hash constructor with "foe" in it, not as %($<foe>); after `:` or in an assignment it is right.
29. **Raku++**, S02-literals/pairs-in-use.raku#17. `my class Z { has NoF $.x }; say 1`
   Rakudo: "Type 'NoF' is not declared"; Raku++: `1`.
30. **Raku++**, S02-magicals/variables-in-use.raku#27. `sub f($c) { my @s; my rule baz { $c { @s.push: &?ROUTINE } }; $c ~~ &baz; say @s[0] === &baz }; f("a")`
   Rakudo: `True`; Raku++: `False`. The same with a regex in a `for` block, or with the rule at the top level, is right.
31. **Raku++**, S02-names/default-forms.raku#8. `my %h is default(Nil); say (%h<zz>:delete).raku`
   Rakudo: `Nil`; Raku++: `Any`. :delete of a missing key gives the default of the hash.
32. **Raku++**, S02-names/pseudo-packages.raku#5. `EVAL q[our sub ec { 6 }]; say &::("OUR::ec").defined`
   Rakudo: `True`; Raku++: `False`, though `&OUR::ec()` finds it.
33. **Raku++**, S02-names/pseudo-packages.raku#7. `our $c = 1; EVAL q[class Bo { $GLOBAL::c++ }]; say ::("OUR::Bo").^name`
   Rakudo: `Bo`; Raku++: `Nil`. `::("Bo")` finds it. Perhaps the cause of 32.
34. **Raku++**, S02-names/pseudo-packages.raku#9. `say ::{"OUR"}:exists`
   Rakudo: `True`; Raku++: `False`, though `::<OUR>:exists` is True. The same for MY and CORE.
35. **Raku++**, S02-names/pseudo-packages.raku#10. `say CORE::.keys.elems > 100`
   Rakudo: `True` (721 keys); Raku++: `False` (none).
36. **Raku++**, S02-names/pseudo-packages.raku#11. `my &new = sub (|) { 7 }; my $new = &new; &CORE::samecase := $new; say &samecase =:= $new`
   Rakudo: `True`; Raku++: `False`, and `samecase(...)` still calls the built-in.
37. **Raku++**, S02-names/pseudo-packages.raku#12. `say EVAL q[my $c = "CORE"; $CORE::_ := 5; $::($c)::_ := 6; $CORE::_]`
   Rakudo: `6`; Raku++: `5`. Binding through `$::($c)::_` after a binding of `$CORE::_` is seen only through `$::($c)::_`.
38. **Raku++**, S02-names/pseudo-packages.raku#13. `my $u = "out"; { my $u = "in"; say UNIT::<$u> }`
   Rakudo: `out`; Raku++: `in`. `$UNIT::u` is right.
39. **Raku++**, S02-names/pseudo-packages.raku#18. `my $v is dynamic = 3; say $::("DYNAMIC")::v`
   Rakudo: `3`; Raku++: `Nil`.
40. **Raku++**, S02-names/pseudo-packages.raku#22. `say $DYNAMIC::True`
   Rakudo: `Nil`; Raku++: "Variable '$True' is not declared". The law draws its chains, so it is not broken with every seed.
41. **Raku++**, S02-names/pseudo-packages.raku#27. `say $::("").Str`
   Rakudo: "No such symbol ''"; Raku++: a warning and an empty string.
42. **Raku++**, S02-names/pseudo-packages.raku#30. `my sub infix:<~~\>> { 1 }; my sub infix:<\<~> { 1 }; (&infix:<~~\>>.name, &infix:<\<~>.name, ).say`
   Rakudo: `(infix:«~~>» infix:«<~»)`; Raku++: "Undefined routine 'infix:<~~>>'". Each of the two alone is right.
43. **Raku++**, S02-names-vars/names-in-use.raku#1. `(do { my @r = (^2).map({ later() }); my $v; sub later { $v++ }; @r }).say`
   Rakudo: `[0 1]`; Raku++: "Variable '$v' is not declared". A sub sees a variable of its block declared before it, also when it is called earlier.
44. **Raku++**, S02-names-vars/names-in-use.raku#2. `say EVAL q[my @r = baz(), baz(); my $a; BEGIN { $a = 3 }; sub baz { $a++ }; @r]`
   Rakudo: `[3 4]`; Raku++: "Undefined routine 'baz'".
45. **Raku++**, S02-names-vars/names-in-use.raku#5. `sub s($i is copy) { for 1..2 { my $z = $i; our $i = 1 } }; say 1`
   Rakudo: X::Redeclaration::Outer; Raku++: `1`.
46. **Raku++**, S02-lexical-conventions/spacing.raku#8. `my $n = 1; say EVAL(q[($n\++, 1)])`
   Rakudo: `(1 1)`; Raku++: parse error "expected ) (got '\')". `$n\.++` is right.
47. **Raku++**, S02-lexical-conventions/spacing.raku#1. `class T { our %a = a => 1, b => 2 }; say EVAL q[(%T::a\«b», 1)]`
   Rakudo: `(2 1)`; Raku++: the same parse error. `\<b>` and `\{"b"}` are right.
48. **Raku++**, S02-lexical-conventions/spacing.raku#19. `my $s = chr 0xA0; say EVAL("«a{$s}b c»").elems`
   Rakudo: `2`; Raku++: `3`. « » splits at the no-break spaces (also U+2007 and U+202F); < > and qw do not.
49. **Raku++**, S02-lexical-conventions/spacing.raku#21. `my $שָׁ = 5; say $שָׁ` (a Hebrew letter with two combining marks)
   Rakudo: `5`; Raku++: parse error at the second mark. Sub names fail in the same way.
50. **Raku++**, S02-lexical-conventions/spacing.raku#31. `sub while() { "#foo" }; say while;`
   Rakudo: `#foo`; Raku++: "Confused (got ';')". The same for until and for; `while()` is right.
51. **Raku++**, stops the table of S02-one-pass-parsing/less-than.raku (an old one). `my $r = EVAL q[say<5>.WHAT]; say $r.^name; say $r.exception.^name`
   Rakudo refuses the program at compile time; Raku++ gives a value that calls itself a Failure and has no method `exception`, so Test::Laws dies. The laws before the table all run.
