# Found by the laws of S32-num, S32-trig, S32-temporal and S17-*

1. **Rakudo**, S32-num/mixed.raku#19, S32-num/fatrat.raku#14, S32-num/power.raku#12. `say ((-7/2) ** -1).nude`
   Rakudo: `(2 -7)`; Raku++: `(-2 7)`. The denominator of a Rat is positive, as Roast rat.t says of Rat.new(7, -1).
2. **Rakudo**, S32-num/expmod.raku#10. `say 42.expmod(-1, 1)`
   Rakudo: dies, "Error in mp_exptmod: Value out of range"; Raku++: `0`. Roast expmod.t:30,40 wants 0 (todo on Rakudo).
3. **Rakudo and Raku++**, S32-num/expmod.raku#10 (and the older #2, #6, #7), S32-num/integers.raku#28. `say 5.expmod(0, 1)`
   Both: `1`. Modulo 1 everything is 0.
4. **Rakudo**, S32-temporal/constructors.raku#7, S32-temporal/DateTime.raku#29, #30, #31, #35. `say DateTime.new(2009,1,21,0,23,49).earlier(hours => 24)`
   Rakudo: `2009-01-20T24:23:49Z`, an hour that does not exist, and a further `.earlier(minutes => 62)` is then a day off; Raku++: `2009-01-20T00:23:49Z`. The same with minutes: `...T19:60:58`.
5. **Rakudo**, S17-supply/strings.raku#13 (an older law; left out of limits.raku#7). `my @g; Supply.from-list(<a1 b>).split(/\d/, :skip-empty).tap: { @g.push: $_ }; say @g.raku`
   Rakudo: `["ab"]`; Raku++: `["a", "b"]`. A separator at the end of a piece is lost; without :skip-empty it is right. And when the first piece is empty and no separator comes (`('', 'a', 'c')`, split on 'b') nothing comes out at all.
6. **Raku++**, S32-trig/kinds.raku#1, S32-trig/points.raku#3, S32-num/cool-num.raku#9. `class C is Cool { method Numeric { -2.0943951 } }; say sin(C.new)`
   Rakudo: -0.866...; Raku++: 0. Likewise `.sin`, `.cos`, `.abs`: the method Numeric of a Cool class is not asked. Roast sin.t:177-178 and its sisters.
7. **Raku++**, S32-num/zero-denominator.raku#13. `class D does Rational[Int,Int] {}; my $x = D.new(0,5); say !$x`
   Rakudo: `True`; Raku++: `False`, though `$x.Bool` is False. `!`, `not` and `.Bool` must agree.
8. **Raku++**, S32-num/mixed.raku#25 and #27. `say Rat.new(1, 99999999999999999999).Str`
   Rakudo: `0.00000000000000000001`; Raku++: `1e-20`. Roast rat.t:651-652. With large parts digits are lost too: `Rat.new(7**90, 2**200).Str` has no fraction on Raku++.
9. **Raku++**, S32-num/mixed.raku#29. `say (1.5, 1.5.FatRat).unique.elems`
   Rakudo: `2`; Raku++: `1`. A Rat and a FatRat are not ===.
10. **Raku++**, S32-num/complex-more.raku#1. `say ("2+3i")i`
   Rakudo: `-3+2i`; Raku++: `0+2i`. The postfix i drops the imaginary part of a numeric string.
11. **Raku++**, S32-num/complex-more.raku#23. `say log(10, 2+1i)`
   Rakudo: `2.1482252561393502-1.237723426183968i`; Raku++: `NaN`. The method form `10.log(2+1i)` is right.
12. **Raku++**, S32-num/integers.raku#5. `say Int.new("42e0").raku`
   Rakudo: `42`; Raku++: `42e0`. The same for "42.0" and "42+0i": Int.new must give an Int.
13. **Raku++**, S32-num/integers.raku#6. `class S is Int {}; say S.new(2**80)`
   Rakudo: `1208925819614629174706176`; Raku++: `9223372036854775807`. A subclass of Int holds only 64 bits.
14. **Raku++**, S32-num/integers.raku#10, S32-temporal/constructors.raku#19. `say +(5 % 0) + 1`
   Rakudo: dies with X::Numeric::DivideByZero; Raku++: `3`. Prefix + of a Failure gives 2 instead of throwing it. `+(Duration.new(1) % 0)` is the same.
15. **Raku++**, S32-num/integers.raku#19. `say floor(Int)`
   Rakudo: dies; Raku++: `0`. Likewise ceiling, round, truncate, sqrt, exp, log, sin of any numeric type object.
16. **Raku++**, S32-num/power.raku#21. `say (-1)⁺⁴⁵⁵³⁵³⁵³⁴⁵³⁶⁴⁵³⁵³⁴⁵⁶³⁴`
   Rakudo: `1`; Raku++: `-1`. Without the ⁺ Raku++ is right: a signed superscript is cut to 64 bits.
17. **Raku++**, S32-num/real-class.raku#7. `class F does Real { method Bridge { 1.99e0 } }; say (floor(F.new), F.new.floor, F.new.rand)`
   Rakudo: `(1 1 0.93...)`; Raku++: `(0 1 0)`. The sub floor and the method rand do not ask the Bridge.
18. **Raku++**, S32-num/rounders.raku#27. `say Rat.new(1234567890123456789012345678903, 2).Int`
   Rakudo: `617283945061728394506172839451`; Raku++: `9223372036854775807`. Int of a Rat or FatRat is cut to 64 bits; floor, ceiling, round and truncate are exact.
19. **Raku++**, S32-temporal/constructors.raku#8. `my $d = Date.new(2020,1,30, formatter => { .yyyy-mm-dd.subst('-', '', :g) }); say ($d ... $d + 2).join(' ')`
   Rakudo: `20200130 20200131 20200201`; Raku++: `20200130 58879 58880`. From the second term on the sequence gives day counts, not Dates.
20. **Raku++**, S17-supply/limits.raku#1-#4, #6, #7. `say Supplier.new.Supply.comb(/./, 3).^name`
   Rakudo: `Supply`; Raku++: `Seq`. comb and split of a live Supply fall through to Str's; from-list is right.
21. **Raku++**, S17-supply/limits.raku#11. `my $s = Supplier.new; $s.Supply.minmax(*.uc).tap: *.say; $s.emit($_) for <b A>`
   Rakudo: `"b".."b"`, `"A".."b"`; Raku++: dies, "No such method 'uc' for invocant of type 'Supply'". As 20: a live Supply's minmax with a key is the list's.
22. **Raku++**, S17-supply/limits.raku#10, not on every run. `(1 .. 4).Supply.throttle(0, { $_ }, :control($c))`, then `$c.emit('limit: 4')`, 40 times over
   Rakudo: 4 values each time; Raku++: 2 times out of 40 only 3. A value is lost when several results end at once.
23. **Raku++**, S17-supply/blocks.raku#7, S17-supply/head-tail.raku#13. `my $n = 0; supply { loop { last if $n > 50; $n++; emit $n } }.head(5).tap: { ; }; say $n`
   Rakudo: `6`; Raku++: `51`. The block is not stopped when head has enough, so an endless loop never ends; CLOSE does not run either. A react with done is right.
24. **Raku++**, S17-promise/failures.raku#3. `class E is Exception { has $.message }; { await start { die E.new(message => 'crumbs') }; CATCH { default { say .gist } } }`
   Rakudo: a gist with `crumbs` in it; Raku++: `E+{X::Await::Died}.new`. An exception class with a role mixed in by await loses the gist of Exception. `.message` is right. Roast basic.t:103.
25. **Raku++**, S17-promise/failures.raku#12, #13, S17-scheduler/timers.raku#5. `say $*SCHEDULER.uncaught_handler`
   Rakudo: the type Callable, and it can be assigned; Raku++: no such method. Roast start.t:270-299.
26. **Raku++**, S17-lowlevel/cells.raku#2. `my $c := 5; cas($c, 5, 42); say $c`
   Rakudo: dies; Raku++: `42`. A name bound to a value is no container, so there is nothing to put a value in. `cas([].item, Any, 42)`, Roast's own, is refused by both.
27. **Raku++**, S17-procasync/streams.raku#4. `my $p = Proc::Async.new($*EXECUTABLE, '-e', '$*ERR.write(Blob.new(214, 108, 233))', :enc('latin-1')); $p.stderr.tap: *.print; await $p.start`
   Rakudo: `Ölé`; Raku++: `Ölé` and then one more byte 233. The last byte comes twice when it is over 127.
28. **Raku++**, S17-procasync/streams.raku#5, S17-procasync/process.raku#15. `my $p = Proc::Async.new($*EXECUTABLE, '-e', 'sleep'); my $e = $p.start; await $p.ready; $p.kill('TERM'); say (await $e).signal`
   Rakudo: `15`; Raku++: `1`. A signal given by name becomes SIGHUP.

Seen beside the laws, where neither Roast nor the documentation says what is right; no law is broken by them:

- **Rakudo**: `say (-10).expmod(-15, 17) % 17` gives 10; it should be 7 (Raku++). The inverse of a negative base is wrong; the law takes positive bases.
- **Rakudo**: `my int $a = -1; my int $b = -7; say $a lcm $b` gives -7, for boxed Ints 7; and `0 lcm 0` dies ("Value out of range") for boxed Ints too. The law takes numbers from 0 up, not both 0.
- **Rakudo**: `acosh(-0.5-2i)` and `asech` in the left half plane give the value with a negative real part; Raku++ gives the principal one. Laws 3 and 4 of S32-trig/principal.raku take either there.
- **Rakudo**: `atan2(Rat)`, a type object, never returns.
