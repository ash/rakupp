# Found while rechecking S32-num, S32-trig, S32-str, S32-scalar, S32-temporal, S02-literals

## Raku++: Buf.new of an array gives wrong bytes once its elements stand in a list
law S32-str/points-numbers.raku#13. `my @l = 97, 10, 98; my $z = (@l[1], @l[2]); say Buf.new(@l).list` prints (97 10 98) on Rakudo, (97 3 3) on Raku++. Elements that have been put into a list became containers, and Buf.new (blob8.new and buf16.new too) takes a number from the container instead of its value.

## Raku++: lines() without arguments ignores $*ARGFILES and $*IN when the program has no arguments
law S32-str/points.raku#32. `$f.spurt("a\nb\n"); my $*ARGFILES = $f.open; say lines().elems` prints 2 on Rakudo, 0 on Raku++; with an IO::CatHandle, and with `my $*IN = $f.open`, the same. With an argument on the command line it works: the sub lines (src/BuiltinsRegister.cpp:2557) looks at $*ARGFILES only if @*ARGS is not empty, and otherwise reads the standard input of the process. get() follows $*IN but ignores $*ARGFILES the same way (`my $*ARGFILES = $f.open; say get()` prints a on Rakudo, Nil on Raku++); words() is right.

## Raku++: there is no sub fc
law S32-str/points.raku#4, S32-str/case.raku#9. `say fc("ABß")` prints abss on Rakudo, Undeclared routine on Raku++. The method is there.

## Raku++: samecase does not turn ß into SS
law S32-str/points.raku#7, S32-str/case.raku#36, #37 (the ligature: `say "\x[FB01]n".samecase("A1")` prints FIn on Rakudo, ﬁn on Raku++). `say "ß".samecase("A")` prints SS on Rakudo, ß on Raku++; uc gives SS on both.

## Raku++: decoding as utf16 takes an odd number of bytes and lone surrogates
law S32-str/points-numbers.raku#17. `say "aoaou".encode("latin1").decode("utf16")` dies on Rakudo (Malformed UTF-16; odd number of bytes), prints two characters on Raku++ and drops the last byte. Roast encode.t:38, 41.

## Both: a heredoc whose blank line has white space in it
law S32-str/points.raku#38. `print EVAL "q:to/END/;\n    A\n  \n    B\n    END\n"`. Right: "A\n\nB\n" and no warning (Roast indent.t:148, todo). Rakudo has the text and warns (Asked to remove 4 spaces, but the shortest indent is 2 spaces); Raku++ does not warn and keeps the blanks: "A\n  \nB\n".

## Raku++: a parameter named &sub cannot be called with parentheses
No law. `sub g(&sub) { sub("x") }; say g({ "called $_" })` prints "called x" on Rakudo, Parse error: Missing block on Raku++.

## Raku++: comb takes a type object
No law. `say "abc".comb(Any)` dies on Rakudo (no signature matches), prints (a b c) on Raku++.

## Rakudo: a negative number to an imaginary power is NaN
law S32-num/complex-more.raku#36. `say (-1) ** -i` prints NaN+NaN\i on Rakudo, 23.140692632779267+0i on Raku++, which is right. Roast power.t:67.

## Both: log10 of a big Int is Inf
law S32-num/log.raku#22. `say (10 ** 1000).log10` prints Inf on both; right is 1000. Roast log.t:114.

## Raku++: the day of the week is wrong in years far below zero
law S32-temporal/calendar.raku#6, #9 .. #12, S32-temporal/juliandate.raku#9, S32-temporal/cases.raku#2. `say Date.new(-2511,6,20).day-of-week` prints 4 on Rakudo, 5 on Raku++, with the same daycount. Also -4713-11-24, a Monday, and 0000-01-01, a Saturday; weeks and truncated-to("week") follow.

## Raku++: dd-mm-yyyy and its kin ignore the separator, and yyyy-mm is missing
law S32-temporal/Date.raku#7, #8. `say Date.new(2020,1,2).dd-mm-yyyy("/")` prints 02/01/2020 on Rakudo, 02-01-2020 on Raku++; `say Date.new(2020,1,2).yyyy-mm` prints 2020-01 on Rakudo, No such method on Raku++.

## Both: cmp, before and after compare Dates and DateTimes as strings
law S32-temporal/Date.raku#14, S32-temporal/DateTime.raku#25. `say Date.new(10173,10,16) cmp Date.new(1869,10,15)` prints Less on both, right is More ("+" sorts before "1"). `say DateTime.new("2020-01-01T10:00:00Z") cmp DateTime.new("2020-01-01T10:00:00+02:00")` prints More on both, which is right by luck; against "2020-01-01T12:00:00+02:00", the same moment, both print Less. `<=>` is right in both cases.

## Rakudo: a range of Dates goes by the strings too
law S32-temporal/Date.raku#25. `say (Date.new(9999,12,30) .. Date.new(10000,1,1)).elems` prints 0 on Rakudo, 3 on Raku++; `(Date.new(-2,12,30) .. Date.new(-2,12,31)).elems` is 367 on Rakudo, 2 on Raku++.

## Rakudo: a moment before 1970 with a fraction is off by a minute
law S32-temporal/DateTime.raku#8, S32-temporal/juliandate.raku#4, #5, #12. `say DateTime.new(-0.5).posix` prints 59 on Rakudo, -1 on Raku++, which is right. It is 60 seconds too late whenever the moment is less than a second before a full minute; julian-date steps by 61 seconds there (S32-temporal/juliandate.raku#8).

## Raku++: equal DateTimes are not eqv
law S32-temporal/DateTime.raku#6, #44. `say DateTime.new(:1970year, :1month, :1day, :0hour) eqv DateTime.new(1).truncated-to("hour")` and `say DateTime.new("1972-06-30T23:59:59Z").later(:1second) eqv DateTime.new("1972-06-30T23:59:60Z")` print True on Rakudo, False on Raku++, though they print alike.

## Raku++: posix of a leap second is one less
law S32-temporal/DateTime.raku#44. `say DateTime.new("1972-06-30T23:59:60Z").posix` prints 78796800 on Rakudo, 78796799 on Raku++.

## Raku++: the Julian date moves with the time zone
law S32-temporal/juliandate.raku#11. `say DateTime.new(14891043216.07).in-timezone(-38820).julian-date` prints 2612937.53722303 on Rakudo, the same as in UTC, 2612937.08791748 on Raku++. A Julian date is of the moment, not of the clock.

## Rakudo: DateTime.now does not look at a $*TZ of the caller
No law. `my $*TZ = 19800; say DateTime.now.offset` prints the offset of the process on Rakudo, 19800 on Raku++; .local follows $*TZ on both.

## Both: the block =begin DATA is not there as $=DATA, @=DATA or $=pod<DATA>
Law: S02-literals/data-block.raku#1, #2, #3
Program: `say @=DATA.elems;` above a block `=begin DATA` / `hello` / `=end DATA`
Rakudo: "RakuDoc variable @=DATA NYI", the same for $=DATA; $=pod<DATA> is a Failure ("Type Array does not support associative indexing"). Raku++: 0 for @=DATA, Nil for `get $=DATA`, and the same death for $=pod<DATA>. Right: 1 and the text of the block, because Roast S02-literals/pod.t:11-28 asks for it.

## Both: IO::Path.child ignores :secure
Law: S32-io/child-secure.raku#1, #2, #3
Program: `say "x".IO.child("../y", :secure).^name`
Rakudo: IO::Path Raku++: IO::Path Right: Failure (X::IO::NotAChild, or X::IO::Resolve where the path cannot be found out), because Roast S32-io/child-secure.t:31-43 asks for it. A path that is allowed should come back cleaned. Roast marks it todo on Rakudo ("doesn't implement :secure yet").

## Both: to-radians, from-radians and the units Radians, Degrees, Gradians and Circles are not there
Law: S32-num/angles.raku#1, #2, #3
Program: `say "17".to-radians(Degrees)`
Rakudo: Undeclared routine: Degrees Raku++: Undeclared name 'Degrees' Right: 0.2967..., because Roast S32-num/cool-num.t:77-84 uses both methods.

## Both: round of a Num adds a half first and so misses the nearest integer
Law: S32-num/rounders.raku#17, #18, #19
Program: `say 4503599627370497e0.round, " ", 0.49999999999999994e0.round`
Rakudo: 4503599627370498 1 Raku++: 4503599627370498 1 Right: 4503599627370497 0, because the first is an integer already and the second is nearer to 0 than to 1. x + 0.5 is no Num for these two and is itself rounded up.

## Both: log of an Int too large for a Num is Inf
Law: S32-num/log.raku#19
Program: `say log(10 ** 400)`
Rakudo: Inf Raku++: Inf Right: 921.034..., because 400 * log(10) is an ordinary Num; only the step through Num.new(10 ** 400) is too large. No Roast test asks for it.

## Rakudo: a shift by -64 or less takes the distance modulo 64
Law: S32-num/int.raku#31
Program: `say -5 +< -65, " ", 21 +< -68`
Rakudo: -3 1 Raku++: -1 0 Right: -1 0, because a +< -n is a +> n, and -5 +> 65 is -1 on Rakudo as well. Only Ints that fit 64 bits are wrong: 2**70 +< -65 is 32.

## Rakudo: powers of -1 and 0 go wrong for large exponents
Law: S32-num/power.raku#9, #10
Program: `say (-1) ** 4294967295, " ", (-1) ** 2147483649, " ", 0 ** 2147483648`
Rakudo: 1 1 1 Raku++: -1 -1 0 Right: -1 -1 0, because the exponents of -1 are odd and 0 ** n is 0 for n > 0. From 2 ** 31 on; (-1) ** 4294967297 is right again.

## Rakudo: srand(0) does not set the seed
Law: S32-num/rand.raku#8, #9
Program: `srand(0); my @a = rand xx 3; srand(0); my @b = rand xx 3; say @a eqv @b`
Rakudo: False Raku++: True Right: True, because the same seed gives the same numbers (Roast S32-num/rand.t:44); with 1 it does on Rakudo too.

## Rakudo: coll tells strings of different lengths apart when every level is off
Law: S32-str/collation.raku#22, #23
Program: `my $*COLLATION = Collation.new; $*COLLATION.set(:primary(0), :secondary(0), :tertiary(0), :quaternary(0)); say "to" coll "A", " ", "ab" coll "cd"`
Rakudo: Less Same Raku++: Same Same Right: Same Same, because no level is left to compare by. The length also wins over the reversed quaternary level: with :quaternary(-1) alone `"opq" coll "g"` is More, `"opq" coll "gab"` Less, as it should be for both.

## Rakudo: sprintf %e of a power of ten, or of a number that rounds up to one, has two digits before the point
Law: S32-str/sprintf.raku#38
Program: `say sprintf("%.2e", 1e15), " ", sprintf("%.0e", 9.5e0)`
Rakudo: 10.00e+14 10e+00 Raku++: 1.00e+15 1e+01 Right: 1.00e+15 1e+01, because %e has one digit before the point; 1e14 is right on Rakudo.

## Rakudo: sprintf %e refuses the smallest Num
Law: S32-str/sprintf.raku#40
Program: `say sprintf("%.16e", 5e-324)`
Rakudo: "Directive %e not applicable for value of type Num" Raku++: 4.9406564584124654e-324 Right: 4.9406564584124654e-324, because 5e-324 is a Num like any other.

## Rakudo: IO::Path.succ and .pred change the directory when it has a dot
Law: S32-io/io-path.raku#27, #28, #30, S32-io/io-path-win.raku#14
Program: `say "a.b/aa9".IO.succ.Str`
Rakudo: b.b/aa9 Raku++: a.b/ab0 Right: a.b/ab0, because only the basename is counted on (Roast io-path-unix.t:69-70, io-path-cygwin.t:89: "succ only effects basename"). Rakudo takes the succ of the whole path, and Str.succ counts in front of the first dot. `"a.b/aa9".IO.pred` dies.

## Rakudo: IO::Spec::Unix.catpath and join lose the slash beside an allomorph that is 0
Law: S32-io/io-spec-unix.raku#25
Program: `say IO::Spec::Unix.catpath("", "a/b", <0>), " ", IO::Spec::Unix.catpath("", "a/b", "0")`
Rakudo: a/b0 a/b/0 Raku++: a/b/0 a/b/0 Right: a/b/0 twice, because <0> is the string "0" here; with <7> it is right. The part is asked whether it is true, not whether it is empty.

## Rakudo: abs2rel of the root from itself is /
Law: S32-io/io-spec-unix.raku#32
Program: `say IO::Spec::Unix.abs2rel("/", "/")`
Rakudo: / Raku++: . Right: ., because every other directory from itself is a dot, and / is not relative.

## Rakudo: 0 lcm 0 dies
Law: S32-num/int.raku#25
Program: `say 0 lcm 0`
Rakudo: "Error performing lcm with big integers: Value out of range" Raku++: 0 Right: 0, because lcm with 0 is 0 (5 lcm 0 is).

## Rakudo: there is no sub times
Law: S32-temporal/moments.raku#11
Program: `say times.elems`
Rakudo: Undeclared routine: times Raku++: 4 Right: the seconds of work of the program, user and system first, because Roast S32-temporal/time.t:103-111 takes them so.

## Rakudo: asinh and atanh of a number near zero are 0
Law: S32-trig/hyperbolic.raku#48
Program: `say asinh(1e-50), " ", atanh(1e-50), " ", sinh(1e-50)`
Rakudo: 0 0 1e-50 Raku++: 1e-50 1e-50 1e-50 Right: 1e-50 for all, because near zero these functions are x; log(x + sqrt(x * x + 1)) is log(1).

## Raku++: EVAL does not take a byte order mark in front of the program
Law: S02-lexical-conventions/unicode.raku#11
Program: `use MONKEY-SEE-NO-EVAL; say EVAL "\x[FEFF]42"`
Rakudo: 42 Raku++: "unexpected operator in term position" Right: 42, because a BOM before a program is ignored.

## Raku++: a radix literal or an underscore in angle brackets stays a Str
Law: S02-literals/allomorphic.raku#19, S02-literals/programs.raku#14
Program: `say <:16<FF>>.^name, " ", <1_000>.^name, " ", <:13<01>/:13<07>>.^name`
Rakudo: IntStr IntStr RatStr Raku++: Str Str Str Right: IntStr IntStr RatStr, because what is written is a number; <0xFF> and <0x1_F> are IntStr on Raku++ too.

## Raku++: "\c[0x41]" is the NUL character
Law: S02-literals/chars.raku#8
Program: `say "\c[0x41]".ords`
Rakudo: (65) Raku++: (0) Right: (65), because the number may have a radix prefix; "\c[65]" is right.

## Raku++: "@$r[]" leaves the @ in the string
Law: S02-literals/interpolation.raku#16
Program: `my $r = [1, 2]; say "@$r[]"`
Rakudo: 1 2 Raku++: @1 2 Right: 1 2, because with the subscript @$r is interpolated as a list; without it the @ stays on both.

## Raku++: \q[...] and \qq[...] are read where they are only text
Law: S02-literals/quoting.raku#2, #4
Program: `say 'a\\q[x]', " ", ｢\q[x]｣`
Rakudo: a\q[x] \q[x] Raku++: ax x Right: a\q[x] \q[x], because in single quotes \\ is one backslash and no beginning of anything, and ｢｣ knows no backslash at all. Q[\q[x]] is right.

## Raku++: q, qq and Q with a comma or semicolon as delimiter do not go over the end of a line
Law: S02-literals/quoting.raku#6
Program: `say q,two` / `lines,`
Rakudo: two, lines on two lines Raku++: Undeclared routines: q, two Right: the string, as on Rakudo: the text of a quote may have line ends, as it may with other delimiters. On one line it works.

## Raku++: ‹ and › are not a pair of brackets for a quote
Law: S02-literals/quoting.raku#9, #10, #11, #12, #13, #14
Program: `say q ‹abc›`
Rakudo: abc Raku++: "Couldn't find terminator ‹" Right: abc, because ‹› is an opening and a closing bracket of Unicode like «», “” and 『』, which work.

## Raku++: a word q, qx or Q inside a list of words begins a quote
Law: S02-literals/quoting.raku#27, #28, S02-one-pass-parsing/less-than.raku#1, #2, #3, #12
Program: `say «IpL q»`; and `sub count($x) { +$x }; say count <a Q ÉCOLE>`
Rakudo: (IpL q); 3 Raku++: "Couldn't find terminator »"; "Couldn't find terminator É" Right: (IpL q); 3, because inside <> and «» words are text. It looks as if the end of the list is searched for with quotes in mind; <a qx> alone is right.

## Raku++: a radix literal takes an underscore anywhere
Law: S02-literals/radix.raku#28
Program: `say :8<1__0>, " ", :8<_10>, " ", :8<1_>`
Rakudo: "Malformed radix number" for each Raku++: 8 8 1 Right: an error, because an underscore stands between two digits.

## Raku++: IO::Path.extension with :parts loses the empty part in front
Law: S32-io/io-path-extension.raku#3, #5, #6
Program: `say "a..gz".IO.extension(:parts(2)).raku`
Rakudo: ".gz" Raku++: "gz" Right: ".gz", because the two parts are "" and "gz", joined by a dot.

## Raku++: a new extension with :parts(0) after a dot at the end adds a second dot
Law: S32-io/io-path-extension.raku#16
Program: `say "foo.".IO.extension("txt", :parts(0)).Str`
Rakudo: foo.txt Raku++: foo..txt Right: foo.txt, as without :parts on both.

## Raku++: Win32 paths that differ in their slashes do not match
Law: S32-io/io-path-win.raku#17
Program: `say IO::Path::Win32.new(Q[C:\a]) ~~ IO::Path::Win32.new("C:/a")`
Rakudo: True Raku++: False Right: True, because both are the same place on Windows.

## Raku++: IO()($s), the coercion type called, dies
Law: S32-io/io-path.raku#3
Program: `say IO()(".").Str`
Rakudo: . Raku++: X::Coerce::Impossible, "from 'Str' into 'IO(Any)'" Right: ., because the parameter `IO() $p` takes the same string on Raku++.

## Raku++: absolute of a path that is absolute already does not clean it
Law: S32-io/io-path.raku#11
Program: `say IO::Path::Unix.new("/./foo/x1").absolute`
Rakudo: /foo/x1 Raku++: /./foo/x1 Right: /foo/x1, because absolute is rel2abs, which gives a canonical path. //foo stays //foo in the same way.

## Raku++: relative forgets the CWD of the path
Law: S32-io/io-path.raku#12, #14
Program: `say IO::Path::Unix.new("a/b", :CWD</zip/loc>).relative("/bar")`
Rakudo: ../zip/loc/a/b Raku++: ../ and then the directory of the process, /a/b Right: ../zip/loc/a/b, because absolute of the same path is /zip/loc/a/b on Raku++ too.

## Raku++: a string does not smartmatch IO::Spec::Unix.curupdir
Law: S32-io/io-spec-unix.raku#38
Program: `say "foo" ~~ IO::Spec::Unix.curupdir, " ", <a . .. b>.grep(IO::Spec::Unix.curupdir)`
Rakudo: True (a b) Raku++: False () Right: True (a b), because ~~ calls ACCEPTS, and curupdir.ACCEPTS("foo") is True on Raku++.

## Raku++: IO::Spec::Win32.join of a volume and its root loses the root
Law: S32-io/io-spec-win.raku#14
Program: `say IO::Spec::Win32.join("C:", Q[\], Q[\])`
Rakudo: C:\ Raku++: C: Right: C:\, because C: alone is the current directory of the drive, not its root, and split gives these three parts of C:\.

## Raku++: floor, ceiling and truncate of a string go through Num
Law: S32-num/cool-num.raku#2
Program: `say "9007199254740993".floor, " ", "9007199254740993".round`
Rakudo: 9007199254740993 twice Raku++: 9007199254740992 9007199254740993 Right: 9007199254740993, because the string is an Int.

## Raku++: wordcase does not use title case and does not see letters after a sign beyond U+FFFF
Law: S32-str/case.raku#27
Program: `say "\x[1C5]".wordcase, " ", "\x[FB01]n".wordcase, " ", "x\x[1D11E]y".wordcase`
Rakudo: ǅ Fin X𝄞Y Raku++: Ǆ ﬁn X𝄞y Right: ǅ Fin X𝄞Y, because wordcase is tclc of each word, tclc gives ǅ and Fin on Raku++ too, and 𝄞 is no letter, so that y begins a word.

## Raku++: wordcase ignores :filter and :where
Law: S32-str/case.raku#28
Program: `say "ab cd".wordcase(:filter(&uc)), " ", "ab cd".wordcase(:where({ .chars > 3 }))`
Rakudo: AB CD ab cd Raku++: Ab Cd Ab Cd Right: AB CD ab cd, because the filter takes the place of tclc and only the words that match :where are changed.

## Raku++: "1+i" and "1 +2i" are taken for complex numbers
Law: S32-str/chars.raku#49, S32-str/parse-base.raku#22
Program: `say val("1+i").^name, " ", val("1 +2i").^name`
Rakudo: Str Str Raku++: ComplexStr ComplexStr Right: Str Str, because the imaginary part needs digits and no space stands inside a number. +"1+i" is 1+1i in the same way.

## Raku++: ComplexStr.Complex gives the ComplexStr back
Law: S32-str/parse-base.raku#20
Program: `say val("13+41i").Complex.raku`
Rakudo: <13+41i> Raku++: ComplexStr.new(<13+41i>, "13+41i") Right: <13+41i>, as .Numeric gives it.

## Raku++: parse-base takes a point without digits after it
Law: S32-str/parse-base.raku#15
Program: `say "1.".parse-base(29)`
Rakudo: X::Str::Numeric Raku++: 1 Right: X::Str::Numeric, because +"1." is refused as well.

## Raku++: decoding utf8 takes code points beyond U+10FFFF
Law: S32-str/encode.raku#17
Program: `say Blob.new(244, 144, 128, 128).decode("utf8").ords`
Rakudo: dies, "Malformed UTF-8" Raku++: (1114112) Right: dies, because U+10FFFF is the last one.

## Raku++: starts-with is False for a string from utf8-c8 with a bad byte
Law: S32-str/encode.raku#21
Program: `say Blob.new(97, 98, 128, 99).decode("utf8-c8").starts-with("ab")`
Rakudo: True Raku++: False Right: True, because the first two bytes are a and b; ends-with, chars and the way back are right.

## Raku++: a string from utf8-c8 loses its own bytes when it is joined with another
Law: S32-str/encode.raku#22
Program: `say (Blob.new(65, 204, 129).decode("utf8-c8") ~ "Z").encode("utf8-c8").list`
Rakudo: (65 204 129 90) Raku++: (195 129 90) Right: (65 204 129 90), because utf8-c8 keeps the bytes; without the ~ "Z" it does on Raku++ too.

## Raku++: gb18030 has no euro sign
Law: S32-str/encode.raku#30
Program: `say "€h".encode("gb18030").list`
Rakudo: (162 227 104) Raku++: (63 104), a question mark Right: (162 227 104), the two bytes of the standard.

## Raku++: index takes no string as its position
Law: S32-str/index.raku#13
Program: `say "aaaa".index("aa", "4").raku`
Rakudo: Nil Raku++: 0 Right: Nil, as with 4 and 4e0: the string is taken as 0.

## Raku++: a regex that matches the empty string steps by bytes
Law: S32-str/split.raku#16, #33
Program: `say "é,é".split(/<?>/).raku`
Rakudo: ("", "é", ",", "é", "").Seq Raku++: ("", "Ã", "©", ",", "Ã", "©", "").Seq Right: as on Rakudo, because a position stands between characters. comb, match and subst with :g do the same (`"éa".subst(/q*/, "-", :g)` is broken text); split("") is right.

## Raku++: sprintf %+u shows a plus for an Int over 64 bits
Law: S32-str/sprintf-flags.raku#2
Program: `say sprintf("%+u", 2 ** 64), " ", sprintf("%+u", 5)`
Rakudo: 18446744073709551616 5 Raku++: +18446744073709551616 5 Right: no plus, because %u has no sign to show.
