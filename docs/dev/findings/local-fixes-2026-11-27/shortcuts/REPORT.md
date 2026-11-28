# Shortcut guard audit (read-only; nothing in the repo edited, built or committed)

There is no single "pristine built-in" predicate, and about 90 shortcut sites each carry their own guard. I confirmed 20-odd real divergences that a shortcut causes (list in section 3).

## Coverage

- **Read in full by me:** `src/MethodCallEntry.cpp`; `src/Builtins.cpp` 6190-6725, 6737-6750, 8195-8270; `src/Interpreter.h` 660-690, 866-925, 5940-6460; `src/InterpreterCalls.cpp` 5176-5305.
- **Delegated to three sub-agents:** `InterpreterCore.cpp` (evalMethodCallExpr, evalCall, evalIndex head, operators), `SiteCache.cpp`, `InterpreterOperators.cpp`, `IntKernel.cpp`, `Cnp.cpp`, `Jit.cpp`, `Codegen.cpp`. They read the ranges they named and grepped the rest.
- **Grep only (not audited):** `evalIndex` 27671-29296, `evalAssign` 13668-14212, Codegen loop lanes 8017-9430, IntKernel run functions 2300-3960, the five `MethodCall*.cpp` chain files, `InterpreterParts.h`.
- **Verification:** I re-ran every divergence marked "re-run" below on both engines. Items marked "sub-agent" were run by a sub-agent and not repeated by me.

## 1. Override channels found in the code

Beyond your list:

| Code | Channel | Where |
|---|---|---|
| X | `builtinExt_` (augment, `^add_method`, wrap of a core method) | Interpreter.h:4376 |
| H | `haveCustomHows_` | Interpreter.h:4116 |
| N | `classes_` / `subsets_` name shadow | — |
| A | `classAliases_` / `pkgKind_` | Interpreter.h:4135 |
| R | `RAKUPP_RACE_ON()` plus `raceLen`/`raceKeys`/`raceOn` | — |
| T | value tags: `hashKind` (also allomorphs, `Value.h:1756`), `enumName`/`enumType`, `natBits`, `big()` | — |
| C | cold block `x_`/`ext()`, shape, `.i` smiley | — |
| O | user operators: `g_lexShadowMask`/`lexShadowPossible`, `g_boundInfixMask`/`boundInfixPossible`, `userInfixOverCore`, `metaInfixUser`, `g_userPrefixShadow` | Interpreter.h:882-925 |
| V | `valueSmartmatch_` | Interpreter.h:2393 |
| W | wrappers on subs: `wrappers`, `builtinRefs_` | — |
| G | `g_symbolGen` (memo generation) | Interpreter.h:899 |
| B | `g_boundTypeMask`/`typeNameBoundPossible` (a scope bound a core type name) | Interpreter.h:895 |
| L | `anyRevSwitch_` (language revision switch) | Interpreter.h:4938 |
| S | subclass or `is` container of a core type, user `CALL-ME` on a core name, user `postcircumfix`/`postfix:<++>` | no flag exists |

Mixins (`but`, `does`) turn the value into an Object, so every shortcut I tested declines them.

Two structural facts shape everything else:
- `builtinExt_` is consulted in three places: `InterpreterCore.cpp:32592` (call site), `Builtins.cpp:8231` (2,000 lines into `methodCallInner`), and by each shortcut by hand. Anything answering before 32592 at a call site, or before 8231 for internal callers (`."m"()`, `*.m`, `».m`, `-O`), must check it itself.
- `--exe` never fills `builtinExt_` for `augment` (Codegen has no augment path), so every `builtinExt_` guard in the `rt*` helpers is dead in a native build.

## 2. Inventory and guard matrix

✓ checked, – not checked, · not applicable.

### Method shortcuts (read by me)

| # | Site | Answers | Motive | X | H | N | A | R | T | C |
|---|---|---|---|---|---|---|---|---|---|---|
| M1 | MethodCallEntry.cpp:99 `typeMatchMemo` | `$x ~~ CoreType` | #217 | – | ✓ | ✓ (+G) | – | – | ✓ | ✓ |
| M2 | :118 `isaMemo` | `.isa(CoreType)` | #217 | ✓ | ✓ | ✓ (+G) | – | ✓ | ✓ | ✓ |
| M3 | :143 | `Buf.new`, `.allocate` | #217 | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ |
| M4 | :159 | `.subst(Str, …, :g)`, no hit | #217 | ✓ | – | · | · | · | ✓ | – |
| M5 | :179 | zero-arg `.Int .Str .Num .defined .WHICH .key .value .elems .kv .end .values` | 150-250 ns | ✓ | – | Type.WHICH only | – | ✓ per arm | ✓ `rtQueryPlain` | per arm |
| M6 | Builtins.cpp:6297 | packed `.elems`/`.end` | PACKED-ARRAY-PLAN | – | – | · | · | – | hashKind | ✓ |
| M7 | :6306 | packed `.sum/.min/.max` | same | ✓ | – | · | · | – | hashKind | ✓ |
| M8 | :6335 | packed `.push` | same | – | – | · | · | workers only | hashKind | ✓ |
| M9 | :6353 | plain `.push` | ~250 ns | ✓ | – | · | · | ✓ | ✓ | ✓ |
| M10 | :6375 | `.join(Str)` of Strs | — | ✓ | – | · | · | **–** | ✓ | ✓ |
| M11 | :6237 | plain user-class `.new` | — | · | · | G-keyed | · | · | · | ✓ |
| M12 | Interpreter.h:6033-6093 `rtMKey/Value/Int/Elems/Defined/Push` | the `-O` twins of M5/M9 | ~300 ns | ✓ (dead in `--exe`) | – | · | · | – | Key/Value –, others ✓ | ✓ |
| M13 | :6023, 6140 `rtBAbs`, `rtBSign` | `abs`, `sign` | ch. 28 | ✓ | · | · | · | · | – | · |
| M14 | :6184-6203 `rtBFloor/Ceiling/Round` | sub forms | ch. 28 | – | · | · | · | · | – | · |

### Call-site shortcuts in `evalMethodCallExpr` / `evalCall` / `evalIndex` (sub-agent; I confirmed the lines and re-ran the tests)

| # | Site (InterpreterCore.cpp) | Answers | Checks | Misses |
|---|---|---|---|---|
| E1 | 31986 + Builtins.cpp:6051; SiteCache.cpp:37 | `$obj.attr`, `$.x` | class, serial, G, R | wrapped accessor |
| E2 | SiteCache.cpp:108-180 | `$obj.m(…)` | L, H, R, junction args | raw `Value*` if a method entry is erased without a gen bump (unverified) |
| E3 | 32007 | `%h.values.map/grep` | T | X |
| E4 | 32089, 32104 | `@a.name`, `%h.dynamic` | syntax only | X, S |
| E5 | 32166 (`uninitMethodShape` 31960) | `.Str/.Int/.Numeric` on undefined | N for `.Str` | X |
| E6 | 32311, 32439 | `.sink` on a read Seq, `Pair.freeze` | value kind | X |
| E7 | 32579 | `bufN.write-*` on a type object | name prefix `buf/blob/utf` + digit | N |
| E8 | 32638 | `Any.push`, `Array:U.push` | type name `Array` | N |
| E9 | 32669 | `.subst-mutate` | nothing | invocant kind |
| E10 | 32952 → InterpreterRegex.cpp:4151 | `@n».abs` kernel | X, T, C | R (unverified) |
| E11 | 26873-27012 | `infix:<op>(…)` call form | lexical `&infix` | W |
| E12 | 27041-27083 | `Set()`, `Array()`, `Slip()`, `Int()` … | lexical sub | N (user `CALL-ME`) |
| E13 | 27403-27470 | `@a[$i]`, `@a[0]` | T, C, R | `big()` at 27446, S |
| E14 | 27614-27652 | `@a[expr]` | T, C, `big()` | R |

`evalCall` keeps no builtin-pointer cache on the node; it looks up `&name` every call, so sub shadowing cannot go stale there.

### Operator shortcuts (sub-agent)

| # | Site | Answers | Checks | Misses |
|---|---|---|---|---|
| P1 | Core 18142-18201 | `applyArith` Int/Num/Rat lanes | `big`, some T | O (caller's job) |
| P2 | Core 23200-23255, 22262 | fast shape `$v OP lit`, `$a OP $b` (ch. 19) | lexShadow, T | enum + `boundInfixPossible`; the sibling at 23280 has it |
| P3 | Core 21983, 22620-23018, 22187 | `tryCondBool`, typed trees, fused assigns | `binaryShadowMaybe`, T | enum arm |
| P4 | Core 13466-13645 | `+= -= *= ~=` lanes | lexShadow, T, C | enum + user multi |
| P5 | Core 25675, 22095 | `$n++` in place | `subsets_`, T | user `postfix:<++>` |
| P6 | Core 25949, 22307 | prefix `-` | `g_userPrefixShadow`, T | the flag is not armed by `my &prefix:<->` |
| P7 | Operators 3248-3298 | WhateverCode curry `* OP x` | lexShadow | `userInfixOverCore`, object and enum arms |
| P8 | Operators 3463, 3772; Core 21845 | `[op]`, `Zop`, `Xop`, `[~]` | `boundInfixPossible`, `metaInfixUser` | Duration/Instant tag |
| P9 | InterpreterCalls.cpp:5183 `whereQuick`, 5284 `dispatchArgKey` | `where * < n`; multi-dispatch cache | T, lexShadow, G | — |
| P10 | Operators 477-493 | chain link | all three operator checks | reference guard |

### Compiled tiers (sub-agent)

| # | Site | Tier | Checks | Misses |
|---|---|---|---|---|
| K1 | IntKernel.cpp:4240-4263, 4498-4535 | kernels | every entry: T, O, `g_userPrefixShadow`, X if methods used, H, L, threads, W | nothing found |
| K2 | Jit.cpp:175-196 | cnp + jit ops | env lookup once per site | re-check on later entries |
| K3 | Cnp.cpp:217-235 | unboxing | enum, `big` | allomorph hashKind |
| K4 | Cnp.cpp:503-520 | `@a.elems` | T, C | X |
| K5 | Cnp.cpp:420-435 | builtin sub via `rtCallB` | lexical `&name` | W |
| K6 | Cnp.cpp:589-626 | prefix `~` as `toStr()` | — | user `.Str` |
| K7 | Codegen.cpp:3255, 7848 | `rtAdd…`, `rtEqS…` | emit-time `opDeclared` | object with user `.Str`; T on `rtBothInt` |
| K8 | Codegen.cpp:3382-3486 | `rtB*`, `rtCallB`, direct `u_f()` | emit-time name sets, literal `.wrap` in source | W by computed name |
| K9 | Codegen.cpp:7892+, Interpreter.h:5604-5631 | unboxed lanes (`rtIntBox`, `rtIntSlot`, `rtNumSlot`) | enum, native width | allomorph hashKind |

## 3. Verified divergences where the shortcut is responsible

Format: program → rakupp | Rakudo 2026.09. Perturbation given where one was needed to pin the cause.

**Interpreter (all re-run by me):**
1. E7: `class buffer2 { method write-x($a) { "user" } }; say buffer2.write-x(1)` → `No such method 'write-x' for Buf` | `user`.
2. E9: `class A { method subst-mutate($x) { "user" } }; say A.new.subst-mutate(1)` → `｢1｣` | `user`.
3. E4: `Array.^find_method("name").wrap(-> |c { "wrapped" }); my @a; say @a.name; say [1].name` → `@a`, `wrapped` | `wrapped`, `wrapped`. The literal-invocant form skips the shortcut and is right.
4. E5: `use MONKEY-TYPING; augment class Any { method Str { "user" } }; my $x; say $x.Str` → uninitialized warning | `user`.
5. E3: `augment class Hash { method values { (10,20) } }; my %h = a => 1; say %h.values.map({ $_ + 1 })` → `(2)` | `(11 21)`. Plain `%h.values` gives `(10 20)` in both.
6. E6: `Pair.^find_method("freeze").wrap(-> |c { "wrapped" }); say (a => 1).freeze` → `1` | `wrapped`. Wrapping `.key` works.
7. E8: `class Array { method push($x) { "user" } }; my Array $x; say $x.push(1)` → `[1]` | `user`.
8. E1: `class A { has $.x = 1 }; A.^find_method("x").wrap({ 42 }); say A.new.x` → `1` | `42`.
9. E12: `class Set { method CALL-ME($x) { "user" } }; say Set(1)` → `Set(1)` | `user`.
10. E13: `my @a = 1,2,3; my $i = 2**70; say @a[$i].raku; say @a[$i + 0].raku` → `1`, `Any` | dies "Cannot unbox 71 bit wide bigint". The lane reads `.i` of a big Int.
11. P7: `class V { has $.n }; multi sub infix:<+>(V $a, V $b) { V.new(n => $a.n + $b.n) }; my $f = * + *; say $f(V.new(n=>1), V.new(n=>2)).^name` → `Num` | `V`. The block form `{ $^a + $^b }` gives `V`.
12. P2: `enum Color <Red Green Blue>; multi sub infix:<==>(Color $a, Cool $b) { "eqq" }; my $a = Green; my $s = "1"; say $a == $s; say Green == "1"` → `True`, `eqq` | `eqq`, `eqq`.
13. P6: `my $i = 1; { my &prefix:<-> = -> $x { "neg" }; say -$i }` → `-1` | `neg`. Cause is the arming rule at Interpreter.h:1158-1162 (sub-agent showed that arming the flag another way fixes it).
14. P8: `say ([+] Duration.new(5), Duration.new(3)).^name` → `Rat` | `Duration`. Binary `$d + $e` is `Duration`.
15. M10 (race channel, no Rakudo reference): one thread pushes to `@a`, another does `@a.join(",")` under `--detect-races` → no report, 3 of 3 runs. With `@a.join(1)`, which the guard rejects, the race is reported 3 of 3. Same for `.elems` and `@a[0]`.
16. E14, same channel (sub-agent): `@a[$i + 0]` hides a race that `@a[$i]` reports.

**Compiled tiers (re-run by me from the sub-agent's files in `shortcuts/tiers/`):**
17. K7: `class A { method Str {"S"} }; my $o = A.new; say $o eq "S"` → `--exe` and `--exe -O`: `False`; interpreter, cnp, jit, Rakudo: `True`.
18. `--exe`: `use MONKEY-TYPING; augment class Int { method foo {"X"} }; say 5.foo` → `No such method 'foo'`; interpreter and Rakudo: `X`.
19. K9: `sub f($x is copy) { $x += 1; $x }; say f(<007>)` → `--exe -O`: `007` (IntStr); others: `8`. A `while` loop form fails under plain `--exe` too.
20. K5: `&abs.wrap(-> $x {42}); … while $i < 300 { $t = abs($x); … }; say $t` → cnp: `3`; interpreter, jit, Rakudo: `42`.
21. K8: `sub f($n){$n*2}; my $m = "wr" ~ "ap"; &f."$m"(-> $x {42}); say f(3)` → `--exe`: `6`; others: `42`.
22. K4 (no Rakudo reference, Rakudo rejects the program): `augment class Array { method elems {43} }` in a hot loop → cnp: `3`; interpreter and jit: `43`.
23. Sub-agent only, not re-run: cnp prefix `~$o` prints `A<…>` where the interpreter prints the user `.Str` (K6); cnp ignores a wrap added to a sub it compiled in place.

## 4. Divergences that are NOT the shortcut (general chain; guard omission is latent)

- `package Str {}; say "a" ~~ Str` → `True` | `False`, and `module Int {}; 5.isa(Int)` likewise. M1/M2 skip `pkgKind_` (M3 checks it), but values the memo refuses (`True ~~ Cool`, `<5> ~~ Int`) are wrong too. Fixing the chain would then expose the memo.
- `my \Int = Str; say 5 ~~ Int` → `True` | `False`; `subset Int of Str; 5.isa(Int)` → `True` | `False`. Same family as your three known cases.
- `augment class Int { multi method ACCEPTS(Int:U: Str:D) {"aug"} }; "a" ~~ Int` → `False` | `True` in every shape.
- `multi sub infix:<+>(Cool $a, Cool $b) {"user"}; say 1 + "2"` → `3` | `user`. A broad-typed candidate never arms `g_lexShadowMask` (InterpreterBinding.cpp:2684-2712), so every shortcut inherits it.
- `sub postfix:<++>($x is rw) { $x = 42 }` is ignored everywhere; `&infix:<+>.wrap` is ignored everywhere; `multi sub postcircumfix:<[ ]>` is ignored (by design per the comment at 27484).
- `class MyArr is Array {…}; my @a is MyArr` yields a plain Array (even a new method `foo` is not found).
- General enum arm calls a user multi the built-in should win: `multi infix:<+>(Color $a, $b)`; `Green + 1` → `mix` | `2`. Here the shortcuts are right and the long path is wrong.
- `array.^find_method("elems").wrap` is ignored for native arrays through every path.

## 5. Inconsistencies between similar shortcuts

| Pair | Difference | Verdict |
|---|---|---|
| M1 vs M2 | M2 checks X and R; M1 checks O and V | (a) for R (no container read); (c) for X, since the chain ignores an augmented ACCEPTS anyway |
| M1/M2 vs M3 | only M3 checks `classAliases_`/`pkgKind_` | latent, see section 4 |
| M3 vs M4/M5 | only M3 checks H | (a) a plain value has no custom HOW |
| M6/M8 vs M7/M9 | packed `.elems/.end/.push` skip X; `.sum/.min/.max` and plain `.push` check it | (b) internally: with `Any.^find_method("elems").wrap(…)`, `@packed."elems"()` gives `3` and `@plain."elems"()` gives `wrapped`. Rakudo gives 3 for both, so not a reference divergence |
| M5 `.elems` vs M10 `.join` | `.elems` calls `raceLen`, `.join` does not | (b) verified, item 15 |
| M5/M9 vs M12 | `-O` twins skip `raceLen` | (c) not run under a race-enabled native build |
| M13 vs M14 | `abs`/`sign` check X; `floor`/`ceiling`/`round` do not | (c) moot in `--exe` (item 18) |
| P2 vs Core 23280 | sibling has the enum + `boundInfixPossible` arm | (b) verified, item 12 |
| P7 vs P10 | curry lacks two of the three operator checks | (b) verified, item 11 |
| E13 packed lane vs boxed lane | 27430 checks `big()`, 27446 does not | (b) verified, item 10 |
| K4 vs IntKernel `.elems` | cnp skips X, the kernel checks it at every entry | (b) verified, item 22 |
| K3/K9 vs IntKernel `plainIntArg` | kernel checks hashKind, cnp and Codegen do not | (b) verified, item 19 |

## 6. Existing helpers that approximate "pristine"

None covers a global channel together with value tags.

| Helper | Covers |
|---|---|
| `rtQueryPlain` Interpreter.h:6071 | hashKind, enumName, enumType, natBits, natFloat. 4 uses |
| `rtElemsPlain` :6075, `rtPushPlainTarget` :6058, `rtPushPlainArg` :6067 | array shape, cold block, typing |
| `rtPlainStr` :6233 | Str, hashKind, enumName |
| `rtBothInt` :5585, `rtIntBox` :5604 | type and `big()` only |
| `rtIntSlot` / `rtNumSlot` / `rtStrSlot` :5620-5634 | enum and native width; not hashKind (Int, Num) |
| `typeMatchShape`, `typeMemoType`, `typeMemoRead` MethodCallEntry.cpp:29, 96, 79 | tags, smiley, cold block; `classes_`/`subsets_` + G. File-static |
| `plainIntSlotValue` InterpreterCore.cpp:22084 | every Int tag |
| `plainIntArg` IntKernel.cpp:4001, `plain{Int,Num,Str,Bool,Rat}Value` :527 | every tag, per type |
| `plainWordValue` Value.h:1876, `dispatchArgKey` InterpreterCalls.cpp:5284 | tags including `isAllomorph()` |
| `binaryShadowMaybe` InterpreterCore.cpp:22075, `opShadowed` IntKernel.cpp:3996 | lexShadow for a node / op |
| `lexShadowPossible`, `boundInfixPossible`, `typeNameBoundPossible` Interpreter.h:912-925, 895 | one global filter each |
| `userInfixOverCore`, `metaInfixUser`, `lexShadowedInfix` InterpreterBinding.cpp:2768, 2857; InterpreterRegex.cpp:4272 | user operator lookup |
| `userClassTypeObj` InterpreterParts.h:206 | `classes_` by name |
| `plainNewClass`, `plainAccessorClass` Builtins.cpp:6010, 6031 | user-class plainness, G-keyed |
| `opShadows`/`opDeclared`/`kernelOpFree` Codegen.cpp:653, 657, 6218 | emit-time operator declarations |
| `builtinExtMethod` Builtins.cpp:6737 | the X lookup itself |

## 7. How many places a new channel would touch

Roughly 90 hand-written guard expressions sit at shortcut sites: about 30 for methods (M and E rows, counting the per-arm sub-guards), about 40 for operators, about 20 in the tiers. Supporting counts from grep:

- `builtinExt_.empty()`: 19 lines in 6 files (18 guards). About 25 further method shortcuts check it nowhere.
- `haveCustomHows_.load`: 10 lines in 5 files.
- Operator shadow predicates (`lexShadowPossible`, `boundInfixPossible`, `binaryShadowMaybe`, `userInfixOverCore`, `metaInfixUser`, `opShadowed`/`opShadows`/`opDeclared`): about 83 call lines.
- `g_userPrefixShadow.load`: 8. `anyRevSwitch_`: 19. `!classes_.count(`: 77 lines in 11 files.
- Value-tag tests are the long tail: `hashKind.empty()` on 401 lines, `enumName().empty()` on 242, `enumType().empty()` on 131, with only 69 lines testing hashKind and enumName together.

A new global channel (like X) means about 45 method-side edits plus the three `builtinExt_` consult points; a new per-value tag means auditing several hundred tag tests.

## Unverified suspicions

- SiteCache.cpp method entry holds a raw `Value*` that could dangle if a method is erased without a `g_symbolGen` bump.
- `InterpreterCore.cpp:23299` sets `valueSmartmatch_` without the Drop guard the `~` arm has at 23767.
- Jit.cpp checks operator shadowing once per site (`opsChecked`) and never again; no program was found that exposes it.
- The `@n».abs` kernel and `@m[$i;$j]` shaped lane make no race calls.
- Cnp prefix `+^` uses `~v.toInt()` on objects and big Ints.
- IntKernel `when` against an augmented `ACCEPTS`, and `anyRevSwitch_` for class-less loops.
