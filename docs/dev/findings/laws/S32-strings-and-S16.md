# Found by the laws of S32-str, S32-encoding, S32-io, S32-exceptions, S16-filehandles and S16-io

Each program was run on both engines. `$p` stands for a path under $*TMPDIR.

## Raku++: substr-eq with a position beyond every string is False, not a failure
law S32-str/search.raku#1. `say "xxy".substr-eq("y", 1e34)` fails with X::OutOfRange on Rakudo, prints False on Raku++. Smaller positions out of range fail on both; only the huge one slips through.

## Raku++: the literal <0b1_> is a number
law S32-str/numeric-strings.raku#3. `say <0b1_>.raku` prints "0b1_" on Rakudo, IntStr.new(1, "0b1_") on Raku++; <0x1__2> is 18 there. `+"0b1_"` and `val("0b1_")` refuse it on both, so quote-words go through another, laxer reading.

## Raku++: :3<1.> is a number
law S32-str/numeric-strings.raku#6. `say (+":3<1.>").raku` is a Failure (X::Str::Numeric) on Rakudo, 1 on Raku++. A radix point needs a digit after it; Roast (numeric.t) refuses these forms.

## Raku++: an underscore next to the e of an exponent is let through
law S32-str/numeric-strings.raku#9. `say (+"1e_2").raku; say (+"120_e2").raku` fails twice on Rakudo, prints 100e0 and 12000e0 on Raku++. Underscores go between digits only.

## Both: "−i" with U+2212 is not -i
law S32-str/numeric-strings.raku#11. `say +"−i"` is a Failure on both; "−1i" works. Roast (numeric.t 192, 199-201) takes U+2212 wherever it takes a hyphen.

## Raku++: sprintf %#b, %#o and %#x of an Int over 64 bits have no prefix
law S32-str/sprintf-flags.raku#6, S32-str/sprintf.raku#17 (from 2**63 on). `say sprintf("%#b", 2**64)` begins with 0b on Rakudo, with 1 on Raku++; %#x and %#o of it have no prefix either.

## Raku++: %#a does not show the point
law S32-str/sprintf-flags.raku#26. `say sprintf("%#a", 1024)` prints 0x1.p+10 on Rakudo, 0x1p+10 on Raku++. Roast (sprintf-a.t) has "0x0.p+0" for %#a of 0.

## Raku++: Bool, Range and List have no method chop
law S32-str/cool-strings.raku#1. `say True.chop; say (1..3).chop; say <a Bc d>.chop` prints Tru, "1 2 ", "a Bc " on Rakudo; No such method 'chop' on Raku++. chop is a method of Cool.

## Raku++: chop of more than 64 bits leaves the string whole
law S32-str/cool-strings.raku#4. `say "abc".chop("1000000000000000000000000000000").raku` prints "" on Rakudo, "abc" on Raku++.

## Raku++: substr of the empty range 0^..^0 fails
law S32-str/cool-strings.raku#20. `say "i".substr(0^..^0).raku` prints "" on Rakudo, a Failure X::OutOfRange on Raku++. The range starts at 1, which is the end of the string and still in range.

## Raku++: indent(*) counts the UTF-8 bytes of a wide space
law S32-str/indent.raku#6. `say "\x[2002]a\n    b".indent(*).raku` prints "a\n   b" on Rakudo, "a\n b" on Raku++: EN SPACE is one column, and three bytes. `indent(-1)` is right.

## Raku++: a handle opened for reading takes print
law S32-io/open-modes.raku#5. `$p.spurt("abc"); my $h = $p.open; $h.print("x"); $h.flush` dies on Rakudo, is silent on Raku++, and the text is lost.

## Raku++: a seek to before the beginning is not refused
law S32-io/open-modes.raku#6, #7. `$p.spurt("abc"); my $h = $p.open; $h.seek(-2, SeekFromBeginning); say $h.tell` dies on Rakudo, prints 0 on Raku++. Roast (seek.t 54, 58) asks for an exception.

## Raku++: of a list of line ends only the first one counts
law S32-io/open-modes.raku#14, #16 and S32-io/cathandle.raku#15. `$p.spurt("a+b-c"); say $p.lines(:nl-in(["+", "-"])).raku` prints ("a", "b", "c").Seq on Rakudo, ("a", "b-c").Seq on Raku++. The same for nl-in assigned to a handle or given to open and to IO::Handle.new; a cat handle has it right.

## Raku++: text that is no UTF-8 is read as if it were Latin-1
law S32-io/open-modes.raku#20. `$p.spurt(Blob.new(0x66, 0xE2, 0x99, 0x6F)); $p.open.slurp` dies on Rakudo (malformed UTF-8), gives "fâ\x[99]o" on Raku++. Roast (io-handle.t 199) asks for a catchable exception. A cat handle does throw there.

## Raku++: the .Num and .Int of a path that is a complex number leave the imaginary part out
law S32-io/path-kinds.raku#17. `say "1+1i".IO.Int` throws X::Numeric::Real on Rakudo, prints 1 on Raku++; .Rat and .FatRat throw on both.

## Raku++: IO::Spec::Cygwin.rel2abs under the root doubles the slash
law S32-io/spec-parts.raku#14. `say IO::Spec::Cygwin.rel2abs("x", "/")` prints /x on Rakudo, //x on Raku++. Two slashes at the front begin a share.

## Raku++: IO::Spec::Cygwin.rel2abs does not see that C:/x is absolute
law S32-io/spec-parts.raku#15. `say IO::Spec::Cygwin.rel2abs("C:/x", "/foo")` prints C:/x on Rakudo, /foo/C:/x on Raku++, although is-absolute is True.

## Raku++: `if True if { }` is X::Syntax::Confused
law S32-exceptions/declaration-errors.raku#14. `EVAL q[if True if { };]` dies of X::Syntax::Missing on Rakudo, X::Syntax::Confused on Raku++. Roast (misc.t 92) asks for X::Syntax::Missing with what => 'block'.

## Raku++, no law
- `say (453973694165307953197296969697410619233826 + .1).Int` prints 9223372036854775807; .truncate is right. The same through .FatRat.Int.
- `sub f(|c) { c.list.elems }; say f((|(1, 2, 3)), 4)` prints 2 on Rakudo, 4 on Raku++: a slip inside parentheses of its own goes into the argument list around it.
- `sub one-of(@a) { @a.raku }; say one-of(<a b>, " ")` is refused on Rakudo (too many positionals), prints ("a", "b") on Raku++.
- `say (1..3).map({ state $a; $a = $_; ($_, $a) })` prints ((1 3) (2 3) (3 3)) on Rakudo, ((1 1) (2 2) (3 3)) on Raku++: the list holds the value, not the container.
- `say IO::Path::Win32.new("/foo").absolute` prints \foo on Rakudo, /foo on Raku++ (S32-io/io-path-win.raku#7 has this kind).

## Rakudo: rindex from beyond the end dies of X::AdHoc
law S32-str/search.raku#4, S32-str/index.raku#15, S32-str/points-find.raku#3. From the end itself too: `say "abc".rindex("c", 3)` dies on Rakudo, prints 2 on Raku++. `say "Hello".rindex("l", 999)` dies on Rakudo, prints Nil on Raku++. Roast (rindex.t 39) asks for a quiet answer.

## Rakudo: split("", limit, :skip-empty) gives other pieces one by one than at once
law S32-str/split-adverbs.raku#15. `say "ab cd".split("", 3, :skip-empty).map({ $_ }).List.raku` prints ("a", "b", " cd"); `.List.raku` without the map gives two pieces, ("a", "b cd"), as Raku++ does both ways. With a limit of 100 the mapped one has an empty piece at its end, in spite of :skip-empty. The iterator's pull-one and push-all differ.

## Rakudo: %d with a precision goes wrong below zero and beyond a machine word
law S32-str/sprintf-flags.raku#21. `say sprintf("%.2d", -1)` prints -1, should be -01 (Raku++); `sprintf("%.0d", 2**64)` dies with "Directive %d not applicable for value of type Int".

## Rakudo: a mantissa that rounds up to ten stays ten
law S32-str/sprintf-flags.raku#22. `say sprintf("%.2e", 999.9996)` prints 10.00e+02, should be 1.00e+03 (Raku++). %.1g of 1e15 is 10e+14.

## Rakudo: %.0g of 0 is 0e+00
law S32-str/sprintf-flags.raku#23. `say sprintf("%.0g", 0)` should print 0 (Raku++): a precision of 0 counts as 1. `%.0g` of 3.14159e-30 is 0e-30, all its digits lost.

## Rakudo: %g goes to the e form too early when there are few digits
law S32-str/sprintf-flags.raku#24. `say sprintf("%.2g", 0.0001)` prints 1e-04, should be 0.0001 (Raku++): the e form starts below an exponent of -4.

## Rakudo: %G writes a small e
law S32-str/sprintf-flags.raku#25. `say sprintf("%G", 0.00001234)` prints 1.234e-05, should be 1.234E-05 (Raku++).

## Rakudo: comb with a string does not heed its limit
law S32-str/cool-strings.raku#11, S32-str/split.raku#31. `say "aaaa".comb("aa", 3).List.raku; say "aXaX".comb("a", -1).List.raku` prints ("aa", "aa", "aa") and ("a", "a"); Raku++ prints ("aa", "aa") and (). "aaaa" holds aa twice, and a limit below 1 takes nothing.

## Rakudo: substr of an empty range between two numbers is not empty
law S32-str/cool-strings.raku#20. `say "abcdef".substr(4^..^4)` prints f, should be empty (Raku++).

## Rakudo: windows-1251 encodes é as the byte of й
law S32-str/encode-tables.raku#24. `say "é".encode("windows-1251")` gives the byte 233, which decodes as й. Raku++ refuses, as Rakudo does for ♥: the character is not in the table.

## Rakudo: an empty replacement puts a NUL in the text
law S32-str/encode-tables.raku#25. `say Blob.new(0x61, 0xA0, 0x0A).decode("windows-932", :replacement("")).ords` gives 97 0 10, should be 97 10 (Raku++).

## Rakudo: slurp(:bin) after get loses a character of several bytes
law S32-io/spurt-slurp.raku#14. `$p.spurt("one\n€5"); my $h = $p.open; $h.get; say $h.slurp(:bin)` gives only the byte of 5; Raku++ gives all four. The first character of the rest is already decoded, and is dropped.

## Rakudo: binding into a subscript of a type object is not X::Bind
law S32-exceptions/declaration-errors.raku#14. `(Int)[0] := 1` dies of X::Multi::NoMatch, `(List)[0] := 1` of X::Parameter::InvalidConcreteness. Roast (misc.t 446, 447, marked todo for Rakudo) asks for X::Bind.

## Rakudo: parse-base loses the minus of a fraction below one
law S32-str/numeric-strings.raku#21, S32-num/base.raku#14. `say "-0.5".parse-base(10)` prints 0.5 on Rakudo, -0.5 on Raku++. The sign is kept by the whole part, and that is 0; "-1.1".parse-base(2) and "-.5".parse-base(10) are right.

## Rakudo, no law
- `say ("aaaaa" ~ 426.chr ~ "a").encode("gb18030").list` gives (97 97 97 97 97 129 48 156 0 97) and then crashes when it is done several times (SIGSEGV, exit 139): a character of four bytes late in a short text is written past the end of the buffer. The right byte is 48 in place of 0, as on Raku++. S32-str/encode-tables.raku#3 stays clear of it, as a law cannot hold a crash.
- `say IO::Path::Win32.new("/foo").gist` prints "/foo".IO, but "\foo".IO once .is-absolute was called on the same path.
- `say IO::Spec::Win32.rel2abs("//t1/t2/t3", "D:/foo")` prints D:\t1\t2\t3: the share is lost. Raku++ keeps it, as canonpath does.
- `say IO::Spec::Unix.abs2rel("/", "/")` prints /, which is not relative; for every other directory it is a dot.
- `say IO::Spec::QNX.rel2abs("x", "/")` prints //x, where x has become a node.
