# Found while rechecking S17-scheduler, S17-supply, S19-S29, S32-array, S32-basics, S32-container, S32-encoding

## Rakudo: the pool's cue of code that is to run at once gives Nil, not a Cancellation
Law: S17-scheduler/scheduler.raku#24
Program: `my $c = $*SCHEDULER.cue({ ; }); say $c.defined, " ", $c ~~ Cancellation`
Rakudo: False False. Raku++: True True. Right: True True; roast/S17-scheduler/basic.t:22,35,51,64 ask for a Cancellation (skipped on Rakudo for another reason, the meaning of .loads); ThreadPoolScheduler declares these two candidates `--> Nil`.

## Raku++: timers that are only waiting count in .loads, those that never run for ever, and the current thread's scheduler counts the pool's
Law: S17-scheduler/scheduler.raku#25 (part 'no load')
Program: `$*SCHEDULER.cue({ ; }, :in(Inf)); say CurrentThreadScheduler.new.loads, " ", $*SCHEDULER.loads; exit`
Rakudo: 0 0. Raku++: 1 1. Right: 0 0; nothing is queued, and a CurrentThreadScheduler never has anything waiting.

## Raku++: the current thread's scheduler does not wait for :in and :at
Law: S17-scheduler/scheduler.raku#4
Program: `my $t = now; CurrentThreadScheduler.new.cue({ ; }, :in(.5)); say now - $t >= .5`
Rakudo: True. Raku++: False. Right: True; the code may not run before the time asked for.

## Rakudo: batch(:elems(1), :seconds) does not cut by :elems
Law: S17-supply/clock.raku#2
Program: `my @g; Supply.from-list(1..6).batch(:elems(1), :seconds(10**9)).tap: { @g.push: .elems }; say @g`
Rakudo: [6]. Raku++: [1 1 1 1 1 1]. Right: six batches of one; the branch for the first value of a new period pushes it and never looks whether the batch is full, and the later test is `==`, not `>=` (Supply-coercers.rakumod, method batch).

## Rakudo: last in a whenever over a list ends the react before its next whenever is set up
Law: S17-supply/whenever.raku#19
Program: `react { whenever Supply.from-list(1..3) { last }; whenever Supply.from-list(1..3) { .print } }; say "."`
Rakudo: `.`. Raku++: `123.`. Right: `123.`; last closes its own whenever, and with a live source (whenever.raku#17, roast/S17-supply/syntax.t:763) the others do go on.

## Both: Supply.rotor without a size does not refuse
Law: S17-supply/live.raku#5
Program: `say (try { Supply.from-list(1..5).rotor; "lives" }) // "dies"`
Rakudo: lives (deprecated). Raku++: lives. Right: dies; roast/S17-supply/rotor.t:9 (todo on Rakudo).

## Raku++: Supply.map and Supply.grep on the type object live
Law: S17-supply/tap.raku#17
Program: `say (try { Supply.map({ ; }); "lives" }) // "dies"; say (try { Supply.grep({ ; }); "lives" }) // "dies"`
Rakudo: dies dies. Raku++: lives lives. Right: dies; roast/S17-supply/map.t:7 and grep.t:7, whose `{...}` stub dies by itself there and so hides it.

## Raku++: min, max and minmax of a real supply accept what is not code
Law: S17-supply/live.raku#1, S17-supply/min-max.raku#9, #17 (produce and reduce as well)
Program: `for <min max minmax> { say (try { Supplier.new.Supply."$_"(23); "lives" }) // "dies" }`
Rakudo: dies, three times. Raku++: lives, three times. Right: dies at the call; roast/S17-supply/min.t:8 says "must be code if specified".

## Raku++: a whenever inside a whenever loses values of supplies that emit from a start
Law: S17-supply/whenever.raku#8 (with up to 100 values in it now, so it breaks in every run)
Program: `my $sod = Supply.on-demand: -> $s { start { $s.emit(42); $s.done } }; my $got = 0; react { whenever Supply.from-list(^40) { whenever $sod { $got++ } } }; say $got`
Rakudo: 40. Raku++: 38, 39 or 40, changing from run to run. Right: 40; only one whenever of a react runs at a time, so no value may be lost.

## Raku++: Supply.flat does not flatten an itemized list
Law: S17-supply/map.raku#12, #15
Program: `my @v = [1,2],[3,4,5]; my @got; Supply.from-list(|@v).flat.tap: { @got.push: $_ }; say @got.raku`
Rakudo: [1, 2, 3, 4, 5]. Raku++: [[1, 2], [3, 4, 5]]. Right: [1, 2, 3, 4, 5]; flat taps each value as a supply, container or not.

## Raku++: hash(range) does not take the values of the range
Law: none (found while writing S29-conversions)
Program: `say hash('a' .. 'd').raku`
Rakudo: {:a("b"), :c("d")}. Raku++: X::Hash::Store::OddNumber. Right: Rakudo; `hash(1, 2)` works on both.

## Raku++: minpairs of a list of one negative number that came out of a map is empty
Law: S29-any/any-methods.raku#3 (there before)
Program: `say [-5].map(-*).List.minpairs.raku`
Rakudo: (0 => 5,). Raku++: (). Right: Rakudo; `(5,).minpairs` and `[-5].minpairs` are right on both.

## Raku++: pairs, kv, keys, values and antipairs of a Date are its attributes
Law: S29-any/any-methods.raku#8, #9 (there before)
Program: `say Date.new(2026,1,2).pairs.raku`
Rakudo: (0 => Date.new(2026,1,2),).Seq. Raku++: (:year(2026), :month(1), :day(2)).Seq. Right: Rakudo, a Date is one value.

## Raku++: run with :enc<latin-1> reads the output as UTF-8
Law: S29-os/system.raku#12 (there before; the Proc::Async form is S17-procasync/streams.raku#4)
Program: `my $q = run 'printf', '\\351', :out, :enc<latin-1>; say $q.out.slurp(:close) eq 'é'`
Rakudo: True. Raku++: False. Right: True.

## Raku++: a decoder with :translate-nl leaves CRLF as it is
Law: S32-encoding/encoding.raku#12 (there before)
Program: `my $d = Encoding::Registry.find('utf8').decoder(:translate-nl); $d.add-bytes("a\r\nb".encode); say $d.consume-all-chars.raku`
Rakudo: "a\nb". Raku++: "a\r\nb". Right: Rakudo.

## Raku++: a CompUnit::DependencySpecification as a string is a list of its attributes
Law: S22-package-format/local.raku#8 (there before), S11-compunit/dependencyspecification.raku#4
Program: `say ~CompUnit::DependencySpecification.new(:short-name<LawsA>)`
Rakudo: LawsA. Raku++: four lines, "api-matcher True" to "version-matcher True". Right: Rakudo.

## Raku++: a module of one name in a second directory is the one of the first
Law: S22-package-format/local.raku#4 (there before)
Two directories, each with a LawsA.rakumod of its own, and a CompUnit::Repository::FileSystem for each; `.need` of LawsA in the second gives the module of the first.
Rakudo: "second". Raku++: "first". Right: Rakudo.

## Rakudo: BIND-POS on an undefined scalar does not make an array
Law: S32-basics/subscripts.raku#20
Program: `my $x; my $y = 3; $x.BIND-POS(0, $y); say $x.raku`
Rakudo: X::Multi::NoMatch. Raku++: $[3]. Right: Raku++; roast/S32-basics/xxPOS.t:66-71, skipped on Rakudo. BIND-KEY does make a hash there.

## Raku++: is holds for two type objects that differ
Law: S24-testing/functions.raku#1, #2
Program: `use Test; is Int, Str`
Rakudo: not ok. Raku++: ok (and isnt fails). Right: Rakudo.

## Raku++: isa-ok with the name of a type as a string passes for any value
Law: S24-testing/functions.raku#9
Program: `use Test; isa-ok Str, 'Hash'; isa-ok '', 'Int'`
Rakudo: not ok, twice. Raku++: ok, twice. Right: Rakudo.

## Raku++ and Rakudo: spaces inside B< > and C< > with an inner angle
Law: S26-documentation/samples.raku#14, #24
Program: `=pod B< < B<foo> > >`, and `=pod C< infix:<+> >`, then `say $=pod.map({ .contents[0].contents.raku })`
Rakudo: "< ", B<foo>, " > " in one B<>; "infix:<+> " in one C<>. Raku++: the B<> and the C<> close at the inner `>`, and " >" follows as text. Right: the code closes at its own angle, and both spaces stay: Rakudo loses the leading one (roast/S26-documentation/08-formattingcode.t:84,86, todo there).

## Rakudo: text further in than a =for block at the same indentation is no code
Law: S26-documentation/samples.raku#5
A pod with a =for block among indented code blocks; the indented text after it is to be a Pod::Block::Code (roast/S26-documentation/04-code.t:143, todo on Rakudo).
Rakudo: not code. Raku++: code. Right: Raku++.

## Raku++: =input # foo and =output # foo are named blocks
Law: S26-documentation/samples.raku#19
Program: `=input # foo` and an indented line below it, the same with =output, then `say $=pod.map(*.^name)`
Rakudo: Pod::Block::Input, Pod::Block::Output. Raku++: Pod::Block::Named, twice.

## Raku++: a second #= line after a parameter is lost
Law: S26-documentation/whys.raku#4
Program: `sub f(\n    $a, #= one\n        #= two\n) { }\nsay &f.signature.params[0].WHY.raku`
Rakudo: trailing "one two". Raku++: trailing "one". Right: Rakudo.

## Raku++: the block in $=pod of a trailing comment has no WHEREFORE, is made twice, or is "{"
Law: S26-documentation/whys.raku#5, #6, #9, #11, #12, #13, S26-documentation/why.raku#4 (two blocks for a thing with `#|{one}` before it and `#={two}` after it)
A trailing comment of a parameter has a block in $=pod whose WHEREFORE has no type; bracket comments before and after one thing make two blocks where Rakudo has one; a `#={` over several lines that begins on the line of the thing is the text "{". The programs are the cases that the laws print.
Rakudo: one block for each thing, with the thing as its WHEREFORE and the whole text. Right: Rakudo.

## Raku++: two subs on one line lose their comments in EVAL
Law: S26-documentation/whys.raku#15 (probably one cause with S26-documentation/why.raku#5, no declarator comments in EVAL)

## Raku++: $*EXECUTABLE-NAME is an IO::Path
Law: S28-named-variables/variables.raku#11 (there before)
Program: `say $*EXECUTABLE-NAME.^name`
Rakudo: Str. Raku++: IO::Path. Right: Str, as $*PROGRAM-NAME.

## Raku++: classify, grep, map, act and unique of a real supply accept what is not code
Law: S17-supply/live.raku#1 has min, max, minmax, produce and reduce; these five are in no law (Roast asks it of the type object only)
Program: `for <classify map act unique> { say (try { Supplier.new.Supply."$_"(23); "lives" }) // "dies" }`
Rakudo: dies, four times. Raku++: lives, four times. Right: dies; probably one cause with min, max and minmax above. (grep takes any matcher and lives on both.)

## Raku++: a live supply has no method do
Law: S17-supply/map.raku#10
Program: `my $s = Supplier.new; my @g; $s.Supply.do({ @g.push: $_ }).tap; $s.emit(1); say @g`
Rakudo: [1]. Raku++: No such method 'do' for invocant of type 'Supply'. Right: Rakudo.

## Raku++: the value of a pair of an array is not the element itself
Law: S32-array/keys-kv-pairs.raku#15 (there before)
Program: `my @a = 1, 2; .value += 100 for @a.pairs; say @a`
Rakudo: [101 102]. Raku++: [1 2]. Right: Rakudo. The values of .kv and .values can be assigned to on both.

## Raku++: log of a negative number to a base is NaN in 6.e
Law: S32-num/six-e.raku#4
Program: `use v6.e.PREVIEW; say log(-2, 3)`
Rakudo: 0.6309297535714574+2.8596008673801268i. Raku++: NaN. Right: Rakudo; log(-2) without a base is a Complex on both.

## Raku++: atanh outside -1 .. 1 is NaN in 6.e
Law: S02-types/six-e.raku#6
Program: `use v6.e.PREVIEW; say atanh(2e0)`
Rakudo: 0.5493061443340549+1.5707963267948966i. Raku++: NaN. Right: Rakudo; roast/S02-types/num.t:773 (not there).

## Raku++: :delete outside the shape of an array dies in 6.e
Law: S09-multidim/six-e.raku#1
Program: `use v6.e.PREVIEW; my @m[2;2] = (1, 2), (3, 4); @m[2;0]:delete; say "lives"`
Rakudo: lives. Raku++: dies with X::AdHoc. Right: the default, as roast/S09-multidim/indexing.t:49,51 asks (not there).

## Raku++: .parse, .subparse and .parsefile set $/ in 6.e
Law: S05-capture/six-e.raku#1, #2, #3
Program: `use v6.e.PREVIEW; grammar G { token TOP { . } }; $/ = 42; G.parse('a'); say $/`
Rakudo: 42. Raku++: ｢a｣. Right: 42; roast/S05-capture/match-object.t:127,133,141 (not there).

## Raku++: a role that is reached by two ways loses BUILD and TWEAK, or runs them twice, in 6.e
Law: S12-construction/six-e.raku#2
Program: `use v6.e.PREVIEW; my @o; role R0 { submethod BUILD { @o.push: 'R0' } }; role R1 does R0 { submethod BUILD { @o.push: 'R1' } }; role R2 does R0 { submethod BUILD { @o.push: 'R2' } }; role R3 does R1 does R2 { submethod BUILD { @o.push: 'R3' } }; class C does R3 { submethod BUILD { @o.push: 'C' } }; C.new; say @o`
Rakudo: [R0 R2 R1 R3 C]. Raku++: [R0 R1 R3 C]; R2 never runs. Right: Rakudo, the reverse of C.^mro(:roles), which is the same on both.

## Raku++: WALK(:roles) does not go in the order of .^mro(:roles)
Law: S14-roles/six-e.raku#4
Program: `use v6.e.PREVIEW; role R0 { submethod n { 'R0' } }; role R1 does R0 { submethod n { 'R1' } }; class C does R0 does R1 { submethod n { 'C' } }; say C.new.WALK('n', :roles)().List`
Rakudo: (C R1 R0). Raku++: (C R0 R1). Right: Rakudo; .^mro(:roles) begins C R1 R0 on both.

## Raku++: the submethods of a 6.c or 6.d role are not in .^submethod_table of the class
Law: S14-roles/six-e.raku#10
Program: `use v6.c; role R { submethod r6c { 1 } }; class C does R { }; say C.^submethod_table.keys.grep("r6c"); say C.new.r6c`
Rakudo: (r6c) 1. Raku++: () 1. Right: Rakudo; the call works on both, only the table lacks it. roast/S14-roles/versioning.t:77.

## Raku++: a Format made by a quote has no arity and no count
Law: S02-literals/six-e.raku#4, #5
Program: `use v6.e.PREVIEW; my $f = q:o/%5s/; say $f.arity, " ", $f.count; say <a b>.fmt($f, ",")`
Rakudo: 1 1 and "    a,    b". Raku++: (Any) (Any), and .fmt dies with X::Str::Sprintf::Directives::Count. Right: Rakudo; Format.new("%5s") is right on both.

## Raku++: the Callable of a Format has arity and count 0
Law: S32-str/six-e.raku#3
Program: `use v6.e.PREVIEW; my $f = Format.new("%5s:%5s"); say $f.Callable.arity, " ", $f.Callable.count`
Rakudo: 2 2. Raku++: 0 0. Right: 2 2, as $f.arity and $f.count say.

## Raku++: MY::<@x> finds an array of a block around it in 6.e
Law: S02-names/six-e.raku#1
Program: `use v6.e.PREVIEW; my @x = 14; { say MY::<@x>[0] }`
Rakudo: X::NoSuchSymbol. Raku++: 14. Right: Rakudo; $MY::x and MY::<$x> are right on both.

## Raku++: the root and OUR:: do not take a name out of a variable
Law: S02-names/six-e.raku#4, #6
Program: `use v6.e.PREVIEW; my $n = '$our-v'; OUR::{$n} = 5; say ::{$n}`
Rakudo: 5. Raku++: X::Undeclared "Variable '$our-v' is not declared". Right: 5; with the name written out, OUR::<$our-v>, it works. For the same reason `::{"OUTERS"}:exists` with the name in a variable is False.

## Raku++: DYNAMIC:: is X::NoSuchSymbol for a variable of a caller
Law: S02-names/six-e.raku#7
Program: `use v6.e.PREVIEW; sub d is raw { DYNAMIC::<$v> }; { my $v = 42; say d.exception.^name }; { my $v is dynamic = 43; say d }`
Rakudo: X::Symbol::NotDynamic, 43. Raku++: X::NoSuchSymbol both times. Right: Rakudo.

## Raku++: EVAL of a text that begins with another language version changes the version of the program around it
Law: none; found while writing S02-types/six-e.raku
Program: `use v6.e.PREVIEW; use MONKEY-SEE-NO-EVAL; EVAL 'use v6.d; 1'; subset Ev of Int where * > 2; say Ev.^ver, " ", (1 .. 0).Bool, " ", sqrt(-1)`
Rakudo: 6.e False 0+1i. Raku++: 6.d True NaN. Right: Rakudo.

## Rakudo: .fmt of an Array with a Format of two directives dies
Law: S32-str/six-e.raku#10
Program: `use v6.e.PREVIEW; say <a b c d>.Array.fmt(Format.new("%s=%s"), ",")`
Rakudo: "Your printf-style directives specify 2 arguments, but 1 argument was supplied". Raku++: a=b,c=d. Right: a=b,c=d, as <a b c d>.List.fmt gives on both.

## Rakudo: a constant q:o// as the value of a pair in a list is a Str
Law: S02-literals/six-e.raku#7 (part 'pairs')
Program: `use v6.e.PREVIEW; my @p = 'a' => q:o/%5s/, 'b' => 1; say @p[0].value.^name; my %h = a => q:o/%5s/; say %h<a>.^name`
Rakudo: Str, Format. Raku++: Format, Format. Right: Format.

## Raku++: a class that does a role does not match its grandparent
Law: S12-class/six-e.raku#4
Program: `my class A { }; my class B is A { }; my role R { }; my class C does R is B { }; say C ~~ A, " ", C.isa(A), " ", C.^mro.map(*.^name)`
Rakudo: True True (C B A Any Mu). Raku++: False False (C B A Any Mu). Right: True; with `is B does R`, the role after the parent, it is True.

## Raku++: a class taken out of its block is the class of the same name of another block
Law: S12-class/six-e.raku#7, S12-class/basic.raku#7
Program: `my @c = { my class A { method m { 1 } }; A }, { my class A { method m { 2 } }; A }; say @c.map({ $_().m }), " ", @c[0]() =:= @c[1]()`
Rakudo: (1 2) False. Raku++: (1 1) True. Right: two classes; inside its own block each is right. (S09-typed-arrays-2.md has the same with two EVALs, and says that two blocks are right: they are as long as the class does not leave the block.)

## Raku++: array[T].new keeps numbers that do not fit the type
Law: S32-basics/subscripts.raku#28
Program: `say array[int8].new(42, 666), " ", array[uint8].new(42, 666), " ", array[int16].new(70000)`
Rakudo: [42 -102] [42 154] [4464]. Raku++: [42 666] [42 666] [70000]. Right: Rakudo; `my int8 @a`, assignment and push are right on both.

## Rakudo: pairup wraps a pair that is an element of an Array in another pair
Law: S32-basics/pairup.raku#5
Program: `my @a = :p(1), :q(2); say @a.pairup.map({ .key.raku ~ " " ~ .value.raku }).raku`
Rakudo: the pairs themselves stand where the values 1 and 2 should. Raku++: ("\"p\" 1", "\"q\" 2").Seq. Right: the second; a Pair among the elements is passed on as it is, by the documentation of pairup. Of a List, `(:p(1), :q(2)).pairup`, Rakudo does it right.

## Rakudo: EVAL inside a method cannot read a private attribute
Law: S29-context/eval.raku#10
Program: `class K { has $.v; method e($c) { EVAL $c } }; say K.new(v => 3).e('$!v')`
Rakudo: dies, "Cannot look up attributes in a RakuAST::Package type object". Raku++: 3. Right: 3; EVAL sees what its place in the program sees.

## Both: chr of a surrogate gives a string
Law: S29-conversions/conversions.raku#9
Program: `say (try { chr(0xD800); "lives" }) // "dies"`
Rakudo: lives. Raku++: lives. Right: dies; roast/S29-conversions/ord_and_chr.t:153 (todo on Rakudo). A surrogate is not a character.

## Raku++: sleep of *, Inf or a very large number returns at once
Law: S29-context/die.raku#23, #24
Program: `start { sleep 1; say "the end"; exit }; sleep *; say "returned"`
Rakudo: the end. Raku++: returned. Right: the end; all three sleep until the program ends.

## Raku++: many methods of a live supply are those of the list, and give a Seq, a List or an error
Law: S17-supply/head-tail.raku#2, #7, #9, S17-supply/rotor.raku#4, #5, #6, S17-supply/sort.raku#1-#10, #12, S17-supply/strings.raku#6-#12, #14, S17-supply/unique.raku#3, #6, #9, #10, #12, S17-supply/min-max.raku#7 (comb and split are also entry 20 of S32-num.md, minmax entry 21)
Program: `say <sort reverse rotate collate repeated comb minmax tail>.map({ Supplier.new.Supply."$_"(|(2 if $_ eq 'tail')).^name }); my $s = Supplier.new; my @g; $s.Supply.sort.tap: { @g.push: $_ }; $s.emit($_) for 3, 1, 2; $s.done; say @g`
Rakudo: (Supply Supply Supply Supply Supply Supply Supply Supply) [1 2 3]. Raku++: (Seq Seq Seq Seq Seq Seq List Seq), and then No such method 'tap' for invocant of type 'Seq'. Right: Rakudo, because each is a method of Supply; with Supply.from-list all are right on Raku++. tail(n), rotor and split do the same, and a key, as in sort(*.abs) or repeated(:as(*.abs)), is called with the Supply itself.

## Raku++: tail and skip without a count, head(*-n), first(:end), max and min of a live supply let the wrong values through
Law: S17-supply/head-tail.raku#5, #6, #8, S17-supply/map.raku#18, #19, S17-supply/min-max.raku#1, #2, #3, #4, #5
Program: `sub live(&c) { my $s = Supplier.new; my @g; c($s.Supply).tap: { @g.push: $_ }; $s.emit($_) for 3, 1, 4, 1; $s.done; @g }; say live(*.tail), live(*.skip), live(*.head(*-1)), live(*.first(:end)), live(*.max), live(*.min)`
Rakudo: [1][1 4 1][3 1 4][1][3 4][3 1]. Raku++: [3 1 4 1][3 1 4 1][][3][3 1 4 1][3 1 4 1]. Right: Rakudo, because a live supply gives what Supply.from-list gives, and that is right on Raku++. With a key, as in max(*.lc), it dies: No such method 'lc' for invocant of type 'Supply'.

## Raku++: head and tail without a count emit Any when the supply is empty
Law: S17-supply/head-tail.raku#4, #5
Program: `for { .head }, { .tail } -> &c { my @g; c(Supply.from-list(())).tap: { @g.push: $_ }; say @g.raku }`
Rakudo: [], [Any]. Raku++: [Any], [Any]. Right: [], [], because there is no value to emit; head(1) and tail(1) give [] on Raku++. For tail on Rakudo see the next entry.

## Rakudo: tail, tail(1) and first(:end) emit Any when there is no value
Law: S17-supply/head-tail.raku#2, #5, S17-supply/map.raku#18, #19
Program: `for { .tail }, { .tail(1) }, { .tail(2) }, { .first(:end) }, { .first(* > 5, :end) }, { .first } -> &c { my @g; c(Supply.from-list(())).tap: { @g.push: $_ }; print @g.raku, ' ' }`
Rakudo: [Any] [Any] [] [Any] [Any] []. Raku++: [Any] [] [] [] [] []. Right: [] each time, because tail(2) and first without :end emit nothing there, and so does the tail of an empty list.

## Raku++: Supply.max, with a comparison of two values, calls it with one
Law: S17-supply/min-max.raku#5
Program: `my @g; Supply.from-list(3, 1, 4).max({ $^b <=> $^a }).tap: { @g.push: $_ }; say @g`
Rakudo: [3 1]. Raku++: dies, Too few positionals passed; expected 2 arguments but got 1. Right: Rakudo, because a block of two parameters is a comparison, as in List.max.

## Raku++: a live supply has no grab, and grab of any supply loses a Seq
Law: S17-supply/sort.raku#11
Program: `my @g; Supply.from-list(1, 2, 3).grab({ .map(* + 1) }).tap: { @g.push: $_ }; say @g; my $s = Supplier.new; $s.Supply.grab(*.sum).tap: *.say; $s.emit(5); $s.done`
Rakudo: [2 3 4], 5. Raku++: [], No such method 'grab' for invocant of type 'Supply'. Right: Rakudo, because grab emits each value of what its code returns.

## Raku++: a live supply has no encode and no decode
Law: S17-supply/strings.raku#16, #17, #18
Program: `my $s = Supplier.new; $s.Supply.encode('utf8').tap: *.say; $s.emit('hé')`
Rakudo: utf8:0x<68 C3 A9>. Raku++: No such method 'encode' for invocant of type 'Supply'; the same for decode. Right: Rakudo; with Supply.from-list both work.

## Rakudo: Supply.rotor(:partial) quits when an overlap is longer than the values that are left
Law: S17-supply/rotor.raku#5
Program: `Supply.from-list([1]).rotor(3 => -2, :partial).tap: *.say, quit => { say .message }; say [1].rotor(3 => -2, :partial)`
Rakudo: "Effective index out of range. Is: -1, should be in 0..^Inf", ((1)). Raku++: [1], ((1)). Right: one batch of the one value, because that is what the list rotor gives.

## Raku++: two whenevers of one react run at the same time when their supplies emit from several threads
Law: S17-supply/syntax.raku#20 (it breaks in every run with the 5 and 8 threads it has now)
Program: `my @s = Supplier::Preserving.new xx 5; my $sum = 0; for @s -> $s { start { $s.emit($_) for 1 .. 100; $s.done } }; react { for @s { whenever .Supply { my $was = $sum; $sum = $was + $_ } } }; say $sum`
Rakudo: 25250. Raku++: less in most runs, as 18977 or 20737. Right: 25250, because only one whenever of a react runs at a time; probably one cause with the whenever inside a whenever above.

## Raku++: RUN-MAIN called by the program itself does not know the types of the options
Law: S19-command-line/main-arguments.raku#14, #15
Program: `{ my sub MAIN(Str :$s, *@r) { say $s, @r }; temp @*ARGS = '--s', 'abc', 'more'; RUN-MAIN(&MAIN, Nil) }; { my sub MAIN(:@x) { say @x }; temp @*ARGS = ('--x=v0',); RUN-MAIN(&MAIN, Nil) }`
Rakudo: abc[more], (v0). Raku++: the usage each time, and exit 2. Right: Rakudo; a MAIN in the mainline takes both on Raku++ too, and there the value of a Str option may be the next argument and an array option may come once.

## Raku++: the usage message does not go through $*ERR and $*OUT
Law: S19-command-line/main-arguments.raku#16, #18
Program: `class Q { has $.t = ''; method print(*@a) { $!t ~= @a.join; True }; method say(*@a) { $!t ~= @a.join ~ "\n"; True } }; my $q = Q.new; { my $*ERR = $q; my $*OUT = $q; my &*EXIT = { ; }; my sub MAIN($alpha) { }; temp @*ARGS = (); RUN-MAIN(&MAIN, Nil) }; say $q.t.chars > 0`
Rakudo: True. Raku++: the usage goes to the terminal, then False. Right: True, because a program that puts an object in $*ERR gets what is written there; the text of one's own GENERATE-USAGE is lost in the same way.

## Raku++: a # in the description of a test is not escaped
Law: S24-testing/plan.raku#10
Program: `use Test; ok 1, 'x # TODO y'; ok 1, 'x # SKIP y'; done-testing`
Rakudo: ok 1 - x  \# TODO y. Raku++: ok 1 - x # TODO y. Right: escaped, because a harness takes " # TODO" for a directive.

(In the programs below, to the one with .meta, pod is `use MONKEY; sub pod($t) { (EVAL "\n$t\n\n\$=pod")[0] }`; the blank line before $=pod ends a =pod paragraph.)

## Rakudo: a paragraph before a blank line with spaces or tabs in it ends with a space
Law: S26-documentation/blocks.raku#4
Program: `say pod("=begin foo\nab cd\n \nef\n=end foo").contents.map(*.contents.raku)`
Rakudo: (["ab cd "] ["ef"]). Raku++: (["ab cd"] ["ef"]). Right: Raku++, because the blank line is no part of the paragraph; with an empty line Rakudo gives "ab cd".

## Raku++: only ASCII blanks are one space in a paragraph
Law: S26-documentation/blocks.raku#18
Program: `say pod("=pod ab\x[2003]\x[3000]cd").contents[0].contents.raku`
Rakudo: ["ab cd"]. Raku++: the two characters stay. Right: Rakudo; only the non-breaking spaces stay (roast/S26-documentation/12-non-breaking-space.t).

## Raku++: =input and =output are named blocks of paragraphs, and so is =code in its short form
Law: S26-documentation/code.raku#6, #8, #9, #11
Program: `for "=begin input\nx\n\ny\n=end input", "=for output\nx\ny", "=code x" { my $b = pod($_); say $b.^name, $b.contents.raku }`
Rakudo: Pod::Block::Input["x", "\n", "\n", "y", "\n"], Pod::Block::Output["x", "\n", "y", "\n"], Pod::Block::Code["x", "\n"]. Raku++: Pod::Block::Named three times, with Pod::Block::Para in it, the lines joined by spaces. Right: Rakudo, because the text of all three is kept as it is written, with formatting codes read in input and output. =begin code and =for code are Pod::Block::Code on both.

## Raku++: the text of a code block has no line end after its last line
Law: S26-documentation/code.raku#7
Program: `say pod("=begin code\nx\ny\n=end code").contents.join.raku`
Rakudo: "x\ny\n". Raku++: "x\ny". Right: Rakudo, because the last line ends like the others (roast/S26-documentation/04-code.t).

## Raku++: a code block with :allow reads all formatting codes
Law: S26-documentation/code.raku#12
Program: `say pod("=begin code :allow<B>\nx B<y> C<z>\n=end code").contents.grep(Pod::FormattingCode).map(*.type)`
Rakudo: (B). Raku++: (B C). Right: (B), because only the allowed ones are read.

## Raku++: $=finish is empty in EVALed code
Law: S26-documentation/doc-cli.raku#5
Program: `say (EVAL "\$=finish\n=finish\nsome text\n").raku`
Rakudo: "some text\n". Raku++: "". Right: Rakudo, as in a file.

## Raku++: the columns of a table divided by spaces are counted in bytes
Law: S26-documentation/tables.raku#2, #7
Program: `say pod("=begin table\née   bb\ncc   dd\n=end table").contents.raku`
Rakudo: [["ée", "bb"], ["cc", "dd"]]. Raku++: [["ée", "", "bb"], ["cc", "d", "d"]], and other cells are cut in the middle of a character. Right: Rakudo.

## Raku++: the first > ends a formatting code with balanced angles in it
Law: S26-documentation/formatting-codes.raku#9
Program: `say pod('=pod C<a<b> a>').contents[0].contents.map({ $_ ~~ Str ?? $_ !! .type ~ .contents.raku }).raku`
Rakudo: ("C[\"a<b> a\"]",).Seq. Raku++: ("C[\"a<b\"]", " a>").Seq. Right: Rakudo, because angles that balance are text (roast/S26-documentation/08-formattingcodes.t:80).

## Rakudo: the space at the start of C< > is lost
Law: S26-documentation/formatting-codes.raku#11
Program: `say pod('=pod C< a >').contents[0].contents[0].contents.raku`
Rakudo: ["a "]. Raku++: [" a "]. Right: [" a "], because the text of C<> is verbatim; roast/S26-documentation/08-formattingcodes.t:84-87 asks for it, todo on Rakudo.

## Raku++: runs of spaces in C<> become one
Law: none; found while checking the one above
Program: `say pod('=pod C<a   b>').contents[0].contents[0].contents.raku`
Rakudo: ["a   b"]. Raku++: ["a b"]. Right: Rakudo, because the text of C<> is verbatim.

## Raku++: E<0d65> is not read as a number
Law: S26-documentation/formatting-codes.raku#13
Program: `say pod('=pod E<0d65>').contents[0].contents[0].contents.raku`
Rakudo: ["A"]. Raku++: ["0d65"]. Right: ["A"]; 65, 0x41, 0o101 and 0b1000001 are right on both.

## Raku++: many HTML entities are not known in E<>
Law: S26-documentation/formatting-codes.raku#15
Program: `say <amp laquo eacute egrave uuml ntilde ccedil szlig oslash bull>.grep({ pod("=pod E<$_>").contents[0].contents[0].contents.join eq $_ })`
Rakudo: (). Raku++: (eacute egrave uuml ntilde ccedil szlig oslash bull). Right: (), because E<> takes the names of HTML.

## Raku++: the parts of E<a;b>, D<a|b;c> and X<t|a,b;c> are one string in .meta
Law: S26-documentation/formatting-codes.raku#16, #21, #22
Program: `for 'E<65;66>', 'D<a|b;c>', 'X<t|a,b;c>' { say pod("=pod $_").contents[0].contents[0].meta.raku }`
Rakudo: ["65", "66"], ["b", "c"], [["a", "b"], ["c"]]. Raku++: ["65;66"], ["b;c"], ["a,b;c"]. Right: Rakudo.

## Both: the declaration comments of variables and constants are not there
Law: S26-documentation/variables.raku#1, #2, #3
Program: `#| one\nmy $x = 17;\nsay $x.VAR.WHY.raku` (a file of three lines)
Rakudo: Nil. Raku++: Nil. Right: one. Roast has these tests in a comment, as not yet implemented (S26-documentation/why-leading.t and others).

## Both: the function cat is not there
Law: S32-container/cat.raku#1, #2, #3, #4
Program: `say cat((1, 2), 3)`
Rakudo: Undeclared routine: cat. Raku++: Undeclared routine: cat. Right: (1, 2, 3); roast/S32-container/cat.t and S05-nonstrings/basic.t use it.

## Both: a zip of two arrays cannot be assigned to
Law: S32-container/cat.raku#5
Program: `my (@a, @b); (@a Z @b) = 1 .. 4; say @a, @b`
Rakudo: X::Assignment::RO, Cannot modify an immutable Seq. Raku++: X::Assignment::RO, Target is not assignable. Right: [1 3][2 4]; roast/S32-container/zip.t has it, skipped.

## Rakudo: a utf-16 decoder that gets its bytes in pieces of an odd length dies
Law: S32-encoding/encoding.raku#11
Program: `my $d = Encoding::Registry.find('utf-16le').decoder; $d.add-bytes(Buf.new(97)); $d.add-bytes(Buf.new(0, 98, 0)); say $d.consume-all-chars`
Rakudo: Incomplete character near bytes 00 at the end of a stream. Raku++: ab. Right: ab, because the pieces together are whole; a character of utf8 cut in two is right on both.

## Raku++: [$_] in a map or a loop over arrays has one element
Law: S32-array/edges.raku#24
Program: `my @a = 1, 2, 3; my @b = 4, 5; say (@a, @b).map({ [$_].elems }); for @a, @b { print [$_].elems }; say ((1, 2, 3), (4, 5)).map({ [$_].elems })`
Rakudo: (3 2) 32 (3 2). Raku++: (1 1) 11 (1 1). Right: Rakudo, because $_ is bound to the array itself there and is no scalar that holds it; after `$_ = @a` it is 1 on both.
