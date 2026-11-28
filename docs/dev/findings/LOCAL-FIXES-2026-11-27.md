# Local fixes — how often a fix covers the reported case and not its class

*Measured 2026-11-27 on `build/rakupp` at `0d134015` (5.11.0-49), against
Rakudo 2026.09. A snapshot. The plan that follows from it is
[`plans/GENERALISE-PLAN.md`](../plans/GENERALISE-PLAN.md). Data, probe kits and
the three raw reports are in [`local-fixes-2026-11-27/`](local-fixes-2026-11-27/).*

The question came from one line, `src/MethodCallEntry.cpp:143`: a shortcut for
`Buf.new` and `Buf.allocate` guarded by twelve hand-written conditions. The
line is correct. What it shows is a habit: a fix or a speed-up is written for
the case that was reported, and the class the case belongs to is left as it
was. This document measures the habit three ways.

**Reproduce:** see the table in
[`local-fixes-2026-11-27/README.md`](local-fixes-2026-11-27/README.md).

## The three measurements

| measurement | size | result |
|---|---:|---|
| Siblings of recent issue fixes | 60 most recent issue-fix commits, 40 examined, 1,169 probes | **34 of 40 are local**: at least one neighbour of the fixed case still differs from Rakudo |
| A user declaration reusing a built-in type's name | 820 probes | **272 diverge**, 533 agree, 15 are programs Rakudo refuses |
| Shortcuts in front of the dispatch chain | about 90 sites read | no shared guard; **22 divergences** caused by a shortcut answering when user code should have |

I re-ran 32 of the reported divergences myself. All 32 reproduce.

### How to read "34 of 40"

"Local" means a probe one step away from the fixed program gives a different
value, type, exception type or success/failure than Rakudo. It does not mean
the fix was wrong; every fix does what its commit says. The probes were written
to find differences, so the number is an upper bound on the habit, not a
conformance rate. Three of the 34 are weak (one or two edge spellings).

The useful signal is the correlation with how the fix was written. The five
commits that came out general all changed a shared routine or removed a gate:
`43afaabe` (shared `parseParenStmtHead`), `79314f20` (fall-through default),
`e60a6163` (pragma gate removed), `477a7194` (shared flag), `e3b16b7e` with its
two follow-ups. The 34 local ones added a condition next to the shared routine:
a list of method names, AST node kinds, value kinds, literal characters, or one
declarator's code path.

## Which neighbours are missed

Counted per local commit; a commit can miss more than one axis.

| axis | commits | example |
|---|---:|---|
| another spelling of the same operation | 16 | `[ h() ]` spreads a returned Hash (`78bb0a72`); `[do h()]`, `[h() \|\| 0]`, `[(h)]` do not |
| another method, operator or hook of the family | 12 | a lazy Seq reads past 1,000,000 for `.elems` (`dbe463ff`); `.Set`, `.first`, `∈`, a slurpy parameter stop there |
| another declarator or scope | 10 | `my foo_t $x = …` checks the type (`b084275a`); a later `$x = 5` and `has foo_t $.a` do not |
| another type | 10 | unknown methods on `$*KERNEL` die (`f8666104`); `$*RAKU.lc` answers a string |
| another argument shape | 10 | `Duration(120)` coerces (`9bcdc9e1`); `Str(1, 2)` gives `"1"` where Rakudo gives `"1 2"` |
| another execution tier | 4 | `for (^3).map(…)` streams (`41e0b608`); under `--exe` it is eager again |
| another symbol kind | 2 | `-c` refuses an unexported module variable (`72e3db13`); an unexported or undeclared sub after `use` passes |
| the other quote kind | 1 | `%o<o><'k'>` (`82f6aba0`); `‘k’`, `｢r｣` in the same place miss |

The per-commit tables and every diverging program are in
[`siblings-01-30/REPORT.md`](local-fixes-2026-11-27/siblings-01-30/REPORT.md) and
[`siblings-31-60/REPORT.md`](local-fixes-2026-11-27/siblings-31-60/REPORT.md).

## Five structural causes

The 34 local fixes and the 272 shadowing divergences reduce to five facts about
the engine. Each one makes the local fix the easy one to write.

### 1. A type is its name

A type object is a `Value` whose identity is a name string. 167 arms in the
method chain test `inv.s == "SomeType"`. A user declaration with the same name
is therefore the same type to most of the engine.

| the program | diverges |
|---|---:|
| `class Int {}`, then `5.isa(Int)`, `5 ~~ Int`, `5.WHAT === Int` | 23 of 24 types, `class` and `my class` alike |
| the same, as a parameter type or a multi candidate | 18 of 24 and 23 of 24 |
| `{ my class Int {}; 5.isa(Int) }` — inside the block only | 23 of 24 |
| `my constant Int = Version; Int.^name` | 26 of 38 |
| `enum Colour <Red Int Blue>; Int.value` | 27 of 38 |
| `sub Int($x) {…}; Int(42)` (Rakudo coerces; we call the sub) | 38 of 38 |
| `subset`, `role`, `package` with the name | 4, 2, 2 of 38 |

Also `package Str {}`, `my \Int = Str` and `subset Int of Str` (from the
shortcut audit). Two pieces of a fix exist. `lexicalTypeName`
(`InterpreterParts.h`) maps a name the lexical scope binds to a type registered
under another name, for imports and constants; it is called at eleven sites,
and `f54b0673` added one of them. `g_boundTypeMask` records that some scope
bound a core type name; only the bare-name memo reads it.

### 2. Built-in arms answer before user code is asked

The chain is 1,704 method-name tests in six files. A user class's own method is
tried first only at fixed points (`tryOwn` in `Builtins.cpp`, for objects, with
`new`, `perl` and `Stringy` excepted). Arms for type objects and several
call-site shortcuts sit ahead of those points.

- A user class named like a built-in loses eight type-object methods:
  `Buf.allocate`, `Blob.allocate`, `Date.today`, `Promise.in`, `Promise.start`,
  `Supply.from-list`, `Supply.interval`, `Array.push`. Its instance methods all
  win (0 of 122 diverge), and so does `new`: that one was reported.
- A user `FALLBACK` is pre-empted for the path-method names: `C.new.add('x')`
  dies where Rakudo answers `fb:add`. `handles *` likewise.
- Path methods answer on values that have none: `(1..3).add('x')` is an
  `IO::Path`.
- A wrapped accessor is ignored (`A.^find_method("x").wrap`), as are a user
  `subst-mutate`, a user `write-x` on a class whose name starts with `buf`, and
  a user `CALL-ME` on a class named `Set`.

### 3. Every shortcut proves "nothing user-defined is in the way" by hand

About 90 shortcut sites: roughly 30 for methods, 40 for operators, 20 in the
compiled tiers. There are fourteen ways user code can change who answers
(a method added to a built-in, a user metaobject, a shadowed name, an alias,
the race detector, a value tag, a parameterized type, a user operator, a
pending value smartmatch, a wrapped sub, a symbol generation, a bound type
name, a language-revision switch, a subclass of a core container). No helper
covers a global channel together with the value tags. Each site lists the
channels it thought of.

- `builtinExt_.empty()` appears at 18 guards; about 25 other method shortcuts
  check it nowhere.
- Similar shortcuts disagree: `typeMatchMemo` checks user operators but not
  added methods, `isaMemo` the reverse; `.elems` reports to the race detector,
  `.join` does not; the boxed `@a[$i]` lane reads `.i` of a big Int, the packed
  lane checks `big()`.
- 16 divergences in the interpreter and 6 in the compiled tiers are caused by
  a shortcut. Examples: `my $f = * + *` ignores a user `infix:<+>` and answers
  a `Num`; `@a[2**70]` answers element 0; `[+]` of two Durations is a `Rat`;
  `@a.join(",")` hides a data race that `@a.join(1)` reports.
- `--exe` never records `augment`, so every `builtinExt_` test in the `rt*`
  helpers is dead there: `augment class Int { method foo {…} }; 5.foo` is
  "No such method" in a compiled program.

The full inventory, the guard matrix and the helper list are in
[`shortcuts/REPORT.md`](local-fixes-2026-11-27/shortcuts/REPORT.md).

### 4. Fixes key on the shape of the source, not on a property of the value

The largest axis (16 commits). The fix asks "is this AST node a `Call` or a
`MethodCall`?" where Rakudo asks "is this value itemized?".

| fix | what it tests | what it means |
|---|---|---|
| `78bb0a72`, `fe5df52a` | node kinds in an array literal; one `@$x` arm | does the value arrive in an item container |
| `a10df015` | `value->kind == Call \|\| MethodCall` | is the value a Proxy, fetched once at binding |
| `41e0b608` | a literal Range with a one-argument `.map`/`.grep` | is the source lazy |
| `06212d97` | six operator words, a list of literal kinds | is the next token an infix; is the term a literal |
| `d3059bf5` | five characters, on the regex-literal path | the regex grammar, wherever a regex is written |
| `a9c5615f` | "every top-level statement is a plain expression" | is the routine declared |
| `8e5485ec` | two more static forms in `parseEnum` | the enum's argument is an expression |

### 5. A shared mechanism that each member must opt in to

The mechanism exists, and the default is the old behaviour.

- Streaming a Seq and dropping what was read is per producer; `.flatmap`,
  `.toggle`, `.duckmap`, `.produce`, `.pairup`, `Z` and `.head` did not opt in.
- The 1,000,000-element drain cap was lifted per consumer; `.Set`, `.Bag`,
  `.first`, `∈`, hyper, slurpy binding and `Seq.new($iterator)` keep it.
- Handle readers stream per reader; `.lines.head(2)` drains the handle.
- `Type(args)` coercion is per type family.
- Trait arguments (`is tagged<x>`) are parsed per declarator; variables, subs,
  attributes and classes receive `True`.

## Two smaller observations

**Tiers.** The interpreter, `-O`, `--exe`, `--cnp`, `--jit` and the JS target
each hold part of the semantics. Four of the audited fixes hold in one tier
only, and the shortcut audit found six more tier differences
(`$o eq "S"` with a user `.Str` is `False` under `--exe`; a wrapped `&abs` is
ignored by cnp). `t/exe/parity.raku` exists as a gate; it does not run sibling
probes.

**Comments.** In the dispatch sources, 321 comments cite an issue number and
643 name the module that prompted the arm (grep counts, approximate). They
record why the arm was added. Few state what must stay true for it to be right,
which is the part a later reader needs.

## Divergences found on the way

The two sibling reports list about 45 divergences unrelated to the commits
under study (`@b.append(gather {…})` appends nothing; `10 - (1..5)` is `10`;
`repeat` loops yield no value; `"$Foo::S"` does not interpolate; `Str(1, 2)`;
`Any.Numeric` is `0e0`). They are in the reports' last sections and are not
triaged here.

## What was not measured

- Only the 60 most recent issue fixes; 18 of those were skipped as performance,
  tooling or documentation commits.
- The chain files themselves (`MethodCallPart*.cpp`) were grepped, not read.
  `evalIndex`, `evalAssign`, the Codegen loop lanes and the IntKernel run
  functions were grepped only.
- The JS target was not probed.
- Six suspicions in the shortcut report have no program that exposes them and
  are listed there as unverified.
