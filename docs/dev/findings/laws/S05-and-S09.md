# Found by the laws of S05-* and S09-*

## S05-mass

1. **Rakudo**, S05-mass/blocks.raku#1, #2. `say 'Ā' ~~ /<:InLatinExtendedAdditional>/`
   Rakudo: `｢Ā｣`; Raku++: `Nil`. U+0100 is in LatinExtendedA. A block whose name starts with the name of another is mixed up with it: also InCyrillicSupplement with Cyrillic, InCombiningDiacriticalMarksforSymbols with CombiningDiacriticalMarks, InCJKUnifiedIdeographsExtensionA/B with CJKUnifiedIdeographs.
2. **Rakudo**, S05-mass/blocks.raku#1. `say so "\x[FFEF]" ~~ /<:InHalfwidthAndFullwidthForms>/, "\x[FFEF]".uniprop('Block')`
   Rakudo: `FalseHalfwidth and Fullwidth Forms`; Raku++: `TrueHalfwidth and Fullwidth Forms`. The block is FF00..FFEF; Rakudo leaves out FF00 and FFEF, which are not assigned, against its own uniprop.
3. **Rakudo**, S05-mass/property-members.raku#8. `say so "\x[FDD0]" ~~ /<:Assigned>/, so "\x[FDD0]" ~~ /<:Unassigned>/, "\x[FDD0]".uniprop`
   Rakudo: `TrueTrueCn`; Raku++: `FalseTrueCn`. A noncharacter is Cn; it cannot be both assigned and unassigned.
4. **Rakudo**, S05-mass/classes.raku#13. `say so "\x[180E]" ~~ /\h/, "\x[180E]".uniprop, "\x[180E]".uniprop('White_Space')`
   Rakudo: `TrueCfFalse`; Raku++: `FalseCfFalse`. U+180E is a format character and no white space since Unicode 6.3.
5. **Both**, S05-mass/classes.raku#12. `say so 'Ⓐ' ~~ /<alpha>/, 'Ⓐ'.uniprop('Alphabetic')`
   Both: `FalseTrue`. Roast properties-general.t:828 (todo on Rakudo) wants `<alpha>` to hold every alphabetic character.
6. **Rakudo**, S05-mass/rx-syntax.raku#8. `say so 'abb' ~~ /^ (.) (.) $١ $/, so 'aba' ~~ /^ (.) (.) $١ $/`
   Rakudo: `FalseTrue`; Raku++: `TrueFalse`. `$١` (ARABIC-INDIC DIGIT ONE) is taken for $0; the value of the digit is lost for every digit but zero. Roast rx.t:230 tries only `$٠`.
7. **Rakudo**, seen beside S05-mass/rx-syntax.raku#12 (which works around it with `{}`). `'ab' ~~ /(ab)/; say so 'cdxab' ~~ /(cd)"x$0"/`
   Rakudo: `True`; Raku++: `False`. In double quotes `$0` is the capture of the match before, not of this one, unless a block stands between; Roast rx.t:429-451 passes by luck ("Use of Nil in string context").
8. **Raku++**, S05-mass/property-members.raku#2, #7, S05-mass/properties.raku#8, S15-unicode-information/uniprop.raku#12 (there <:Uppercase>, taken for Lu). `say so 'ª' ~~ /<:Lowercase>/, 'ª'.uniprop('Lowercase')`
   Rakudo: `TrueTrue`. Raku++: the pattern is False. `<:Lowercase>` is taken for Ll; it lacks Other_Lowercase (ª º ʰ ⅰ ⓐ).
9. **Raku++**, S05-mass/rx-syntax.raku#1. `say 'xaaay' ~~ /xa**:2..4 y/`
   Rakudo: `｢xaaay｣`; Raku++: X::Syntax::Regex::UnrecognizedModifier. `**:` is the possessive form, as `*:`; `**!`, `**?`, `**:!`, `**:?` work.
10. **Raku++**, S05-mass/rx-syntax.raku#14. `say ('abcdefg' ~~ /$1=[ (.) (.) (.) ] (.)/).list.map(~*).skip(1)`
   Rakudo: `(abc a b c d)`; Raku++: `(abc d)`. Groups inside `$n=[ ]` take the numbers from n + 1 on; Raku++ hides them inside capture n.
11. **Raku++**, S05-mass/rx-syntax.raku#9. `say ~('kkee' ~~ / [ (.) $0 ]+ /)`
   Rakudo: `kkee`; Raku++: `kk`, and on 'kkekek' it takes `kkeke`. In a repeated group `$0` is the capture of this round, not of the first.
12. **Raku++**, S05-mass/rx-syntax.raku#20. `say (try { EVAL 'rx/[ | ]/'; 'accepted' }) // $!.^name`
   Rakudo: `X::Syntax::Regex::NullRegex`; Raku++: `accepted`.
13. **Raku++**, S05-mass/rx-modifiers.raku#8. `say 'ab cd' ~~ /:s(\w+) (\w+)/`
   Rakudo: both words, two captures; Raku++: `｢ab｣` with one capture. `(\w+)` right after `:s` is a group, only a number in parentheses is its argument. (Unlike `:s()`, which Rakudo refuses.)
14. **Raku++**, S05-mass/named-chars.raku#3. `say <0>.uniname`
   Rakudo: `DIGIT ZERO`; Raku++: `<control-0000>`. An IntStr is asked as the text, not as a code; the same for `<5>.uniprop` (`Nd`, Raku++ `Cc`).

## S05-metasyntax

15. **Rakudo**, S05-metasyntax/class-lookahead.raku#1, S05-metasyntax/charset.raku#15 (`"a" ~~ /^ . <?-[a]> /`). `say so "" ~~ /<![a..d]>/, so "" ~~ /<![\w]>/, so "" ~~ /<![a b c d]>/`
   Rakudo: `FalseFalseTrue`; Raku++: `TrueTrueTrue`. At the end of the string no character is in the class, so the negated look holds; with a single range or a single backslash class Rakudo says no.
16. **Rakudo**, S05-metasyntax/patterns.raku#8. `say ("\n" ~~ /<?after ^^>/).from, ("a\n" ~~ /<?after $$>/).from`
   Rakudo: `11`; Raku++: `01`. `^^` and `$$` next to a line end are read the wrong way round inside `<?after >`: `<?after ^^>` should hold where `^^` does (`"\n" ~~ /^^/` is at 0).
17. **Both**, S05-metasyntax/alternation-length.raku#12. `say "abcde" ~~ / ab <![e]> cde | ab.. /`
   Both: `｢abcd｣`. Roast longest-alternative.t:461 (todo on Rakudo) wants `abcde`: a look ahead takes nothing and should not end what counts for the length.
18. **Raku++**, S05-metasyntax/class-lookahead.raku#1. `say so "1" ~~ /^ <?+digit> ./, so "a" ~~ /^ <?+alpha - [x]> ./`
   Rakudo: `TrueTrue`; Raku++: False for the first, a parse error ("Unrecognized regex metacharacter -") for the second. `<?+name>` and `<!+name>` are looks at a class.
19. **Raku++**, S05-metasyntax/class-lookahead.raku#8. `say so "a" ~~ /<[ _ .. \x[7e] ]>/`
   Rakudo: `True`; Raku++: `False`. A range whose last end is written `\x[..]` is empty unless the first one is too (`\x[5b] .. \x[7e]` works).
20. **Raku++**, S05-metasyntax/patterns.raku#2. `"foo" ~~ /<test+>/; say "accepted"`
   Rakudo refuses it when compiling; Raku++: `accepted`, also `<test?>` and `<test!>`.
21. **Raku++**, S05-metasyntax/patterns.raku#14. `"foo" ~~ /: a/; say "accepted"`
   Rakudo: X::Syntax::Regex::SolitaryBacktrackControl; Raku++: `accepted` (it refuses `/ : /`).

## S05-modifier

22. **Rakudo**, S05-modifier/combined.raku#11. `my $a = 1; my regex p { $a $a }; my regex la { :let $a = 5; <&p> }; say so '23' ~~ /^ <la=&la> $/; say $a`
   Rakudo: `False`, `5`; Raku++: `False`, `1`. `:let` gives the old value back when the match fails (Roast my.t:71, todo on Rakudo).
23. **Rakudo**, S05-modifier/letters.raku#5. `my $one = 'ﬁ'; say 'fi' ~~ /:i "$one"/, 'fi' ~~ /:i $one/`
   Rakudo: `｢f｣｢fi｣`; Raku++: `｢fi｣｢fi｣`. In double quotes the match is as long as the needle, not as what it matched.
24. **Rakudo**, S05-modifier/letters.raku#6. `say '_ﬁ_' ~~ /:i fi /`
   Rakudo: `｢ﬁ_｣`; Raku++: `｢ﬁ｣` (Roast ignorecase.t:155, todo on Rakudo).
25. **Rakudo**, S05-modifier/letters.raku#9. `say "\x[1F0]" ~~ /:m j/, "\x[1F0]" ~~ /:i:m j/, "\x[1F0]\x[323]" ~~ /:i:m j/`
   Rakudo: `｢ǰ｣Nil｢ǰ̣｣`; Raku++: all three match. A letter with a mark that has no capital of its own (ǰ, ẖ) is lost when :i joins :m.
26. **Raku++**, S05-modifier/combined.raku#5. `say 'a'.match(/ . /, :nth(1,3,5), :x(2..3)).elems`
   Rakudo: `0`; Raku++: 1 match. With `:nth` and `:x` fewer matches than `:x` asks for is no match at all.
27. **Raku++**, S05-modifier/combined.raku#14. `for 1..2 { my token t { :state $z++; c $z }; say so 'c1' ~~ &t }`
   Rakudo: `True` twice; Raku++: `True`, `False`. A `:state` variable belongs to the closure, and each turn of the loop makes a new token.

## S05-capture, S05-grammar

28. **Rakudo and Raku++**, S05-capture/nested.raku#12. `"7".NFD ~~ / \d /; say $/.orig.^name`
   Both: `Str`; right: `NFD`, as `.orig` is what was matched against (Roast match-object.t:99, todo on Rakudo).
29. **Raku++**, S05-capture/nested.raku#11. `say "a".NFD ~~ / ^ \d+ /`
   Rakudo: `Nil`; Raku++: `｢97｣`. The numbers of the codes are matched, not the text.
30. **Raku++**, S05-capture/nested.raku#19 (also S05-interpolation/variables.raku#12). `my $l = <bar foob>.list; say ~("bar4" ~~ / $<cat>=@($l.list) 4 /)`
   Rakudo: `bar4`; Raku++: dies with "Undefined routine 'foob'". The words of the list are put into the source as code; `@(@l)` works.
31. **Raku++**, S05-grammar/calls.raku#2. `grammar A { token abc { abc } }; say so 'abc' ~~ / <A::sea> /`
   Rakudo: X::Method::NotFound; Raku++: `True`, an empty match. A rule that is not there must be an error.
32. **Raku++**, S05-grammar/calls.raku#4. `grammar L { token TOP { <lit 'ab'> }; token lit($s) { $s } }; say so L.parse('ab')`
   Rakudo: `True`; Raku++: `False`; `<lit: 'ab'>` and `<lit('ab')>` work.
33. **Raku++**, S05-grammar/calls.raku#10. `grammar B { token TOP { <b> }; proto token b {*}; token b:sym<<bar>> { <sym> } }; say so B.parse('bar')`
   Rakudo: `True`; Raku++: `False`. `:sym<<bar>>` is the same as `:sym<bar>`.
34. **Raku++**, S05-grammar/calls.raku#11. `grammar F { our token foo { foo } }; say &F::foo.WHAT; say so 'bar' ~~ &F::foo`
   Rakudo: `(Regex)`, `False`; Raku++: `(Any)`, `True`. An `our` token is not in the package.

## S05-interpolation, S05-metachars, S05-transliteration

35. **Raku++**, S05-interpolation/variables.raku#14, #16, S05-interpolation/cases.raku#8. `my $c = '"foo @*ARGS[] bar"'; 'a' ~~ / <$c> /; say "accepted"` (also `<foo=!{ 1 }>`, `"foo &infix:<+>() "`)
   Rakudo: X::SecurityPolicy::Eval; Raku++: `accepted`. Text from outside may not run code without MONKEY-SEE-NO-EVAL; the older law #14 is broken for the same cause.
36. **Raku++**, S05-interpolation/variables.raku#17. `my $c = '<::(1)::File>'; 'a' ~~ / <$c> /; say "accepted"`
   Rakudo: X::NYI; Raku++: `accepted`. A name looked up while matching is refused in such a text.
37. **Raku++**, S05-metachars/anchors.raku#13. `say "a\r\nb\r\n".match(/ $$ /, :g).map(*.from); say so "\r\n" ~~ /^^\s*$$/`
   Rakudo: `(1 3)`, `True`; Raku++: `()`, `False`. `$$` does not stand before a line end made of CR LF.
38. **Rakudo**, S05-transliteration/trans.raku#21. `say 'x&gt;&amp;x'.trans(:c, (['&nbsp;', '&gt;', '&amp;'] => ['???', 'AB', '>']))`
   Rakudo: `???&gt;&amp;AB`; Raku++: `???&gt;&amp;???`. Roast trans.t:148 says that :c uses the first element; Rakudo takes another one after two needles in a row.

## S09-subscript, S09-hashes

39. **Raku++**, S09-subscript/slice.raku#24, #26 (and the older #3, #5, #7). `my @b = 'a'..'e'; my $i = (7, (0,)); say @b[$i.list].raku`
   Rakudo: `(Any, ("a",))`; Raku++: `(Any, "a")`. An inner list is flattened when the index list is not written out in the subscript.
40. **Raku++**, S09-subscript/slice.raku#29. `my @b = 'a'..'e'; my $m = 2; my @t := @b[$m, $m + 1]; @t = <A B C D>; say @b`
   Rakudo: `[a b A B e]`; Raku++: `[a b c d e]`. With variables as indices the bound slice is a copy; with `@b[1, 2]` it works.
41. **Raku++**, S09-subscript/slice.raku#32. `my @d = 'a'..'d'; my @in = 2, 3, 4; say @d[1, (lazy @in)].raku`
   Rakudo: `("b", ("c", "d"))`; Raku++: `("b", (("c", "d", Any),))`. `(lazy @in)` is not seen as a lazy list; `(lazy 2, 3, 4)` is.
42. **Raku++**, S09-hashes/objecthash.raku#21 (and the older #20). `my %a{Any} = 1 => { 2 => 3 }; say %a{1;2}:exists`
   Rakudo: `True`; Raku++: `False`. `:exists` with several levels finds nothing in an object hash; a plain hash is right.
43. **Rakudo**, seen beside S09-hashes/objecthash.raku#21, in no law. `my %a{Int} = 1 => { 2 => 3 }; say %a{1,1;2}:exists`
   Rakudo: dies, "expected Int but got List ((1, 1))"; right: `(True True)`, as with `%a{Any}`. A list at the first level is checked as if it were a key.

## Rakudo: once the code is hot, a native shaped array takes rows that are too wide, and drops what does not fit
law S09-multidim/assign.raku#2 (repaired 2026-12-20: its "refused" branch was a lone Pair and could not fail). Fails on most runs, not all.
`my $wrong = 0; for ^3000 { my int @a[2;2]; try { @a = ((1, 2, 3), (4, 5, 6)); $wrong++; 1 } }; say $wrong`
prints 2897 on Rakudo 2026.11, 0 with MVM_SPESH_DISABLE=1, 2875 with MVM_JIT_DISABLE=1: so it is spesh, not the JIT. The first
hundred or so are refused ("Index 2 for dimension 2 out of range"). Without `int` it happens too (218 of 400 in one run). Raku++ refuses all.

## Raku++: match with :nth past the last match gives an empty list, not Nil
Law: S05-modifier/several.raku#11 and #19
Program: `say "ccc".match(/c/, :nth(5)).raku`
Rakudo: Nil. Raku++: (). Right: Rakudo: there is no such match, and `with`/`.defined` must say so.
