# Plan: fix the class, not the case

*Written 2026-11-27, before any code. It follows from
[`findings/LOCAL-FIXES-2026-11-27.md`](../findings/LOCAL-FIXES-2026-11-27.md):
34 of 40 recent issue fixes leave a neighbour of the fixed case wrong, 272 of
820 probes of a shadowed built-in name diverge from Rakudo, and about 90
shortcuts each carry a hand-written guard.*

**Status: phase 0 is built (2026-11-28), except its CI step, and so is phase 1
(the shortcut guards, method side and operator side), except the compiled
tiers' twins, and phase 2 (user code is asked first, the path
methods included), and phase 3 (a setting type's name that the program binds is read from the
scope), except for modules and packages of such names; see the "built" sections below. Phase 4's table is done: all six rows (itemization, the Proxy, the lazy
source, a term or an operator, regex source, the routine is declared) are
built, with the classes they turned up (holes, stored Nils, a pointy
block's variable, a modifier loop written as a `map`, a type's name read as
a routine). Its opt-out list is done too: all four items (Seq streaming and
the drain cap; handle readers; `Type(args)`; trait arguments) are built.
Phase 5: the sibling probes run compiled (`--tier=exe`,
`--tier=exe-O`) with a baseline each, what `--exe` cannot honour it
refuses, and compiled code calls the interpreter's array composer, array
store and contextualizers, and the operators and smartmatch, a pointy
block's variable and a map's readers, `start` and `return`, a scalar read
as a list, a CStruct, adverbs, a call's arguments, return types, lazy
keys, a type's name and a qualified `&` name, what `use fatal` throws, a
proto, a store into a held container, a Pair's value and a scalar of any
kind as a list, an import that meets the program, a loop that reads its
source as it goes, an in-place hyper, a reader that writes through a list
of an Array's elements, grep's answer as such a list, a reader over bare values,
a name bound to a value, a store into a shaped array and a multi rule's
candidates agree or are refused; the gate runs `--jit` and `--cnp` too,
with their shortcuts asking what the interpreter asks. Phase 5 is done
(2026-12-05): no probe differs under any tier (1,957 run compiled, 4,720
under `--jit` and `--cnp`), and every tier's known list is empty. Phase 6,
the backlog, is under way: a `return` outside every routine is an error a
`try` catches (2026-12-05), and a control word that leaves a thread's code,
or a `proceed` with no `when`, is X::ControlFlow (2026-12-08). The compiled
lists had 12 entries again by 2026-12-10, from fixes made since, and 11 of
them are gone. A `succeed` ends the block that has the `when`, as in Rakudo,
and is X::ControlFlow with none (2026-12-11). What is left, with its order, is in [TODO.md](TODO.md)
sections 2 and 3. One decision is open, and one was taken as recommended without
being asked; see the last section.**

**The number a stranger can re-measure:**

```bash
mkdir /tmp/shadow && cp docs/dev/findings/local-fixes-2026-11-27/shadow/{gen.raku,run.sh,tally.pl} /tmp/shadow && cd /tmp/shadow
rakudo gen.raku && RAKUPP=/abs/path/build/rakupp RAKUDO=/abs/path/rakudo ./run.sh
# 2026-11-27: same 533  diverge 272  rakudo-refuses 15
```

## What this plan is for

The findings name five structural causes. Each makes the narrow fix the easy
one to write. The plan removes them in the order of cost, cheapest first, and
adds a gate at the start so that the habit cannot return while the rest is
being done.

It is not a conformance campaign. The 45 unrelated divergences the audits
found, and the neighbours of the 34 fixes, are a backlog (phase 6). The phases
before it change how fixes get written.

| phase | cause it removes | size | risk |
|---|---|---|---|
| 0. The sibling gate and the rule | the process | small | none (tests and docs) |
| 1. One guard vocabulary | 3: hand-written guards | medium | performance of the hot shortcuts |
| 2. User code is asked first | 2: built-in arms pre-empt | medium | performance of object method calls |
| 3. A type is more than its name | 1: types are names | large | wide; every name comparison |
| 4. Properties, and opt-out | 4 and 5: shape tests, opt-in | ongoing | per conversion |
| 5. Tiers agree or refuse | tiers | medium | `--exe` builds |
| 6. The backlog | — | ongoing | — |

Phases 1 and 2 are independent of each other. Phase 3 needs phase 0's gate and
is easier after phase 2. Phase 4 is a rule plus a list, done as the code is
touched.

## Phase 0 — the sibling gate and the rule

Nothing in the engine changes. Two things are added.

**A gate: `t/siblings/`.** The probe kits from the findings become a suite.

- Each probe file is a family: a fixed case and its neighbours along the axes
  (spelling, method family, declarator, type, argument shape, quote kind).
- Expected output is Rakudo's, generated once by a script and committed, as
  `findings/corpus-diff/` does. CI needs no Rakudo.
- A baseline file lists the probes that diverge today. The gate fails when a
  probe not on the list diverges, and when a listed probe starts to agree
  without being removed. The list only shrinks.
- Seeds: the 820 shadowing probes, the 1,169 sibling probes, the 22 shortcut
  programs.
- The generator stays: `shadow/gen.raku` is 50 lines and adding a type or a
  declarator to it is one word.

**A rule for an issue fix.** Written as `docs/dev/FIXING.md`, listed in the dev index's Process section beside
[`RELEASING.md`](../RELEASING.md), and into the instructions a coding session
starts from:

1. Before writing the fix, name the class: one sentence of the form "a user's
   method beats a built-in arm of the same name", not "`Buf.new` on a user
   class".
2. Write the sibling probes first, along every axis in the table that applies,
   and run them against Rakudo. They go into `t/siblings/`.
3. Fix at the place all the siblings pass through. If the fix is a new
   condition next to a shared routine (a name list, a node-kind test), say in
   the commit message why the shared routine could not take it.
4. Siblings that still diverge go on the baseline with the commit, on purpose,
   not by omission.
5. A comment on a new arm states what must stay true for the arm to be right.
   The issue number and the module that prompted it go in the commit message.

**Done when:** the gate is listed with the other separate gates in `t/README.md`,
runs in CI, and the baseline is committed.

### Phase 0 — built 2026-11-28

- `t/siblings/run.raku` is the gate: 2,049 probes in 43 families, 1,219 agree,
  827 are listed in `t/siblings/known.txt`, 3 have no stable answer from
  Rakudo. About 13 s with eight workers; three runs in a row gave the same
  827.
- It compares stdout, the exit status and the type of the exception (both
  engines run with `RAKU_EXCEPTIONS_HANDLER=JSON`). It fails on an unlisted
  divergence, on a listed probe that now agrees, on a listed probe that no
  longer exists and on a probe with no reference. All four were exercised.
- The families: ten generated `shadow-*` ones (`t/siblings/gen/shadow.raku`),
  thirty-two from the two sibling audits, one of shortcut programs.
- Under the gate's comparison the shadowing matrix diverges on 277 of 820
  probes. The findings counted 272 plus 15 that Rakudo refuses to compile,
  with a looser comparison that also saw error wording.
- [`FIXING.md`](../FIXING.md) is the rule; it is in the dev index's Process
  section, `t/README.md` lists the gate, and `RELEASING.md` has it as gate 2a.
- **Not done: CI.** The references come from macOS arm64. A few probes print
  what the platform is (`$*KERNEL`, native sizes), and the `start` probes have
  not run on a loaded runner. Next step: run the gate once on Linux, move what
  differs into a platform-keyed skip, then add the step to `release.yml`.
- Left out of the gate: `.pick(*)` on a 1,200,000-element Seq, which does not
  finish in 30 s here (200,000 elements take 4.5 s, so it is quadratic). It
  belongs in phase 6.

## Phase 1 — one guard vocabulary

Today each shortcut lists the override channels it thought of. After this
phase a shortcut states which channels it may ignore, and why.

**Design.**

- A header, `src/Pristine.h`, owns the list of channels as bits: added method,
  user metaobject, shadowed name, alias, race detector, value tag, cold block,
  user operator, value smartmatch, wrapped sub, bound type name, revision
  switch.
- One word, `g_userTouched`, holds the global channels that are armed. Arming
  happens where each flag is set today (`builtinExt_` insert, `haveCustomHows_`
  store, `g_lexShadowMask`, …). A shortcut's global test becomes one load and
  one mask.
- Two predicates: `pristineType(v, waive)` for a type object and
  `pristineValue(v, waive)` for a value. **The default is every channel.** A
  site passes the channels it waives, with a comment giving the reason:
  `pristineValue(inv, Waive::Hows /* a plain Str has no metaobject */)`.
- The file-static helpers that approximate this today fold into it:
  `typeMemoType`, `rtQueryPlain`, `rtPlainStr`, `plainIntArg`,
  `plainWordValue`, `plainIntSlotValue` and the rest of the list in the
  shortcut report, section 6.
- A lint in the line-budget style: a raw `builtinExt_.empty()`,
  `haveCustomHows_.load` or `lexShadowPossible` outside `Pristine.h` fails.

**What it fixes directly:** the 16 interpreter divergences of the shortcut
report (curry ignoring a user `infix:<+>`, the big-Int index, `[+]` of
Durations, the enum arm of `==`, `prefix:<->`, the race reads of `.join` and
`@a[expr]`, and the rest). They are the phase's tests.

**Two arming bugs to fix on the way**, both from the report's section 4: a
broad-typed user candidate (`multi sub infix:<+>(Cool, Cool)`) never arms
`g_lexShadowMask`, and `my &prefix:<->` does not arm `g_userPrefixShadow`.

**Gates.** Roast, `t/run.raku`, `t/exe/parity.raku`, `t/jit`. Performance: the
shortcuts exist for speed, so `run-bench` before and after, with the order
swapped once (the first command of a round wins about 0.6%). One load and a
mask should be no slower than the three to twelve tests it replaces.

**Done when:** the lint passes, the 16 programs agree with Rakudo, and no
benchmark moves beyond noise.

### Phase 1a — built 2026-11-28: the method side

The design changed in one respect when it met the code. The operator filters
(`g_lexShadowMask`, `g_boundInfixMask`) are per spelling on purpose: as a
single flag, one program's `infix:<tops>` made every `+` 2.4x slower. They
stay as they are. What `src/Pristine.h` owns is the three channels that are
global to a program.

- **`g_userTouched`**, one word: `Touch::Ext` (a method added to a built-in
  type or wrapped), `Touch::Hows` (a user metaobject), `Touch::Race` (the
  detector is on). Armed where each is first used, never cleared.
- **`pristine()`** asks all three. **`pristineBut(waiver)`** names what a
  shortcut may ignore: `Touch::PlainValue` (a plain core value has no
  metaobject of its own) or `Touch::Reports` (it reports its own reads and
  writes, or touches no container). `touched(Touch::Ext)` is for code that is
  not a shortcut.
- **`Interpreter::extMethodsFor(type)`** is the one way to add a method to a
  built-in type, and arms `Touch::Ext`.
- **`Interpreter::coreNameTaken(name)`** is the one test for "a user class,
  subset, alias or package has this core type's name". `typeMatchMemo` and
  `isaMemo` asked about two of the four.
- Every `builtinExt_.empty()` is gone (19 lines in 6 files), and
  `tools/source-helpers/guards.raku`, run by `t/run.raku`, keeps it gone.
- The line the audit started from, `MethodCallEntry.cpp:143`, went from
  twelve conditions to
  `typeMemoType(inv) && pristine() && !coreNameTaken(inv.s)`.

What that fixed, each a probe in `t/siblings/families/shortcut-guards.txt`:

| shortcut | was | now |
|---|---|---|
| packed `.elems`, `.end`, `.push` | asked nothing about added methods | `pristineBut(PlainValue)` |
| `.join(Str)` | did not report its read; `--detect-races` missed it | reports, like `.elems` |
| `` | the same | reports, like `` |
| the `-O` helpers `rtMElems`, `rtMPush` | answered under the race detector | stand aside (by construction; no race-enabled native build was run) |
| `%h.values.map`, `.name`, `Pair.freeze`, `.Str` on an undefined value | ignored an added or wrapped method | ask |
| `write-*` on a type object | took any class named `buf…N` | not a user class |
| `Any.push`, `Array:U.push`, `.append`, `.unshift` | took a user class named `Array` | not a user class |
| `.subst-mutate` | took an object with its own method | an object answers itself |
| `Set(…)`, `Array(…)`, `Int(…)` | ran the core coercer for a user class of the name | the class's `CALL-ME` answers |
| `` with a big Int | read `.i`, answered element 0 | takes the general path |

Ten probes came off `known.txt`, and nine of the fifteen siblings written
before the fix agree.

Left on the list on purpose:

- A big Int index should die ("Cannot unbox 71 bit wide bigint"); the general
  path answers `Any`. A class of its own: an Int that does not fit a native
  int is not an index, for reads, writes and slices.
- A wrapped method of a native array is ignored on every path.
- `A.^find_method("x").wrap(…)` on a generated accessor: there is no method
  for the wrap to go on. A feature, not a guard.

**Gates on the finished binary (2026-11-28).** Roast 1,425 of 1,425 files;
`t/run.raku` 2,425 of 2,425; `t/siblings` 0 new; `t/race-detect` 138 of 138
with two cases added (`.join` and a computed index); eleven kernels over the
converted shortcuts timed against the previous binary, all within noise.
`perf-guard` flags `junctionwide` at 17% over the v5.11 baseline; both
binaries run it in the same 23 ms, so it predates this work. `t/exe/parity`
reports two real differences that the previous source has too:
`array-composer-spreads-returned-hash.raku` and
`list-of-undefined-scalar.raku` pass interpreted and fail compiled, because
their fixes (78bb0a72, fe5df52a) were made in the interpreter only.

### Phase 1b — built 2026-11-28: the operator side

Forty-one sibling probes first, forty-seven by the end (`t/siblings/families/operator-shortcuts.txt`);
26 diverged. Each fix went into the routine the siblings share.

| what | was | now |
|---|---|---|
| the curry `* + *`, `* - 1`, `* ~ *` | ran `applyArith` on its two values | runs what `l op r` written out runs (`applyUniOp`): a user multi over an object or enum operand answers |
| an enum operand and a user multi | the fast shape always answered with the built-in; the long path always called the user's | weighed against the built-in's own candidate, in one routine (`userInfixForOperands`): with `multi infix:<==>(Color, Cool)`, `Green == "1"` is the user's and `Green == 1` the built-in's, as in Rakudo |
| `my &prefix:<-> = -> $x {…}` | not noticed: the flag was armed only by a value that was already code at declaration | armed at declaration, as a lexical infix is |
| `[+]`, `Z+`, `X+`, `»+«` over Durations and Instants | a `Rat` | a `Duration` or `Instant`: `applyBinOp` tags its result as `evalBinary` does |
| `multi infix:<+>(Cool, Cool)` and `1 + "2"` | never asked: broad types were taken to lose to every built-in candidate | asked: mixed core operands meet the built-in at `(Any, Any)`, which `Cool` is narrower than. `1 + 2` is still the built-in's |

The enum row is the instructive one. The first fix made the fast shape agree
with the long path, and two probes that had passed began to fail: the long
path was wrong the other way. Both were replaced by the weighing that
`userInfixOverCoreOf` already did for two core operands.

Six more probes came off `known.txt`; 44 of the 47 new ones agree.

`t/run.raku` caught one more case after that: with `multi infix:<+>(Order,
Order)`, `Less + More` had become the built-in's. The type table does not
know the built-in enum `Order` as an Int, so the weighing called the
candidate broader. A parameter typed with the operand's own enum is now the
narrower one by definition. Six probes for built-in enums were added before
that fix (`core-enum-*`, `bool-user-infix`).

Left on the list on purpose: a user `postfix:<++>`, `postfix:<-->` or
`prefix:<++>` sub is ignored on every path. A missing feature, not a guard.

**Cost.** A program that declares a core operator over two broad scalar types
(`Any`, `Mu`, `Cool`, `Numeric`, `Real`, `Rational`, `Stringy`) now sends that
operator through the weighing everywhere, as one that declares it over `Int`
always did. Interpreted operator loops with no such declaration time the same
as before (−0.5%, −0.1%, 0.0% on three kernels); the curry keeps its old path
for operands with no cold block.

**Gates on the finished binary (2026-11-28).** Roast 1,425 of 1,425 files;
`t/run.raku` 2,425 of 2,425; `t/siblings` 0 new, 820 listed; `t/race-detect`
138 of 138. `t/exe/parity` and `t/jit` were run on the build before the
`Order` fix and showed what they showed after phase 1a: the two
interpreter-only fixes, measured numbers, and the recorded JIT baseline.

**Not done.** The compiled tiers' twins of these shortcuts (cnp `.elems`
and prefix `~`, Codegen's `rtAdd…` on an object with a user `.Str`, the
unboxed lanes on an allomorph). They are phase 5's.

## Phase 2 — user code is asked first

One rule at the top of the method call: **if the invocant's class is declared
by the user, or has a user-declared ancestor, its method resolution order
answers before any built-in arm.** Built-in arms are reached only for a core
type, or by falling through to a core parent.

- The rule covers instances and type objects. Today only instances get it
  (`tryOwn`), with `new`, `perl` and `Stringy` excepted by name.
- `FALLBACK` and `handles *` belong to the user class and are asked before the
  path-method guard and every other name list.
- A wrapped method or accessor is the user's method.
- The path methods (`add`, `parent`, `dirname`, …) answer for a `Str` and an
  `IO::Path`. The `kPathOnly` name list with its per-kind switch goes; the
  test is the invocant's type.
- The `!classes_.count(…)` tests (77 lines in 11 files) become
  unreachable for user classes and are removed as the arms are touched.

**What it fixes:** the eight type-object methods that lose to a built-in arm,
`FALLBACK` and `handles *` pre-emption, the wrapped accessor, `subst-mutate`,
`write-x`, `CALL-ME` on a class named `Set`, `(1..3).add('x')`.

**Risk.** `methodCallOwn` moved ahead of the ladder for objects for a measured
reason (the comment at `Builtins.cpp` ~6690: unwinding through the large
frame). The extension to type objects must keep that. `MethodCallPart2.cpp` is
close to its line ceiling; this phase removes lines from it.

**Done when:** the `meth` rows of the shadowing matrix are 0 of 150, and the
`FALLBACK`/`handles`/wrap probes agree.

### Phase 2 — built 2026-11-28

Forty-six sibling probes first (`t/siblings/families/user-class-first.txt`),
on top of the generated `shadow-type-methods` family and `path-methods`.

- **A user class's type object answers its own methods first**
  (`Interpreter::methodCallOwnType`, asked at the top of `methodCallInner`
  where an instance already was). `Buf.allocate`, `Date.today`, `Promise.in`,
  `Promise.start`, `Supply.from-list` and `Supply.interval` on a user class of
  the name now run the user's method: `shadow-type-methods` is 0 of 150.
  The same step fixes a method reached through a variable, a quoted name,
  `.?`, a multi, a role and a parent, and a class method named like a
  metamodel call (`C.mro`, `C.methods`, `C.ver`, `C.can`), which had answered
  the metamodel's.
- **`.^mro` is never the class's own `method mro`.** A meta call is forwarded
  to the type object under its bare name; that forward now skips the class's
  own methods. Without it the first change made `C.^mro` call the user's
  `mro`: a probe written for the purpose caught it.
- **The path-method guard hands an object to its class.** `C.new.add("x")`,
  `.parent`, `.basename` raised X::Method::NotFound before `handles *` or a
  `FALLBACK` was asked. An object now goes to `catchAllDelegation` and then
  `methodCallUnresolved`, the routine every other miss ends in; a user class's
  type object likewise. `dir` and `contents` joined the guard: `C.new.dir`
  listed the directory named by the object's gist.
- A side effect worth having: a class-method call on a user class no longer
  walks the built-in ladder. `Foo.make($x)` in a loop is 45% faster; calls on
  core type objects time the same.

17 probes came off `known.txt`; 44 of the 46 new ones agree.

`t/exe/parity` caught one more case after the commit: a grammar that
overrides `parse` and calls `nextwith` failed compiled ("nextwith is not in
the dynamic scope of a dispatcher"). The built-in `parse` is no method in the
class chain; the ladder's grammar arm is what makes it the next candidate.
`methodCallOwnType` leaves `parse`, `subparse` and `parsefile` of a grammar
to that arm. Four probes were added (`grammar-*`,
`type-method-nextsame-to-core`); one stays listed: `callsame` from
`MyDate.today` answers a `Date`, not a `MyDate`, as it did before.

Not done, and why:

- **The path methods** were done next: "Phase 2, the path methods", below.
- **`"a/b".basename` answers `b`.** Rakudo refuses it. A Str is accepted as a
  path here on purpose; listed, not changed.
- **`has Str $.s handles Str`** (delegation by type) and
  **`.wrap` on a generated accessor** are missing features.
- **The `!classes_.count(…)` tests in the ladder** are now unreachable for a
  user class's own methods, and are still there. They go as arms are touched.

### Phase 2, the path methods — built 2026-11-28

The arms for `add`, `parent`, `basename` and the rest test the method name
and stringify whatever reaches them. The guard in front listed the kinds of
value to refuse, so every kind not on the list was a path: `(1..3).add("x")`
was `"1 2 3/x".IO`, `Date.new(…).parent` a directory, `v1.2.basename` a
file name, and `42.modified` looked for a file called 42.

The plan was to move the arms under one test of the invocant, about a
thousand lines. The same effect needed twenty: the guard's test was
inverted. `pathlessValue(v, m)` now says what CAN be a path (an IO::Path, a
Str or allomorph, an object with an IO:: class in its chain) and everything
else is refused, with the three names another type owns kept for it:
`Version.parts`, a Buf's `contents`, `BagHash.add`. A handle is no path and
keeps its `open`. The timestamp names, `dir`, `contents`, `SPEC` and `CWD`
joined the guarded names; they had no guard for any kind.

The measurement came first: `t/siblings/gen/path-kinds.raku` generates one
probe a kind, 41 kinds, each listing which of 40 IO::Path method names the
value has. Rakudo's answer is one line: only an IO::Path has them, plus the
few another type owns. Before the change no kind agreed (the timestamp names
answered for every value); 37 of 41 agree now. `IO::Path.inode` and `.dev`
were missing and are added, from the stat `mode` already makes.

Still listed:

- **A Str is a path** (`"a/b".basename`), by the earlier decision.
- **`IO::Path.contents`** exists here and not in Rakudo.
- **`.rw` of a Block and a Regex** is Routine's, another matter.

The matrix probe that found the path cells (18 kinds of value, 52 method
names) had 114 cells where we answer and Rakudo has no such method. 65 were
the path names. The other 49 were two more groups of arms that answer by
name, done next.

### Phase 2, Cool's methods and `succ`/`pred` — built 2026-11-28

The arm for `chars`, `uc` or `sqrt` turns whatever reaches it into a string
or a number. That is right for a Cool value and wrong for the rest:
`(a => 1).uc` was `"A\t1"`, `set(1).chars` 1, `{ 1 }.lines` a Seq,
`Any.uc` an empty string, and `(1, 2).succ` 3.

Measured first, as the path names were: `t/siblings/gen/cool-kinds.raku`
writes one probe a kind, 40 kinds, each listing which of 25 names it has
(Cool's string and number methods, `succ`, `pred`). Thirteen kinds agreed.
The ones that did not were always the same eighteen, the kinds that are not
Cool.

One test, ahead of the ladder (`Interpreter::typeLacksMethod`, asked in
`methodCallInner`):

- **Which names** comes from a table the engine already had for `.can`:
  Rakudo's own list of Cool's methods beyond Any's. No new list of names.
- **Which values**: the kinds that are not Cool (a Pair, a Regex, code, a
  QuantHash, a Date, a Version, a Capture, a Promise, a Channel, a Supply, an
  exception, `Any` itself). A name the kind owns stays its own, again from
  the table where it has the kind (a Supply's `lines`) and by name for two
  that it does not (a Date's `IO` and `succ`).
- **`succ` and `pred`** are refused for those kinds and for the Cool ones
  that do not count: a List, an Array, a Hash, a Range, a Match.
- The table is trusted only for these names. As a general "does this type
  have this method" it has gaps (`Code` lists no `name`), so the test does
  not ask it that.

38 of the 40 kinds agree now. The matrix is at 2 cells of 114: `.rw` of a
Block and of a Regex. The two kinds left: `Int.IO` and `Str.IO` on the type
objects, where Rakudo has the method and refuses the invocant another way.

Cost: a method call on a Pair, a Block or a QuantHash asks one hash set
first. A loop of such calls measures 2.5% slower; calls on other values are
unchanged.

## Phase 3 — a type is more than its name

The large one. 167 arms compare a type's name to a string, and the plan does
not rewrite them.

**Design: a colliding user type gets its own registry name.** The chain keeps
asking `inv.s == "Int"`; the answer is true only for the core type.

- When a declaration binds a name that is a core type's (`class Int`,
  `my class Int`, `constant Int = …`, `subset Int`, an enum value `Int`,
  `package Int`), the user type is registered under a distinct internal name
  and the source name is bound lexically to it.
- A type name is resolved once, where the name is evaluated or a declaration
  reads it, through the lexical scope. `lexicalTypeName` already does this for
  imports and constants at eleven call sites; it moves to the one place every
  name passes through. `g_boundTypeMask` already says whether any scope bound
  a core name, so a program that never does pays one load.
- `.^name`, `.raku`, `.gist` and error messages print the source name.
- `::('Int')`, `EVAL` and a module that exports such a type resolve through
  the same lexical lookup.
- `Int(42)` with a user `sub Int` in scope is a coercion: a parser rule,
  separate and small.

The alternative is a type id in `Value` and a rewrite of the name comparisons.
It is cleaner and much larger, and it touches the `Value` layout, which has a
32-byte floor. It can follow later if the registry-name scheme proves leaky.

**What it fixes:** the `isa`, `~~`, `===`, signature, multi and inner-scope
rows of the shadowing matrix, the `constant` and `enum` rows, and the latent
`pkgKind_`/`classAliases_` gaps in `typeMatchMemo` and `isaMemo`, which then
need no name-shadow channel at all.

**Order inside the phase:** `class` and `my class` first (157 of the 272 divergences, with the
scope row), then `constant`, then enum values, then
`subset`/`role`/`package`.

**Done when:** the shadowing matrix diverges only where the baseline says a
row is out of scope, with a reason.

### Phase 3a — built 2026-11-28: `class` and `my class`

The registry-name route, for a class. It needed less new machinery than
planned, because three pieces were already there: a class declaration binds
its source name lexically to whatever key it registered under; a class
record can carry a name to print that differs from its key (role puns use
it); and `resolveClassAlias` is the one place most class lookups by name pass
through.

- **The key.** A top-level class whose name is a core type's (`class Int`,
  `my class Str`) is registered as the name plus one marker byte
  (`Interpreter::kOwnTypeMark`) and prints as the plain name
  (`ClassInfo::shownName`). Which names: the types Rakudo's setting declares
  (`settingTypeName`, an explicit list), where the setting's lexical symbol is
  found ahead of a GLOBAL class. Not `isKnownTypeName`: that passes every
  `X::…` and `IO::…`, which Roast found (six files), and names the engine
  merely knows, like `Nd`, which `t/run.raku` found: a class of such a name
  is an ordinary one, reached by name from any unit that loads it.
- **`CORE::Int $x` stays the setting's type** whatever the scope made of
  the name (`kSettingTypeScope`). `t/run.raku` found that too, on a module
  with its own `DateTime` beside `CORE::DateTime` candidates.
- **The name, read lexically.** `Interpreter::ownNamesake(name, scope)`
  answers the class's key where its declaration is in scope, and null where
  the name is the core type's. It is asked in a handful of shared routines,
  behind one flag, so a program that never takes a core name pays one load:
  the bare term (`Int`, `Int:D`), `classAliasOf`, `typeOrSubsetMatches`,
  `rtTypeMatch`, `typedDefault`, a declaration's type object, the coercer
  call, and a parameter's type as the scope its routine was DECLARED in
  reads it (`paramTypeFor`, `TypeScopeGuard`).
- **The core name, untouched.** `inv.s == "Int"` in the ladder is now true
  only for the core type, which is the point: none of the 167 arms changed.
- **Speed paths that read a name as the core type stand aside**: a routine
  that names a taken type is not lean (`plainSubShape`), its return type has
  no shortcut, and the integer kernel is not entered in a program where any
  core name was taken.
- A class inside a package had its own key already (`M::Int`); its bare name
  inside the package now asks the scope too, so `Int.z` there is the
  package's class. That was wrong before this work.

What it fixed: 141 probes off `known.txt` (shadow-class 140 → 20,
shadow-scope 22 → 2), and all 37 of the new `own-namesake` family, written
after the first build and before the rest: typed variables, arrays and
attributes, return types, smileys, named parameters, `when`, subsets,
inheritance, roles, a closure that leaves its scope, the core type still
working and reachable as `CORE::Int`, and what prints.

Still listed in the two families, and why:

- **Ten `sig` probes** (`sub f(Int $x); f(5)`): Rakudo refuses at compile
  time ("will never work"). We refuse at run time, which prints differently.
- **`Mu`, `Nil`, `Junction`, `Whatever`**: a class of those names meets
  special terms and autothreading; not attempted.

Not done:

- **The other declarators** were phase 3b, below.
- **Classes are declared when their statement runs, not at compile time.** A
  mainline `my Int $x` is created with the core type when the unit starts and
  retyped when its own statement runs after the class's. Hoisting class
  declarations would remove the retyping; it is a change of its own.
- **Messages** built outside `makeTypedEx` can still show the marker byte. It
  is one invisible character; three common ones are cleaned by name.
- **The compiled tiers** (`--exe`, `--cnp`, `--jit`) do not know about it.

### Phase 3b — built 2026-11-28: constants, enum values, subsets, and `Int(42)`

Phase 3a asked the scope about a name only when a class had taken it. The
other declarators needed the same question, so the trigger moved to where
every name is bound.

- **Any binding of a setting type's name is noticed.** `noteNameBound`, which
  every scope insert already calls, now looks at names of two characters and
  up (it skipped anything under four, so `Int`, `Str` and `Mu` were never
  seen), and sets a bit for the name in `g_takenSettingNames`: one word, a bit
  a type, armed and read without a lock. The set of names a class took
  (`ownNamesakes_`) is gone.
- **A constant, a sigilless name, an enum value**: the bare term reads the
  scope once the name's bit is set, so `my constant Int = Version; Int.new`
  builds a Version and `enum E <Red Int>; Int.value` is 1. `ownNamesake` now
  answers any type the scope bound the name to, not only a class, so a
  parameter or a variable typed `Int` follows a constant as well. A constant
  whose initializer names itself (`my constant Str = Str`) reads the core
  type: its own slot is still empty.
- **A subset** at the top level whose name is a setting type's is registered
  under its own key, as a class is, and bound in its scope. `{ my subset Int
  of Str }` used to change `Int` for the rest of the program.
- **`Int(42)` is the coercion** whatever `sub Int` the program declares, as
  Rakudo ranks it for every type tried (`settingTypeOutranksRoutine`); the
  static call check stands aside for such a name. `&Int(42)` still reaches
  the sub. This reverses a decision the code recorded: a user routine named
  like a built-in had always won here.
- **The integer kernel and the lean call** stand aside only when one of the
  names they read as core types is bound (`kernelTypeNameTaken`: Int, Num,
  Str, Bool, Rat and kin), not for any setting name.

81 probes came off `known.txt` (constant 26 → 1, enum 27 → 1, `Int(42)` 38 →
13, subset 4 → 1), and 25 of the 29 new ones in `bound-type-names` agree.

Still listed, and why:

- **Thirteen `Type(42)` probes** now reach the coercion and differ in what
  the coercion does (`Date(42)`, `Hash(42)`, `Supply(42)`). That is the
  `coercer-calls` family's class, not this one.
- **A `module` or `package` named like a type**: `5 ~~ Int` is still True.
  Their names are also the prefix of every qualified name inside them, so a
  key of their own is a larger change.
- **`Int 42` without parentheses** calls the sub; Rakudo refuses it.
- **`subset Int of Str; sub f(Int $x); f(5)`** is refused at run time, where
  Rakudo refuses at compile time, like the ten `sig` probes above.

## Phase 4 — properties, and opt-out

Not one change. A rule for new fixes (phase 0, step 3) and two lists of
existing code to convert when it is next touched.

**Shape tests to turn into properties.** Each starts with a question the audit
did not answer: does the value carry the property today?

| property | shape tests that stand in for it | first step |
|---|---|---|
| the value arrives itemized | array-literal node kinds (`78bb0a72`), the `@$x` arm (`fe5df52a`), `my @b = $x` | find out whether a returned container keeps its item flag through a call |
| the value is a Proxy, fetched once at binding | `kind == Call \|\| MethodCall` (`a10df015`) | one fetch point in binding, for `=`, parameters, `for`, `with` |
| the source is lazy | a literal Range with one `.map` (`41e0b608`) | `for` asks the iterator, whatever built it |
| the token is an infix; the term is a literal | six words and a list of literal kinds (`06212d97`) | the operator table and the term parser answer |
| this is regex source | five characters on the literal path (`d3059bf5`) | the check moves into the regex parser that `token`, `s///` and `<?before>` share |
| the routine is declared | "plain statements only" (`a9c5615f`, `1a5145f1`, `72e3db13`) | the `-c` check walks every block |

**Opt-in to turn into opt-out.** The shared mechanism becomes the default and
a member that cannot use it says so.

- Seq streaming and the 1,000,000 drain cap: every producer and consumer
  streams and reads to the end; the helper that keeps the cap for a running
  gather is the exception, named.
- Handle readers: a reader is lazy unless it is marked eager.
- `Type(args)` coercion: one rule for every type, with the type's own
  constructor as the fallback.
- Trait arguments: one parser for `is name<…>`, `is name[…]`, `is name(…)`
  used by every declarator.

**Done when:** each row has either been converted or has a note in this file
saying why not.

### Phase 4, itemization — built 2026-11-28

The first row of the table. Its question had an answer: **yes, the value
carries the flag.** A `$` variable's store, an element read (`itemizeElem`)
and `$(…)` set `itemized`; an `@` variable, a call and a literal do not. The
shape tests were standing in for a property that was already there. Three
routines changed, each one the shared one.

- **The array composer.** `[X]` decided by the node kind of X, kind by kind,
  and a wrapper it had no arm for fell to a default. Every way of writing the
  argument that only hands a value on (`do X`, `(X)`, `c ?? X !! Y`,
  `X || Y`, `X // Y`, `try X`, a block, an `if`) now reads the flag:
  `[do @g]` is what `[@g]` is and `[do $a]` what `[$a]` is. The arms for a
  variable, an index, a call and a literal stay, as their comments say why.
  A junction is no list under any wrapper (`[1|2]` is one element).
  `array-composer-sources`, 38 kinds of source under 11 wrappers, agrees in
  full; Rakudo's answer never depends on the wrapper.
- **List assignment.** `coerceArray` dropped an undefined value: `my @b = $u`
  was `[]`, and so was `@b = %h<missing>` or `@b = @a[9]`. An undefined value
  is one element, as any scalar is. The rule is in `coerceArray` itself. One
  of its 25 callers wanted the old answer and now says so: `my (:@a) := %h`
  where `%h` has no `a` binds an empty array (Cro's router classifies a
  signature's parameters this way; `t/run.raku` caught it).
  `undefined-item-sources`, 20 sources under 9 forms, agrees in full.
- **Filling an attribute is the assignment its sigil makes.**
  `coerceToSigil`, which `C.new(a => X)` and `has @.a = X` go through, had
  its own copy of the rules, and the copy had drifted: a `%` attribute
  dropped whatever was not a Pair (`h => (1, 2)` gave `{}`, a lone value was
  not refused), kept a Set or a Map as it was, and SHARED the caller's hash,
  so `%!h<k> = 1` inside the class wrote to the caller's variable. It now
  calls `coerceArrayTake` and `coerceHash`, the routines `my @a = X` and
  `my %h = X` use, and says nothing of its own. `has %.b is Bag` takes its
  values as `my %b is Bag = …` does. `attribute-store-sources`, 29 kinds of
  value under 4 forms and 2 sigils: 9 agreed before, all 29 now.

13 probes came off `known.txt` (`array-literal-spread` 9 → 3, `undef-in-list`
24 → 17).

**Found here: a stored undefined value read as a hole.** The next section.

Still listed, and why:

- **`array-literal-spread`**: `[%h || 0]` and kin, where the operand is a
  hash variable under a wrapper; `[@a».foo]` and `[@a.map(…)]` under the
  same wrappers. The hash and the hyper arms still key on the node.
- **`undef-in-list`**: the 17 left are other classes filed under this name:
  seven are `"$Foo::S"` interpolation, three are `@$x` on Mu or a Failure,
  the rest `$x[*]` on an undefined scalar and one warning's position.
- **`has %.s is Set` given a value** holds the Set; Rakudo 2026.09 answers
  `set()`, which reads as its own bug.
- **A typed `@` attribute given a list with a Nil in it** (`has Int @.a`,
  `a => (Nil, 1)`) is refused; Rakudo stores the element type.
- **`--exe`** has the assignment and the attribute store, which it shares
  with the interpreter, and not the composer: `[do @g]` is one element when
  compiled. `Codegen.cpp` has its own copy of the composer's arms; phase 5.

Cost: constructing an object with an `@` and a `%` attribute from the
caller's containers, 0.22 s → 0.23 s for 300,000 (the hash is copied now); a
loop of composers and array assignments, 27.20 → 27.24 billion instructions.

### Phase 4, the hole — built 2026-11-28

The first row of the table turned round: a value's shape (undefined) stood
in for a property of the SLOT (nobody wrote it). The undefined scalar and an
unwritten slot had one representation, so by every route an undefined value
was stored (assignment, `push`, the composer, a slurpy, an attribute, a
`gather`) it read back as a hole: `my @a = $u; @a[0]:exists` was False and
`@a.List` showed `(Nil,)`.

- **A hole is its own thing.** `Value::hole()` makes one and `isHole()` asks;
  it is an undefined Any with one bit set (`unset_`, the last spare bit of
  Value's tag block, so sizeof(Value) is unchanged), and no value has it. It
  still reads as an undefined Any to everything that does not ask, so
  iteration, `.defined`, the kernels and the renderers needed no change.
- **Who makes one**: the routines that grow an array past its end
  (`containerFill`, the grow-to-index loops, the integer kernel's), `:delete`
  and `DELETE-POS`, and a fresh untyped shaped array.
- **Who asks**: `rtSlotExists` (`:exists`, `EXISTS-POS`, the shrink after a
  delete), `.List` (a hole is Nil there), the reads that give a typed or
  `is default` array's default, `fillArrayHoles`, `.raku`.
- **What is read out of a hole is a value**: an element read, `AT-POS`,
  `pop`/`shift`, and a copy by assignment (`my @b = @a` leaves no holes, as
  in Rakudo; a typed source's holes arrive as the element type).

`stored-undefined-elements`: 25 of 27 differed, 4 do. The new `array-holes`
family pins the other half (what a real hole is) in 18 probes, all agreeing.

Still listed, and why:

- **A Nil stored by `Array.new`, `.Array`, the `push` sub or `splice`**: the
  next section.
- **A typed shaped array** (`my Int @a[3]`) is filled with its type object,
  so its slots exist; Rakudo's do not.

Cost: none measured. A loop of indexed stores, reads, copies, grows and
deletes runs 4.56 → 4.53 billion instructions.

### Phase 4, a stored Nil — built 2026-11-28

A Nil stored into an element is the container's default: `is default(v)`,
else the element type's own, else Any. `nilElemDefault` has said so since
assignment was fixed, and the comment over it claimed every store came
through it. Six did not; each had its own copy of the rule, or none.

- **`.push`, `.unshift`, `.append`, `.prepend`** had a copy that asked the
  element type before `is default`, so `my Int @a is default(7)` took Int.
- **The `push` sub** had its own loop for an untyped array, which knew a
  Slip and nothing else (no Nil, no native's tags, no `is default`). It is
  the method now, as `unshift` already was, behind the method's shortcut on
  the method's guards.
- **`ASSIGN-POS`, `Array.new`, `.Array`** stored the Nil.
- **`@a[i] = Nil`** had the three branches written out; it calls the routine.
- **An attribute** (the copy I added two commits ago) calls it too.
- **`splice` is not such a store**, and now says so: a Nil argument is Any,
  as any slurpy sees it, whatever the array's default, and a typed array
  refuses it (X::TypeCheck::Splice), where it was let through as a Nil.

`stored-nil-elements`: 25 routes under 4 containers (untyped, `Int`,
`is default(7)`, both) and 11 constructors. 18 of the 36 agreed; 35 do.
`stored-undefined-elements` is 27 of 27.

Still listed, and why:

- **`$_ = Nil for @a`** on an `is default(7)` array leaves Any. The topic is
  an alias to the slot and does not know whose slot it is.

Cost: a loop of `push @a, $_` and kin, 7.98 → 8.11 billion instructions.

### Phase 4, the Proxy row — built 2026-11-28

The second row of the table. A Proxy is a container; the question is who
takes a VALUE out of it, and the answer belongs to the taker, not to the
spelling of what handed the Proxy over.

- **`=` reads any Proxy that reaches it.** The test for a call node on the
  right is gone. (Nothing depended on it: the wrappers already passed.)
- **A value parameter takes the value** (`paramTakesValue`): a `$` parameter
  that is not `is raw` or `is rw` fetches once, where it is bound. The
  general binder asks, for a positional and a named one, and so do its three
  fast lanes and the `for` loop's variable. Before, only a positional
  argument of a call was fetched, and that at the call site: a named
  argument, a block's parameter under `for`, `map`, `with` or `if` stayed
  live and ran FETCH at every read.
- **The Proxy handed to its own FETCH or STORE** (`sub ($self) { … }`) is
  the container itself; the binder does not fetch it there.

**Found here: a pointy block's lone variable was not a parameter.** Two
copies of the same shortcut, one at run time and one in the parser.

- **At run time**, `if X -> $t`, `with`, `given`, `while` and `repeat` each
  defined the name as the value came: not readonly (`with 5 -> $t { $t = 6 }`
  ran), a list not itemized, a Proxy live. Only `for` bound it as a
  parameter. They all call `bindPointyVar` now; `-> $_` is readonly too, as
  in Rakudo.
- **In the parser**, each of five statements kept its own list of what "the
  name alone" would drop, grown a trait at a time (`…and a COERCION`, `…and
  an @`), while `for` already asked `pointyParamNeedsBinding` once. A type,
  a `where`, `is copy`, `is rw` and a second parameter were dropped by one
  statement or another: `with 5 -> Str $t` bound the 5, and `with 5 -> $t,
  $u = 3` did not know `$u`. `lonePointyNeedsBinding` is the one question,
  and anything past one plain name goes to `bindParams`. An `is rw` one is
  linked to the condition's own container (`given $x -> $t is rw { $t = 9 }`
  writes `$x`).

`proxy-fetch`: 33 of 47 agreed, 40 do. The new
`pointy-variable-is-a-parameter` family: 17 of 18 (4 of 18 before).

Still listed, and why:

- **The raw side** (four probes): an argument is fetched when it is
  EVALUATED, whatever parameter will take it, so `is raw`, `is rw` and `+v`
  get the value where Rakudo binds the container, and a `:=`-bound Proxy
  passed to an `is raw` parameter stops being live. Dispatch needs the
  value to choose a candidate and a raw parameter needs the container; a
  Value is one or the other here. The fix is an argument that carries both,
  or a fetch that waits for the binder with dispatch fetching for itself.
  The last shape test of this row lives there too: `Proxy.new(…)` WRITTEN
  as an argument is kept whole (`freshProxy`).
- **A plain routine's return value** is not decontainerized: `sub g { f() };
  my $a := g()` stays live. A routine has a dozen exits and no one place
  where a result leaves.
- **`my constant K = $o.m`** is refused by Rakudo for the probe's own reason
  (the object does not exist at BEGIN time); the probe wants rewriting.
- **A conditional's block with too few values** (`if 5 -> $t, $u { }`) binds
  Any to the second, where Rakudo refuses the call.

Cost: a loop of calls, named arguments, method calls, `for`, `map`, `while`,
`if` and `with` blocks: 8.24 → 8.32 billion instructions (+1.0%).

### Phase 4, the lazy source — built 2026-11-29

The third row. The property is not the loop's: it is the `map`'s. A `map` or
`grep` block runs when its result is READ, an element a pull, and the result
carries that with it to whoever reads.

Before, a map over a list that was all there ran its block where the call
stood, and four shape tests each bought laziness for one spelling:

| shape test | what it recognised |
|---|---|
| `forListEval` | `for` over `.map`/`.grep` of a Range written as one (`41e0b608`) |
| `LazyChainMark` | `.first` or `.head` written directly after a one-argument map or grep |
| `lazyTail`, set by the parser | a map or grep that is a routine's or block's last statement, or `return`'s operand |
| `mapBlockReturnsOut` | a map whose block contains a `return` |

All four are gone, with the AST field, its serialized form and the compiled
tier's refusal for it. What replaces them:

- **One loop for `map`, `flatmap` and `grep`** over a finished list
  (`ChainStep`, MethodCallTail.cpp): the eager loop made resumable, a chunk a
  pull, with everything it knew (arity, the short last chunk, loop phasers,
  `$_` and `is rw` aliasing, holes, grep's adverbs and `redo`). A plain
  Array's elements are read where they are, with no snapshot of them, and an
  Int Range is counted out (`lazyChainSource`) and never built. The lazy
  arms for a source with a producer of its own (an endless one, a gather, a
  handle's lines) are two functions now, `lazyMapOver` and `lazyGrepOver`.
  The `map` sub had a fourth copy of the loop; it calls the method, as the
  `grep` sub did.
- **`for` asks the value** (`LazySeqState::walkedLive`): a producer that has
  not said it is done is read one pull an iteration, whatever built it. The
  test was written out four times (endless, streaming, a running gather);
  the loop no longer drains anything first. A map or grep of a finished
  list holds no more than that list, so the fast array loop pulls it; one
  that drops what it has read (a Range, a stream) takes the general loop.
- **Every other method reads it whole, unless it says otherwise**
  (`readsAsItGoes`). The lazy-list block had a list of methods that read to
  the end first (`forceAll`), and a method missing from it saw the prefix
  already pulled, which for a map nobody had read is nothing. For a map or
  grep over a finished list the list is now of the exceptions: `map`,
  `grep`, `first`, `head`, `skip`, the views (`Seq`, `list`, `cache`, `kv`,
  `pairs`, `antipairs`, `flat`, `rotor`, `batch`) and the questions that
  read nothing. The view arms, written for endless sources and gathers, take
  an unread map too.
- **It is not lazy** (`.is-lazy` False, `seqIsLazy`): list assignment, a
  slurpy, `+@a`, a sub-signature and a sink read it to its end, as they read
  a gather.

**What the eager map had been hiding.** Each of these read a list's storage
where a list that was all there used to be:

- **A sunk statement after a block** was not sunk: the "is this value still
  in a container" flag was whatever the last block to run had left, and an
  eager map always ran one. Two map statements in a row ran the first only.
  The flag is cleared before a sunk statement is evaluated.
- **A modifier loop in expression position** was two things. `(EXPR for
  LIST)` was a loop; after a statement prefix (`do EXPR for LIST`, `gather
  take $_ for LIST`) the parser wrote `map({ EXPR }, LIST)`. Under `gather`
  nothing reads that map, so nothing was taken. Both are the loop now, and a
  List (`do $_ * 2 for 0, 1` was a Seq; `next` in it died "next without
  loop construct").
- **A List or Slip made of a Seq** kept the Seq's read-once token, so
  `(1, 2, 3).Seq.Slip.raku` was `Seq.new()`.
- **An index into a lazy list was evaluated twice**, once to read the list
  that far and once to subscript it: `$s[$i++]` stepped `$i` by two, for a
  gather as for a map. It is evaluated once.
- `@a = @a.grep(…)` (the array was emptied before the grep read it), a
  sub-signature's unpacking, an `@` parameter (which binds the List of it,
  as it did of a Seq already read), hyper operators, `cmp`, a slice whose
  index list is a map, `AT-POS`/`EXISTS-POS`, `.Slip`, `.skip(*-1)`,
  `await`, the JSON writer, a list-backed Supply's `grep(Type)`, a Slip of
  a map spread by another map, and the copy a list assignment makes (its
  elements kept the source's readonly marks).
- **The compiled tier** had a fifth copy of the "read it live" test in its
  `for`; it asks `walkedLive` too, so a natively compiled loop over a map
  runs in the interpreter's order. The interpreter's call of a builtin
  routine reads a finite lazy argument to its end first (`c0691dff`); the
  compiled call did not, and `slip`, `await` and a composer handed a map
  held none of it. Both ask `builtinTakesListAsIs`, and the compiled
  composer reads a lazy Slip before it splices it.
- The lazy arms' own limits, written for endless sources: `grep` gave up
  after a million elements without a match and `first` after a million
  elements, whatever the source; `last` in a grep ended it for one reader
  only.

Families: `map-runs-as-it-is-read` (58 readers, each over ten sources): 14
agreed, 50 do. `map-result-readers` (302 readers of a map's result: methods,
operators, routines, constructors, subscripts, parameters, loops; Rakudo
gives five no stable answer): 277 of 297 agreed, 289 do.
`modifier-loop-as-expression`: 11 of 18, now 18. In the older families 31
listed probes now agree, and `known.txt` went from 579 lines to 564.

Still listed, and why:

(The first four were closed by the opt-out unit below, the same day: they
are views now.)

- **`squish` and `unique`** read their source whole; Rakudo's read as they
  go. They have no arm of that kind for any source. The opt-out list's
  first item (every producer and consumer streams) is where they belong.
- **`Z`** reads both sides to their end first, where Rakudo stops with the
  shorter one. Same item.
- **`for lazy X.map(…)`**: the `lazy` prefix reads its operand.
- **A map over a gather** under `.flat` is read whole (the gather's own
  list of lazy views does not have `flat`).
- **`for map({…}, $r)`** with a Range held in a scalar is one item in
  Rakudo; the argument loses its item flag on the way to the routine
  (the itemization row's leftover).
- **Readers that should refuse**: `(lazy M).elems`, `.pop` and `.push` on a
  Seq, a Seq read twice (`X::Seq::Consumed`), and `.minpairs`/`.maxpairs`
  on a Seq. None is about laziness; the family found them.
- **An `@` parameter** reads the map when it is bound; Rakudo binds the Seq
  and reads it when the routine does. No probe yet.
- **`for @a.grep({…})`** over an Array runs the grep before the body, in
  the block form too: the loop writes `$_` through to the array, and finds
  the positions by recognising the grep's node (`grepArrayView`), which
  filters first. A grep whose result held the array's containers would
  need no recognising; that is the aliasing kind of shape test.
- **`@b[$held<>] = …`** takes the held Seq as one index (the itemization
  row's leftover).
- **The hyper subscripts** (`@a»<k>`, `@a».[0]`) are written by the parser
  as a `map`, so they are a Seq read later, where Rakudo's hyper is done
  when it returns. Their blocks only read, so the order cannot be seen.
- **The JS tier** has its own eager `map`. Phase 5.

Cost, in instructions retired, a block of `$_ + 1` or the like:

| | before | after |
|---|---|---|
| `@a.map({…}).sum`, 1,000 elements × 2,000 | 6.72 G | 6.31 G (−6%) |
| `@a.grep({…}).elems`, the same | 6.73 G | 5.89 G (−12%) |
| `my @b = @a.map({…})`, the same | 6.78 G | 6.56 G (−3%) |
| `for @a.map({…}) {…}`, the same | 9.66 G | 9.27 G (−4%) |
| `@a.map({…}).sum`, 3 elements × 600,000 | 14.00 G | 14.41 G (+2.9%) |
| `@a.grep(…).elems`, the same | 12.01 G | 12.15 G (+1.2%) |
| `my @b = @a.map(…)`, the same | 14.38 G | 15.01 G (+4.4%) |
| `for @a.map(…) {…}`, the same | 13.83 G | 14.07 G (+1.7%) |

A long list is faster because nothing copies it first; a three-element one
pays for the Seq's state (two allocations a call). The first cut cost +33%
on the short lists: it dispatched the method twice and kept a second state
for the source.

### Phase 4, a term or an operator — built 2026-11-29

The fourth row: "the token is an infix; the term is a literal", which stood
in the parser as six words and a list of literal kinds (`06212d97`). Three
questions were being answered by lists, and each has one answer now.

**Is this word an infix?** Six copies of the list of word-shaped infixes
(`eq`, `x`, `and`, `div`, …), no two the same: two in the parser, the six
loose ones written out twice more, one in the runtime's "did you mean", and
the four registered as routines. One table is left, in the runtime
(`isWordInfixName`, InterpreterCalls.cpp; a --slim binary has no parser),
and the parser asks it. Where a TERM belongs such a word is a name:

- **After a comma** any of them that the unit declares, as a routine or a
  sigilless term, is that (`my \and = 5; my @a = 1, and`); any other is an
  undeclared routine. It was the six loose ones, and a declared term by
  one of their names was refused too.
- **After a routine's name** (`say eq 3`, `f and 3`) it is the routine's
  argument, so an undeclared routine, for every word and for a routine the
  unit declares as for the four output listops. In EVAL'd snippets only, as
  the rule it replaces: in a file a lowercase name may be a term a module
  exports, which the parser cannot see.
- **`cmp`, `leg`, `before` and `after` are no routines.** `cmp(1, 2)` ran;
  Rakudo has `&infix:<cmp>` and no `&cmp`.

**Did an operator make this term?** An adverb modifies the operator before
it. After a term no operator made there is nothing to modify, and Rakudo
says "You can't adverb 42". Three lists of literal kinds asked (Int, Num and
Bool glued; Int, Num and Str before a closing paren; nothing anywhere
else), and `"a":foo`, `<a b> :foo`, `$x :foo`, `(1, 2):foo` and `[1]:foo`
were a different error or none. The expression parser asks now, once
(`attachSpacedAdverb`): an adverb it can give to no operator, after any
term node, is refused (`refuseTermAdverb`). `:$var` is an adverb like
`:name`; a version literal is a term though it is built as a call; two
adverbs are two complaints (X::Comp::Group); a colon pair is followed by
the next one, as before.

**Is this name a term or a routine?** A type is a term, and what follows a
term is never its first argument. `Int 5`, `Int $x`, `Int [1]`, `Int *` and
`Int :foo` were read as the coercion `Int(…)` and ran; two rules each
vetoed that for one follower (a block or a pointy; `~`, `+`, `-`, a spaced
`<`). One rule is left: a known type's name is not a listop, whatever
follows, unless the unit declares a routine by that name. Only glued
parentheses call it.

**Found on the way.**

- `C .= new` on a type object ran, and Roast's test of it passed only
  because the statement was misread as `C(.= new)`, which died. It is
  X::Assignment::RO now.
- `DYNAMIC::<$*x>:exists` (and CALLER, CORE) left its adverb for the
  enclosing call: `ok DYNAMIC::<$*x>:exists, "…"` passed a named argument
  to `ok`. A list of pseudo-package names decided which lookups took the
  adverb; every one does now, through the package's own EXISTS-KEY.
- The regex word boundary `>>` does not match before `»` (`"M»" ~~ / M >> /`
  is False). Not fixed; the generators avoid it.

Families: `word-infix-in-term-position` (24 positions, each over 34 words):
8 agreed, 24 do. `adverb-on-a-term` (40 terms, eight ways of writing
the adverb): 5 agreed, 35 do. `type-name-is-a-term` (33 followers,
ten names): 3 agreed, 16 do.
The seventeen that still differ there all refuse what Rakudo refuses, or
are one of the other matters below; none accepts what Rakudo refuses for a
core type or a class.
In the older families 18 listed probes now agree, 16 of them in
`adverb-and-infix`; `known.txt` is at 568 lines (22 added, 18 gone).

Still listed, and why:

- **A different refusal.** Where both refuse but name it differently:
  `2i:foo` and `$x++ :foo` (Rakudo gives the adverb to the postfix, which
  has no such candidate), `pi:foo` and a sigilless `t:foo` (Rakudo reads
  one longer name, X::NoSuchSymbol; here it is an undeclared routine), a
  block followed by an adverb, and a type followed by a block, a prefix, a
  regex or `*` (Rakudo's X::Comp::AdHoc "unexpected block", ours
  X::Syntax::Confused).
- **`int` is not a term here**: `int ~ "x"` is an undeclared routine.
- **`T[1]`, `T<a b>` and `T: 5`** after a type are parameterization, a
  subscript and a label; the family found them and they are other matters.
- **A subset in arithmetic** (`S + 1`) is quiet here; Rakudo warns that the
  type object is used as a number.
- **In a file** `say eq 3` is still `say() eq 3` (see above).
- **`PROCESS::<$OUT>:exists`** is False (the PROCESS stash does not list
  it), and **`MY::<$x>:exists`** sees an outer scope's variable.

### Phase 4, regex source — built 2026-11-29

The fifth row. In regex source a character that is neither a word
character, a space nor regex syntax must be quoted to match as itself:
`/a,b/` is refused and `/a ',' b/` matches (`d3059bf5`). The test was a scan
of the pattern's TEXT, run on a `/…/` literal and a `regex` declaration: 110
lines that kept their own idea of where a quote, a class, a code block, an
escape and a variable's name end, for five kinds of character (`,`, a
backtick, `-`, `=`, a symbol beyond ASCII), with `;`, `!` and a leading `-`
in another branch. So it did not run where the text was not a literal's:

    my token t { a,b }          # matched "a,b"
    s/a,b/x/                    # substituted
    / <?before a,b> a /         # matched
    my $r = token { a-b }       # built

The regex COMPILER reads every regex there is, the same way. It notes the
first character it has to take as a bare literal that is no word character
(`Regex::noteUnquoted`, at the one place such an atom is made), and the
parser asks it for each regex source it builds a node from
(`Parser::checkRegexSymbols`): a literal, `rx`, `m`, the pattern of an
`s///`, a `token`, `rule` or `regex` (named, anonymous, in a grammar, a
proto's candidate). What is inside a group, a capture, an alternation or a
lookaround is read by the same compiler, so it is covered without a word.
The text scan and its helpers are gone. A regex built at run time is matched
as it was: the note is only asked for at compile time.

With more of the pattern after the character Rakudo reports two things, the
character and the regex it could then not finish, as one X::Comp::Group;
alone or last it is X::Syntax::Regex::UnrecognizedMetachar. Both as there.

**What the compiler had to learn** to be handed raw source, all of it found
by Roast: `@( … )` is code and is stepped over (the interpreter evaluates it
before the pattern is compiled); `:temp`, `:let`, `:our`, `:state` and
`:constant` declare as `:my` does (`:temp $a = 5;` was read as an adverb and
then as literal text); an escaped character beyond ASCII is escaped whole
(`\€` left two bytes behind). The adverbs the lexer writes before a pattern
are not part of it, and `tr///` is no regex.

Family `regex-source-unquoted-symbol` (38 places the source stands, ten
characters): 7 agreed, 35 do.
In the older families eight listed probes now agree, six of them in
`regex-metachars`; `known.txt` is at 563 lines.

Still listed, and why:

- **`/=b/` and `/=/`** are lexed as the `/=` operator before any regex is
  seen.
- **`\x` with nothing after it** is refused under another name (X::AdHoc
  for Rakudo's X::Comp::AdHoc).
- **A regex built at run time** (`<$str>`, `EVAL`'s own are compiled and
  checked; a string interpolated as a pattern is not) matches such a
  character as itself, where Rakudo refuses it when the match runs.

### Phase 4, the routine is declared — built 2026-11-29

The sixth row, and the last. A call to a routine nothing declares is a
compile-time error in Rakudo, wherever the call stands. Here the check ran
"on plain statements only" (`a9c5615f`, `1a5145f1`): a walker that knew
three statement kinds and gave up on any other, and three callers that each
asked first whether every top-level statement was an expression. One `my`,
`if`, `for`, `sub` or `use` and the unit was not checked:

    if 0 { nope() }                  # ran, said nothing
    sub f { nope() }                 # the same
    my class C { method m { nope() } }
    my $s = "a{ nope() }b" if 0;

Each died only if and when the call ran.

The call checker (CallCheck.cpp, the "will never work" pass) already walks
every statement and block and keeps, scope by scope, what a call can see
declared: subs above and below, parameters, `&` variables, constants,
sigilless names, enum values. It now also notes a call it can resolve to
nothing (`findUnresolvedCalls`), and the old check asks IT for the names
instead of walking by itself, then asks the setting and the enclosing scope
as before and words the report as before. The three "is it plain"
preconditions are gone: the main program, an EVAL and `-c` are all checked
whole. A bare name (`nope` with no arguments) and `&nope` are calls too.

It stands down, as that pass does, where the unit brings names in that it
cannot follow (`import`, `require`, an enum whose values are computed, a
sub whose name is computed), and leaves out a name an imported module may
supply.

**Declarations the checker had to learn**, each found by Roast or the
regression suite as a false refusal: `my regex`/`token`/`rule` (`&b`), a `method` written where
statements are (`my method m`), `sub term:<x>`, a named sub term
(`my &up = sub k { }`), a loop's label, the names a sub-signature unpacks
(`-> ($a, \b)`), a class body's subs when an attribute default calls one,
the native type names, `now` and `time`, a role's parameters
(`role R[&how]`), and a routine written through a package (`&OUR::f`),
which is no lexical lookup to judge. An operator's name is left alone in a
unit that declares operators (`infix:<Rfoo>` may be a metaop over one).
Three tests had the old stand-down written into them (a call in a program
with a declaration "is refused when it runs, after the first output") and
say what Rakudo says now.

Family `undeclared-routine-anywhere` (51 places a call can stand, each
written four ways, and 38 ways a name is or is not declared): 28 agreed,
86 do.
In the older families 18 listed probes now agree, 17 of them in
`check-undeclared` (the family phase 0 wrote for this very check);
`known.txt` is at 548 lines.

Still listed, and why:

- **Three places where Rakudo says more**: under `gather`, `CATCH` and
  `LEAVE` it reports the undeclared name together with a second complaint
  (X::Comp::Group); here it is the one.
- **A module is not checked when it is loaded**, only the main program, an
  EVAL and `-c`.
- **Where it stands down** (above) an undeclared call is found when it runs,
  as before.

### Phase 4, opt-out: Seq streaming and the drain cap — built 2026-11-29

The first item of the opt-out list. Two mechanisms existed, each with a list
of members that had asked for it.

**Streaming.** A Seq made of a list reads that list when it is read itself:
`for $src.map({…}) {…}` runs the source and then the body, an element at a
time. `map` and `grep` did (the lazy-source row); `kv`, `pairs`, `rotor` and
`flat` did over some kinds of source and not others, each arm with its own
test (`infinite || gatherLive || streamLive || chainLive`, in four spellings);
`unique`, `squish`, `repeated`, `toggle`, `produce`, `head(*-N)`, `slice`,
`Z`, `X` and every routine form read their source to its end first.

**The cap.** A read of a whole list stopped at 1,000,000 elements. It had
been lifted for `.elems`, `for` and assignment; a gather read by `.Set`,
`.Bag`, `∈`, a hyper operator, a slurpy parameter, `.Str` or interpolation
still stopped there, and answered as if that were all.

Probes first: two families, `seq-producer-reads-as-it-goes` (104 producers
over six sources: a map over an Array, a map over a Range, a grep over a
List, a gather, a Seq over an Iterator, a map over an endless Range that ends
itself) and `seq-read-to-its-end` (74 readers over six sources of 1,000,010
elements). Before: 22 of 104 and 2 of 74 agreed with Rakudo. After: 86 of
104 (16 listed, 2 with no stable answer from Rakudo) and 59 of 74 (15
listed). In the older families 32 listed probes now agree, most of them in
`seq-drain`; `known.txt` went from 548 lines to 547 with the 31 new ones in.

What was built:

- **One reader and one constructor for a view** (`src/SeqViews.cpp`: `Pull`,
  `viewOver`, `LazySeqState::viewOf`). A view reads by its own count, drops
  what it has read when nobody else holds the source, and *is* what its
  source is (endless, a gather, a stream, lazy) by one rule with three
  kinds: an answer for each element, some of the elements, or an end of its
  own. `unique`, `squish`, `repeated`, `toggle`, `produce`, `head(N)`,
  `head(*-N)` and `slice` are written against it once. The eager arms of the
  first five are gone: over a list that is all there, with no callback the
  program could watch, the same step is run to its end at once.
- **A view arm takes any list still being produced.** The lazy-list block
  asks one question, `live` (`walkedLive()`, or endless), where each arm
  listed the kinds of source it knew. `kv`, `pairs`, `antipairs`, `flat`,
  `rotor`, `batch`, `skip`, and the identity views (`Seq`, `list`, `List`,
  `cache`, `values`) all use it, and take their flags from `viewOf`.
- **`map` and `grep` take what they took over an Array**: N elements a call,
  `flatmap`, grep's `:k`, `:kv` and `:p`, a matcher that is no block.
- **`Z` and `X` have one lazy path** (`zxOp`), where there were three (both
  sides endless; a cross with an endless side; a side that is a gather) and
  a drain of anything else. Z reads every side before it finds one has
  ended, and X reads its left side one ahead, as Rakudo's do.
- **A routine that is its method takes the list as the method does**
  (`builtinTakesListAsIs`): `unique(@x)`, `head(2, @x)`, `first(…, @x)`,
  `produce`, `flat`, `kv`, `zip`, `cross`, `lazy` and the rest hand a list
  still being produced on, unread.
- **An endless Range is the endless list of its elements to every method
  that makes a view** (`makesView`). The arm named six methods; any other
  saw `flatten()`'s first 10,000 elements, so `(1..*).toggle(* <= 20_000)`
  had 10,000.
- **The cap is gone from reading a gather** (`forceLazy`), and from the two
  searches that gave up after a million tries over an endless source (the
  lazy `grep` and `first`). The one test that leaned on it bound an endless
  gather to an `@` parameter, which read it there; it is bound as it is now.

Found on the way, same class or next to it:

- **`[1..1_000_010]` was one element**, a Range: the array composer and the
  compiled tier's one-argument rule asked whether the Range was shorter than
  a million, not whether it ends. `[1^..5]` was one element too.
- **`.pick(*)` was quadratic** (it erased from the middle of its pool): a
  million elements did not finish.

What the cap had been hiding. With it gone, three regression tests read an
endless gather for ever where they had read a million elements of it and
passed: `.flat` and `flatmap` read an element that is itself a gather whole
before spreading it, and an `@` parameter read its argument at binding. Both
are fixed where they read (`FlatInner`: an element still being produced is
spread an element a pull; a running gather is bound as it is).

What it costs, and saves (user seconds, three runs each, before → after):

- **Memory.** A loop over a view no longer holds the list. `for
  (gather { take $_ for ^3_000_000 }).squish {…}`: 318 MiB → 11 MiB.
  `for (^3_000_000).map(* + 1).toggle(* > 0).kv {…}`: 654 MiB → 11 MiB.
- **A list that is all there, nothing to watch.** The step runs to its end
  on the spot, with no Seq state made. `.unique` of 200,000 elements, 30
  times: 0.45 → 0.48. `.squish`: 0.12 → 0.13. `.toggle`, `.produce`,
  `.repeated`: unchanged. Four-element lists, `.unique` and `.squish`
  200,000 times each: 0.30 → 0.35 (the step's state is one allocation).
- **A gather read whole through a view.** A view that only computes asks
  its source for as many as its own reader asked it for, so a gather hands
  over a batch a switch: `.unique.elems` of 500,000 takes: 0.37 → 0.41. It
  was 0.87 before the batching, a switch an element.
- **A gather read by a `for` through a view**: 0.24 → 0.76 for 1,500,000
  elements. That is what a `for` over the gather itself costs (0.67), now
  that the view reads it an element an iteration instead of all at once.
- **A map `Z` an Array**, 300,000 pairs, 10 times: 0.30 → 0.36. It streams.

**The exception, named.** `.Slip` of a running gather reads at most
1,000,000 elements. A Slip is spliced whole by whoever holds it, some
thirty places that read its buffer, and a gather may never end:
`(gather { take $_ for 1..* }).Slip[^3]`. It is the one reader that keeps
the million, and says so where it does (`MethodCallPart2.cpp`, the `Slip`
arm). `materializeLazy` still stops at a million for a list flagged as one
that may not end (endless, lazy by declaration) when a caller asks for all
of it; nothing in Roast or `t/run.raku` reaches that.

Still listed, and why:

- **A lazy Slip** (`.Slip`, `|X`, `slip(X)` in a `for`): Rakudo's reads as
  the loop goes. The exception above is the reason.
- **`[\+] X`, `roundrobin`, `flat(X, 9)`, `X.rotate`**: each builds its
  operand list first (the triangle reduce at five call sites). `rotate`
  reads all but the first element as it goes in Rakudo, which nothing here
  is written to do.
- **`X ... 4`** with a Seq on the left stops at the Seq's end; Rakudo
  continues the sequence. A different rule (the sequence operator's
  left-hand list), found by these probes.
- **A list flagged endless that ends itself** (a map over `0..*` whose block
  says `last`), read by a method with no lazy arm: `.Set`, `.Bag`, `.Int`,
  `(|X, 0)`, a hyper method call and `.iterator.push-all` read the prefix it
  has, which is nothing. Rakudo refuses the first three and reads the rest
  whole. `.reduce`, `.Hash`, a junction, `.pairup`, `.deepmap` and
  `.duckmap` run it out now (`kRunsOut`), and `.classify`, `.categorize`,
  `.minmax`, `.combinations` and `.nodemap` refuse, as Rakudo does; the
  others are answered before the lazy block is reached. This is the same
  list-of-methods shape the unit set out to remove, one level down.
- **`Value::flatten` hands out 10,000 elements of an endless Range** to a
  caller with no arm for one. The view methods no longer get there; `.pick`,
  `.sum` over a custom type and the like still do.
- **A routine is exempt from the drain by name** (`builtinTakesListAsIs`):
  the property belongs to how a routine is registered, and is still a list.
- **Sunk, a `.toggle` runs none of its callbacks** in Rakudo; here it does.
- **Rakudo's own**: `.produce` over a gather dies with an internal error
  (`continuationreset requires a continuation`), `.keys` of a Seq and
  `rotor()` as a routine have no stable answer, a two-parameter `grep`
  block dies.

### Phase 4, opt-out: handle readers — built 2026-11-30

The second item of the opt-out list: a reader of a handle is lazy unless it
is marked eager.

`$fh.lines` was lazy, and the handle was read out anyway. One block ahead of
every method (`Builtins.cpp`) read a handle's lines in full "before a list
method works on it", and excused a named few from that: `.kv`, `.pairs`,
`.antipairs`, a one-argument `.map`, a `.grep`. So `for $fh.lines { last }`
left nine lines on the handle and `$fh.lines.head(2)` left none.

Probes first: `handle-reader-is-lazy`, 51 readers (`.lines` and its views,
`.words`, `.comb`, `.split`, the one-at-a-time readers, a pipe, a
CatHandle, a path) each read in twelve ways (a `for` that stops, `.head`,
an index, `.first`, held unread, an iterator, a view of a view, `Z`,
`.elems`), reporting what was read and what the handle hands out next.
Before: 28 of 51 agreed with Rakudo. After: 47.

What was built:

- **The block is gone.** A handle's lines are a list still being produced,
  as a gather's are, and the lazy-list block of the item above already says
  which methods read such a list whole (`forceAll`, and the general arms
  through `toList`) and which make a view of it. Nothing about handles is
  left in the rule.
- **`.lines($limit)` stops at its limit instead of reading up to it at
  once.** `for $fh.lines(5) { last }` read five lines. With `:close` the
  handle still closes the moment the limit is reached (Roast's
  `.lines(2, :close)[^2]`).
- **`.lines(:!chomp)` and `.lines(:chomp)`** are honoured for that read,
  whatever the handle's own setting; the argument was dropped.
- **`.tail(N)` is a view**: nothing is read until it is, and then all of it.
  `my $t = $fh.lines.tail(3)` read the handle where it stood.
- **`.skip(N)` steps over its N elements where it is called**, as Rakudo's
  steps its iterator; it read nothing until it was read.
- **A zip is lazy only if both sides are.** `($fh.lines.lazy Z (7, 8)).List`
  was `(...)`.

In the older `handle-reads` family 12 of 23 listed probes agree now.
`known.txt`: 547 lines to 539.

What it saves, over a 50 MB file of 500,000 lines (peak memory, user
seconds, before → after): `.lines.head(3)`, 122 MiB and 0.07 s → 11 MiB and
no measurable time; `.lines.unique`, `for … .lines.squish` and
`.lines.tail(2)`, 137 MiB → 13 MiB at the same speed. `.lines.elems`,
`.lines.grep(…).elems` and `.lines.map(…).sum` are unchanged.

Still listed, and why:

- **`$fh.lines.cache Z (7, 8)`** (and `.list`, `.List`): Rakudo's `Z` reads
  a List to its end, and a Seq as far as it zips. Here both are read as far
  as they are zipped.
- **`.lines(:!chomp)` over a handle nothing has read from**: Rakudo applies
  the argument from the second line (the first comes back chomped).
- **`.words`, `.comb` and `.split`** read the handle whole in Rakudo too,
  for a file this small; over a file larger than the text window `.words`
  streams here (#262). The family has no probe that large.
- **The readers are still written per kind of handle** (a file, standard
  input, a pipe, a CatHandle each have a `.lines` of their own, and only
  the file's takes a limit lazily). One reader over a "next line" function
  would be the same move one level down.

### Phase 4, opt-out: `Type(args)` coercion — built 2026-11-30

The third item of the opt-out list: one rule for every type, with the
type's own constructor as the fallback.

A type applied to arguments was answered in four places, each with arms for
the types it knew: the name in a call (`evalCall`: `Slip`, the eight list
and set types, `Any`/`Mu`/`Cool`, a user class, a subset, then the rest),
`typeCallCore` for compiled code and the scalars (`Hash`/`Map`, `Date`,
`Uni`, the Blob family, seven scalar names), `callNonCode` for a type held
in a variable (the Blob family, then the first argument), and
`coerceToType` for a `T()` parameter (`Duration`, the Blob family,
`IO::Path`, a class boxing `Str`/`Int`/`Num`/`Rat`, a qualified name, an
enum). What a type did depended on which of the four was asked and on how
many arguments it got: `Str(1, 2)` was `"1"`, `Hash(1, 2)` was `{1 => 2}`
by name and an error through a variable (`Set(1, 2)` was `Set(1)` there),
`Int(5, :x)` was 5, `Hash(a => 1)` built a hash from a named argument,
and a class with `method new($a, $b)` was called with two arguments as
if `P(1, 2)` were `P.new(1, 2)`.

Probes first: `type-call-is-one-rule`, 90 types (the scalars, time and
versions, lists and hashes, bytes, the types with no coercion, the ones
that answer a call themselves, natives, and 25 kinds of user type: plain,
with a COERCE, a multi COERCE, a submethod, a `new` of one, two, a slurpy
and a multi, a CALL-ME, a COERCE that answers the wrong type or dies, a
child, a class of `Int`, `Str`, `List` and `Hash`, roles, a parameterized
role, two subsets, an enum, a grammar, a nested class, a constant) each
asked in eighteen ways (`T(5)`, `T("7")`, `T(1, 2)`, two flattened lists,
with a named argument, with only one, with a type; held in a variable;
`T.(5)`; a `T()` and a `T(Str)` parameter, a `T()` variable, a `--> T()`
routine, `T().^coerce`), and four kinds of argument (one that has a method
of the type's name, one that lacks it, one with a FALLBACK, a type object)
against ten types in seven ways. Rakudo's rows are regular: every way gives
the same answer. Before: none of the 94 agreed. After: 71.

What was built (`src/TypeCalls.cpp`):

- **`typeCall`, the call.** A CALL-ME of the type answers with every
  argument. With no positional argument there is nothing to coerce
  (X::Method::NotFound for `CALL-ME`, as Rakudo says it). A named argument
  beside a positional one is impossible. One positional is coerced, and
  several are coerced as the List of them: `Str(1, 2)` is `"1 2"`,
  `Int(1, 2)` is 2, `Hash(1, 2)` is `{1 => 2}`, `Any(1, 2)` is `(1, 2)`.
- **`coerceToType`, the coercion**, for every caller it already had and the
  ones that had their own: the value if it is of the type; for a subset,
  the type it refines and then the subset's check; the value's method of
  the type's name; the type's COERCE that takes the value; the type's
  constructor, if it takes the value (`coerceThroughType` for a `new` the
  class wrote, by `.cando`; the inherited or built-in one by calling it,
  where "takes no positional" is the refusal). What answers has to be of
  the type.
- **The four places call it.** `evalCall` lost some 150 lines of arms and
  `typeCallCore` its lists; `callNonCode`, `.^coerce`, the return type and
  the smiley form (`Int:D(x)`) are one line each. `subsetCoerceCall` is
  gone. The coercion type (`Int()`, `Int(Str)`) is still read where it is
  written, and is what was written: `Int(|@none)` is a call with nothing.
- **Built-in constructors refuse what they do not take.** The constructor
  is the last route, so one that took anything turned an impossible
  coercion into a wrong value. `refuseCtorArgs`, one table at the
  constructor: the default constructor (`Channel.new(5)`,
  `X::AdHoc.new(5)`, `Proc.new(5)`, 42 types and every `X::`, `CX::` and
  `Pod::` name), a `new` with named parameters only (`Promise`, `Lock`,
  `Proxy`), exactly two (`Pair`, `Range`, the allomorphs), and `Date` and
  `DateTime` given one value that is no date. An element of a Blob or a
  Buf is an integer (`Blob.new("a")` was `Blob:0x<00>`).
- **A type with parameters** (`Array[Int]`, `Hash[Int]`, `Blob[uint16]`) is
  built by the type object, which carries them; applied to nothing or to a
  type it is the coercion type. The one-argument arm that filled a
  `Hash[…]` or an `Array[…]` by hand is gone, and `Hash[Int].new(%h)`
  checks the values of a hash it is given as a store does, which that arm
  did and the constructor did not.
- **An enumeration's call takes one value** (`Col(1, 2)` answered
  `Col(1)`), and `Col()`, `Col(Any)` and `Even()` for a subset are the
  coercion type.

One kind of type opts out, and says so (`kNativeCtor` in `coerceToType`): a
type whose constructor takes a native value. Rakudo's `.cando` refuses a
boxed value for it, so `Semaphore(5)` is impossible although
`Semaphore.new(5)` is a Semaphore.

What it costs and saves, 1.5 million calls in a loop (user seconds, before
→ after): `Int($num)` 0.25 → 0.19, `Str($int)` 0.26 → 0.24, `Num($int)`
0.29 → 0.22, `Bool($int)` 0.27 → 0.23, a type in a variable `$t("42")`
0.75 → 0.41, an `Int()` parameter given a string 0.69 → 0.50, a class's
COERCE 0.24 → 0.25, `Array(1, 2, $x)` with `Set(1, $x)` 0.45 → 0.52.
`Int("42")` is 0.26 → 0.38: it is the string's `.Int` now, which refuses
`Int("abc")` where the arm answered 0. That method read its string with a
`std::regex` first; read by hand, `"42".Int` itself went 0.60 → 0.24. The
general routine alone was two to four times slower than the arms, so it
carries three shortcuts, each asking `Pristine.h`: a plain machine Int or
Num to Int, Num, Str or Bool; a plain built-in value has no method named
after a user's class; `List` and `Array` of several arguments are the list
in hand. A built-in's name with no class behind it skips the questions
about aliases, captures, subsets and enums.

In the older `coercer-calls` family three of twelve listed probes agree
now, and four in `shadow-lexsub` (`Type(42)` under a user sub of the
name). `known.txt`: 539 lines to 555 (7 off, the family's 23 on).

Still listed, and why:

- **`int`, `num`, `str`, `uint8`**: a native type's name in a call is
  refused at compile time here. Rakudo runs it and fails inside (`method
  int returned an instance of BOOTInt`).
- **`Junction`, `Code`, `Failure`**: Rakudo's own CALL-ME answers (a
  Junction autothreads the call, a Code's is its invocation, Failure's
  wants an instance) and dies its own way; here the coercion is impossible.
  Both die.
- **`IntStr`, `Allomorph`, `Range`**: what Rakudo's constructor or
  `5.Range` dies with (too few positionals, an invocant that must be a
  type object); here the coercion is impossible.
- **`Signal`**: `Signal("7")` is SIGEMT, a member the table here lacks.
- **`Supply`**: the gist of a Supply.
- **`Uni`, `buf8`, `blob16`**: `Uni.new("7")` still numifies its
  argument, and a message names `buf8` where Rakudo names `Buf[uint8]`.
- **A type with parameters in a declaration**: `--> Array[Int]()` is a
  return type check before the coercion, a `Blob[uint16]()` parameter
  loses the parameter, and a parameterized role's pun (`Par[Int]`) shows
  its internal name. The coercion type is a name here, and these read it
  as one.
- **`my Col() $v = 5`** for an enumeration holds a member where Rakudo's
  variable holds the Failure.
- **The `arg-…` rows**: Rakudo counts a FALLBACK as the method of the
  type's name; a Hash key and a List's `.Str` do not call an object's own
  `.Str`. Neither is this rule.
- **The built-in constructors are still an arm each.** `refuseCtorArgs`
  tells some sixty of them what they refuse; a table of what each takes (its
  signatures, as Rakudo has them) would make the refusal the default and
  is the same move one level down.

### Phase 4, opt-out: trait arguments — built 2026-11-30

The fourth and last item of the opt-out list: one parser for `is name<…>`,
`is name[…]`, `is name(…)`, used by every declarator.

Each declarator read a trait's argument itself. A parameter took every
form but `<<…>>` and `«…»` (`e46aa838` had taught it `<…>`, `[…]` and
`{…}`). A routine took `(…)` and `<…>`, the words as plain strings, so
`is tag<1>` was `"1"` and `is tag<=s>` was True. A variable took `(…)`. An
attribute and a class took all but `[…]` and an angle the lexer had fused
with what follows it. A subset took `(…)`. A module, a package and an enum
took none. Where a form was not read the trait arrived as True, or the
declaration did not parse.

Probes first: `trait-argument-on-every-declarator`, 39 declarators (ten
kinds of parameter, eight of routine, eight of variable, five of
attribute, eight of type) each with 19 forms of argument (bare, eight
angle forms, `<<…>>`, `«…»`, five parenthesized, `[…]`, a Block, a Hash,
two traits), reporting what `trait_mod:<is>` was called with. Rakudo's rows
are regular: the argument is the same whatever is declared. Before: none of
the 39 agreed. After: 38.

What was built:

- **`Parser::parseTraitArg`.** The argument is the circumfix glued to the
  trait's name, read as the term it is, as Rakudo's grammar has it
  (`<longname><circumfix>?`): `<x>` is the word, `<x y>` the two, `<1>` the
  allomorph, `("p", 2)` the list, `()` the empty one, `["q", 1]` an Array,
  `{ 1 }` a Block, `{ a => 1 }` a Hash. Twelve places call it (a parameter
  and a capture, a routine, an anonymous routine, a variable, an attribute,
  a class, a module or package, a subset, an enum), and each lost its own
  reading; `is DEPRECATED` reads its argument there too.
- **The declarators that ran no trait run theirs**: a method's parameters
  (only a sub's ran), a capture parameter (it did not parse), a module and
  a package (a bare `is name` was read as a parent, and is one still when no
  trait takes it), and an enum, before or after its values.
  `Interpreter::offerTypeTrait` hands a trait to `trait_mod:<is>` for the
  types that are no class; a subset's was the only one that did.
- **A subset's type object dispatches as the type it refines.** It matched
  any nominal type the engine does not know as a class, through the lenient
  tail of `typeMatchesArg`, so `multi f(Routine $)` took `S` ahead of
  `multi f(Mu:U $)` and died binding. That kept a subset's trait from a
  handler with a Routine candidate beside it. A module's and a package's
  type object is of no type but its own.

In the older `trait-arguments` family 18 of 31 listed probes agree now.
`known.txt`: 555 lines to 538 (18 off, the family's one on).

Nothing is measured: the parser runs where a trait is written.

Still listed, and why:

- **`token t is tag<x> { … }`**: a `token`, `rule` or `regex` declaration
  is read whole by the lexer, which keeps its name and its body and drops
  its traits. It is the one declarator that does not reach the parser.
- **When a trait runs.** Rakudo runs every trait while it compiles, so
  `sub a(:$v is option<a> = 5) { $v }; say a(); sub b(…is option<b>…)`
  reports both traits before the first `say`, and `is option<<a $z>>` sees
  `$z` before it is assigned. Here a trait runs when its declaration does.
- **`will name { … }`** for a user's `trait_mod:<will>` is refused as an
  unknown trait; only the phaser names are read.
- **The runtime half is still per declarator.** `applyParamTraits`,
  `callRoutineTrait`, the variable's, the attribute's and the class's each
  evaluate the argument and call `trait_mod:<is>` in their own lines
  (`offerTypeTrait` serves four of them). One routine taking the declarand
  and the trait would be the same move on the other side of the parser.
- **A built-in trait's argument that is data for the parser** (`is
  assoc<left>`, `is equiv(&infix:<+>)`, `is export(:tag)`) is read where
  the parser needs it, as words, and not as an expression.

## Phase 5 — tiers agree, or refuse

- `t/siblings/` runs under `--exe` and `--exe -O` as well, on the families
  that compile, with its own baseline. `--cnp` and `--jit` follow.
- The `rt*` twins of the interpreter's shortcuts use `Pristine.h` (phase 1),
  so a guard is written once.
- What a compiled tier cannot honour, it refuses at compile time. Today
  `augment` under `--exe` compiles and answers "No such method", and a wrap by
  computed name is ignored. A refusal with a message is right; a silent wrong
  answer is not.
- The six tier divergences of the shortcut report are the tests.

### Phase 5, the gate and the refusals — built 2026-11-30

The first part of phase 5: the sibling probes run compiled, and `--exe`
refuses what it cannot honour.

**The gate.** `t/siblings/run.raku --tier=exe` and `--tier=exe-O` build
every probe with `--exe` (and `-O`) and compare the binary with the
interpreter, the way a probe is compared with Rakudo: stdout, the exit
status, the type of the exception. Rakudo's answer is not consulted; the
question is whether the tiers agree. `--exe` hands what it does not compile
to the interpreter (it bundles), and such a probe is counted as bundled and
not run. A `-c` family and a probe Rakudo has no stable answer for are
skipped. Each tier has its own list (`known-exe.txt`, `known-exe-O.txt`),
with `--prune` and `--accept`. A run is 16 minutes on this machine, so it is
a gate of its own and not a part of `t/run.raku`.

The first run under `--exe`, 3,473 probes: 1,534 agreed, 1,432 were
bundled, and 497 compiled and answered something else than the interpreter.

**The refusals** (`shadowRefusal` and `methodRefusal`, in
`src/codegen/Refusals.cpp`):

- **A core type's name given another meaning.** 317 of the 497 were this one
  class, phase 3's: `class Int { }; say 5 ~~ Int` was True compiled,
  `sub Int($x) { "mine" }; Int(42)` called the sub, `my constant Str =
  Version; Str.^name` was `Str`. The interpreter reads such a name from the
  scope that bound it; native code emits a core type's name as the core
  type. A program that declares a type, a term or a routine under a setting
  type's name, or a routine named like a type of its own, is refused.
- **`augment`.** `augment class Int { method foo {"X"} }; 5.foo` was "No
  such method": a native call of a built-in's method goes to the runtime's.
- **A method called on a routine by a computed name.** `&f."$m"(…)` with
  "wrap" in `$m` wrapped nothing a native call could see. A literal `.wrap`
  was refused already.

**The six tier divergences of the shortcut report** are the family
`tiers-agree`, fifteen probes with their neighbours. The four that are
`--exe`'s agree now, two by a refusal (above) and two by a fix:

- **`$o eq "S"` with a user `method Str`** was False compiled. `eq`, `ne`
  and `leg` with an object operand ask its Str in `applyArithGeneral`, where
  `~` had an arm of its own and `lt` reached the method another way; the arm
  is the string operators' now. `$o x 2` was `A<…>A<…>` interpreted too.
- **`sub f($x is copy) { $x += 1; $x }; f(<007>)`** was `007` under `-O`: an
  unboxed lane wrote the number of an allomorph and kept its string. A
  tagged number (an allomorph, a Duration) is no lane slot (`rtIntSlot`,
  `rtNumSlot`).

The two that are cnp's (a wrapped `&abs`, an augmented `.elems` in a hot
loop) are probes of the family and not touched.

After: 142 probes differ under `--exe` and 149 under `--exe -O`, listed.

Listed then (the next section took the first group), and why. They are the
compiled copies of what phases 1 to 4 fixed in the interpreter, and each is
a family:

- **What an array composer spreads and what a list keeps** (phase 4's
  itemization and holes: `stored-undefined-elements` 23, `undef-in-list` 13,
  `array-composer-sources` 13, `array-literal-spread` 12,
  `attribute-store-sources` 10, `undefined-item-sources` 5 and four smaller
  ones). Compiled code builds `[f()]` and `(…, $undefined)` with routines of
  its own.
- **Operators and smartmatch** (`smartmatch-meta` 10, 16 under `-O`;
  `operator-shortcuts` 6; `shortcut-guards` 4): a user infix over core
  types, a metaoperator over a junction, the `rt*` twins that ask no guard.
- **A pointy block's variable** (6) is written where the interpreter refuses
  the write, and **`.map`'s result** (6) is read whole.
- About thirty single probes in twenty families.
- **`--cnp` and `--jit`** have no tier in the gate yet.

### Phase 5, the composer, the array store and the contextualizers — built 2026-12-01

The second part: where compiled code had a copy of an interpreter routine,
it calls the routine. The copies were the largest group of the 142: what an
array composer spreads, what a store keeps of a Nil, a hole and an
undefined item (eight families, 81 probes).

- **The array composer.** The interpreter's per-item rule is
  `Interpreter::composeArrayItem`, moved out of `eval`: the item's value,
  and what the rule asks of the way the item is written (its node kind, a
  variable's sigil, a hyper call, a contextualizer; `ComposerItem`). The
  code generator emits a call for each item with those as constants. Its
  own case "mirrored the interpreter's per-item splice rules" from the
  syntax alone and predated phase 4: `[f()]`, `[do @g]` and `[%h.clone]`
  were one element, `[Nil]` kept the Nil. The six runtime helpers that
  case emitted (`rtOneArgArray`, `rtOneArgAtVar`, `rtOneArgItem`,
  `rtSpliceIfList`, `rtHyperItem`, `rtMarkList`) are gone.
- **Array assignment.** `rtArrayVal` was a second `coerceArray`, with a
  comment on each asking that the two agree. It is `coerceArray` now, plus
  the store's rule for a Nil element; a packed array's words and a Slip
  still to splice, which are the compiled side's own, stay in front of it.
  So a copied hole is a value compiled too, and an object with an
  `.iterator` assigned to an `@` gives its elements.
- **`@(…)` and `%(…)`** are `Interpreter::listContext` and `hashContext`,
  the two arms of `evalUnary`. Compiled code used the assignment routine
  for the first (`@($u)` was the Array `[Any]`, `@(Nil)` was empty) and a
  hash store for the second (`%$u` died "Odd number").
- **`:exists` on an element** asks `rtSlotExists`: a stored undefined is
  there. **`@a[0] = Nil` and `%h<k> = Nil`** store the default. **`for Nil
  { }`** runs once.
- **An attribute's default in a compiled class is computed for each
  instance**, through the `buildFn` a runtime-built attribute already had.
  It was evaluated once, when the class was registered: `has $.s = []` was
  one Array for every object, `has $.id = next-id()` one id, `has @.g = @g`
  what `@g` held before the program assigned it. No probe had this; the
  attribute-store family showed its last case. A literal default is still
  its value, which the plain fill stores without a call.

Cost, compiled with `-O` (user seconds, before → after): a composer
`[$i, $i + 1, 2]` in a loop 0.35 → 0.31; `my @b = $i, 2, 3` 0.34 → 0.35;
`@($r)` with `for @$r` 0.28 → 0.29; `my @b = @a` of 50 elements 0.30 → 0.33
and `for @a` of 20 0.21 → 0.23. The last two pay for what the copy skipped
(a copied hole, a bound element, a Nil). `coerceArray` made three passes
over a copied buffer; it makes one, with a single test for the element that
needs nothing, which the interpreter gains too.

The eight families: 81 probes differed under `--exe`, 4 do. Over all of
them, 142 → 65 under `--exe` and 149 → 72 under `--exe -O`, with no probe
newly differing.

Still listed, and why:

- **Operators and smartmatch** (`smartmatch-meta` 10, 16 under `-O`;
  `operator-shortcuts` 6; `shortcut-guards` 4): a user infix over core
  types, a metaoperator over a junction, the `rt*` twins that ask no guard.
- **A pointy block's variable** (6) is written where the interpreter refuses
  the write, and **`.map`'s result** (6, and 3 in two smaller families) is
  read whole where interpreted it is read as it goes.
- **`start` and `return`** (4), **CArray types** (4), **an undefined item**
  in four more spellings (a typed zen slice, a hash in a `for`, a Failure
  in a list), **`require`** (3), **a nested routine** (3, 4 under `-O`).
- Fourteen single probes in twelve families.
- **`--cnp` and `--jit`** have no tier in the gate yet.

### Phase 5, operators and smartmatch — built 2026-12-01

The third part: the operator group of the list, 20 probes under `--exe`
and 27 under `-O`. In 7 of them (13 under `-O`) the interpreter was wrong
too, and the binary had Rakudo's answer or a third one. So the tiers are
made to agree with Rakudo, at the routine both reach where there is one.

- **A user operator that meets the built-in's own candidates is refused.**
  `multi sub infix:<+>(Cool $a, Str $b) { "user" }; 1 + "2"` is the user's in
  Rakudo and interpreted, where the operator's candidates are weighed against
  the built-in's (`userInfixOverCore`). Compiled code cannot weigh them, and
  its refusal tested the parameter types with a list of its own, which took
  `Any` and `Cool` for broad: such a program compiled and answered 3. The
  test is one now, `UserInfix.h`, which the interpreter arms its weighing by
  and the compiler refuses by. A candidate that names one of the program's
  enums is refused too: an enum value is a core value (`Green` is an Int),
  and whether `Green + 1` is the user's is the same weighing
  (`userInfixForOperands`). Compiled, the candidate was called for any enum
  operand.
- **A Callable of no parameters is called with nothing** when it is
  smartmatched: `1 ~~ -> { True }`, `when -> { True }`, `(1, 2) X~~ -> {
  True }`. The interpreter called a pointy block with the topic and died; a
  bare block still takes its `$_`. `smartmatchCallArgs` is the one rule, and
  it now reads a compiled routine's signature too, which `rtSig` gives it:
  `(1,) X~~ &z` with `sub z() { True }` died compiled.
- **`X` and `Z` take a junction as one item of a side.** `(1, 2) X==
  (1|3)` is `(any(True, False) any(False, False))`: the interpreter spread
  the junction into two items (four results), and the binary threaded the
  junction over the whole cross (`any((…), (…))`), because `applyArith`
  autothreads before it reaches the cross. `zxOp`'s side, `applyArith`'s
  junction arm and the n-way `[X]` and `[Z]` (`nwaySide`, which was three
  copies of the side rule) all hold it whole.
- **A regex literal is a value as an operand.** `<a b> X~~ /a/` crossed a
  match of `$_` compiled; the general binary case uses `exVal`, as the value
  positions already did.
- **A hyper smartmatch matches a WhateverCode on its right**, as `~~` does:
  `(1, 2, 3) »~~» *.so` is `(True True True)`. It curried, interpreted and
  in plain `--exe`; `-O` emitted `say`'s argument without its own curry
  scope, so it agreed by accident and `say (… »+» *).^name` did not.
  `hyperSmartmatchOverCode` is the interpreter's rule and `Whatever.cpp`
  says the same; `-O`'s one-argument built-ins take their argument as any
  call does (`exArg`). `»!~~»`, like `!~~`, curries, as Rakudo has it.
- **A class's own `subst-mutate`** is called compiled: `substMutate`, which
  both sides call, leaves an object to its method.

`t/siblings/run.raku --prune` takes a listed probe off a tier's list when
the tier now refuses it: a bundled program runs the interpreter.

Cost: none measured. The arms are behind a junction, a WhateverCode or a
regex literal operand, a refusal changes no compiled program that compiles,
and the interpreter's Int and Str fast paths are untouched.

The operator group: 20 → 0 probes differ under `--exe` and 27 → 0 under
`-O`, eight of them by a refusal. Over all, 72 → 52 under `--exe` and 79 →
52 under `-O`, with none newly differing (the 72 and 79 count the seven
probes each that another commit listed after the second part). Against
Rakudo, 13 more probes agree.

Still listed, and why:

- **A pointy block's variable** (6) is written where the interpreter
  refuses the write, and **`.map`'s result** (6, and 3 in two smaller
  families) is read whole where interpreted it is read as it goes.
- **A curried subscript** (5) and **a return type's parent** (2), listed
  by another commit on 2026-12-01.
- **`start` and `return`** (4), **CArray types** (4), **an undefined item**
  in four more spellings, **`require`** (3), **a nested routine** (3).
- Twelve probes in ten families.
- **`--cnp` and `--jit`** have no tier in the gate yet.

### Phase 5, a pointy block's variable and a map's readers — built 2026-12-01

The fourth part. Both groups were compiled code reading a value its own way
where the interpreter has a routine.

- **A pointy block's variable** (`if X -> $t`, `with`, `orwith`, `given`)
  is bound as the interpreter binds it (`bindPointyVar`): the value out of a
  Proxy, one item (`with @a -> $t { $t.raku }` is `$[1, 2]`), and read-only.
  Compiled, it was a plain variable. `rtPointyBind` gives it the binder's value, and
  a write to such a `$t` is refused at compile time, as a write to a
  read-only parameter already was (`checkWritable`).
- **A map's result, read as the interpreter reads it.** A `.map` or `.grep`
  over a list that is all there is a Seq that runs its block as it is read.
  Compiled code called the same `.map` and then read the result with
  helpers of its own:
  - an index (`@a.map(* + 1)[*-1]` died "out of range": nothing was read).
    `readLazyForIndex`, moved out of `evalIndex`, reads a lazy base as far as
    the key reaches and a key that is a map result whole; `idxW`,
    `rtIndexGet`, `rtIndexAdverb` and `evalIndex` ask it;
  - an adverb (`%h{@a.map(…)}:exists` asked about one key). A key that is a
    list value is a slice, as `rtIndexGet` already had it; `rtIndexAdverb`
    answers each key;
  - a store (`@b[@a.map(…)] = …` stored the whole list in one element). The
    interpreter decides at run time whether a call's result is a slice; the
    slice store is `Interpreter::sliceStore` now, out of `evalAssign`, and
    compiled code makes the same test (`rtManyKey`, Codegen's `runtimeSlice`)
    for a subscript that is a call;
  - an `@` parameter (`sub f(@v)` bound the Seq where the interpreter binds
    the List it caches into). `bindAtParam` is the binder's `@` arm, which
    compiled code's `rtSigilArg` calls;
  - a slip (`|@a.map(…)` slipped nothing, `|Buf.new(1, 2)` one Buf):
    `rtSlipShallow` is the interpreter's `slipOf`;
  - a `for` over `.produce` (all its steps ran before the first iteration).
    A view of a list that is all there is read at once when its callback is
    none the program could watch, and a compiled block looked like a
    built-in to that test: `CodeInfo::programCode` tells them apart.

Moved to `codegen/Whatever.cpp` for room (`Codegen.cpp` is at its
ceiling): `hasStarLit`, `isSliceSubscript` and the `ctl*` path walks.

Cost, compiled (user seconds, plain `--exe` and `-O`, before → after,
interleaved best of five): a sub with an `@` parameter called 15 million
times 0.51 → 0.52 and 0.31 → 0.31; `@b[k($i)] = $i` and `%h{$s.uc} = $i`
5 million times 0.45 → 0.46 and 0.36 → 0.38; `my @c = |@a, 4` a million
times 0.10 → 0.10 and 0.10 → 0.09; `with $i -> $t { $s += $t }` 20 million
times 0.17 → 0.19 and 0.11 → 0.13, which is the read-only mark the
interpreter's binder sets too (about a nanosecond an iteration). Each of the
first three has a test in front for the case with nothing to do (a plain
Array, a key that is no list), and a plain Array slips as it did. The
interpreter's own times are unchanged.

Still differing in this group: `for @a.grep(PRED) { … }` with `$_` runs
PRED over the whole array before the first iteration, interpreted
(`grepArrayView`, which finds the positions a write to `$_` goes back to).
The binary interleaves, as Rakudo does. The view's walk counts its
iterations up front for a LAST phaser, so making PRED lazy there is a
change to that loop of its own (2 probes).

Probes: 52 → 38 under `--exe` and 52 → 38 under `-O`, none newly
differing. Eight now run compiled and agree (the map readers, `produce`
in a `for`, `(Nil, Failure)` slipped); six are refused, each a write to a
pointy block's variable, which the bundled interpreter then reports as
Rakudo does. The six still differing
that are not listed (`kernel-grid-read` ×3, `kernel-inline-str-methods` ×2,
`multi-dispatch-cache-shapes/callsame-shapes`) came with their families'
commits and differ at the commit before this one as well.

### Phase 5, `start` and `return`, a scalar as a list, CStruct — built 2026-12-01

The fifth part: three groups of the list. The undefined item turned out to
be one spelling of a wider class, the positional read of a scalar, which
compiled code had no rule for at all (`5[0]` was Nil).

- **A routine a worker runs owns its `return`** (`Promise.start(&g)`, `sub
  { return 5 }`). A worker's first frame is marked as outside every routine
  when it was spawned in the mainline, so that `start { return }` has nothing
  to leave; the mark was applied to a sub too, and its own `return` died.
  `callCallableRaw` applies it to a bare block only. The interpreter was the
  one wrong here.
- **A scalar is a one-item list.** The interpreter's rule (the value at 0 and
  `*-1`, a Failure past it, `[*]` the one-element list, a slice failing as a
  whole) was the tail of `evalIndex`; it is `scalarAsListIndex` now, and
  compiled code's `rtIndexGet` reads by it for a defined scalar, a type
  object, a Regex and an object with no AT-POS (`rtScalarAsListBase`).
  An undefined value is an empty container when a variable or an element
  holds it (`my Int $x; $x[1]` is Any) and the one-item list when it is
  bound: a bare type object, a parameter, a pointy block's variable
  (`sub f($x) { $x[1] }; f(Any)` is a Failure, as in Rakudo). The
  interpreter decides by the base's node and the variable's read-only mark,
  compiled code by Codegen's `readonlyVars_` (`rtIndexGetC`, `rtIndexGetB`).
  A curried subscript reads its argument as `{ $_[1] }` does, which is a
  container in both tiers (below). An arm of `evalIndex` that answered Any
  to every subscript of an untyped undefined item, whatever its adverb
  (`$x[0]:exists` was Any), is gone; the general path answers each.
- **`X[N..*]` compiled** was a plain Array's alone (`rtSliceFrom`): a Range,
  a Seq and an element gave `()`, a Str its substring. Anything else is now
  the interpreter's subscript. A regex literal subscripted (`(/a/)[0]`) is
  the Regex (`exVal`), not a match against `$_`.
- **`X{*}` is `X{X.keys}`** for anything but a Hash (`whateverKeySlice`,
  both tiers): `()` for an undefined item, a Pair's value, what a class's
  AT-KEY gives for its keys. An associative read of a plain Array is a
  Failure, as of a scalar (it died at once), and a Capture's missing name is
  Nil.
- **A CStruct class keeps its `repr` compiled** (`nativesizeof` was 8 for
  every struct). Its fields live in native memory, which a compiled
  method's `$!a` does not read, so a native-memory class with methods is
  refused; one of fields alone compiles.

Cost, compiled (user seconds, plain `--exe` and `-O`, before → after,
interleaved best of five): three million reads of `@a[$i]`, `@g[$i][$j]`
and `%h<a>[$i]` 0.35 → 0.36 and 0.26 → 0.27; three million calls reading a
parameter's element 0.14 → 0.15 and 0.05 → 0.05. The scalar test sits
where an Array read with an Int key never passes (first placed in front of
every read, it cost 6–12%). The interpreter's times are unchanged.

Still differing, found here, and each a class of its own:

- **A block's `$_` is raw-bound to its argument** in Rakudo: `{ $_[1]
  }(Any)` is a Failure, `{ $_ = 5 }(1)` dies, and `$f($u)` writes through
  to `$u`. Here it is a plain variable, and the topic of `for Any` and
  `given Any` too, in both tiers (`scalar-as-list`, 4 probes in known.txt).
  `*.[1]` stays that block's equal: `curried-subscript-is-the-subscript`
  holds the two together.
- **A lazy key on a scalar**, `my @k := 0..*; 5[@k]`, is `()` interpreted
  (Rakudo `(5,)`; from 1, X::OutOfRange): the key is read only as far as it
  is materialized. `('foo',).map(*.[1..*])` is that `()` interpreted and
  the Failure compiled.
- **`@a<x>:delete`** is Any, both tiers; Rakudo's is a Failure.

After: 24 probes differ under `--exe` and 24 under `-O` (38 before), none
newly; 14 came off each tier's list. Interpreted, seven probes now agree
with Rakudo and came off known.txt (a routine run by `start`, `X{*}` on an
undefined item, the decontainerized index); the four new ones are the block
`$_` above and `@a<x>:delete`. New family: `scalar-as-list`, 36 probes.

### Phase 5, adverbs, a call's arguments, return types, lazy keys — built 2026-12-01

The sixth part, from the curried-subscript, return-type and lazy-index
probes still listed. Each turned out to be a routine of the interpreter
that compiled code, and sometimes the interpreter itself, went around.

- **A subscript with adverbs is the interpreter's** on any base. Compiled
  code had its own reader (`rtIndexAdverb1`), which keyed a `:p` pair by
  the index as text (`@a[1]:p` was `"1" => 11`), answered `[]` for a Range
  or a Str and had no `:!k`. `rtIndexAdverb` now hands every subscript to
  `subscriptOn` but one Str key of a plain Hash or one Int index of a plain
  Array under `:exists`/`:!exists`/`:delete`, which it answers itself
  (`rtIndexAdverbPlain`, faster than the old reader: an `:exists` loop
  14–19% compiled). New family `subscript-adverbs`, 19 probes.
- **A call checks its arguments against the callee's signature**, whatever
  the callee. The interpreter took a named argument as a bare block's topic
  (`({ $_ })(a => 1)` was the Pair) and as a curried subscript's or
  method's argument (`(*.<a>)(a => 1)` read `.<a>` of it); Rakudo dies.
  Every WhateverCode now takes its stars' worth of positionals and no named
  argument, and a block with no signature or an empty one no named argument
  unless its body may read `%_` (blockTakesAtArgs). Compiled code called a
  value without the check (`RT.callCallable(code, args)`) and its blocks
  bound what came; it now passes `arityCheck` as `evalCall` does, and
  `callCallableRaw` checks a compiled closure by its signature:
  `checkCallArity` (moved out of `callCallableRaw`) and
  `refuseUnknownNamed` (shared with the proto's named check). A call with
  no Pair and a count in bounds is decided inline.
- **`».&code` is one routine**, `hyperCodeCall`, out of the MethodCall
  eval: compiled `rtIndirectMethod` mapped the rows without descending
  (`((1, 2), (3, 4))».&f` was `(1 3)`) and ignored `is nodal`, which a
  compiled sub now carries; and Codegen curries the `*` in a method-call
  expression (`».&(*.[0])` died "No such method ''"). New family
  `call-binds-arguments`, 26 probes.
- **A return type checks what Rakudo's does.** `checkRetType` let every
  undefined value through (`--> Int` returning Any), a Junction through any
  type but the seven it named (`--> Any`, `--> Cool`) while refusing one
  for `--> Junction`, and a Seq through `--> Positional` (the binder's bind
  failover). The parser dropped a container's type parameter (`--> Positional[Int]`
  took `[1]`); it keeps it now, and the check asks `~~` as a parameter of
  that type does (`typeArgsKnown`, out of the binder). A Hash binds an
  `Iterable` parameter. Compiled code skipped `--> Any:D` and a constant
  naming a type (`my constant Num-ish = Numeric`); `retCheckOf` checks both.
- **A lazy key is read as far as the base reaches**, read or written.
  Compiled `rtIndexGet` flattened `0, 1 ... *` to what had been produced
  (`@a[0, 1 ... *]` was two of three) and now asks `subscriptOn`; the
  interpreter's slice store did the same, or grew the array to the whole
  `lazy ^9`, and now takes the keys a read takes (`lazyIndexKeys`, out of
  `evalIndex`). New family `lazy-index-key`, 18 probes.

Cost, compiled (user seconds, plain `--exe` and `-O`, before → after,
interleaved best of five): six million calls through a variable 0.20 →
0.21 and 0.19 → 0.19 (the inline test; through the two routines it was
11–15%); six million `:exists` 0.36 → 0.31 and 0.31 → 0.25; six million
typed returns 0.24 → 0.24 and 0.12 → 0.13. The interpreter's times are
within 2%.

After: 17 probes differ under `--exe` and 17 under `-O` (24 before), none
newly. Interpreted, 23 probes now agree with Rakudo (22 return types and
`key-on-pair`); two join known.txt, both old: a bare block reading `%_` has none, and a
`--> Positional[T]` over a type capture stays unenforced.

Still differing, found here:

- **An itemized lazy key**, `my $s = (0, 1 ... *); @a[$s]`, slices here;
  Rakudo takes it as one item and dies counting it.
- **A trailing `:delete`** shortens an array here; Rakudo 2026.09 keeps
  its length, or not, depending on how much of it was reified.

### Phase 5, a type's name in both tiers — built 2026-12-02

The seventh part, from the lowercase-type, imported-subset and
qualified-name probes still listed. Each is one question asked two ways:
what type a declaration's name stands for, and what a qualified name holds.

- **A `constant` naming a type is that type**, in every declarator and both
  tiers. Compiled, the constant was a C++ global no scope held, so
  `constant Al = Int; sub g(Al $x)` bound a Str and `my Al $v; $v = "s"`
  stored it. Codegen now collects every `constant N = SomeType` at any depth
  and rewrites each type the program spells with one before it reads any
  (`resolveTypeConsts`, in `codegen/TypeConsts.cpp`): parameters,
  `-->`, pointy and loop signatures, attributes, variables. One declared
  twice or as a type expression, and one inside a type's arguments, is
  refused. The interpreter read `my Bl $w` as a type called Bl (mainline
  and in a block) and `Array[Bl]` as unresolved, binding anything;
  `typeAliasIn`/`typeAliasTarget` now read a parameterized name part by part
  (`mapTypeArgs`), and an unpassed optional's default and a native routine's
  typed store resolve the name where it was written.
- **A lowercase name is a native only when it is one.** Both tiers took
  `foo_t`, `buf8` or a lowercase subset for a native by its first letter,
  so `my foo_t $x; $x = 5`, `$!y = 5` into a `has foo_t $.y` and an `is copy`
  parameter went unchecked. `nominalDeclType` (Ast.h) is the one test: a
  name that is no native, or a class the program declares under a native's
  name (`class long`). `typedDefault` takes natives by their exact names.
- **A compiled `$!x = v` checks the attribute's type** (`rtAttrStore`); a
  plain attribute keeps `rtAttrNil`.
- **A qualified `&` name is what the interpreter reads**: `&Foo::bar`,
  `&GLOBAL::nope`, `&OUR::x` compiled were taken for builtins; they go to
  `varNamed` now, and `&CORE::uc` under a program's own `sub uc` is refused
  (compiled subs answer to their names as builtins do).
- **The compiled scope is a routine's declaring scope** (`declScopeOf`), so
  `.signature`/`.returns` of a compiled sub name an imported type in full.
- **`.$m()` with a Str in `$m`** is no method name (`methodVarInvocable`),
  and **`self!priv` on a type object** finds the private method in both
  tiers (`privateCallFirst`).

New family `type-name-in-both-tiers`, 18 probes; `qualified-miss` and
`subset-imported` grew by 4 and 3.

Cost, interpreted (user seconds, interleaved best of five, before →
after): a `my Int $w; my Str $q` in a loop of three million 1.17 → 0.99
and two million calls leaving `Int $m?, Int :$n` unpassed 0.67 → 0.58
(`typedDefault` no longer compares an uppercase name against the native
names; with the lowercase tests in place and not that, they were 13% and
17% slower). Attribute stores and typed stores retire the same
instructions as before; compiled, all four are unchanged.

After: 10 probes differ under `--exe` and 10 under `-O` (17 before), none
newly; a `-O` lane no longer writes an Int into a `class long`'s slot.
Interpreted, 19 listed probes now agree with Rakudo (18 of `lowercase-types` and
`subset-imported`'s `parametric-with-local-class-in-package`), and none joins
known.txt.

Still differing, found here:

- **A parameterized attribute type** takes any Array: `has Array[Int]
  $.a` stores `[1]`, which Rakudo refuses.
- **Buf, Blob and IO::Path** are not refused on a typed store in either
  tier (`my Buf $b = "s"` passes).
- **A native int attribute** takes `2**70` in the interpreter.
- **`my foo_t $x := 5`** binds unchecked.
- **`require` imports** (3 probes in `require-imports`) need the
  compile-time clash and MissingSymbols checks; compiled subs are not in
  the Env the runtime check reads.

### Phase 5, `use fatal`'s calls, an overridden accessor, a deferring multi — built 2026-12-02

The eighth part, from the four tier differences no list held (the gate
failed on them every run): a negative index under `try`, an accessor a
subclass overrides (two probes), and `callsame` in a multi method. Each
turned out to be a class of its own.

- **`use fatal` throws what a subscript or a prefix hands back.** In Rakudo
  `@a[$k]` is a call (`postcircumfix:<[ ]>`), and so is `+$s`, so a `try`
  block — which is under `use fatal` — throws their Failure where it is
  handed back: `try { my $x = @a[-1]; … }` dies. Both tiers ran on with
  the Failure. Index and Unary nodes carry `fatalExempt` now, the
  interpreter's eval and Codegen's `fatalCallSite` check them, and
  `markFatalExempt` (in Ast.h, shared) marks a loop's and a statement
  modifier's condition too: `1 if f()`, `while f() { }`, `repeat … while`,
  `loop (;f();)` tested the Failure in Rakudo and threw here, a call's
  included. `defined X` exempts X compiled as interpreted. Compiled,
  `use fatal` outside a `try` is refused.
- **A Failure indexed is the Failure** (`@g[-1][0]`), compiled as
  interpreted (`rtIndexGet`); compiled `:delete`/`:exists` read a negative
  index from the end (`@a[-1]:delete` removed the last element) and now
  hand it to `subscriptOn`, which answers the Failure.
- **`$.x` in a method is `self.x`** compiled when anything else in the
  program declares `x` — a subclass's method or attribute, a method of the
  attribute's own class (`accessorMayBeOverridden`, codegen/ClassRefusal.cpp);
  it read the attribute directly.
- **A multi whose candidate defers** (`callsame`, `nextsame`, `callwith`,
  `nextwith`, `nextcallee`, `samewith`) is the interpreter's: the native
  dispatcher keeps no candidate list, and the call died "not in the
  dynamic scope of a dispatcher" (`multiDefers`, codegen/MultiOrder.cpp),
  multi subs and multi methods alike.
- **`typeAliasTarget`'s cache is locked.** Concurrent `start` blocks
  dispatching a multi filled it at once: 8 runs in 60 of
  `multi-dispatch-cache-shapes/threads` crashed or hung (an old race, since
  2026-09, that the gate had been reporting as load noise).

New family `fatal-subscripts-and-prefixes`, 13 probes;
`kernel-inline-str-methods` grew by 3 and `multi-dispatch-cache-shapes` by 2.
`varNamed` moved to InterpreterCalls.cpp (InterpreterBinding.cpp was at
its ceiling).

Cost: interpreted, the same instructions within 0.3%; compiled, an index
read retires 0.4% more and one in a `try` 4% more (its throw check), with no
time between them (0.16–0.17 s, 0.04–0.05 s).

After: the tier gates pass with no unlisted difference for the first time;
10 probes differ under `--exe` and 10 under `-O`, all listed.

Still differing, found here:

- **`andthen`, `notandthen`, `^^`, `orelse` and `xor`** exempt their left
  side from `use fatal` here; Rakudo throws its Failure. (`orelse` is
  exempt for S04-exceptions/fail.t's `fails-like`.)
- **Compiled `use fatal` outside a `try`** is refused, not compiled.

### Phase 5, a proto, a store into a held container, a Pair's value, a scalar as a list — built 2026-12-02

The ninth part, from four of the ten listed tier probes (a proto method in a
`callsame` chain, `$o.a = 1..3` into an `is rw` array, `$p.value = 5` on
`a => 1`, `$v[0]` on a Version). Each was the visible end of a wider class.

- **A bare `proto … {*}` is no candidate.** Compiled, a proto method was the
  group's first candidate, so every call answered `*`; a proto sub with a
  typed signature sorted first and did the same (`proto p(Int $) {*}`), and
  a proto with a body of its own lost the body (`<int>` was `int`).
  `bareProto` (Ast.h) is now the one test, the interpreter's `isProto` and
  codegen's `protoNotCandidate` (codegen/MultiOrder.cpp) both read it: a
  bare proto leaves the native dispatcher (a lone one still answers
  X::Multi::NoMatch), a proto with a body is the interpreter's.
- **`@a = …` and `%h = …` keep the container.** Compiled, the variable took
  a new Array or Hash, so whatever else held the old one kept the old
  contents: `my $r = @a`, a routine's `@p` (`sub f(@p) { @p = 5, 6 }` left
  the caller's array alone), `my @x := $o.a`. `rtArrayAssignTo` and the new
  `rtHashAssignTo` refill it in place when another Value shares it, as the
  interpreter's store does; one no one else holds is replaced as before.
  And `$o.a = 1..3` into an `is rw` `@` attribute stored the Range as one
  element: `rtAccessorAssign` handed the value over in a `$` variable, which
  itemized it.
- **A Pair of a value refuses `.value = …`; a Pair of a variable writes
  it.** Compiled, `a => 1` took the write; now a Pair whose value names no
  container is read-only (`rtPairRO`, the interpreter's markPairValueRO).
  A compiled Pair cannot hold a native variable's container, so a program
  that writes a Pair's `.value` and builds a Pair of a container
  (`a => $x`, `Pair.new(k, $x)`) is the interpreter's (`pairCellRefusal`).
  Compiled `.value++ for %h.pairs` died "Target is not assignable"
  (`accessorRef` knows a Pair now), and the interpreter's `Pair.new('a', $x)`
  copied $x where Rakudo binds it.
- **A scalar of any kind read positionally is a one-item list.** A Version,
  an IO::Path read Nil compiled; a Date, a DateTime, a Set, a Bag, a Map, a
  Promise read (Any) in both tiers; `%h[1]` was (Any), not out of range;
  `5[$i]` with `$i = -1` was 5, not a Failure. `rtScalarAsListBase` and
  evalIndex's tail take every kind but the positional ones (a Buf, a Blob, a
  CArray, a Pointer, IO::Path::Parts), and `*-1` counts one item (a plain
  Hash's pairs).

New families `proto-is-the-group` (12 probes), `assignment-keeps-the-container`
(11), `pair-value-container` (9); `scalar-as-list` grew by 4.

Cost: interpreted, the same time (1.55–1.56 s, 0.65 s). Compiled, an `@a = …`
or `%h = …` into a container another name holds retires 7.5% more
instructions (it now refills it; before it replaced it, and the other name
kept the old contents), one no one else holds 1.4% more (0.28–0.31 s,
0.28–0.29 s); a Pair built retires 0.6% fewer.

After: 6 probes differ under `--exe` and 6 under `-O`, all listed: the
for-grep pair, three `require` imports and a documented LTM gap; four
listed ones now agree and are pruned.

Still differing, found here:

- **`for @a.grep(…)`** (2 probes) runs the grep first interpreted, as
  recorded in the part that found it.
- **`Pair.new('b', @a[0])` and `b => @a[0]`** copy the element in the
  interpreter; Rakudo binds it.
- **`5[$i]:exists`** with `$i = -1` is True in both tiers (evalIndex's
  adverb arm reads -1 as the item, for a `*-1` resolved against no length).
- **`$p.value++` on `a => 1`** is X::Assignment::RO here, X::Multi::NoMatch
  in Rakudo.
- **`\(1, 2, :k(3))[*-1]`** is the named `k => 3` in both tiers; Rakudo
  counts the positionals only and answers 2. Older than this part.

### Phase 5, an import that meets the program — built 2026-12-02

The tenth part, from three of the six listed tier probes (`use Foo; sub
foo …`, `require Foo <&foo>; sub foo …`, `require Foo <&nope>`). Compiled,
an import was never checked against the program, and the class was wider
than the three.

- **A routine of the program's own beside an imported one.** A compiled
  call to the program's own routine is static, so it saw no import: `use
  Foo; sub foo …` answered the local `foo` in either order, with a tag and
  in a block, where the interpreter refuses the clash (X::Redeclaration); a
  local `multi infix:<+++>` lost the module's candidates (`"a" +++ "b"` was
  X::Multi::NoMatch); `sub g { use Foo; foo(1) }` called the outer `foo`.
  And `{ use Foo }; foo(2)` ran: the compiled import lands in the program's
  scope. A program that declares a routine named like one an embedded
  module exports, or imports a module inside a block or routine, is the
  interpreter's (`importClashRefusal`, codegen/Refusals.cpp).
- **A compiled `require` loads as the interpreter's.** `rtUse` takes
  `isRequire`: a bare `require` imports nothing, and a list is checked by
  `requireSymbolsImported`, the UseStmt arm's lambda made a member both
  call. `require Foo <&nope &gone>` was ignored compiled.
- **A binary knows its modules' export tags.** A binary carries a module's
  AST, not its source, and `scanExportTags` reads the source: `use Foo
  :nosuch` was ignored in every binary tier (`--exe`, `-O`, `--bundle`).
  `emitModuleTable` runs the same scan at compile time and registers its
  answer (`rakuppRegisterModuleTags`); the embedded load checks the tags
  as the parse path does.

`require-imports` grew by 14 probes (`import-meets-*`); 9 are listed for
Rakudo, which refuses these at compile time where the interpreter throws
the same exception at run time.

Cost: none measurable. A binary that `use`s and `require`s a module and runs a
loop of its routines retires 672.73M instructions before and 672.66M after;
interpreted it runs in 8 ms on both builds.

After: 3 probes differ under `--exe` and 3 under `-O` (6 before), all
listed: the for-grep pair and a documented LTM gap; the three `require`
imports now agree and are pruned.

Still differing, found here:

- **`require Foo <&foo $lex>`** does not compile to C++ (an imported `$lex`
  is emitted as a native local) and bundles; older than this part.
- **A class, a constant or an `our` variable of the program's own named
  like an export** is the program's in both tiers; Rakudo refuses the
  redeclaration.
- **A module that builds its own `EXPORT`** has no tags the scan can read,
  so a missing tag passes in every tier, as before.

### Phase 5, a loop reads its source as it goes — built 2026-12-02

The eleventh part, from the last two listed tier probes (`for-grep`,
`statement-for-grep`). They were the interpreter's: the binary interleaved
the grep and the body as Rakudo does, and the interpreter ran the grep over
the whole array first. The class is a loop, or a reader, that runs its
source ahead of what it reads, and it had two causes.

- **grep's view of an Array.** `for @a.grep({…}) { $_ = … }` writes the
  array's own elements, and finds them through `grepArrayView`, which ran
  the matcher over every element before the first iteration. So did every
  reader of the view: `last` and `next` in the body, an `is rw` or `<->`
  parameter, a `LAST`, a `push` in the body (not walked), `my \x =
  @a.grep({…}).first` (the matcher ran to the end), and `for
  @a.grep({…}).first { … }`, which ran it twice. The view (`ArrayView`,
  Interpreter.h) now finds a position when the reader asks for the next
  one; `.head(n)` and `.first` stop at what they take, and a `.first`
  source is read once, as the view (both loop forms).
- **A `LAST` phaser over a live source.** A loop learns a live source's
  end by asking for one more element, and it asked before the body, so
  the source's block ran ahead whenever the body had a `LAST`: `for
  (^3).map({…}) { …; LAST {…} }` was `m0 m1 b0 m2 b1 b2`, over a map, a
  gather, a file's lines, with one parameter or several or a
  sub-signature. The loop now asks after the body, where it would pull
  anyway, and runs `LAST` there (`lastAfter`, and the array walk's
  `pulls`).

A new family, `loop-reads-as-it-goes` (32 probes): 26 differed before, 30
agree now, and 2 are listed (below).

Cost: a loop over a grep of a 2,000,000-element Array retires 0.6% more
instructions (3.744 G to 3.765 G summing, 5.207 G to 5.237 G writing: the
view asks for each position through a call), and a map loop with a LAST
0.6% fewer (9.670 G to 9.616 G); wall clock within noise (0.146 to 0.151 s,
0.396 to 0.390 s).

After: 2 probes differ under `--exe` and 2 under `-O` (3 before), all
listed: the documented LTM gap and `@a.grep(…)»++`, which a binary
answers with "Undefined routine" (older than this part; the new family
found it). The for-grep pair agrees and is pruned.

Still differing, found here:

- **`for @a.grep({…}).head(2) { $_ = 7 }`** writes nothing back: a
  `.head(n)` over the view is a lazy Seq, and the loop reads copies.
  Rakudo writes the array. Older than this part (listed).
- **`@a.grep({…}).first = 4`** is X::Assignment::RO; Rakudo assigns the
  element. Older than this part (listed).
- **A `.first` that finds nothing** in a `for` that writes `$_` runs its
  matcher twice: the view answers nothing, and the loop evaluates the
  source again.

### Phase 5, `--cnp` and `--jit` in the gate, and what their shortcuts ask — built 2026-12-03

The twelfth part: the last two tiers the phase names. `t/siblings/run.raku
--tier=jit` and `--tier=cnp` run each probe again in the same interpreter
with its loops tiering up on their first iteration, the lanes of
`t/jit/run.raku` (`--jit=sync,threshold=0,nocache`, `--cnp=threshold=0`),
and compare the two runs. Nothing is built, so nothing bundles: a probe
whose loops the tier cannot lower agrees by running as it did. Each tier
has its list, `known-jit.txt` and `known-cnp.txt`, and both start empty.

The first run: `--jit` agreed on every probe, and `--cnp` differed on the
three `tiers-agree` probes the first part left to it (a wrapped `&abs`
and an augmented `.elems` in a hot loop, and a Duration in a loop). Each
was a shortcut of the kernel's that asked less than the interpreter's own
path, and the class, probed in a new family (`tier-shortcuts-ask`, 22
probes, all entered by cnp and most by the JIT), was wider and reached
`-O` and the JIT too:

- **A wrapped built-in.** cnp calls a built-in the program did not shadow
  straight through its function, and a `wrap` is no shadow: `&abs.wrap(…)`,
  `&sqrt`, `&chr`, a wrapper that calls `callsame`, all ran the bare
  built-in. The interpreter had four hand-written copies of the question;
  it is one member now (`builtinWrapped`), and the kernel's route asks it;
  until a program wraps something (`g_anyWrap`) it is a load.
  (`-O` refuses `.wrap`, part one.)
- **An augmented `.elems`.** The kernel's array length (`rk_cnp_alen`)
  answered the built-in under `augment class Array`; it asks `pristine()`
  first, as the interpreter's shortcuts do.
- **A number with a tag.** cnp unboxed a value with an enum tag but not
  with a `hashKind`, so a Duration, an Instant or an allomorph rode a lane
  as a bare number (`$d += 1` a Rat, `<2.5e0>` a Num); and its operators
  called `applyArith` by a `std::string`, the overload that does not tag
  an Instant or Duration result, where every compiled operator reaches
  `applyArithLit`; and its prefix `-` and `+` were `0 - $x` (`-$d` a Num).
  The lanes exclude a tagged value (as `rtIntSlot` does), and the kernel
  calls `applyArithLit`, `rtNegSlow` and `rtPlus`, what Codegen emits.
- **A copy of a tagged Int under `-O`, and so under `--jit`**, which emits
  its kernels through Codegen: the statement lane `$t = $x` read `$x`'s
  int64 under `rtIntBox`, which an allomorph and an enum pass, and stored
  a bare Int (`IntStr 5` became `Int 5`, `b` became `1`). Arithmetic drops
  the tag, a copy keeps it: a copy asks `rtIntCopy`.

Cost: a cnp loop that calls `abs` 3,000,000 times retires 1.6% more
instructions (4.265 G to 4.332 G: the lanes' tag test; the wrap question
cost 5.5% before `g_anyWrap` made it a load), wall clock 0.162 to 0.163 s;
a `-O` loop that copies an Int 20,000,000 times retires 3.3% more (3.674 G
to 3.794 G: the copy's guard asks two tags), 0.116 to 0.120 s. A cnp
`.elems` loop and a Rat loop are unchanged (425.8 M, 2.017 G).

After: every probe of the gate (4,046) agrees under `--jit` and under
`--cnp`, and both lists are empty; `--exe` and `-O` differ on the 2
listed, as before. `t/jit/run.raku --cnp` enters a kernel in 41 of its 41
tier-up cases.

Still differing, found here:

- **`augment class Array { method elems … }`** cannot be referenced:
  Rakudo's own compile dies on it, and `augment class Int { method abs … }`
  is refused ("already has a method"), where rakupp replaces the method.
  The probes stay in `tiers-agree`, listed against Rakudo.
- **Simple numeric loops** (`while $i < N { $s += $i; $i++ }`, `for ^N`)
  are lowered by neither tier: the interpreter's own loop kernels take
  them first, so the tiers' gate reaches loops with a call, a method or a
  boxed value in them.

### Phase 5, an in-place hyper steps the containers it is handed — built 2026-12-03

The thirteenth part, from the last listed `--exe` probe of the eleventh
(`loop-reads-as-it-goes/grep-hyper-postfix`): `@a.grep({…})»++` was
"Undefined routine 'hyper-postfix:<++>'" in a binary. It was not the grep:
every hyper postfix was, `@a»++` too. The parser spells `»++` as a call to
`hyper-postfix:<++>`, an arm of the interpreter's evalCall, and codegen sent
the name to the built-in table, which has no such routine. The hyper prefix
(`++«@a`, a Unary) was refused already, so the binary bundled it.

The class around it was the interpreter's, and wider:

- **A binary and a hyper postfix.** Codegen refuses a `hyper-` call name as
  it refuses `++«` (`builtinCall`, one arm with `hyper-with:`), and the
  program bundles. The parser's other names for the interpreter's own arms
  (`__sym-lookup`, `__qx__`, `__radix`, `atomic-fetch`, `cas` …) were
  probed in a binary and agree.
- **Which containers an in-place hyper steps.** A `for` loop finds the
  containers behind its source with eight helpers (`derefArrayAlias`,
  `valuesArrayAlias`, `reverseArrayAlias`, the grep, slice and ends views,
  `valuesAliasSource`, `scalarListAlias`). `»++` asked three of them, and
  `++«` none, so `@a.reverse»++`, `@a.values»++`, `@a[*]»++`,
  `%h.values»++`, `%h<a b>»++`, `($x, $y)»++`, `++«@a.grep(…)` and
  `--«@a[0, 2]` stepped copies. One member now asks them all in turn
  (`containerSlots`, InterpreterCalls.cpp), and both hypers go through it
  (`hyperInPlace`). What a view answers is a List, as in Rakudo (`say
  @a.reverse»++` was `[2 1 0]`, the grep arm's too).
- **Two sources the loop missed.** `.skip(n)` hands back containers as
  `.head`/`.tail` do (`endsArrayView`; a binding `my \x = @a.skip` takes
  the Seq, not an element), and `%h{*}` is `%h.values`
  (`valuesAliasSource`): `for @a.skip(1) { $_++ }` and `for %h{*} { … }`
  wrote nothing.

A new family, `hyper-steps-containers` (39 probes): 17 differed from Rakudo
before and 30 differed under `--exe`; all agree now.

Cost: `for @a.skip(1) { $s += $_ }` (a 1,000-element array, 2,000 times)
retires 15% more instructions (3.391 G to 3.906 G), 0.137 to 0.156 s: it
walks the array's own containers now, not a copy, which is what `for @a`
(3.62 G), `for @a.head(999)` (3.92 G) and `for @a[1..*]` (3.97 G) cost
already. `++«@a` (10 elements, 200,000 times) retires 0.9% more (2.002 G to
2.019 G; a plain variable goes straight to the old path: asking the eight
helpers cost it 2.9%), and `@a.grep(* > 500)»++` 1.1% more (3.454
G to 3.492 G), 0.138 to 0.144 s. `%h.values»++` over 1,000 keys costs what
the writes it used to drop cost (1.691 G to 2.144 G).

After: `loop-reads-as-it-goes/grep-hyper-postfix` comes off
`known-exe.txt` and `known-exe-O.txt`, which leaves one probe on each (the
LTM gap, `ltm-nested/multi-token-candidates-documented-gap`); `--jit` and
`--cnp` agree on every probe (4,001 run).

Still differing, found here:

- **`.map` over the same sources** writes nothing: `@a.reverse.map({ $_++
  })`, `@a[*].map(…)`, `%h<a b>.map(…)`, `@a.skip(1).map(…)`,
  `@a.grep(…).map(…)` (Rakudo steps the elements). `%h.values.map` does
  (mapHashValues). A reader of its own; the next part's.
- **A view of anything but a variable** (`(do { %h }).values»++`) steps
  copies: the helpers take a named Array or Hash only.
- **`$x»++` and `%h<a>»++`** step a copy and answer the old value; Rakudo
  dies ("Cannot resolve caller postfix:<++>(Int:D)"), and so does its `say
  @a[1, 2]»++` (a slice in a non-sink hyper), where the sink form steps.
- **The JS target** (`Js.cpp`) has no arm for `hyper-postfix:<…>` either;
  untested.

### Phase 5, a reader writes through a list of an Array's elements — built 2026-12-03

The fourteenth part, from the thirteenth's first left item: `.map` over the
sources an in-place hyper now steps (`@a.reverse.map({ $_++ })`, `@a[*]`,
`@a[1, 2]`, `.head`, `.skip`) wrote nothing, where Rakudo steps the
elements. Probing it turned up the class at the value, not the syntax: in
Rakudo `@a.reverse` is a list of `@a`'s containers wherever it goes, so
`my $r = @a.reverse; $r.map({ $_++ })`, `f(@a.reverse)` with `sub f(\l) {
l.map(…) }` and `for $r.list { $_++ }` step `@a` too. Rakupp keeps that
list as well (`ElemView`: element i is the Array's element `at(i)`), but
only an assignment through it (`$r[0] = 9`) asked it.

- **The readers ask the view.** One routine answers the Array's slot
  behind element i while the Array has its size (`viewElemSlot`,
  MethodCallTail.cpp), with the list's copy made that slot's value again
  after a write (`viewElemSync`), a typed array's guard (`viewElemGuard`)
  and the positions as a `for` loop's walk (`viewArrayView`). `.map` and
  `.grep` (ChainStep's `slotAt` and `elem`), `.first`
  (`firstMatchIndex`), both `for` forms (the view as their `pick`) and an
  in-place hyper over a value (`hyperInPlace`: `$r»++`) go through it, and
  the block reads what the Array holds now.
- **Four sources made no view.** An Array's `.values`, `.head(n)`,
  `.tail(n)` and `.skip(n)` are its elements, as `.Seq` and a slice were
  (`endsView`); a kept `.head`/`.tail`, whose list holds the containers
  themselves (`keepEndsContainers`), drops the view.
- **A write to `$_` before `next`, `last` or `die`** was dropped:
  callCallableRaw copied a block's `$_` back to the element only on a
  normal return. `@a.map({ $_++; next if $_ == 2; $_ })` was `[1 1 3]`, as
  Rakudo's `[1 2 3]` now. It copies back however the block is left
  (`topicLeft`; softly, as a CATCH's leaving does).

A new family, `readers-write-views` (51 probes): 47 differed from Rakudo
before (the 4 that agreed only read, or refuse a typed write); all agree
now. Under `--exe` its 6 run probes agree and 45 are bundled, as before.

Cost: a reader over a view finds the Array's slot for each element and
leaves the list's copy holding what the block wrote. `@a.reverse.map({ $s
+= $_ })` and `@a.head(999).map(…)` retire 2.8% more instructions (1–4%
more time), `@a.reverse.first(* < 5)` 5.7% (5.4%); a plain Array's `.map`,
a `next`-heavy one and `.skip(1).elems` move 0.1–0.4%. The first cut asked
the list for the slot twice an element (12.9% on `.first`); a reader now
copies the view once (`viewSlotOf`), and `.first` keeps only its hit's
value.

After: the sibling gate's other 92 families and the four tiers are as
they were (0 new; 1 differs under `--exe` and under `-O`, listed).

Still differing, found here:

- **grep's Seq is no view**: `@a.grep(…).map({ $_++ })`, `for
  @a.grep(…).head(1) { $_ = 7 }` and `@a.grep(…).grep({ $_++ })` write
  nothing; the grep is lazy, and its view would grow as it is read.
- **A Hash's views** (`%h{*}.map`, `%h<a b>.grep`) step copies: an
  ElemView is an Array's. Only `%h.values.map`/`.grep` writes
  (`mapHashValues`, by its syntax).
- **A list that holds containers** (`($x, $y).map({ $_++ })`, a kept `my
  $l = ($x, $y)` read by `.map`, `for @$l`, `$l»++`) is read as values
  through a `$` name, by design (`listOfContainersRead`); Rakudo writes
  `$x`. A decision of its own: the readers would have to take the
  containers where every other read takes the values.
- **`@$r`, `@($r)` and `$r.flat`** over a view answer a list without one,
  and a view whose Array has changed size since (a `push`) is values;
  Rakudo's list still holds the containers.
- **`.map({ $_ })` answers values**: `.++ for @a.reverse.map({ $_ })`
  steps nothing; Rakudo's map hands back the container.
- **`last` in `.first`'s block** is "last without loop construct"; Rakudo
  ends the search (`@a.first({ $_++; last })`).
- **`my \r = @a[1, 2]; r»++`** reads `r` as a call.

### Phase 5, grep's answer is a list of the Array's elements — built 2026-12-03

The fifteenth part, from the fourteenth's first left item: a reader over
grep's answer (`@a.grep(…).map({ $_++ })`, `.grep`, `.first`, `for
@a.grep(…).head(1) { … }`, `$g[0] = 9` after `my $g = @a.grep(…)`) wrote
nothing, where Rakudo's grep hands out the Array's containers. The
fourteenth part's readers ask a list of an Array's elements for the slot
behind element i (`viewElemSlot`), but grep's answer is a lazy Seq, read
as it is asked for, and carried no such list.

- **grep's Seq carries its picks.** The view gains an offset for its
  explicit indices (`ElemView::at`), and grep over an Array or over such a
  list attaches one whose indices grow as the matcher keeps an element
  (`ChainStep::grepOver`, `picked`; `lazyGrepOver` for a grep of a lazy
  one): values only, one element a test, by attachElemView's rules.
- **The lazy readers ask it.** A Seq that is such a list and keeps what it
  has read (`lazyViewed`) is read by the lazy arms an element a pull:
  `lazyMapOver`, `lazyGrepOver` and a lazy `.first` alias `$_` to the
  Array's slot and leave the Seq's copy holding what the block wrote,
  however it was left (`ViewSyncAt`). A lazy `.skip(n)` is the same list n
  further on, `.head(n)` (SeqViews' view, or the eager one) the same list,
  `.list` was already the same Seq, and `.sort` and `.reverse`, which read
  it whole, compose it as before. A `for` loop walks it as it grows
  (`viewArrayView`'s `more`), an in-place hyper reads it whole first, and
  `$g[i] = v` reads it as far as i.
- **A compiled store into a lazy list** (`$g[1] = 9` after `my $g =
  (1,2,3).map(…)`, a gather, `my @l = lazy 1..5; @l[1] = 9`) grew the
  unread buffer: a binary printed `((Any) 9 1 2 3)` where the interpreter
  prints `(1 9 3)`. `rtIndexRef` reads it up to element i first, as
  `rtIndexGet` and the interpreter do; `$g[1]++` and `$g[0] += 5` through
  grep's list reach the Array in a binary too.

A new family, `readers-write-grep` (53 probes): 41 differed (the 12 that
only read agreed); all agree now, and under `--exe` and `-O` its 12 run
probes agree (41 bundled), where 3 differed: the two stores into a lazy
Array and a kept grep's `$g[2] = 5; $g[0] = 9`.

Cost: a reader over grep's answer now aliases `$_` to the Array's slot,
which takes the call off the lean path, as the eager readers over an
Array already are: 2,000 `@a.grep(* %% 2).map({ $s += $_ }).sink` over
1,000 elements +5.3% instructions, time even; 4,000 `@a.grep(* >
5).first(* > 990)` +5.0%, +2% time. A grep read for its count +1.1%
instructions, time even; a map over a lazy map, which is no view, +0.9%
(two curried maps +1.4%). A store into an Array is even interpreted, and
+2.9% instructions in a binary (rtIndexRef's lazy test), time even. The
first cut asked the list for the slot twice an element and left
`ViewSyncAt`'s destructor out of line for every list (`.first` +11%, two
lazy maps +2.7%); a reader now copies the view once and tests it inline.

After: the other families and the tiers are as they were (0 new; 1
differs under `--exe` and under `-O`, listed).

Still differing, found here:

- **A write to what is no container** (`@a.grep(…, :k).map({ $_++ })`, an
  arity-2 grep's groups, an element of a map's or a gather's Seq: `$g[1] =
  9`) changes a copy; Rakudo refuses (X::Assignment::RO, "Cannot resolve
  caller postfix:<++>"). Not refused yet: Rakudo's `.map({ $_ })` hands
  back the containers, which rakupp's map does not know it holds.
- **The other views of grep's answer** (`.unique`, `.squish`, `.rotor`,
  `.batch`: SeqViews) are values: `@a.grep(…).unique.map({ $_ *= 10 })`
  steps nothing.
- **A grep whose Array grew before it was read** (`my $g = @a.grep(…);
  @a.push(9); $g.map({ $_++ })`) is values, as a view whose Array changed
  size is.
- **A Hash's views** (`%h.values.grep(…).map(…)`), as the fourteenth part
  left them.

### Phase 5, a reader over bare values refuses a write — built 2026-12-04

The sixteenth part, from the fifteenth's first left item: a write through
a reader's `$_` where there is no container behind it. `for 1, 2, 3 { $_ =
0 }` was refused, as in Rakudo ("Cannot assign to an immutable value"), by
a test of the loop's source (`immutableLoopSource`: a literal list, a word
list, a Range, `.kv`/`.pairs`/`.List`, `list(@a, @b)`). The readers that
walk the same source with a block asked nothing: `(1, 2, 3).map({ $_ = 5
})`, `(^3).grep({ $_ = 0; True })`, `(1..5).first(…)`, `.sort({ $^a = 0;
… })`, `.min`, `.classify`, `.deepmap` wrote a copy, an `is rw` parameter
bound one, and `(1, 2) »+=» 1` stepped one.

- **The readers ask the loop's test.** A method call to a reader (`map`,
  `flatmap`, `grep`, `first`, `sort`, `min`, `max`, `minmax`, `classify`,
  `categorize`, `deepmap`, `nodemap`, `toggle`, `reduce`, `produce`,
  `snip`) whose invocant `immutableLoopSource` calls bare is decided once
  from the syntax (`bareReaderShape`); its blocks are handed on as a copy
  that marks what it binds as values (`bareReaderBlocks`, the Callable's
  `bareArgs`). The copy reaches every arm, the lazy ones too, unchanged.
  `callCallableRaw` marks such a block's arguments immutable, drops the
  slot a reader offers `$_` (`topicWriteback`), and refuses an `is rw`
  parameter (X::Parameter::RW); `$_ = …` and a `\x` write are refused by
  the assignment as they are for the loop. Such a call leaves the lean
  method path for `evalMethodCallExpr`, where the step is.
- **An op-assign to `$_` bound to a value** (`for 1, 2 { $_ += 1 }`,
  `(1, 2).map({ $_ ~= "x" })`) said X::Assignment::RO, "Cannot modify an
  immutable Int"; Rakudo, and our `given`, say "Cannot assign to an
  immutable value" for `$_`, and the typed one for another name (`\x += 1`,
  `my $a := 42; $a += 10`). `topicTarget` tells them apart.
- **An in-place hyper over such a source** (`(1, 2, 3)»++`, `++«(1, 2)`,
  `(1, 2, 3) »+=» 1`, `(1..3) »*=» 2`, `<a b> »~=» "x"`) is refused as the
  loop is: `hyperInPlace` and the hyper compound assignment ask the same
  test. `(1..3) »*=» 2` was X::NYI.

What a reader hands back is a value as before: stored, pushed, appended or
taken, it is writable (`my @r; @r.push(|(1, 2).map({ $_ })); @r[0] = 9`).

A new family, `readers-over-bare-values` (53 probes): 34 differed (the 19
that read, write an Array or were refused already agreed); all agree now.
Under `--exe` and `-O` 11 run and agree, 39 bundle, and 3 differ, listed:
a binary writes a copy for `(3, 1, 2).sort({ $^a = 0; … })`, whose block
it compiles (the readers' other writes bundle already), and for `my $a :=
42; $a += 10` and `given 3 { $_ += 1 }`, which differed before this part.

Cost: a reader over a bare source is decided once and leaves the lean
method path: 4,000 `(^3).first(…)` +5.3% instructions (0.159s to
0.169s), `<b a c>.sort` +3.4%, `(1..3).map(* + 1)` +0.5%; a map over a
literal list -0.6%, a map over an Array +0.6%, a plain loop even. The
first cut kept the flag on the block's CodeInfo, whose copy cost every
call about 2,300 instructions (`.first` +15%); it lives on the Callable.

After: the other families and the tiers are as they were (0 new; 4
differ under `--exe` and under `-O`, listed: this part's 3 and the one
before).

Still differing, found here:

- **A kept list, Seq or map's answer** (`my $l = (1, 2, 3); for @$l { $_
  = 5 }`, `$l.map(…)`, `$l»++`, `my $g = (1, 2).map(* * 2); $g[1] = 9`,
  `for (1, 2).map({ $_ }) { $_ = 9 }`, a gather's element, `.grep(…, :k)`
  and an arity-2 grep's groups) is read through a name, not a syntax the
  test sees: values are refused only by the source's spelling. A value
  test is the container/binding refactor `literalOnlySource` names.
- **A named block** (`.unique(:as({ … }))`, `.squish(:as(…))`) is not
  marked.
- **Compiled**: the three listed above.
- **`(1..3).max({ … })`** runs; Rakudo's Range.max takes no block.

### Phase 5, a name bound to a value refuses a write, and the lists are empty — built 2026-12-05

The seventeenth part takes the last probes off `known-exe.txt` and
`known-exe-O.txt`. Three were the sixteenth's (`my $a := 42; $a += 10`,
`given 3 { $_ += 1 }`, a `$^a` write in a sort block), four the `.=`
part's (845da0b3: a `given` topic written by `.=`, a shaped array's
`.=`), and one the LTM gap. Each was a class.

- **A name bound to a value.** Rakudo refuses a write to a name with no
  container behind it. The interpreter missed some: a placeholder parameter
  (`{ $^a = 0 }(3)`, `sub g { $^a = 0 }`, `$:a`, `$^a` in a map or a `for`)
  was writable, where Rakudo binds it read-only as a declared `$a`; `my $a
  := -1` (a prefix operator's answer) and `my ($a, $b) := (1, 2)` (each `$`
  of a declared list, a variable's value too: `my ($a) := ($x,); $x = 7`
  leaves `$a` 1) were writable; `given 1 + 2`, `given -3`, `given P.new`
  bound `$_` writable. The binder now marks a placeholder read-only and
  takes its value (as a declared `$a`), `bindsBareValue` counts a prefix
  operator's answer (`-`, `~`, `!`, `^`, `++`, …), a declared list's `$`
  are bound read-only, and `given`/`with` ask `bindsBareValue` for the
  topic as `:=` does, where they knew five literal kinds. A bare `s///` on
  a read-only topic said X::Assignment::RO where `$x ~~ s///` and Rakudo
  say X::AdHoc; both throw the same now (`throwNotWritable`).
- **…compiled.** A binary bound such a name into a C++ local, which a write
  then changed: `my $a := 42; $a += 10` ran. A program or a routine that
  binds a `$` name to a value (`:=` to anything but a variable or an
  element, a declared list) and writes that name is the interpreter's
  (`valueBindRefusal`); a block's placeholders join the read-only names a
  write to which is refused (`readonlyVars_`), as a `sub`'s did.
- **`given`/`with` over a variable.** A binary held the topic in a C++ local
  of its own: `given $s { s/a/X/ }`, `.=uc`, `$_ ~= "!"` and `with $s { $_
  = "z" }` left `$s` as it was, and `given 3 { $_ = 4 }` ran. A
  `given`/`with` whose body writes the topic is the interpreter's
  (`givenRefusal`, with the emitter's own `writesTopicS`).
- **A store into a whole shaped array** after its declaration (`my @s[2];
  @s = 3, 4`, `@s .= map(…)`, `@s = ()`, `my @c[2;2] .= new(…)`) stored a
  plain Array in a binary: `[3, 4]`, `[]`. Such a program or routine is the
  interpreter's (`shapedStoreRefusal`); the declaration's `=` and element
  stores are compiled as before. Interpreted, a lazy right side (a map, a
  gather) left every element of a two-dimensional one empty, `@s =
  @s.map(* + 1)` included, where Rakudo fills it or refuses it as
  unstructured: `rtShapedStore` reads it first. An element past a
  dimension's end said X::OutOfRange ("Cannot assign 3 elements…") or
  X::Assignment::ArrayShapeMismatch; it is Rakudo's X::AdHoc "Index 2 for
  dimension 1 out of range (must be 0..1)".
- **A call to a multi rule ends the declarative prefix.** `[ <f(0)> | 'ab'
  ]` with `multi token f(0) { … }` on "abcd": the LTM builder took the call
  for a gap and sent the alternation to the full-match probe, which took
  the longest full match, "abcd". Rakudo ends the prefix at the call
  (which candidate runs depends on the arguments), so `'ab'` ranks first
  and the answer is "ab" whatever f(0) matches. `ltmResolve` answers 6 for
  such a rule, and the NFA ends the prefix there. The binary already
  answered "ab"; the interpreter was the tier that was wrong.
- **A multi rule's literal candidates, compiled.** A binary registered
  each `multi token e(…)` under the bare name, so the candidate declared
  last answered every call: `multi token e(0) { 'x' }; multi token e($n) {
  … }` ran `e($n)` for `<e(0)>`, and a recursive grammar never reached its
  base case. The probe of the multi call above found it. The interpreter's
  `installRule` is now `ClassInfo::installRule`, which a binary's class
  registration calls too; a `token t:sym(EXPR)` name, which the interpreter
  evaluates when it installs the grammar, is the interpreter's. A call no
  literal candidate takes, with no generic one (`<e(2)>` with `e(0)` and
  `e(1)`), failed the subrule; it dies with X::Multi::NoMatch, as in Rakudo.

Three new families, `names-bound-to-values` (68 probes),
`shaped-array-stores` (27) and `multi-rule-candidates` (23), and six probes
in `ltm-nested`: on the parent build 37 of the first 101 differed, and of
`multi-rule-candidates` 3 differed interpreted and 15 compiled. All agree
now but two, listed below. Under `--exe` and `-O` 78 of the four families'
probes run and agree and 77 bundle.

Cost, instructions retired against the parent, warm: a block called with
placeholders 600,000 times +1.5%, `given` in a loop +1.6% and +1.2%, a
`map` with a placeholder +0.8%, a sort with placeholders and a grammar
parse even.

After: every tier's known list is empty. 4,794 probes run interpreted
(542 differ from Rakudo, all listed in `known.txt`); 1,957 run compiled
under `--exe` and 1,958 under `-O`, 4,720 under `--jit` and `--cnp`, and
none differs from the interpreter. Phase 5 is done.

Still differing, found here:

- **A value reached through a call or a method** (`my $a := f()`, `my $a
  := @b.elems`, `my $a := (1, 2)`, `:= [1, 2]`, `given f() { $_ = 4 }`) is
  writable interpreted; Rakudo refuses. `bindsBareValue` is a syntax test,
  and a routine's answer carries no mark of having been decontainerized: the
  container/binding refactor `literalOnlySource` names.
- **`given my $x = 3 { $_ = 4; say $x }`** prints 3; Rakudo writes `$x`.
- **`($a, $b) := (1, 2)`** without `my` binds; Rakudo refuses it at compile
  time.
- **A `for` over placeholders that writes one** (`for 1, 2 { $^a = 0 }`)
  makes C++ that does not compile; the program bundles, so the answer is
  right, but the emitter should refuse it.
- **A multi rule's typed or `where` candidates** (`multi token e(Int $n)`
  and `e(Str $s)`; `e(Int $n where * > 0)` and `e($n)`): the interpreter
  keeps one generic candidate, the last declared, where Rakudo dispatches
  on the signatures. Listed in `known.txt`; it needs the parser to keep each
  candidate's signature.

## Phase 6 — the backlog

The neighbours of the 34 local fixes and the 45 unrelated divergences. They
enter `t/siblings/` in phase 0 as baseline entries, so each one is a line that
can be removed. Phases 1–4 remove many without being aimed at them. What is
left is ordinary issue work, done under the phase 0 rule.

### Phase 6, a `return` outside every routine is an error a `try` catches — built 2026-12-05

The first part takes the largest family in `known.txt`, `start-return`
(28 entries), at its biggest class.

- **A `return` with no routine around it.** `return` is lexotic: it
  returns from the routine it is written in, wherever it is called. One
  written in the mainline, a phaser or a block made there has none, and
  Rakudo throws X::ControlFlow::Return ("Attempt to return outside of any
  Routine") where it runs. The interpreter carried it as an unwind to the
  top, where nothing could catch it: `try { return 5 }; say $!.^name` died
  instead of printing the name, a CATCH in the block never ran, and `my $x
  = try { return 5 }` ended the program. `ReturnStmt` and the `return`
  operator now throw the error at the site when `lexicalRoutineFrame()`
  finds no routine, so `try`, CATCH and `$!` see it as any other error;
  a `return` in a routine, a block called from one or a pointy block made
  in one is unchanged.
- **A BEGIN or CHECK in a routine that dies.** Roast's `return.t` found
  this through the first: `sub { CHECK return }` is X::Comp::BeginTime in
  Rakudo, and the phaser runner wrapped only the bare unwind. It now wraps
  every error a BEGIN or CHECK there dies with, so `sub { CHECK die "x" }`
  is X::Comp::BeginTime too, where it was X::AdHoc. An INIT's error is its
  own, as in Rakudo.

A new family, `return-outside-routine` (45 probes: `try`, CATCH, every
statement form and phaser, a block called from a sub, EVAL, `start`, and the
routine cases that must not change): the parent build differs on 27, this
one on none, interpreted, compiled and under `--jit`. Twelve entries come
off `known.txt`: eleven of `start-return` and `found-on-the-way/x-try-return`.
The `start-return` probe of a BEGIN keeps its answer in a variable, since a
binary runs BEGIN when it is built (docs/guide/CLI.md).

Cost, instructions retired against the parent: a loop of 800,000 calls
that return, from the routine and from a `for` in it, even.

Still in `start-return` (17): six are `next`, `last`, `proceed` and
`succeed` inside a `start` with no loop or `when` around them, which
Rakudo turns into X::ControlFlow at the thread; four are the same in the
mainline or a sub, which needs to know whether any loop is running; seven
are Rakudo's own answers to leave listed (`map`, `grep`, a hyper and a
race over a `return`, a reduction, an attribute default, a lazy list).

### Phase 6, control flow with nothing to handle it — built 2026-12-08

The second part takes the class behind most of what the first left in
`start-return`: a control word that finds no handler. In Rakudo that is
X::ControlFlow ("next without loop construct"), thrown where it runs.

- **Leaving a thread's code.** A `start` block, a `Promise.start` and a
  `.then` block begin with no loop and no `when` around them, so a `next`,
  `last`, `redo`, `proceed` or `succeed` that leaves one had nothing to
  handle it. The promise was Broken with no cause: `try await start { next
  }; say $!.^name` said Any. The three places a thread's code ends now ask
  `escapedControlFlow`, which names the word and what should have enclosed
  it, and the promise is broken with that X::ControlFlow.
- **An `await` of an `await`.** `await start { await start { die "x" } }`
  mixed X::Await::Died in a second time (`X::AdHoc+{X::Await::Died}+{X::Await::Died}`);
  an error that does it already passes as it is.
- **`proceed` with no `when`.** `proceed` belongs to the matched `when` or
  `default` running around it, however far down the calls (`sub f {
  proceed }` called in a `when` goes on to the next `when`), or to a CONTROL
  block. There is one place a matched `when` runs its body, so a count of
  them on the thread (`t_hot.poll.whenNest`) is complete: with none, and no
  CONTROL block, `throwProceed` throws X::ControlFlow where `proceed` runs,
  and `try { proceed }` catches it, where it went to the top. A binary's
  `when` neither counts nor takes a `proceed` back, and a `proceed` in one
  reached the top as an error: the emitter refuses `proceed`, and such a
  routine or program is the interpreter's.

A new family, `control-without-handler` (40 probes: each word leaving a
`start`, a `Promise.start` and a `.then`, from a sub and from a loop inside
them, a nested `await`, and `proceed` under `try`, CATCH, CONTROL, from a
sub or block inside a `when`, in a `default`, a `for`, a CATCH's `when`):
the parent build differs on 20, this one on none, interpreted, compiled
and under `--jit` and `--cnp`. Six entries come off `known.txt` from
`start-return`.

Still differing, found here:

- **`succeed` is any block's.** Rakudo's `succeed` (and a matched `when`)
  is taken by the block that has the `when` among its statements; with
  none running, it is X::ControlFlow. The interpreter lets a `given`, a
  loop, a routine or any called block take it as its value: `{ succeed 5
  }()` is 5, `given 1 { succeed 5 }` runs on, and `start { succeed 5 }` is
  Kept, where Rakudo says "succeed without when clause". The same rule
  the other way: `given 1 { if True { when 1 { say "a" } }; say "b" }`
  never prints "b", since the `if` block does not take its own `when`'s
  succeed. The next part.
- **`next` or `last` with no loop running, on the main thread** (`try {
  next }`, `sub f { next }; try f()`): it needs to know whether any loop
  or `map` on the thread would take it, and the places that take one are
  over a hundred, in the interpreter, the Supply code and compiled code.
  `t_hot.poll.loopNest` counts only the interpreter's statement loops.

### Phase 6, the compiled lists — built 2026-12-10

Phase 5 left every tier's list empty. Fixes made in the days after it put 12
probes on `known-exe.txt` and `known-exe-O.txt` between them. Each was one case
of a class:

- **A Buf grown through a parameter.** A Buf's bytes are the value here, so
  `sub g($b) { $b.append(5) }; g($x)` needs the copy the interpreter's binder
  makes after the call, and a call from native code to native code makes none.
  A program whose text has something a Buf comes from, and a routine or block
  that may grow a `$` parameter, is refused (`bufParamRefusal`). It bundles,
  and its routines still compile, with the copy.
- **A sub in a block used as a value.** `do { sub infix:<+>($, $) { 9 }; 1 + 2
  }` was 3: a `do`, `try`, `gather` or `do given` block has no entry where its
  subs are installed, and the declaration was dropped. A declaration nothing
  installed is refused, whatever its name.
- **A method that defers to a built-in one.** `method ws { callsame }` in a
  grammar, `method gist { … callsame … }`, `method new { callwith() }`: the
  interpreter finds the core's method from the running method's frame, and
  native code has none. Refused when no class of the program above has the
  method (`coreDeferRefusal`). A multi candidate that says `callsame` without
  parentheses was missed by the test for one that defers.
- **An `&` variable with nothing in it** is (Callable), and `f()` and `&f` are
  that variable from its declaration on. A block's `sub f` hides an outer `my
  &f`, and a block's `my &f` an outer `sub f`.
- **A dynamic parameter under `-O`.** `sub t($*C)` took its argument as a C++
  parameter, where nothing it calls looks.
- **`use` in an EVAL.** The binary carries the modules a literal `EVAL 'use M'`
  names, when they are found at build time (EvalUses.cpp), and the sources of
  its modules when anything EVALs, so an imported operator keeps its
  precedence in the string.

Six new families have 89 probes; none differs compiled. Of the repository's
2,014 example, benchmark, tool and regression programs, 856 compile natively
against 857 before: three lost, two gained, all in t/regression. The twelfth
probe, `module-scanned-again/quote-sub`, is the parser's and is not part of
this.

Still differing, found here, all in the interpreter too and on `known.txt`: a
Buf assigned to a second variable is not shared, nor one grown through `$^b`;
`callsame` in `ACCEPTS` and in an implicit `Bool`; an unset `has &.cb`.

### Phase 6, `succeed` ends the block that has the `when` — built 2026-12-11

The class the second part found and left: where a `succeed` ends. Rakudo's
rule, from probes: a `succeed`, and a matched `when` or `default`, which is
one, is taken by the innermost running block that has a `when` or `default`
among its OWN statements, whatever kind of block it is (a `given`'s, a loop
body, an `if`, a bare block, a closure, a `do`, a routine, a method, the
mainline), however far down the calls the `succeed` is. A `given`, a loop or
a routine with none passes it on; with no such block running it is
X::ControlFlow ("succeed without when clause") where it runs, which `try` and
CATCH see, and CONTROL sees CX::Succeed. A `when` statement modifier is an
`if` (the parser makes it one) and ends nothing.

- **The interpreter.** Every `given`, loop and routine took a `succeed`, and
  no other block did: `{ succeed 5 }()` was 5, `sub f { succeed 3 }; say
  f()` was 3, and `given 1 { if True { when 1 { say "a" } }; say "b" }`
  ended the `given`, so "b" never printed. Whether a block, or a routine's
  body, owns a `when` is now decided once and kept on it (`Block::whenHome`,
  `CodeInfo::bodyWhen`). `execBlock` runs such a block through
  `execWhenHome`, which takes the `succeed`; a loop body and the four routine
  runners take one only when theirs owns a `when`, and pass it on otherwise;
  the mainline takes one when it has a `when`. A count of such blocks
  running (`t_hot.poll.succeedNest`, as `whenNest` is for `proceed`) tells
  `throwSucceed` there is none, and it throws X::ControlFlow at the site. A
  `try` or `do` block with a `when` no longer runs in place, so it is one.
  The `given` itself lost its own handling: its body is a block like any
  other.
- **`--cnp`.** The tier-up kernel compiled a `when` anywhere inside a
  `given`, with the `given` taking it. It now refuses one that is not among
  the `given` body's own statements.
- **`--exe`.** A compiled `given` with a `when` ended its matched `when` with a
  `goto`, which is right, but nothing compiled took a `succeed`: `given 1 {
  succeed 5; when 1 { 7 } }` ended the binary with an uncaught C++ exception.
  Such a `given` now counts as a home while it runs (`SucceedHome`, in
  Interpreter.h for both) and catches the `succeed`, whose value is the
  given's. The emitter compiles a `when` nowhere else, so this is all of it.
  `--target=js` already labelled each block that has a `when` and refuses
  `succeed`.

A new family, `succeed-ends-when-block` (59 probes: a `when` or `default` in an
`if`, a bare block, a loop, a pointy block, a `try`; `succeed` from a sub, a
method, a closure, a `do`, `gather`, `map`, `grep`, `start`; under `try`,
CATCH, CONTROL; the mainline; the modifier form): the parent build differs on
30, this one on none, interpreted, compiled (26 run native, under `-O` too) and
under `--cnp`. `start-return/st-succeed` comes off `known.txt`.

Cost, instructions retired against the parent (the least of four runs, 400,000
iterations): a `given` with three `when`s the same, a sub call +0.1%, a method
call +0.2%, a bare block +0.6% (`execBlock` asks whether the block owns a
`when`). A binary's `given` with a `when` the same.

Measuring that found a binary's `when 0` paying ~1,100 instructions a match,
the full smartmatch for two plain Ints; two plain Ints or Strs now answer at
once (`plainLiteralMatch`, shared by the interpreter and compiled code). Its
family, `when-against-a-literal` (26 probes around the shortcut: allomorphs,
enums, mixins, big and native Ints, combining characters, junctions, a user
ACCEPTS), agrees with Rakudo but for three, which differed before it too:

- **A matcher that is a built-in value in disguise**, a mixin (`when (1 but
  False)`) or a subclass (`when MyInt.new(3)`), is False to `~~`, where its
  `.ACCEPTS` and Rakudo say True.

### Phase 6, what is left — 2026-12-20

Five classes this round found are open. Each is a line in TODO.md's backlog
item for the round (section 2), with its probes on `known.txt`; the CArray
element and struct field classes, found since, sit there too. Smallest first:

1. **`has &.cb` left unset is (Any)**, Rakudo's (Callable): one probe,
   `undefined-code-var/attribute`.
2. **A matcher that is a built-in value in disguise** (`when-against-a-literal`
   `/int-subclass`, `/mixin-matcher`, `/str-mixin`): `~~` and `when` decide
   in the operator path, which never reaches the built-in value's ACCEPTS.
   `plainLiteralMatch` steps aside for both (a mixin has its tag, a subclass
   is no plain Int), so the fix is on the full path.
3. **`callsame` in `ACCEPTS` or `Bool`** (`defer-to-core/accepts`,
   `/implicit-Bool`): in an `ACCEPTS` it recurses until the stack ends; in a
   `Bool` called by `?$x` it finds no dispatcher.
4. **A Buf is a value here and an object in Rakudo** (`buf-param-grown`, three
   probes): the copy-back after a call covers a named parameter only. Sharing
   the bytes fixes the class and removes both the copy-back and the `--exe`
   refusal standing in for it (`bufParamRefusal`). Large.
5. **`next` or `last` with no loop running, on the main thread**
   (`start-return/mainline-next`, `/sub-next`, `/mainline-last-blockvar`): to
   be an X::ControlFlow a `try` catches, the throw has to know whether any of
   the hundred-odd places that take one is running, in the interpreter, the
   Supply code and compiled code. `t_hot.poll.loopNest` counts only the
   interpreter's statement loops. Large.

The other open ends are the three decisions TODO.md keeps under "Decisions
waiting on the maintainer": whether the sibling gate runs in CI, whether
`augment` and a computed `.wrap` stay refused under `--exe` as built (decision
2 below), and where the rule lives (decision 3).

## What this plan does not do

- **It does not replace the method chain with a table.** A table keyed by
  value kind and method name would make most shortcuts unnecessary, and
  phases 1–3 make it more mechanical. It is a separate decision with its own
  measurements: [`DISPATCH-PERF-PLAN.md`](DISPATCH-PERF-PLAN.md) records that a
  call-site inline cache was built, measured neutral and reverted.
- **It does not rewrite the 321 comments that cite an issue.** The rule
  applies to new arms and to arms that are touched.
- **It does not change `Value`.**

## What would falsify it

- Phase 1: the single mask is measurably slower than the hand-written guards
  on the benchmarks the shortcuts were written for. Then the predicates stay
  and the per-site waivers are tuned by hand, which is still one vocabulary.
- Phase 3: the registry name leaks into user-visible output in more places
  than can be enumerated (`.^name` in every error path). Then the type id in
  `Value` is the route, and this phase's probes are its gate.
- Phase 0: after a month under the rule, a second audit of 40 fixes still
  finds most of them local. Then the rule is not what is missing, and the
  cause is in how the work is specified.

## Decisions to make before starting

1. ~~Phase 3's route.~~ Decided 2026-11-28: a registry name for a colliding
   user type. Phase 3a is built on it.
2. **`augment` and computed `.wrap` under `--exe`.** Refuse at compile time
   (recommended), or implement. *Built as recommended on 2026-11-30 (phase 5,
   below): both are refused and the program bundles. Nobody was asked; it
   stays here until someone says it is the decision.*
3. **Where the rule lives.** In the dev index's Process section and in the
   standing instructions for coding sessions (recommended: both), or the
   index only.
4. ~~Order.~~ Done as 0, 1, 2, 3a.
