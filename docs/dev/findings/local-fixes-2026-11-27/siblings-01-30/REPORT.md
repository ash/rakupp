# Sibling audit of issue-fix commits 1–30

**Result: 19 of the 22 commits examined are `local`** — at least one neighbour of the fixed case still diverges from Rakudo 2026.09. Three are `general`. Eight of the 30 were skipped: `fdf40adb` and `6ce6ba24` (`rakupp info`), `23366987` (installer), `5aa572bf` (REPL), `0dbf0f95` and `a2dc3017` (releases), `8ee0378b` and `f936dca6` (docs).

Everything below was run on `build/rakupp` at HEAD `0d134015` against Rakudo 2026.09. The repo is untouched. Probes and runners are in `siblings-01-30/` (`cNN-*.txt` probe sets, `run.pl`, `runexe.pl`, `final.txt`).

## Table

| Hash | Issue | Fix | Verdict | How implemented |
|---|---|---|---|---|
| fffc225d | #274 | `OUR::` write inside a package creates the variable | local | New helper `ourWriteSlot`, but it uses the package current at run time |
| 26ec71cf | #291 | Bare `require Foo` imports nothing | local | Change on the statement-form `require` only |
| f8666104 | #279 | Unknown methods on `$*KERNEL`/`$*DISTRO`/`$*VM` die | local | Per-class method lists for those three classes |
| 0fef8e51 | #279 | `dd $*KERNEL` shows `Kernel.new(...)`; `Version.new` spelling | local | `.raku` arms for three classes; spelling fixed in `Version.new` only |
| e6278cea | #275 | Path methods on undefined invocants raise NotFound | local | Guard keyed on the `kPathOnly` name list |
| 28fc129a | #286 | LTM sees through nested protos and parameterized rules | local (weak) | Shared NFA expansion; 19 of 21 siblings agree |
| 43afaabe | #288 | Statements in parens end at a line-closing `}` | general | Shared `parseParenStmtHead` |
| 8e5485ec | #287 | Enum member after a colonpair word is a term | local | Two more static forms in `parseEnum` |
| 72e3db13 | #282 | `-c` refuses an unexported module variable | local | Text scan for `is export`, in the variable check only |
| c78578b9 | #269 | Multi defers up only its own method's frame | local | Mechanism change (frame records its name); same-name deferral kept |
| fe5df52a | #266 | `@$x` of an undefined item is a one-item list | local | One arm (`ctx@`) |
| 78bb0a72 | #283 | `[ h() ]` spreads a returned Hash | local | Call/MethodCall node kinds added to the ArrayLit rule |
| f54b0673 | #278 | Subset of an imported short-named class resolves | local | One more call site of `lexicalTypeName` |
| e46aa838 | #284 | `is option<!>` on a parameter; MAIN asks ARGS-TO-CAPTURE | local | `recordParamTrait` only; hook wired for one of three hooks |
| a10df015 | #281 | Proxy returned by a call is read once at `=` | local | Test on `value->kind == Call \|\| MethodCall` |
| b084275a | #280 | `my foo_t $x` keeps a lowercase type | local | Patched each first-letter test it found; some sites missed |
| 82f6aba0 | #285 | Quotes inside a chained `<…>` subscript are part of the key | local | Re-adds ASCII `'`/`"` to an already-lexed token |
| 43558c4f | #275 | Path methods on non-Str, non-path values raise NotFound | local | Name list plus a switch over value kinds |
| 79314f20 | #274 | `%Foo::BAR` miss reads as Any | general | Fall-through default plus a parser mark; 18 of 19 agree |
| e3b16b7e | #279 | `.total-memory` and two others answer Ints | general at HEAD | Three arms; the catch-all was only removed by the two follow-ups above |
| 9bcdc9e1 | #276 | `Duration(120)`, `Blob(1,2)` coercer calls | local | `coerceToType` plus `isBlobFamilyName` |
| edc7c865 | (cites rakudo#3802) | `--exe` nested classes and six wrong compiled answers | local | Several point fixes |

## Diverging programs (rakupp → Rakudo)

**fffc225d** — scope: a routine called from outside its package.
`class P { method m() { $OUR::D = 7 } }; P.m; say $P::D // 'undef'` → `undef` / `7`. The value lands in `$GLOBAL::D`. Same for `our sub`, `BUILD`, and a closure called from outside.

**26ec71cf** — spelling and symbol kind.
- `require "../lib2/Foo.rakumod"; say MY::<&foo>:exists` → `True` / `False`.
- `require Foo; say ::('Klass').hi` → `klass` / X::NoSuchSymbol. A static `Klass.hi` also runs, and so does the unexported `Inner`.

**f8666104** — type.
- `say $*RAKU.lc` → `"name\traku\nver\t6.d"` / X::Method::NotFound.
- `$*RAKU.compiler.chars` → `23` / NotFound; `$*RAKU.elems` → `2` / `1`. `$*PERL` behaves the same.
- Also: `$*KERNEL.name(1)` → `darwin` / dies; `Kernel.new` → NotFound / works; `$*KERNEL ~~ Systemic` → `False` / `True`; `.^can('hostname')` is empty.

**0fef8e51** — spelling.
`class A:ver<1.2-3> { }; say A.^ver.raku` → `v1.2-3` / `v1.2.3`; `:ver<1a2>` → `v1a2` / `v1.a.2`. Also `$*RAKU.raku` and the compiler's carry extra `build` and `build-date` attributes.

**e6278cea** — method family.
- `Any.modified` → X::IO::DoesNotExist / X::Method::NotFound (still reads the path ""). Same for `.accessed`, `.changed`, `.created`.
- `Any.lines.raku` → `().Seq` / NotFound.
- `class C { method FALLBACK($n, |c) { "fb:$n" } }; C.dir` → NotFound / `fb:dir`. The guard pre-empts a user FALLBACK for exactly the `kPathOnly` names, `contents` and `dir`; whether this predates the commit was not checked (no older build).

**43558c4f** — type.
- `(1..3).add('x')` → IO::Path `"1 2 3/x"` / NotFound.
- `Date.new(2020,1,1).parent`, `set(1).dirname`, `/a/.extension`, `'a'.encode.parent`, `DateTime.new(0).sibling('x')` all succeed / all NotFound.
- FALLBACK: `C.new.add('x')` → NotFound / `fb:add`. `has $.p handles * = 'a/b'.IO; .basename` → NotFound / `b`.

**28fc129a** — spelling.
- `my token r { 'a' <?{ True }> 'bcd' }; say ('abcd' ~~ / [ <&r> | 'ab' ] /).Str` → `abcd` / `ab`. The same token inside a grammar agrees.
- `<$q>` with `$q = / 'a' {} 'bcd' /` → `abcd` / `ab`.

**8e5485ec** — argument shape.
- `constant @names = <a b c>; enum E (@names); for a, b { say .Int }` → parse error "Missing block (apparently claimed by 'b')" / `0 1`. Same for `enum E (<a b c> Z=> 10, 20, 30)`.
- `enum E (:a, :b); say a.Int, b.Int` → `01` / `11`.

**72e3db13** — symbol kind, declarator, export tag. All print "Syntax OK" under `-c`; Rakudo refuses each.
- `use Z; say $TAGGED` where the variable is `is export(:extra)`.
- `use Z; say oursub()`, and even `use Z; say nosuchsub()`. Without the `use`, the undeclared routine is caught.
- `use ZP; say $PQ` with a block-form `module ZP { our $PQ }`.
- `{ use Z; say $EXP }; say $EXP`, and `require Z; say $EXP`.

**c78578b9** — inheritance and method family.
- `class P { method foo { 'parent' } }; class C is P { multi method foo(C:D:) { 'child' } }; say C.foo` → `parent` / X::Multi::NoMatch.
- `class C { multi method defined(C:D:) { True } }; C.defined` → X::Multi::NoMatch / `False`. Also `.WHICH` (NoMatch / works) and `.raku` (`(C)` / `C`).

**fe5df52a** — spelling.
- `my $x; my @b = $x; say @b.raku` → `[]` / `[Any]`. Same for `@b = $x<>`, `my @c = ($x)`, `my @c = %h<k>`, `my @d = @a[3]`.
- `$x[*].raku` → `Any` / `(Any,)`.

**78bb0a72** — spelling and type. With `my %g = a=>1, b=>2; sub h { %g }`, each of these gives 1 element / 2:
- `[do h()]`, `[True ?? h() !! 0]`, `[h() || 0]`, `[(h)]`, `[h]`, `[try { %g }]`, `[if 1 { %g }]`, `[slip h()]`, `[:{1=>2, 3=>4}]`.
- Arrays too: `[do { @a }]`, `[@a || 0]`.

**f54b0673** — declarator.
`use Login; my UserSession @a; say @a ~~ Array[UserSession]` → `False` / `True`. `@a.^name` is `Array[UserSession]` / `Array[Login::UserSession]`. `my UserSession %h` and passing `@a` to an `Array[Login::UserSession]` parameter fail the same way.

**e46aa838** — declarator and argument shape.
- `my $a is marked<x>` hands the trait `True` / `"x"`.
- `sub d() is tagged['q']` → `True` / `["q"]`; `is tagged<=s>` → `True` / `"=s"`; `is tagged{ 1 }` is a parse error.
- `has $.d is col['q']` and `class E is kind<=s>` → `True`.
- Parameters: `is option<<a b>>`, `is option«c d»` and `|c is option<4>` are parse errors; on a method parameter the trait is never called.
- Hooks: a user `RUN-MAIN` is ignored. `&*GENERATE-USAGE` is "Undefined routine". `sub ARGS-TO-CAPTURE(&main, @args) { &*ARGS-TO-CAPTURE(&main, @args) }` → "Too many levels of recursion" / works.

**a10df015** — argument shape and spelling. With `f()` returning a counting Proxy:
- `sub h(:$v)` called as `h(v => f())` reads live / once.
- `for f() -> $t`, `with f() -> $t`, `.map(-> $t …)` read live / once.
- `sub r($a is raw)` reads once / live.
- `sub g { f() }; my $a := g()` reads live / once.

**b084275a** — declarator.
- `class foo_t { }; my foo_t $x; $x = 5; say 'stored'` → `stored` / X::TypeCheck::Assignment. Only the initializer is checked.
- `has foo_t $.a` → `Any` / `foo_t`.
- `class long { }; my long $l` → `Any` / `long`. `class int_t { }; my int_t $i` → `Int` / `int_t`.
- `my foo_t $x is default(...)` → "Can't use trait 'is default' on a native".

**82f6aba0** — quote kind. All in a non-first subscript:
- `%o<o><‘k’>` misses / hits. Same for `“q”`, `｢r｣`, `„k“`.
- `%o<o><a'b'>` → four Anys / hit.
- `%o<o><'a\'b'>` and `%o<o><q/x/>` miss / hit.
- `%o<o><a#b>` and `%o<o><it's>` are parse errors / hits.
- `f <a ‘b c’ d>` rewrites the quotes to ASCII.

**9bcdc9e1** — argument shape and spelling.
- `Str(1, 2)` → `"1"` / `"1 2"`; `Int(1, 2)` → `1` / `2`; `Version(1, 2)` → `v1` / `v1.2`; `Any(1, 2)` dies / `(1, 2)`.
- `my $t = List; $t(1, 2)` → `(1,)` / `(1, 2)`. `my $d = DateTime; $d(5)` → X::Coerce::Impossible / works.
- `Rational(5)` dies / `5`.

**edc7c865** — tier, plus two both-tier siblings.
- Tier: `my @a = 1,2,3; say @a[0, 1 ... *].elems` → exe `2`; interpreter and Rakudo `3`. `@a[0 ... *]` → exe `(1,)`.
- Tier: `method w { my $m = 'pub'; self.$m() }` → exe `pub`; interpreter and Rakudo die.
- Both tiers: `class S { method Str { 'own' } }; say (k => S.new).Str` → `k\tS<addr>` / `k\town`. `put %h` likewise.
- Both tiers: `say ('abc' ~~ .chars == 3)` dies "No such method 'chars' for Any" / `False`.

## Tally

- 19 local, 3 general, 8 skipped. `28fc129a` is a weak local (two edge spellings).
- Missed axes, counted per local commit (several miss more than one):
  - Spelling / AST shape of the same operation: 9 (fe5df52a, 78bb0a72, a10df015, 9bcdc9e1, 26ec71cf, 0fef8e51, 28fc129a, edc7c865, f8666104).
  - Declarator or scope: 5 (fffc225d, 72e3db13, f54b0673, e46aa838, b084275a).
  - Argument shape: 5 (8e5485ec, e46aa838, a10df015, 9bcdc9e1, f8666104).
  - Type: 5 (f8666104, 0fef8e51, 43558c4f, 78bb0a72, 9bcdc9e1).
  - Method or hook family: 4 (e6278cea, c78578b9, e46aa838, edc7c865).
  - Symbol kind: 2 (26ec71cf, 72e3db13). Quote kind: 1 (82f6aba0). Tier: 1 (edc7c865).
- The local fixes share one implementation habit: the condition is a list of AST node kinds, method names, value kinds or one declarator's code path. The two fixes that changed a shared parser or NFA routine (43afaabe, 28fc129a) came out general or nearly so.

## Unrelated divergences found on the way

- `package Foo { our $S = 's' }; say "$Foo::S"` → compile error "Variable '$Foo' is not declared" / `s`. `"@Foo::BAR[]"` and `"%Foo::H<a>"` are not interpolated.
- `role P { say "body" }` runs the body with no composition; Rakudo does not.
- `repeat` loops yield no value: `my @r = do repeat { $n++ } while $n < 3` → `[Any]` / `[0, 1, 2]`.
- `{(1; 3) => 4}.^name` → `Block` / `Hash`.
- A type named `Q` or `SS` followed by `.^` is lexed as a quote or substitution (`subset SS of Small; SS.^refinee` is a parse error).
- Type checks missing regardless of case: `my m::Foo_t $x; $x = 5`, `my Foo_t \t = 5` and `$x := 5` all pass; `sub g(Foo_t @l); g([Foo_t.new])` is accepted.
- `require "nope/Missing.rakumod"` does not die; Rakudo throws X::NotFoundInRepository.
- `Order(5)` → `More` / X::Enum::NoValue; `Col("red")` → `Col::red` / Failure; `Blob("7")` works / X::TypeCheck.
- `Version.new(1, 2)` → `v1` / X::Constructor::Positional; `Version.new('1.2a-3+').lc` answers / NotFound.
- `Any.Numeric` → `0e0` / `0`; `Mu.list` works / NotFound; `@(Failure.new).elems` → `2` / throws.
- `(a => 1).IO` and `{;}.lines` work / NotFound; `42.path` is a Str / IO::Path.
- `(while … { })` in parens is a List / Seq; `@l»<k>` is a Seq / List; `my $anon = subset :: of T` is unsupported.

Documented as "not changed" in the commits and so not counted: Str invocants staying paths, multi-parent classes staying paths, `multi token f(0)` candidates in LTM, top-level `my @B; @OUR::B`, and `.^methods`/`.^attributes` on `$*KERNEL`.
