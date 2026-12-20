# Open issues #201–#314: fix plan, easiest first

Written 2026-12-08 on main at 5.11.0-263. This plan covers the 30 issues
that were labelled that day. Each repro marked "reproduces" was run on
build/rakupp and on Rakudo 2026.11. Every fix follows
[FIXING.md](../FIXING.md): name the class, write the sibling probes,
fix the shared routine, and run the sibling gate.

## Tier 0 — already fixed, close them

| # | Evidence |
|---|---|
| 274 | 79314f20 and fffc225d. The repro now prints `False` / `Any` / `Any`, as Rakudo does |
| 270 | 23366987, with a check in t/install/run.raku |

Close each one with a comment that names the commit.

## Tier 1 — one place, small fix

**1. #298: methods on a wide Blob count bytes, not elements.** Done in
9bc3c9c0. This
reproduces, and it is wider than `subbuf`. On `blob16.new(1,2,300)`,
`.subbuf(1)`, `.reverse` and `.head(2)` are all wrong, while `.elems`,
`[ ]`, `.list` and `~` are right. The `subbuf` arm is at
`src/MethodCallPart3.cpp:5213`: it uses `inv.s.size()` and byte offsets.
The class is "a sized Blob's positional methods index elements". Walk the
whole Blob method family (`subbuf`, `subbuf-rw`, `reverse`, `head`,
`tail`, `skip`, `splice`, `reallocate`, `allocate`) over the uint16, 32
and 64 types and their signed forms.

**2. #294: `!∈` doesn't parse.** Done in 0f01a60a. This reproduces. `!(elem)` works, so
the `!` meta-op is only missing for the Unicode spellings. The siblings
are `!∋ !∉ !⊂ !⊆ !⊃ !⊇ !≡` and their ASCII forms. The fix belongs in the
negation meta-op's operator lookup, not in a list of individual symbols.

**3. #296: MAIN ignores a default that has a `where`.** Done in 37bc10fd. This reproduces.
`sub MAIN(IO() $f where *.f = 'x')` prints the usage text when it is
called with no arguments. The `where` clause, or the coercion, is
probably checked against the missing argument before the default fills
it in. The siblings are a default with no `where`, `where` with no
coercion, a named parameter, and `multi MAIN`.

**4. #308: `--exe` drops a dist's resources found through `-Ilib`.** Done in 3428f0ef. The
parent of a bare `lib` is the empty string, so resolving the dist root
fails. It should be `.`. Check `-Ilib`, `-I./lib`, `-I/abs/lib` and the
implicit `lib/`.

**5. #299: META6 `resources` globs are taken literally.** Done in 802c7ac8, as Rakudo's -Ilib rule
(every file under resources/), not glob expansion: Rakudo expands no globs. This
reproduces: `%?RESOURCES` has the key `*.txt`. Expand the globs in two
places: when building `%?RESOURCES` from a `lib/` path, and in
`rakupp install`. Then the `--exe` embedding from item 4 picks up the
expanded list.

**6. #304 (part b): `eager(1..3)` is accepted.** Done in 9f19a888. In Rakudo, a statement
prefix (`eager lazy hyper race sink quietly once`) followed directly by
a paren is an undeclared routine. The list is at `src/Parser.cpp:13622`.
Search raku-corpus for `eager(` and its siblings first: modules that
work today must not break.

## Tier 2 — parser and interpreter, medium

**7. #314 + #302: raw-source scans read strings and pod as code.** Done in 1adb56ad. Both
reproduce, and they are one class. `Lexer::scanUserOps`
(`src/Lexer.cpp:892`) checks only for a `#` before a match on the same
line, so `"our sub term:<$x>"` inside a string declares a term. The
declaration skim, `Lexer::scanDeclaredSubNames` (`src/Lexer.cpp:2238`),
skips comments and quotes but not pod, and it doesn't require the
keyword to start a word (`$.class is rw` makes `is` a type). Build one
helper that marks which bytes are code (outside strings, comments, pod
and heredocs). Use it in both scans and in every other `src_.find`
prescan. This also unblocks Raylib::Bindings, together with item 2.

**8. #312: a parameter default can't see the caller's dynamic
variables.** Done in 2f3a78cf. This reproduces. The default is evaluated in a frame whose
dynamic chain skips the caller. Siblings: `@*`/`%*` defaults, a `where`
clause, a call through `&var`, a method, and a `--exe` tier.

**9. #305: `»++` on a slice drops the changes.** Done in 4a3971ee. This reproduces for
Array, Hash and SetHash. The slice hands the hyper op values instead of
containers. Siblings: `»=`, `».++`, `>>+=`, `@a[0,1] Z= …`, and
`@a[^2].map(*++)`.

**10. #303: `<$rx>` in `s///` doesn't match.** Done in b3b2a1fb. This reproduces. The same
`<$rx>` matches inside `~~ / /`, so the substitution path compiles the
interpolated regex differently. Siblings: `S///`, `.subst(/<$rx>/)`,
`m:g`, and `<$rx>` inside a capture.

**11. #304 (part a): `double($x)` calls the prefix, not the sub.** Done in cea92cc3. This
reproduces. With a paren straight after the name, Rakudo calls the
routine `&double`. With a space, it parses the prefix operator. This
needs a parser rule for a name followed directly by `(` when both a
prefix op and a sub exist.

**12. #300: a role can't share its `unit module`'s name.** Done in 0f97240a. This
reproduces ("Redeclaration of symbol"). Rakudo installs the role as
`Sample::Sample`. Siblings: class, grammar, enum, subset, and a
non-`unit` module block.

**13. #297: enum names from a computed list don't parse before a
block.** Done in 11838758. This reproduces for lowercase names only, which suggests the
parser learns enum keys only from literal lists. Fold the key
expression at parse time when it is a constant; otherwise record the
names when the enum is defined.

**14. #301: sigils aren't enforced.** Done in 994e34ca and bf1fa6c5 (and 2e10658a, a #304
follow-up the corpus run turned up). raku-corpus before and after: no program
changed for the worse. This reproduces, as two defects:
`$!cb` reads `&.cb`, and `my &f = 42` is accepted. Both are correct to
fix, but run raku-corpus and the module set before and after, because
some module code may rely on the lax behaviour.

**15. #293: built-in roles appear in `.^mro`.** Done in 5f7b4bd1. This reproduces.
`Associative`, `Positional` and `Iterable` are wired in as parents, so
`nextwith` in `method new` rebinds to the role. Compose them as roles,
the way user roles are handled. Check `.^roles`, `.^does` and `~~`
afterwards.

## Tier 3 — `--exe` / `--bundle`

These go through `t/exe/parity.raku` after each fix. The repros
need no Linux, but #307 and #311 need modules installed with
`--to=<tmp>` (see the memory note on store commands).

**16. #306: a `CArray` argument reaches C as its element count.** Done in f9b469c3: the cause was `my CArray[uint8] $x .= new`, whose invocant native code built from the type's text. This
happens only when the caller is natively compiled. The libc repro has
three lines. Look at codegen's marshalling of NativeCall arguments: Blob
takes the pointer path, CArray doesn't.

**17. #310: `require` in an embedded module runs when the program
starts.** The embedded module's body is probably compiled with its
`require` hoisted as if it were `use`.
Done in c696b5d3: not hoisting. The serialized AST dropped
`UseStmt.isRequire`/`.isImport`, so the `require` read back as `use`.

**18. #311: a module loaded at run time has no `$*LANG`.** Slang
`EXPORT` fails with a warning (Text::CSV → Slang::Tuxic). Fixing #310
first removes the eager load, but a lazy load still needs a `$*LANG`
when it happens.
Done in 66446a96: the warning was the embedded loader not knowing the
module is a slang. In a bundle the program is already parsed, so no
`$*LANG` is needed at load time.

**19. #313: the caller's variable comes back readonly.** The report
traces it to `rtAotParamBack` keeping the readonly flag on a container
shared with the caller. The flag belongs to the parameter binding, not
the cell.
Done in cc735789. Two causes: copyOutRw stored the parameter's readonly
flag into the caller's variable (interpreter too), and a native `return $b`
moved the local before AotParamBack copied it back.

**20. #307: an imported sub can't be resolved inside a closure in a
native module.** In the worse case, it silently binds to an operator of
the same name. The closure's lookup misses the module's import scope.
Done in 6f8adb19: closures in module routines (and every routine of a
module importing from a `sub EXPORT`) look the name up in the routine's
lexical scope first.

**21. #309: a named `Str` argument arrives as its container.** There is
no minimal repro. Retest after #313 and #307, which touch the same
container-passing path, then ask the reporter.
Retested 2026-12-09 after #313 and #307: the issue's exact App::Rak build
(`-Iinst#$HOME/.raku --exe`) now prints `1.2.3.4` for `--json-per-line`,
the same as the interpreter. The `:$enc` cell did not show up. Ask the
reporter to retest on the next release. That build command itself
segfaulted the compiler before the dangling-statics fix (see Found on the
way).

## Found on the way

- A pointy block's `@x` takes a Str: `for ("ab", "cd") -> @x { say +@x }`
  dies with X::Str::Numeric, where Rakudo refuses the bind
  (X::TypeCheck::Binding::Parameter, expected Positional).
- `CORE::say(1)` in an `--exe` binary dies with "Undefined routine": the
  compiler has no CORE:: lookup. It is a pre-existing bug. #304b only refuses
  the shadowed statement prefixes, `CORE::eager` and its siblings.
- t/exe/parity.raku: data-native-zlib-reference, handle-text-window and
  io-readers-stream print measured numbers (a ratio, MiB), which differ
  between runs; list them in parity-known.txt with the other timing tests.
- `infixWordsInSrc_` (Lexer::scanUserOps) still counts `infix:<W>` written
  anywhere, a string or pod included: on purpose ("merely mentioned"), so left
  out of #314. Regex bodies (`/…/`, `rx{…}`) are still read as code by
  codeBytes, since telling `/` the regex from `/` the division needs the lexer.
- A loop or `.map` writing through a MISSING slice element (`$_++ for %h<a b>`,
  `@a[^2].map(*++)` on an empty @a) still makes nothing: a slice hands out only
  the containers that exist, and a write-made container needs a lazy one, as
  a read must vivify nothing. #305 covers the hyper and `Z=` / `X op=` writes.
- `$baghash<x> -= 2` with weight 2 leaves the key (elems 1); Rakudo removes it.
- An s/// replacement interpolates `$/` as text inside a `{…}` block
  (`s/(\w)(\d)/[{$/.list.elems}]/` gives `[{b3.list.elems}]`, Rakudo `[2]`) and
  drops a subscript after `$<p>` (`[$<p>[1]]` gives `b3[1]`). Found by #303.
- `rx:P5/…/` compiles in rakupp; Rakudo refuses it ("Adverb P5 not allowed on rx").
- A named class declared in parentheses with a qualified role does not parse:
  `say (class C does M::R {}).new` is "expected ) (got '{')"; at statement level
  it works, and so does an unqualified `does R`. Found by #300.
- `unit module Sample; role Sample is export {…}` then `use Sample` imports a
  `Sample` over the module's own: Rakudo refuses it ("Redeclaration of symbol
  'Sample'" at the `use`), rakupp loads it quietly.
- Inside `unit module Sample;` after `class Sample`, Rakudo reads `Sample::g` as
  the inner class's (Could not find symbol '&g'); rakupp still finds the module's.
- `EVAL q[unit module S; class S {}; S.^name]` answers "S::S" in rakupp and the
  type object `(S)` in Rakudo: the unit's value is not its last statement's there.
- `q` and `s` as enum members: `enum E <p q r>; if q { … }` lexes `q { … }` as a
  quote. Rakudo reads a declared term there. Found by #297.
- A constant whose initializer prints (`constant K = (say "boo"; <m n>)`) is not
  folded into an enum's list; Rakudo runs it at compile time. Left lenient.
- Mainline `state $s = 1; say $s` prints (Any); inside a sub it works. So a
  mainline `state &s = 1` isn't checked either.
- A compile error in `-e` code says "Error while compiling /Users/ash/rakupp/-e";
  Rakudo says `-e`. Old behaviour.
- `has &.cb` set by `.new(cb => 42)` isn't refused, and an unset `&` attribute is
  (Any) rather than (Callable): the attribute paths only know `$`.
- `submethod BUILD(:@!v)` beside `has $.v` is X::Attribute::Undeclared; Rakudo
  wraps it in X::Comp::Group.
- `--exe`: `my &f; say &f` prints `sub { ... }`, not (Callable) (known-exe).
- `--exe`: `multi g(Int $x) {…}; multi g(Str $x) {…}; g(1 | 'a')` dies "Cannot
  resolve caller g(Junction:D)" — junction-argument-autothreads/multi-sub, new
  with 78537ec2 and not in known-exe; it fails on HEAD before #301 too. In
  the exe-O tier eight probes of that family differ (none-junction, recursive,
  return-type, two-junction-arguments, typed-int-any, typed-str, untyped too).
- `&return` and a bare `infix:<o>` evaluate to an undefined Any, which a call treats
  as a coercion and so as an identity. In Rakudo they are a Sub and a Block. With
  `my &r = &return`, `&r(42)` returns 42 from the block rather than from the
  routine.
- NativeCall: a CArray passed to a `Pointer` parameter is accepted (rakupp
  passes its buffer); Rakudo dies "This representation (CArray) cannot unbox to
  a native int". The #306 repro relies on it.
- Rakudo refuses `class W does Awaitable { }` (an unimplemented stub method) and
  `class G does Associative does Positional { }` (`of` in both roles); rakupp
  accepts both.

## Tier 4 — ecosystem and no-repro

**22. #295: a Cro template macro from an imported template is
undefined.** Install Cro::WebApp into a temporary store and reproduce.
The macro is compiled as `__TEMPLATE_MACRO__card` and isn't exported
across `<:use>`.

**23. #211: DBDish's in-memory SQLite crashes; NativeLibs `EXPORT` fails
with "No such method 'dispatcher'".** Reproduce with DBIish and
`:database<:memory:>`, then find the `.dispatcher` call in NativeLibs.

**24. #253: suspended `gather`s abort under `ulimit -v`.** This is
Linux-only: macOS doesn't enforce `ulimit -v`. Coroutine stacks reserve
too much address space. Reserve less, or fall back to a heap stack, and
verify on the CI Linux leg.

**25. #201 and #290: no repro.** #201 is a 5.5.0 regression, and #290
is an occasional Cro type-check failure. Ask both reporters whether the
problem still happens on the next release, and leave them under `hmm`
until then.

**#310 finding: a used module's mainline runs in program order.**
`say "start"; use ReqLoud;`, where ReqLoud says something in its
mainline: rakupp prints "start" first. Rakudo runs the module at compile
time, before "start".

**#311 finding: a slang that adds no production is refused.** A module
whose EXPORT does `$*LANG.define_slang('MAIN', $*LANG.slang_grammar('MAIN')
.^mixin(EmptyRole), $*LANG.actions)` (or passes MAIN through unchanged) is
fine in Rakudo. rakupp's `use` fails with "the module registered no slang".

**#311 finding: a --slim binary cuts Parser.cpp.** Runtime code may not
call anything that lives in the parser (`rakuppEmbeddedModuleSource`):
every `--slim` level above `safe` fails to link and falls back to
bundling. The first #311 fix did that; t/run.raku's slim checks caught it.

**#313 finding: native-to-native calls don't hand a grown Buf back.**
Under `--exe`, `sub g($b) { $b.append(5) }; my $x = Buf.new(1); g($x);
say $x` prints `Buf:0x<01>` (Rakudo and the interpreter print `01 05`).
An element store (`$b[1] = 7`) does get through. Five param-copy-back
probes are in known-exe/known-exe-O for it.

**#307 finding: `?? %h{…}:p !!` is accepted.** Rakudo refuses it at
compile time ("Precedence of :p is too loose to use inside ?? !!; please
parenthesize"). rakupp parses it and runs it.

**#309 finding: a slang host left the process statics dangling.** When a
compile parses a `use` of a slang, no Interpreter exists yet, so the
scratch host's guard has nothing to restore, and the statics it took
(g_revInterp, g_matchClasses, …) pointed into the freed host. The native
module codegen then read them through `programDeclaresType` and crashed
(`rakupp -Iinst#$HOME/.raku --exe` on App::Rak, every time). Fixed in 00df53b7:
the Interpreter destructor resets them. No small repro: in other builds the
freed memory still read as valid, even with MallocScribble.

**#309 finding: `--exe` that crashes prints nothing.** The segfault above
left an empty `rak.rakupp.stub.cpp` and no message; only the exit code
(139) said anything.

