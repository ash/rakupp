# The next release's CHANGELOG entry, collected as work lands

*Emptied at the v5.11.0 tag: everything collected here is in
[CHANGELOG.md](../../CHANGELOG.md). This is not a CHANGELOG entry yet:
[RELEASING.md](RELEASING.md) step 2 writes that at the tag, with the tag's
own gate figures. Add each item as it lands, in the CHANGELOG's own shape —
what changed, what it measured and how, with the commit — so the entry starts
from this page. Move each item into CHANGELOG.md at the tag and delete it
here.*

*Covered so far: 5aa572bf, 6d2ee659, 606e98fe, e3b16b7e, 79314f20, 43558c4f, 82f6aba0, b084275a, a10df015, e46aa838, f54b0673, 23366987, 78bb0a72, fe5df52a, c78578b9, 72e3db13, cd3c0205, c0876601, 8e5485ec, 6ce6ba24, fdf40adb, 43afaabe, 10fdfef3, 28fc129a, 04a1722e, 92c4004b, d435fc87, 591c50cd, d1ea5d8f, 32fcd90a, a6124a27, e2a4dd59, 2db47ea5, 2889ad4a, 10a7dd49, 7249d816, 632d445c, f9f31192, 38c09ed9, 89ae59a3, 2b37fac0, fb6cb38c, 4bbe5af5, ada0ee08, 74a142c7, 38f99ac6, bdb5c4e7, 2453b71c, 3ccd1bca, 1f5dc0d6, 0991a484, 9feca80d, 76cb5dc6, 48056b36, ed429f27, 662b1d56, 74a32ef2, e0e27a4a, e7244865, b2736add, 729dac45, 473c4cd2, c58391ff, 69d0eaa7, d4302f30, ed6f0987, a1439e11, c82fe1b4, cf86aa05, f488639c, 3a20d6e1, 4298156d, 9961a34b, b039e069, e371047f, 93c8d519, 9229ccc1, a4621aa2, 5b8209d6, ff444ed7, 948e2c6d, 32aa2f05, 474210ea, 9d534e94, 2194387e, 23739c51, cf7a670e, ad7535c8, 845da0b3, 301808cd, 96b4f490, be660581, 11337794, b267ac7b, b438e4c6, 0a3b8612, 761937f1, 1eedf350, d2dc1371, bab862aa, 26f60b8f, 472dd991, 475b7c5c, 8c700c7a, 3bbe8e3c, 7c87b432, 9bc3c9c0, 0f01a60a, 37bc10fd, 3428f0ef, 802c7ac8, 9f19a888, 1adb56ad, 2f3a78cf, 4a3971ee, b3b2a1fb, 78537ec2, cea92cc3, 0f97240a, 11838758, 2e10658a, 994e34ca, bf1fa6c5, 5f7b4bd1, f9b469c3, c696b5d3, 52e342ca.*

---

### New

- **The sibling gate runs compiled** (76cb5dc6): `t/siblings/run.raku
  --tier=exe` and `--tier=exe-O` build every probe with `--exe` and compare
  the binary with the interpreter. A probe the compiler hands to the
  interpreter is counted, one it compiles has to agree. The first run found
  497 probes that compiled and answered differently; 142 are left
  (`known-exe.txt`), 149 under `-O`.
- **`rakupp info Foo` describes a distribution** (6ce6ba24, fdf40adb) (#289): the
  `zef info` view of one dist in the store — identity, description, authors,
  license, source URL, tags, who installed it, its dependencies by phase,
  each provided module with its blob, its `bin/` wrappers, and the installed
  distributions that depend on it. A module name finds the dist that provides
  it; every installed version answers, newest first. A name not installed
  is looked up in the ecosystem index, as `zef info` does, and its newest
  release described, marked `(not installed)`; a name in neither exits 1 with
  a near-miss hint. t/regression/install-info.raku.
- **`rakupp deps Foo` draws a module's dependency tree** (be660581): `info`
  shows one level and `install --dry-run` a flat list; this is the graph.
  Each line is the distribution that answers a dependency — the installed one
  when the store has one that satisfies it, else the release `install` would
  fetch, marked `(not installed)` — so a fully installed module is drawn from
  the store alone (Cro::HTTP, 20 distributions: 0.09 s) and the index is read
  only for a name the store lacks (Red: 0.74 s). Build and test dependencies
  are labelled, `--runtime` leaves them out, `(*)` marks a repeat and stops a
  cycle. `rakupp deps .` and `rakupp deps app.raku` work as they do for
  `install`. `--reverse` draws which installed distributions need the module;
  `--dot` prints either graph for Graphviz. t/regression/install-deps.raku.
- **A misspelled module name gets a "did you mean"** (11337794): `rakupp
  install JSON::Fsat` answered "not in the ecosystem index" and stopped. Every
  command that reports a name nothing answers now names the nearest it knows —
  install, test, reinstall, deps, info and `--auto` from the ecosystem index
  they have already read, uninstall and `deps --reverse` from the store. Near
  is the same name but for case or separators (`json-fast`), one slip (a
  letter wrong, missing, extra, or two swapped), two slips for a name of five
  characters or more, or the end of a longer name (`UserAgent` for
  HTTP::UserAgent). Only the nearest are offered, three at most; a name that
  exists is never second-guessed; nothing is installed or removed under a
  guessed name. 0.77 s for a miss on the live index.
  t/regression/install-did-you-mean.raku.

- **`--rat`: a numeric program's Rats as Nums** (38f99ac6, bdb5c4e7): a decimal literal
  and an Int divided by an Int are Rats, and one Rat makes everything it
  meets a Rat, so `my $h = 1 / $n` puts a whole loop on fractions.
  `--rat=check` runs a program as written and reports the divisions that
  made Rats and the variables that held them; `--rat=compare` runs it both
  ways and compares the output and the time; `--rat=num` runs it with Nums.
  Each unit's tree is rewritten in memory, modules included, and the source
  and the parsed-module cache are not touched. A two-million-step
  integration went 2.73 s → 0.38 s interpreted and 2.47 s → 0.032 s under
  `--exe -O` (Apple M4), with the same output. A unit that names `Rat` is
  left as written, and its `Rat` parameters, attributes and variables take a
  Num as `Rat(Num)` does, so a declared Rat stays one. What it does not
  reach is listed in docs/guide/CLI.md, "Rats as Nums". 27 checks in
  t/run.raku.

- **`$*RAT-OVERFLOW` is honoured, and `--rat=fat` sets it for a run** (2453b71c):
  a Rat whose denominator passes 64 bits becomes a Num, so a computation
  that starts exact can stop being exact without a word. Raku's dynamic
  variable for this was ignored; it now decides, as on Rakudo: `Num` (the
  default), `FatRat`, `Failure`, `Exception` or `CX::Warn`, for Int / Int,
  Rat arithmetic and powers, with Rakudo's messages. `--rat=fat` makes
  `FatRat` the default for the whole run without a change to the source,
  and `--exe` compiles the setting in: a sum of sixty fractions is
  `FatRat 4.6798704129517378171888468119245` where it was a Num. The
  default path costs what it did (mandel-rat at 600 × 520: 2.2 s before and
  after). Exact numbers grow, and `sqrt`, `sin` and `pi` are still Nums:
  docs/guide/CLI.md, "Staying exact". 12 checks in t/run.raku.

- **`--rat=compare` runs the exact way too** (9feca80d): a program is run as
  written, with `--rat=num` and with `--rat=fat`, and each output is compared
  with the first. The exact run is stopped after ten times the run as
  written (five seconds at the least) when it does not finish, as a value
  squared in a loop does not. A long line is shown around the column where
  the two part. `tools/bench/pi.raku` no longer sets `$*RAT-OVERFLOW`, so it
  is the program the three differ on: `3.1415926535897936` as written,
  `3.141592653589794` with Nums, every digit asked for when exact. Its
  benchmark row is kept exact by `run-bench.raku`'s new `:rat<fat>`.

- **`$el<data-line>` reads the attribute under `use js`** (1eedf350): on a
  DOM element a hyphenated key that is not a property names the HTML
  attribute, as no JavaScript property can have that name, so
  `$el<data-fileline>` is `getAttribute('data-fileline')` where it was Nil,
  and assigning, `:exists` and `:delete` set, test and remove it. Any other
  key is still the property (`$el<value>` is what was typed). `:exists` and
  `:delete` on any `JS::Object` reach it now; they answered False and Any.
  t/js/interop/dom-basics.raku.

- **A DOM playground** (bab862aa): `rakujs/playground/dom.html` puts an
  HTML editor, a Raku editor and the page they make side by side, with a
  console under it. The program is compiled to JavaScript in the browser by a
  new `rakupp_to_js()` export (what `--target=js --standalone` writes) and
  runs in a sandboxed iframe with the HTML, so `use js` reaches a real DOM.
  `<script src="raku.js">` marks where the program loads; Share carries both
  editors in the link. Four examples; the release zip carries the page.

### Faster

- **The multi-dispatch cache keeps a list of argument shapes** (d4302f30):
  it held only the shape of a multi's first cacheable call, so every other
  shape paid full candidate scoring on every call, and a Rat argument never
  cached. A multi method called with an Int, a Rat and a Str in turn now
  costs 142, 213 and 145 ns a call, against 168, 429 and 349. mutsu's
  bench-multi-dispatch went from 93.5 to 82.1 ms (Rakudo: 141). 16 sibling
  probes.

- **A loop kernel reads `@g[ROW][COL]`** (69d0eaa7): a two-level subscript
  kept its loop interpreted. The row and the element are checked at every
  read, so a ragged or mixed grid bails only where it is ragged or mixed;
  a loop that reads a grid and stores into a container is not compiled.
  mutsu's bench-index-read went from 10.4 to 3.1 ms (Rakudo: 81.6). 24
  sibling probes.

- **A method of statements whose value is a Str compiles in place too**
  (c58391ff): `if $!n > 2 { return "big" } else { return "small" }`, an
  `elsif` chain in value position, and a Str local built up with `~=` and
  returned no longer keep the loop calling them interpreted. 13 sibling
  probes.

- **`.sqrt` and a Num's `.abs` run inside a loop kernel** (473c4cd2): a loop
  whose method body ended in `.sqrt` ran interpreted. mutsu's method-call
  benchmark, a Point distance asked 10,000 times, went from 7.7 ms (Rakudo:
  8.1) to 0.13 ms. A negative operand bails, so 6.c still answers NaN and
  6.e a Complex. 16 sibling probes.

- **A Str-valued method compiles in place in a loop kernel** (729dac45):
  `method describe() { return $.name ~ " has " ~ $.legs }` and `method bark()
  { "Woof!" }` were refused because a double-quoted literal is an
  interpolation node even with nothing interpolated, and a lone `return E`
  went a route whose value slot took only numbers. mutsu's bench-class, a loop
  that makes a Dog and asks its description and its bark, went from 8.3 to
  3.3 ms (Rakudo: 7.2). 27 sibling probes.

- **`~` and the string comparisons of plain values skip the general
  operator path** (b2736add): `$a ~ $n` with an Int went from 177 to 106 ns,
  a four-part `~` chain from 317 to 210, and `~ eq ne lt le gt ge` on two
  plain Strs no longer wait behind two hundred lines of operator tests.
  mutsu's bench-class went from 9.1 to 8.6 ms (Rakudo: 7.3). 22 sibling
  probes.

- **`.chars`, `.uc`, `.lc`, `.tc` and `.abs` of a plain value skip the
  method chain** (e7244865): in an interpreted loop `$s.chars` went from
  141 to 13 ns, `$s.uc` from 169 to 29 and `$n.abs` from 110 to 12 (Rakudo:
  55, 126, 71). They join `.Str`, `.Int`, `.defined` and `.elems`, which
  were already answered before the general dispatcher; a tagged value, a
  mixin, a subclass or an `augment` still takes it. mutsu's bench-class
  went from 11.2 to 9.1 ms. 22 sibling probes.

- **A branch under a constant condition no longer keeps code out of a
  kernel** (e0e27a4a): `if DEBUG { note … }` with `constant DEBUG = False`
  kept the sub and every loop calling it interpreted, because `note` is not
  in a kernel's vocabulary. A kernel now decides a constant condition when it
  compiles — a literal, a top-level `constant` holding an Int or a Bool, `!`
  of one — and compiles only the branch taken. mutsu's debug-guard
  benchmark went from 145 ms (Rakudo: 77) to 5.1 ms. 26 sibling probes.

- **A return type that is a parent or a role of the value costs no more**
  (74a32ef2): `--> Map:D` returning a Hash took 802 ns a call where an untyped
  return takes 406; `--> Numeric` returning an Int 484 ns against 197, and
  `--> Positional` an Array 569 against 242. The return check's shortcut took
  only the value's own type, and every other name went through the full
  check on every return. It now takes a parent type or role too, decided
  once by asking the matcher about one plain value of each kind.
  Math::NIntegrate declares `--> Map:D` throughout: an integral over the whole
  line went from 21.1 to 18.5 ms. 44 sibling probes.

- **`my Int` variables cost what untyped ones do** (cd3c0205): a loop over
  `my Int` variables now runs as a kernel (one was refused as "a container a
  plain store would not honour"), and so does a loop with `div=`, `%=` or
  `mod=`. Interpreted, `my Int $x = …`, `$x = $x op …` and `$x += …` take the
  assignment lanes when the value is an Int. 2M rounds of
  `$z = $z + 3; $z = $z div 2` on a `my Int $z` went from 0.97 s to 0.012 s
  (Rakudo 0.26 s); 3M interpreted `my Int $e = 5` from 1.00 s to 0.22 s. A
  Kaprekar-number search written with `Int` types went from 1.93 s to 1.48 s
  (Rakudo 1.2-1.35 s). t/regression/typed-int-store-lanes.raku.

- **A loop with a `return` in it runs as a kernel** (c0876601): the kernel ends at
  the `return`, writes its variables back, and the statement itself then runs
  the ordinary way, so its value may be anything; a `return` naming a loop
  variable, a `my` of the body or the loop's topic still declines. The
  Kaprekar-number search above went from 1.48 s to 0.38 s (Rakudo 1.25 s).
  t/regression/loop-kernel-return.raku.

### Fixed: silent wrong answers

- **`--exe`: a module's closure can call a sub imported through `sub
  EXPORT`** (6f8adb19, #307): a closure handed out by a natively compiled
  module routine died with "Undefined routine" or X::Undeclared::Symbols,
  and under `try` it quietly produced nothing. App::Rak's `--json-per-line`
  printed no output because of it. An import named like a built-in (`flip`,
  `uc`) now wins over the built-in in such a module, as in Rakudo.

- **A Buf passed to a sub stays writable in the caller** (cc735789, #313):
  after `sub g($b) { $b.append(5) }; g($x)`, the store `$x = Buf.new(2)`
  died with "Cannot assign to a readonly variable or a value". Under
  `--exe`, a natively compiled module routine that returned its Buf
  parameter also handed an interpreted caller an empty Buf. A named Buf
  parameter (`g(:b($x))`) now hands its changes back too.

- **`--exe`/`--bundle`: a `require` in an embedded module waits until it
  runs** (c696b5d3, #310): a module stored inside a binary lost the flag
  that makes a `require` a `require`, so `sub maybe() { require Loud }`
  loaded `Loud` when the program started, called or not. It now loads when
  the `require` runs, as in Rakudo.

- **`--target=js`: a junction argument autothreads the call** (78537ec2):
  `sub live(Str $t) { say "I will live in the $t." }; live 'Past' & 'Present'`
  printed one line with `all(Past, Present)` in it, and `sub f(Int $x) { say
  $x * 2 }; f 1 | 2` printed 0. Subs, methods, multis, named arguments,
  anonymous subs and typed pointy blocks now run once per eigenstate and
  answer a junction of the results, as the interpreter and --exe do; a Mu,
  Junction or slurpy parameter still takes the junction whole.
- **Raku.js: a view of a lazy gather reads past its first element**
  (472dd991): in the WebAssembly build, `.head(4)`, `.kv`, `.map` or
  `.unique` of an endless or `lazy` gather, read whole, showed one element
  (`gather { loop { take $n++ ** 2 } }.head(4).List` was `(0)`). A
  regression from fb6cb38c in builds without coroutines only; koans.app's
  Raku koans caught it.
- **`say` in a browser event handler is printed** (d2dc1371): a compiled
  program's stdout waited in a buffer flushed when the mainline ended, so a
  `say` from a click handler never reached the console on a quiet page. Under
  a browser or worker host the buffer now flushes when the task that wrote it
  ends.
- **`--exe -O` checks a literal parameter** (cf7a670e): `sub f(1) { "x" }; f(2)`
  answered "x" in an optimized binary, where a plain positional signature
  takes a direct-call form that skips the binder. A literal or an unnamed
  typed parameter now keeps the checked form, and an enum member written as a
  parameter is left to the interpreter under `--exe`, as a literal is.
- **An enum declared as a value declares its members** (23739c51): `my %h = enum
  :: <x1 x2 x3>; say x2.value` was refused before it ran, "Undeclared routines:
  x2". The check for undeclared routines listed an enum's members only from an
  `enum` statement; it now reads the declaration in expression position too,
  anonymous or named.
- **An enum member mixed in as a value brings only its type's method** (2194387e):
  `5 but b` answered `.b` True and `.a` False, where Rakudo has no such method:
  a value mixed in brings one method, `.E`. The method per member comes with
  the enum mixed in as a role, `$x but E(b)` or `$x does E(1)`, and that
  mixin is now named `Str+{E}` (it was `Str+{<anon|1>}`).
- **An enum member written as a parameter is a literal** (9d534e94): `sub one(a)`
  took any member of the enum, `multi f(a)` lost to `multi f(E $e)`, and
  `multi k(Less)` to `multi k(Order $o)`: the name was read as a type nothing
  resolved. It is now looked up where the signature was written, and a member
  makes the parameter a literal that takes that member only and ranks with
  the other literals in dispatch. The signature shows `:(E::a)`.
- **An enum's metaobject answers for the enum** (474210ea): `E.^elems` was 1,
  `E.^isa(Int)` and `E.^does(Enumeration)` False, `E.^roles` no method,
  `E.^can("key")` False, a member's `.HOW` a ClassHOW and `Order.^mro` `(Any
  Mu)`. These, `.^parents`, `.^methods`, `.^find_method` and `.^lookup` are now
  answered by one routine for a declared enum's type object, a member, a core
  enum and an enum that arrived as its name (`a.WHAT`). Left: `.^archetypes`,
  `.^type_check`, `.^attributes`, and the roles NumericEnumeration and
  StringyEnumeration.
- **A core enum answers from its table** (32aa2f05): `Bool.keys` was `()`,
  `Order.enums` no method, `Less.succ` the Int 0 and `Endian.pick(*)` the one
  type object. Bool, Order, Endian, PromiseStatus, Signal, SeekType,
  FileChangeEvent, ProtocolType and ProtocolFamily now answer `.keys .values
  .pairs .kv .antipairs .invert .enums .pick .roll`, `.^enum_values`,
  `.^enum_value_list` and `.^enum_from_value` from one table, and a member
  reads `.enums`, `.succ` and `.pred` from it. FileChangeEvent's members are 1
  and 2, as Rakudo's are (they were 0 and 1).
- **A compiled program declares its enums** (948e2c6d): under `--exe`,
  `enum E <a b c>; E.keys` was empty, `E.enums` no method, `E(1)` an
  undefined routine and `a.succ` the Int 1, and a typed `my E $x` accepted
  any Int. The binary kept the members as C++ statics and never told its
  runtime the enum exists. Its startup now declares each enum through the
  routine the `enum` statement itself calls, so the type object and the
  members answer from the same table compiled or interpreted. 46 sibling
  probes (enum-table-compiled): compiled, 24 differed from the interpreter
  and none do now (31 agree, 15 bundled).
  t/regression/exe-enum-table-native.raku, built natively by t/run.raku.

- **`.tail` answers the element, not a Seq of it** (ff444ed7): `(1, (5,)).tail`
  and `((5,), 1).head` answered `(5,).Seq`, so `$l.tail ~~ List` was False.
  The mark that makes `.sort`, `.keys` or `.head(2)` a Seq went by the
  method's name alone. It now leaves alone an element handed back whole and
  whatever a user's own method of such a name returns
  (`class C { method keys { (1, 2) } }` answered `(1, 2).Seq`), on an
  object, a type object, a subclass of a built-in or an augmented type.
  `.values` on a subclass or mixin of a List or Hash is a Seq, as on the
  collection. 51 sibling probes (one-element-is-not-a-seq), 11 → 50
  agreeing; no measurable cost on built-in calls (+0.05% instructions).
  t/regression/head-tail-answer-the-element.raku.

- **`.flat(1)` opens one level** (5b8209d6): a level count on `.flat` was
  read only beside `:hammer`; `((1, (2, (3,))), (4,)).flat(1)` answered
  `(1 2 3 4)` where Rakudo answers `(1 (2 (3)) 4)`. The count now holds for
  a List, an Array, a Seq and a source still being read, for `*`, Inf and a
  count that is a Rat or a Str, and under `:hammer` for a Hash or Range
  element too. A Map element opens into its pairs as a Hash does.
  ML::SparseMatrixRecommender builds its rows with
  `.map({ … .map({ %(…) }) }).flat(1)` and got Pairs for Hashes, so
  `raku install` refused it; it installs now. 51 sibling probes
  (flat-levels), 47 agreeing; left: a count given to a `.flat` that takes
  none (`(1..3).flat(1)`) is ignored where Rakudo refuses it.
  t/regression/flat-level-count.raku.

- **A multidim subscript on a Match walks its captures** (6d2ee659):
  `$m{*;'name'}` answered `()` and `$m{'a';'c'}` answered `(Any)`. The
  walker knew Arrays and Hashes but not a Match. Both now answer what Rakudo
  answers, and so does `$m{*}`, which answered Nil instead of the named
  captures' values. LLM::Prompts' own tests use the first form, so
  `raku install LLM::Prompts` refused it; it installs now.
  t/regression/match-multidim-subscript.raku.

- **`$*KERNEL.total-memory`, `.free-memory` and `.cpu-usage` answer Ints**
  (e3b16b7e) (#279): all three answered the kernel's name, `linux` or
  `darwin`. They now give physical and free memory in bytes and the
  process's CPU time in microseconds, read as Rakudo reads them (libuv's
  sources per platform, getrusage). t/regression/kernel-memory-cpu.raku.
- **`%Foo::BAR` / `@Foo::BAR` naming no symbol read as Any** (79314f20)
  (#274): they read as a new defined empty Hash or Array, so
  `%Foo::BAR // 5` answered `{}`. `%OUR::BAR` died with X::Undeclared; it
  answers Any too. t/regression/qualified-sigil-miss.raku.
- **Quotes inside a chained `<…>` subscript are part of the key**
  (82f6aba0) (#285): `%a<a><'b-c'>` read the key `b-c`; it reads `'b-c'`,
  as the first subscript and Rakudo do. `f <a 'b c' d>` in argument
  position gave three words; it gives Rakudo's four.
  t/regression/chained-angle-quoted-key.raku.
- **`my foo_t $x` keeps a lowercase type name** (b084275a) (#280): a
  type was recognised by its capital letter, so `foo_t` was taken for a
  native and dropped: `$x` started as Any, took any value, and
  `my foo_t $x .= new` called .new on Any. Cairo's matrix declarations died
  there, and `raku install Gnome::Gtk4` with them. A lowercase name that is
  no native is a type now, in `$`, `@` and `%` declarations alike.
  t/regression/lowercase-type-in-my.raku.
- **A Proxy returned by a call is read once, at the assignment**
  (a10df015) (#281): `my $a = $obj.m`, with an `is rw` method returning a
  Proxy, stored the Proxy, so every read of `$a` ran FETCH again. A CStruct
  built in FETCH kept changing under the copy: Cairo's
  `my $prev = $ctx.matrix` followed the matrix it was meant to save.
  t/regression/proxy-returned-by-call-fetched-once.raku.
- **`[ h() ]` spreads the Hash a call returns** (78bb0a72) (#283): an
  array composer took a single Hash apart only for `[%h]`, `[{…}]` and
  `[%(…)]`; a Hash or Map returned by a sub or method call stayed one
  element, where Rakudo gives its pairs. A call's result now spreads too.
  `[$h]`, `[h(),]` and `[@r[0]]` are still one element. Code that relied
  on the old answer needs a trailing comma, as the Perl showcase did.
  t/regression/array-composer-spreads-returned-hash.raku.
- **`@$x` of an undefined scalar is one item** (fe5df52a) (#266): `my $x;
  @$x` was the empty list, so `for @$x { … }` never ran. It is `(Any,)`, as
  in Rakudo; a missing capture's `@<x>` is `(Nil,)`. `@(Empty)` is still
  empty. t/regression/list-of-undefined-scalar.raku.

- **A subscript on a `*` read nothing from a map that had not run** (ed429f27):
  `(*.[2])((10, 11, 12).map(* + 0))` was Nil, since f9f31192 made a map's
  result a list whose block runs when it is read: the curried subscript was
  a second subscript of its own that read an Array's storage where it lay.
  Math::NIntegrate's `@g.map(*.[$i])` lost a column, and five of its 24 test
  files failed or did not end (408 s; 5 s now, all passing). The curried
  form is the real subscript now, so it also keeps its adverbs
  (`*.[2]:exists` answered the element), has a zen slice (`*.[]` died),
  honours `is default`, and reads its index at each call (`*.[$i]` read `$i`
  once). `.map(*.[1])` over plain rows costs what it did. 80 sibling probes,
  34 → 74 agreeing; t/regression/curried-subscript-is-the-subscript.raku
  holds it to the block form over 1,534 value and subscript pairs.

### Fixed: crashes

- **`--exe`: a compile that activates a slang no longer crashes later**
  (00df53b7): building a program whose modules use a slang (App::Rak, via
  Text::CSV and Slang::Tuxic) could segfault the compiler with no message.
  The slang's scratch interpreter left process-wide pointers to its freed
  memory behind.

- **`--exe`: a CArray made with `.=` reaches C as a pointer** (f9b469c3, #306):
  in a routine compiled natively, `my CArray[uint8] $d .= new` made a CArray of
  another kind, and NativeCall passed C its element count for the buffer: memcpy
  into it, or `Digest::SHA256::Native`'s `sha256-hex`, died of SIGSEGV. Such a
  routine now stays interpreted. t/regression/exe-carray-mutating-new.raku.

- **`?self` on a type object in a role's method answers False** (c78578b9)
  (#269): with a `multi method Bool(R:D:)` in a role that does Iterable,
  `?self`, `so self` or `self ?? … !! …` on the class's type object died
  "No such method 't' for invocant of type 'Iterable'", naming the
  method that was running. A multi whose candidates do not fit now passes the
  call only to a parent's method of the same name.
  t/regression/bool-of-type-object-inside-role-method.raku.

### Behaves like Rakudo

- **`--bundle`: a slang module loads without a `$*LANG` warning**
  (66446a96, #311): a bundled program using Text::CSV printed "Module
  Slang::Tuxic EXPORT failed: Dynamic variable $*LANG not found" twice on
  every run.

- **A built-in role named first in `does` is composed, not a parent** (5f7b4bd1,
  #293): `class C does Associative { method new(*%a) { nextwith(h => %a) } }` died
  "No such method 'new' for invocant of type 'Associative'", and the role showed in
  `C.^mro`. It is now in `.^roles` only, as in Rakudo.

- **Sigils are enforced** (994e34ca, bf1fa6c5, #301): `$!cb` beside `has &.cb` read the `&`
  attribute; it is now "Attribute $!cb not declared", as in Rakudo. And `my &f = 42`
  was accepted; an `&` container now holds only a Callable (X::TypeCheck::Assignment,
  or ::Binding for `:=`), and `&f = Nil` resets it to (Callable).

- **A computed enum's members are terms** (11838758, #297): `enum Square (1..8 X[R~]
  "a".."h"); for a1, e1 { … }` died "Function 'e1' needs parens"; a value list built
  from pure operations is now evaluated while parsing, as Rakudo does at compile time,
  and a used module's exported enum supplies its members as terms too. An unbracketed
  list (`enum E :a(3)`, `enum E qw<a b>`) is refused as in Rakudo.

- **A package named like its `unit module` lives inside it** (0f97240a, #300):
  `unit module Sample; role Sample {…}` died "Redeclaration of symbol"; the role,
  class, grammar, subset or module is now `Sample::Sample`, as with a block module.

- **A word glued to a paren calls the routine, not the prefix** (cea92cc3, 2e10658a, #304):
  with `sub prefix:<double>` and `sub double` both declared, `double(3)` called the
  prefix; it now calls the sub, while `double 3`, `double (3)` and a glued word right
  after another prefix (`-double(3)`) stay the prefix. A spaced `so 0` / `not 0` is
  the built-in even when the unit declares `sub so` / `sub not`. A prefix spelled as a
  symbol (`prefix:<👨>`) still takes a glued paren: `👨("J")`.

- **`<$rx>` in a substitution calls the regex** (b3b2a1fb, #303): `s/<$rx>/X/`
  with `$rx = rx/\d+/` on "a 12" gave "a X2"; the value was spliced as a character
  class. `<$x>` and `<alias=$x>` now call the value in s///, S/// and `s[…] = …` as
  `~~` does, and a Str value compiles as a pattern there too.

- **A write through a slice makes the missing elements** (4a3971ee, #305):
  `my @a; @a[0, 1]»++` left @a empty and `$sethash<a b>»++` added nothing; the
  hyper stepped copies whenever an element was missing. `++«`, `».++` and `Z=` /
  `X+=` over a slice write each element too, and a zip or cross assignment
  takes the whole comma list whatever its target (`@g[0, 1] Z= 7, 8` wrote
  index 2). A hyper `++`/`--` steps as `$x++` does: `False»--` stays False,
  `<a z>»++` is (b aa).

- **A signature sees the caller's dynamic variables** (2f3a78cf, #312):
  `sub f(:$a = $*X)` missed the caller's `my $*X`, though the body found it;
  so did a `where` (as the parameters bind, and as a multi candidate is
  scored) and an attribute default at `.new`. A `$*X` read in a signature
  now also counts as the body's read for X::Dynamic::Postdeclaration, not
  the enclosing block's.

- **Strings, pod and comments declare nothing** (1adb56ad, #314, #302):
  the scans that read raw source before lexing took a declaration's text
  for one. `say "our sub term:<$kebab-case-name>"` declared a term and broke
  `my $kebab-case-name`; a used module's `has $.class is rw` declared a type
  named `is`, so the importer's `is value(), 'wanted', 'why'` ran as `is()`
  and passed; prose in its pod did the same to an imported routine. Only
  code counts now (not comments, pod, quoted text, heredocs or word lists),
  and a declarator keyword only where a word starts.

- **A statement prefix glued to a paren is a call** (9f19a888, #304):
  `eager(1..3)` calls a routine named `eager`; only `eager (1..3)` is the
  prefix. rakupp ran both as the prefix, so an undeclared `eager(...)`
  worked; it is now X::Undeclared::Symbols, and a routine of that name,
  even declared below, is called. The same for lazy, hyper, race, sink,
  quietly, once, do, try, gather, start, react and supply. `eager 5` is a
  one-element List.

- **Under `-Ilib` every file in resources/ is a resource** (802c7ac8, #299):
  when the -I prefix holds no META6.json, Rakudo lists a dist from the
  files around it, so every file under resources/ is in `%?RESOURCES`,
  listed in META6 or not. rakupp read only the META6 list, so a dist whose
  list held a glob (`"*.txt"`, which Rakudo does not expand either) had
  nothing. With the dist root as the prefix (`-I.`) only the listed names
  count, as before. `--exe` embeds the same set.

- **`--exe` embeds a dist's resources when its lib path is relative** (3428f0ef, #308):
  built from a distribution's own root with `-Ilib`, `-Ilib/` or the
  implicit lib/, a binary carried none of the dist's resources, and every
  `%?RESOURCES` lookup in it was Any (App::Rak's `--help` died on it). The
  walk up to META6.json now starts from the module's absolute path. Also for
  `--bundle` and `--aot`.

- **A coerced parameter's default is coerced, before its `where`** (37bc10fd, #296):
  `sub MAIN(IO() $f where *.f = 'x')` printed its usage when run with no
  argument, because the default stayed a Str. In any routine, a positional
  default now goes through the parameter's coercion as an argument does
  (`sub a(IO() $f = '/')` gives an IO::Path, not a Str), and multi dispatch
  coerces a default before checking its `where`. 19 new sibling probes;
  the previous build differed from Rakudo on 15.

- **`!` negates every comparison, and refuses what is not one** (0f01a60a, #294):
  `1 !∈ (^4)` was a parse error. Every operator at comparison precedence
  takes `!` now, whatever its spelling (`!∈ !⊆ !≡ !≠ !(<) !(==)`), and so do
  the junction constructors `& | ^`. On any other infix `!` is
  X::Syntax::CannotMeta, named by its precedence family; `2 !** 3` and
  `2 !max 3` used to run. 33 new sibling probes; the previous build
  differed from Rakudo on 27.

- **A sized Blob counts its elements, not its bytes** (9bc3c9c0, #298):
  on a blob16, blob32 or blob64, `subbuf`, `subbuf-rw`, `splice`,
  `reallocate` and `reverse` worked in bytes, so `blob64.new(^10).subbuf(0, 3)`
  was `Blob[uint64]:0x<00 00 00>`. They now count elements, and a Blob's
  `subbuf` keeps its element type. On every Blob, `max`, `min`, `minmax`,
  `sum`, `join`, `head(n)` and `tail(n)` read the elements, where `max`
  answered the Blob itself. 22 new sibling probes; the previous build
  differed from Rakudo on 16.

- **Date::Calendars installs** (8c700c7a, 3bbe8e3c, 7c87b432): three
  fixes let `rakupp install` take the distribution with its own test suite
  passing.
  - A `my ( … )` list takes `;` and `;;` between its items, as a signature
    does: `my ($a; $b) = 1, 2` was "expected ) (got ';')". 19 new sibling
    probes over my, our, state, has, nested and bound lists.
  - `next`, `last`, `redo` and `return` are routines a sub of that name
    replaces: with `sub next($a) { $a + 1 }` declared, `say next 1` says 2
    (it was "'next' takes a value only from 6.e on"), and `next(…)` calls
    the sub. The sub shadows the word from the top of the block declaring
    it. As a listop's argument the control is called: `for ^2 { say next }`
    prints nothing, where it printed two empty lines. 17 new sibling probes.
  - `Date.bless`, `DateTime.bless` and a subclass's bless store the parts as
    given; only `new` range-checks them. `class D is Date {};
    D.bless(year => 1431, month => 2, day => 29)` was "Day out of range".
    11 new sibling probes.
  All 47 agree with Rakudo on every tier that compiles them.
- **Control flow with nothing to handle it is X::ControlFlow** (475b7c5c):
  a `next`, `last`, `redo`, `proceed` or `succeed` that leaves a `start`, a
  `Promise.start` or a `.then` block breaks the promise with X::ControlFlow
  ("next without loop construct"), where `$!` after the `await` was Any. A
  `proceed` with no `when` or CONTROL around it is X::ControlFlow where it
  runs, so `try { proceed }` catches it. An `await` of an `await` mixes
  X::Await::Died in once. 40 new sibling probes; the previous build differed
  from Rakudo on 20 of them, this one on none.
- **A `return` outside every routine is an error a `try` catches**
  (0a3b8612): `try { return 5 }; say $!.^name` says
  X::ControlFlow::Return, where the program died with "Attempt to return
  outside of any Routine"; a CATCH in the block sees it too. A BEGIN or
  CHECK inside a routine that dies is X::Comp::BeginTime whatever it died
  of (`sub { CHECK die "x" }` was X::AdHoc). 45 new sibling probes; the
  previous build differed from Rakudo on 27 of them, this one on none.

- **A slash after a user postfix divides** (761937f1): with `sub postfix:<!>`
  declared, `9! / 8 / 7 / 6` was a parse error, the `/ 8 /` read as a regex.
  A declared postfix tight behind a term ends it, stacked (`3!! / 10`),
  word-spelled (`50pct / 5`) or non-ASCII (`3² / 3`), and under EVAL.

- **A name bound to a value refuses a write** (b438e4c6): `{ $^a = 0 }(3)`,
  `my $a := -1; $a = 5`, `my ($a, $b) := (1, 2); $a = 5` and `given 1 + 2
  { $_ = 4 }` die as in Rakudo; a placeholder is read-only like a declared
  `$a`. A binary agrees or hands such a program to the interpreter, and a
  `given`/`with` that writes its topic or a store into a whole shaped
  array (`my @s[2]; @s = 3, 4`) is the interpreter's too. A shaped array
  of two dimensions is filled from a `map` or `gather`, and one element
  too many says Rakudo's "Index 2 for dimension 1 out of range". A call
  to a multi rule ends the LTM prefix (`[ <f(0)> | 'ab' ]` takes "ab"), a
  binary keeps a multi token's literal candidates (`multi token e(0)` was
  never reached), and a call no candidate takes dies with
  X::Multi::NoMatch.

- **A proto regex answers with one candidate** (b267ac7b): when what
  follows a `<p>` call fails, the match goes back into the candidate that
  matched and never on to another one, as in Rakudo. With `regex
  p:sym<long> { 'ab' }` and `regex p:sym<short> { 'a' }`, `<p> 'bc'` no
  longer matches `abc`. Trying every candidate made each proto call a
  branch point: Lingua::NumericWordForms, whose language roles have their
  own candidate beside an inherited one, parsed a twelve-digit number in
  words in minutes. Its Armenian test file takes 0.18 s (22.28 s before,
  Rakudo 0.84 s), the English one 0.18 s (28.01 s, Rakudo 0.80 s), all 25
  files 3.4 s (56.9 s, Rakudo 19.5 s), and the action of a candidate
  Rakudo never reaches no longer runs. The JavaScript target has the same
  change. t/siblings/families/proto-regex-commits.txt, 26 probes.

- **A reader keeps what it read when its Array is refilled** (96b4f490):
  `my $r = @a.grep(* < 3); @a = @a.grep(* > 2); say $r` said `()`, and a
  grep or map read after the refill wrote the old elements back into the
  Array through `$_` (URI 0.3.8's `$q<key>:delete` left the wrong pairs,
  once 845da0b3 made `.=` refill in place). A map, a grep or a `for` loop
  that is still reading when its Array is assigned to (`=`, `.=`, `@$b =
  …`, STORE, also from compiled code) now reads on over what the Array
  held and writes there, as Rakudo's iterators keep the old containers;
  a push, a pop, a splice or an element write is seen as before. `@$b =
  …` and `%$h = …` store as `@a = …` and `%h = …` do, so `my Int @i; my
  $r = @i; @$r = 'x'` dies. Cost, eight alternating runs: a million maps
  and greps over three elements 2.29 to 2.38 s user (2.25 to 2.51 s
  before); a million `for` loops over three elements 0.42 to 0.47 s (0.40
  to 0.43 s before), about 25 ns a loop.

- **`@$b` is the Array, not a copy of it** (301808cd): `@$b.push(4)`,
  `push @$b, 4`, `@$b .= head(2)`, `my @x := @$b; @x.push(5)` and
  `f(@$b)` with a `sub f(@p) { @p.push(6) }` wrote a copy of the Array in
  `$b` and left the Array as it was. They write the Array now, as `%$h`
  wrote the Hash and `$b<>` the Array. `@$seq` is a List of the Seq's
  values and `@$range` a List, both as in Rakudo. Nothing is copied, so
  20,000 rounds of `@$b.elems` and `@$b[5]` over 1,000 elements went
  from 0.07 s user to under 0.01 s.

- **`.=` stores what `=` stores** (845da0b3): `self.items .= head(2)` on a
  `has @.items` bound the attribute to the Seq, and the next two `.map`
  over it died "The iterator of this Seq is already in use/consumed"
  (Math::NIntegrate 0.0.14 did not install). An Array or a Hash that any
  expression answers is now filled where it is: an accessor (`$o.h .=
  grep(…)` too), a method or a sub that answers the Array (`f() .=
  head(2)` was X::Assignment::RO), a sigilless name, `$x<>`. `@a .= map(…)`
  on a variable keeps the container (`my $r = @a` and a routine's `@p` see
  it), its element type (`my Int @t; @t .= map(*.Str)` dies), its default
  and its nativeness. `given $o.items { .=sort }` and `given %h { .=grep(…)
  }` write the container, as `given @a` did. `@a.AT-POS(0)` reads an item,
  as `@a[0]` does. `$o.x .= grep(…)` on a `has $.x is rw` stores one item,
  and `$x.self .= uc` dies, both as in Rakudo. `.=` into a variable costs
  what `=` costs (a 200-element `@a .= map` loop: up to 15% more time).

- **A reader over bare values refuses a write** (ad7535c8): `(1, 2,
  3).map({ $_ = 5 })`, `(^3).grep({ $_ = 0; True })`, `.first`, `.sort({
  $^a = 0; … })`, `.min`, `.classify` and `.deepmap` over a literal list, a
  word list or a Range wrote a copy; they say "Cannot assign to an
  immutable value", as `for 1, 2, 3 { $_ = 0 }` already did. An `is rw`
  parameter there is X::Parameter::RW, and an in-place hyper (`(1, 2,
  3)»++`, `(1, 2) »+=» 1`, `(1..3) »*=» 2`) is refused too. `for 1, 2 {
  $_ += 1 }` says the same as Rakudo, not X::Assignment::RO. A reader over
  a bare Range costs up to 5.3% more instructions (`(^3).first`).

- **grep's answer is a list of the Array's elements** (a4621aa2):
  `@a.grep(* %% 2).map({ $_++ })`, `.grep({ $_ *= 10; True })`,
  `.first({ $_ = 9; True })`, `for @a.grep(…).head(1) { $_ = 7 }`,
  `@a.grep(…)»++` and a kept `my $g = @a.grep(…); $g[0] = 9` step `@a`'s
  elements, where they stepped copies; so do `.skip(n)`, `.head(n)`,
  `.reverse` and `.sort` of it. A binary's store into an element of a lazy
  list (`my @l = lazy 1..5; @l[1] = 9`) landed ahead of everything not yet
  read, `((Any) 9 1)` for `@l[^3]`; it is `(1 9 3)` now, as interpreted.
  `.grep(…).map(…)` costs 5.3% more instructions, `.grep(…).first(…)` 5.0%.
- **A reader writes through a list of an Array's elements** (9229ccc1):
  `@a.reverse.map({ $_++ })`, `@a[1, 2].grep({ $_ *= 10; True })`,
  `@a.head(2).first({ $_ = 9; True })`, `@a.skip(1).map(…)` and
  `@a.values.map(…)` step `@a`'s elements, where they stepped copies, and
  so do a kept or passed list (`my $r = @a.reverse; $r.map({ $_++ })`,
  `for $r.list { … }`, `$r»++`, `sub f(\l) { l.map(…) }`). The block reads
  what the Array holds now, and a typed array's element refuses what its
  type does. A block's `$_` write before `next`, `last` or `die` is kept:
  `@a.map({ $_++; next if $_ == 2; $_ })` was `[1 1 3]`, now `[1 2 3]`.
  `.reverse.map` costs 2.8% more instructions, `.reverse.first` 5.7%.
- **An in-place hyper steps the containers it is handed** (93c8d519):
  `@a.reverse»++`, `@a.values»++`, `@a[*]»++`, `%h.values»++`, `%h<a
  b>»++`, `($x, $y)»++`, `++«@a.grep(…)` and `--«@a[0, 2]` step the
  elements, as a `for` loop's topic writes them, where they stepped
  copies; a view's answer is a List (`(2 1 0)`, not `[2 1 0]`). A binary
  ran no hyper postfix at all ("Undefined routine 'hyper-postfix:<++>'")
  and now runs it as the interpreter does. `for @a.skip(1) { $_++ }` and
  `for %h{*} { … }` write the elements too.
- **A hot loop's shortcuts ask what the interpreter asks** (e371047f):
  under `--cnp`, a loop that calls a wrapped built-in (`&abs.wrap(…)`)
  runs the wrapper, an `augment class Array` `.elems` is the program's,
  and a Duration, an Instant or an allomorph keeps its type through `+=`,
  `-` and the comparisons; under `-O` and `--jit`, `$t = $x` keeps an
  IntStr or an enum value as it is rather than storing a bare Int.
- **A loop reads its source as it goes, as in Rakudo** (b039e069): `for
  @a.grep({…}) { … }` runs the grep's block for an element just before
  the body that is handed it, as it does over a List or a Range; before,
  the grep ran over the whole Array first, and so `last`, `next`, an `is
  rw` parameter or a `push` in the body saw it run ahead. `my \x =
  @a.grep({…}).first` stops at the first match, and `for
  @a.grep({…}).first { … }` runs the block once, not twice. A `LAST`
  phaser in a loop over a map, a gather or a file's lines no longer runs
  the source one element ahead of the body.
- **An import that meets the program, compiled as interpreted**
  (9961a34b): a compiled program whose own routine is named like one a
  module it uses exports, or that imports a module inside a block or
  routine, runs interpreted, so `use Foo; sub foo …` is
  X::Redeclaration, a local `multi infix:<+++>` keeps the module's
  candidates and `{ use Foo }; foo(2)` is X::Undeclared::Symbols in
  every tier. A compiled `require Foo <&nope>` throws
  X::Import::MissingSymbols, a bare compiled `require` imports nothing,
  and `use Foo :nosuch` throws X::Import::NoSuchTag in a binary too.
- **A proto, a store into a held container, a Pair's value and a scalar
  as a list as in Rakudo** (4298156d): a proto whose body is only `{*}` is
  no candidate of its own group, so compiled a proto method no longer
  answers `*` and a proto with a body keeps it. Compiled, `@a = …` and
  `%h = …` refill the container in place, so `my $r = @a`, a routine's
  `@p` and a bound attribute see the new contents, and `$o.a = 1..3` into
  an `is rw` array stores three elements. `my $p = a => 1; $p.value = 5`
  throws X::Assignment::RO compiled, and `.value++ for %h.pairs` runs.
  A Version, a Date, a Set or any other scalar read positionally is a
  one-item list in both tiers, and `%h[1]` or `5[$i]` with `$i = -1` is
  out of range.

- **`use fatal` on a subscript, an overridden accessor and a deferring
  multi as in Rakudo** (3a20d6e1): inside a `try` block a subscript or a
  prefix operator that hands back a Failure throws it, as a call's does
  (`try { my $x = @a[-1] }` and `try { my $x = +"a" }` ran on), while a
  loop's or statement modifier's condition tests it (`1 if f()` threw).
  Compiled, a Failure indexed stays the Failure, `@a[-1]:delete` no longer
  removes the last element, `$.name` calls a subclass's `name`, and a multi
  whose candidate calls `callsame` runs. A rare crash or hang of `start`
  blocks dispatching one multi is gone.

- **A type's name, and a qualified `&` name, read as in Rakudo** (f488639c):
  a `constant` naming a type is that type everywhere a declaration spells
  it. Compiled, `constant Al = Int; sub g(Al $x)` bound a Str; interpreted,
  `my Bl $w` was a type called Bl and `Array[Bl]` took any Array. A
  lowercase class (`class foo_t`) or `buf8` is no native in either tier, so
  `my foo_t $x; $x = 5` and `$!y = 5` are refused; a compiled `$!x = "a"`
  into `has Int $.x` is too. Compiled, `&Foo::bar` and `&GLOBAL::nope` are
  Any rather than builtins, `$p.$m()` with a Str in `$m` refuses as Rakudo
  does, and `self!priv` works on a type object. A typed `my` in a loop is
  15% faster interpreted.

- **Adverbed subscripts, a call's arguments, return types and lazy keys
  agree with Rakudo** (cf86aa05): compiled, `@a[1]:p` was `"1" => 11` and
  `(1..3)[1]:p` was `[]`; `-> $x, $y { }(1)` ran; `».&(*.[0])` died and
  `».&f` did not descend. Interpreted, `({ $_ })(a => 1)` and
  `(*.<a>)(a => 1)` took the Pair as their argument where Rakudo refuses a
  named argument. A return type now refuses an undefined value of another
  type (`--> Int` returning Any), a Junction (all but `--> Mu`/`Junction`),
  a Seq for `--> Positional` and an untyped `[1]` for `--> Positional[Int]`,
  whose parameter `.returns` now names. `@a[0, 1 ... *]` reads to the end of
  the array compiled, and `@b[lazy ^9] = …` fills the slots it has without
  growing it. An `:exists` loop is 14–19% faster compiled.

- **A routine run by `start`, a scalar read as a list and a CStruct agree
  with Rakudo** (c82fe1b4): `await Promise.start(sub { return 5 })` died
  "return outside of any Routine" interpreted. `sub g($x) { $x[1] }; g(Any)`
  is a Failure, as `5[1]` is, while `my Int $y; $y[1]` stays Any; compiled,
  all three were Nil. Under `--exe`, `(1..5)[2..*]` was `()`, `(/a/)[0]`
  matched against `$_`, `(a => 1){*}` gave the Pair (interpreted, it died;
  it is `(1)` in both now) and `nativesizeof` of a CStruct was 8. A CStruct
  class with methods is refused by `--exe` and runs interpreted.

- **A `.map` result reads the same compiled as interpreted** (a1439e11):
  under `--exe`, `@a.map(* + 1)[*-1]` died "out of range", `%h{@a.map(*.uc)}:exists`
  gave one answer for the whole list, `@b[@a.map(* - 1)] = <x y z>` stored
  the list in one element, `|@a.map(…)` slipped nothing and `|Buf.new(1, 2)`
  one Buf, and `for (1..3).produce(&[+])` ran every step before the first
  iteration. A pointy block's variable (`with @a -> $t`) is one item and
  read-only compiled too, as it is interpreted and in Rakudo.

- **Smartmatch and the cross operator answer as Rakudo, interpreted and
  compiled** (ed6f0987): `1 ~~ -> { True }` and `when -> { True }` died
  "Too many positionals" (a block of no parameters is called with nothing);
  `(1, 2) X== (1|3)` spread the junction into four results, and `[X+] (1,
  2), (3|4)` too (a junction is one item of a cross); `(1, 2, 3) »~~» *.so`
  was a WhateverCode (a hyper smartmatch matches against it, as `~~` does).
  Under `--exe`, `<a b> X~~ /a/` matched `$_` instead of crossing the
  Regex, a class's own `subst-mutate` method was skipped for the built-in,
  and `(1, 2) X== (1|3)` threaded the junction over the whole cross. A
  program with a user operator candidate over core types or over one of its
  enums (`multi infix:<+>(Cool $a, Str $b)`) compiled and answered with the
  built-in; `--exe` bundles the interpreter for it now.
  t/regression/exe-tiers-agree-or-refuse.raku.
- **Compiled array code answers what the interpreter answers** (662b1d56): under
  `--exe`, `[f()]` with a sub returning an Array was one element, `[Nil]`
  and `my @a = Nil, 1` kept the Nil, `@($u)` of an undefined item was
  `[Any]`, `%$u` died "Odd number", and `@a[0]:exists` was False after
  `@a.push: $u`. Compiled code calls the interpreter's array composer, array
  store and contextualizers now. And a class's attribute default
  (`has $.items = []`, `has $.id = next-id()`) is computed for each object
  in a compiled program: it was computed once, so every object shared one
  Array.
  t/regression/exe-tiers-agree-or-refuse.raku.
- **`--exe` refuses what it cannot run as the interpreter does** (76cb5dc6): a
  program that gives a core type's name another meaning (`class Int { }`,
  `sub Int($x) {…}`, `my constant Str = …`), one that uses `augment`, and
  one that calls a method on a routine by a computed name (a `wrap` in
  disguise) compiled and answered something else: `5 ~~ Int` was True under
  a user `class Int`, and `5.foo` after `augment class Int` was "No such
  method". Such a program is bundled with the interpreter now, with a note
  that says why.
- **A compiled `$o eq "S"` asks the object's Str** (76cb5dc6): with a user
  `method Str`, `eq`, `ne` and `leg` were answered by identity under
  `--exe`. `$o x 2` asks it too, interpreted as well.
- **An allomorph in a compiled loop keeps its value** (76cb5dc6): under
  `--exe -O`, `sub f($x is copy) { $x += 1; $x }; f(<007>)` answered
  `007`; it is 8.
  t/regression/exe-tiers-agree-or-refuse.raku.
- **A trait's argument reaches the trait, whatever is declared** (74a142c7):
  `my $a is tag<x>` handed a user's `trait_mod:<is>` True; it hands it
  `"x"`. Every declarator reads the argument the same way now, `<…>`,
  `<<…>>`, `[…]`, `{…}` or `(…)`: a parameter, a routine, a variable, an
  attribute, a class, a module, a subset and an enum. On a routine
  `is tag<1>` is the allomorph and `is tag<=s>` the word, where they were
  `"1"` and True. The traits of a method's parameters, of a capture
  parameter, of a module, a package and an enum run; they did not, and
  `module M is tag<x> { }` died as an unknown parent.
  t/regression/trait-argument-on-every-declarator.raku.
- **A subset's type object dispatches as the type it refines** (74a142c7):
  with `multi f(Routine $)` beside `multi f(Mu:U $)`, `f(S)` for a
  `subset S of Int` took the first and died binding.
- **A type applied to arguments is one rule for every type** (ada0ee08):
  `Str(1, 2)` was `"1"` and is `"1 2"`: several arguments are coerced as the
  List of them, so `Int(1, 2)` is 2, `Hash(1, 2)` is `{1 => 2}` and
  `Version(1, 2)` is `v1.2`. A named argument is refused (`Int(5, :x)` was
  5, `Hash(a => 1)` built a hash; write `Hash((a => 1))`), a class's
  `new($a, $b)` is no longer called by `P(1, 2)`, and a type held in a
  variable answers as its name does (`my $t = Hash; $t(1, 2)` died). The
  coercion itself is the value's method of the type's name, then the type's
  COERCE, then its constructor, for `T(x)`, a `T()` parameter or variable, a
  `--> T()` routine and `T().^coerce` alike. `Int("abc")` fails as
  `"abc".Int` does, where it was 0.
  t/regression/type-call-is-one-rule.raku.
- **Built-in constructors refuse a positional they do not take** (ada0ee08):
  `Channel.new(5)`, `Promise.new(5)` and `X::AdHoc.new(5)` built an object,
  `Pair.new(5)` was `5 => Any`, `Date.new(5)` the first of January of the
  year 5, and `Blob.new("a")` was `Blob:0x<00>`. Each is the error Rakudo
  gives. `Hash[Int].new(%h)` checks the values of the hash it is given.
- **`"42".Int` is two and a half times faster** (ada0ee08): a string of
  digits is read by hand, where a `std::regex` matched it first.
- **A reader of a handle leaves the rest on the handle** (4bbe5af5):
  `$fh.lines.head(2)` read the handle to its end, so `$fh.get` after it was
  Nil; it reads two lines now. The same for `.first`, an iterator, `.skip`,
  `.unique`, `.rotor`, `Z` and every other view of `$fh.lines`: only a `for`,
  an index, `.kv`, `.pairs` and a one-argument `.map` or `.grep` had left the
  rest unread. `.lines($limit)` stops at its limit instead of reading up to it
  at once, `.lines(:!chomp)` keeps the line endings, and `.tail(N)` reads
  nothing until it is read. Over a 50 MB file `.lines.head(3)` held 122 MiB
  and holds 11.
  t/regression/handle-reader-leaves-the-rest.raku.
- **A Seq reads its source as it is read** (fb6cb38c): `for
  $src.map({…}).unique {…}` ran the source to its end before the first
  iteration; it runs the source and then the body for each element now, as
  `.map` and `.grep` already did. The same for `.squish`, `.repeated`,
  `.toggle`, `.produce`, `.head(*-N)`, `.slice`, `Z`, `X`, grep's `:k`, `:kv`
  and `:p`, a `map` that takes two elements a call, `flatmap`, and the routine
  forms (`unique(@x)`, `head(2, @x)`, `first`, `zip`, `cross`), whatever
  produces the source: a map over an Array, a gather, a handle's lines, an
  endless Range. A loop over such a view no longer holds the list: 318 MiB
  became 11 MiB for three million elements. `(1..*).toggle(* <= 20_000)` had
  10,000 elements.
  t/regression/seq-views-read-as-they-go.raku.
- **Reading a gather whole reads all of it** (fb6cb38c): `.Set`, `.Bag`,
  `∈`, a hyper operator, a slurpy parameter, `.Str` and interpolation stopped
  at 1,000,000 elements and answered as if that were the list. A lazy `grep`
  or `first` over an endless source gave up after a million tries. `.Slip` of
  a running gather still reads at most a million (a Slip is spliced whole,
  and a gather may never end).
- **`[1..1_000_010]` is a million elements**, not one Range, and `[1^..5]`
  is four (fb6cb38c). `.pick(*)` of a long list no longer takes time
  quadratic in its length.
- **An undeclared routine is refused wherever the call stands** (2b37fac0):
  `if 0 { nope() }`, `sub f { nope() }` and a method that calls `nope()` ran
  and said nothing, and `say 1; sub f { }; nope()` printed 1 before dying:
  the compile-time check looked only at a program of plain statements. Every
  block is checked now, by a run, an EVAL and `-c`, and the program is refused
  before its first statement, as in Rakudo. A file that `import`s or
  `require`s is left to run, and so is a name a `use`d module may supply.
  t/regression/undeclared-routine-in-every-block.raku.
- **An unquoted symbol is refused in every regex** (89ae59a3): `/a,b/` was
  refused, as in Rakudo, but `my token t { a,b }`, `s/a,b/x/`, an anonymous
  `token { a-b }` and `/ <?before a,b> a /` matched the symbol as itself. The
  regex compiler is asked now, where a scan of a literal's text was, so every
  regex is checked the same way. With more of the pattern after the symbol the
  error is an X::Comp::Group, as Rakudo's is; alone or last it is
  X::Syntax::Regex::UnrecognizedMetachar. `:temp $a = 5;` in a regex is a
  declaration, as `:my` is (it was matched as text).
  t/regression/regex-source-checked-everywhere.raku.
- **A term is a term: adverbs, type names and word infixes** (38c09ed9): an
  adverb after a term no operator made is refused as Rakudo refuses it,
  "You can't adverb 42", for any term and not only some literals
  (`"abc":foo`, `$x :foo`, `<a b> :foo`; `(1, 2):foo` and `v1.2:foo` ran).
  A type's name is never a call without parentheses: `Int 5`, `Int $x` and
  `Int :foo` ran as `Int(…)` and are errors now, and `Int:foo` is an invalid
  type smiley. A word infix where a term belongs is a name: `cmp(1, 2)` ran
  and is an undeclared routine (`cmp`, `leg`, `before` and `after` are
  operators only), `my \and = 5; my @a = 1, and` is the term, and in an EVAL
  `say eq 3` is an undeclared `eq`. `C .= new` on a type object is
  X::Assignment::RO (it ran), and `DYNAMIC::<$*x>:exists` answers instead of
  passing `:exists` to the enclosing call. t/regression/term-or-operator.raku.
- **A `map` or `grep` block runs when its result is read** (f9f31192):
  `for @a.map({…}) {…}` ran the block for every element before the body saw
  the first (`m0 m1 m2 b0 b1 b2`); it runs block, body, block, body, as
  Rakudo does and as a literal Range already did. The same holds for `grep`,
  the sub forms, and a map held in a variable, which runs when the variable
  is read and never if it is not; `.first` and `[0]` run the block only as
  far as their answer. Assignment, a slurpy, an `@` parameter and a sunk
  statement still read it whole. Fixed on the way: `gather take $_ for 1, 2`
  took nothing and `do $_ * 2 for 0, 1` was a Seq (the parser wrote such a
  loop as a `map`), two sunk map statements in a row ran only the first,
  `$s[$i++]` on a lazy list stepped `$i` twice, `(1, 2, 3).Seq.Slip.raku`
  was `Seq.new()`, and a lazy `grep` gave up after a million elements
  without a match. Maps over 1,000-element lists are 3% to 12% cheaper in
  instructions; over three-element lists 1% to 4% dearer. 50 of 58 probes
  of who reads a map agree with Rakudo (14 before), and 289 of 297 readers
  of its result. t/regression/map-runs-as-it-is-read.raku.
- **A pointy block's variable is a parameter, and a parameter reads a Proxy
  once** (632d445c): `with 5 -> $t { $t = 6 }` ran, `with 5 -> Str $t` bound
  the 5, `with 5 -> $t, $u = 3` did not know `$u`, and `given $x -> $t is rw`
  did not write `$x`. Under `if`, `with`, `given`, `while` and `repeat` the
  lone variable was defined as the value came, and five parser sites each
  listed what a bare name would drop; all bind as `for` does now, through
  the signature when there is more than a plain name. A Proxy given to a
  named parameter or to a block's parameter (`for f() -> $t`, `.map(-> $t
  …)`, `with f() -> $t`) is fetched once, where it is bound, as a positional
  argument was; it ran FETCH at every read. 17 of 18 pointy-block probes
  agree with Rakudo (4 did) and 40 of 47 Proxy probes (33 did).
  t/siblings/families/pointy-variable-is-a-parameter.txt, proxy-fetch.txt.
- **A stored Nil is the element default, by every route** (7249d816):
  `push @a, Nil` stored the Nil, `my Int @a is default(7); @a.push: Nil` took
  Int, and `Array.new(Nil, 1)`, `(Nil, 1).Array` and `@a.ASSIGN-POS(0, Nil)`
  kept the Nil. Each route had its own copy of the rule or none; all call
  the one routine now, and the `push` sub is the method. `splice` is not
  such a store: its Nil argument is Any, and a typed array refuses it
  (X::TypeCheck::Splice). 35 of 36 routes and constructors agree with
  Rakudo over four kinds of container (18 did).
  t/siblings/families/stored-nil-elements.txt.
- **A stored undefined value is an element, not a hole** (10a7dd49):
  `my @a = $u; @a[0]:exists` was False and `@a.List` showed `(Nil,)`, by
  every route an undefined value was stored: assignment, `push`, `[$u, 1]`,
  a slurpy, an attribute, a `gather`. The undefined scalar and a slot nobody
  wrote had one representation. A hole now has its own (`Value::hole()`,
  one spare bit, `sizeof(Value)` unchanged), made where an array grows past
  its end, by `:delete` and in a fresh shaped array, and what is read or
  copied out of one is a value: `my @b = @a` leaves no holes. 23 of 27 ways
  of storing agree with Rakudo (2 did), and 18 probes of what a real hole is
  all agree. t/siblings/families/stored-undefined-elements.txt,
  array-holes.txt.
- **A value says whether it is one item** (2889ad4a): `[do @g]` was one
  element where `[@g]` is two, `my @b = $u` and `@b = %h<missing>` were empty,
  and `T.new(h => %src)` let the class write to the caller's `%src`. The
  array composer reads the value's item flag under every form that only
  hands a value on (`do`, parentheses, `?? !!`, `||`, `//`, `try`, a block);
  an assigned undefined value is one element, `[Any]`; and filling an `@` or
  `%` attribute, by `.new` or by its default, is the assignment `my @a = X`
  or `my %h = X` makes, with its refusals (`T.new(h => 1)` is
  X::Hash::Store::OddNumber, where it was `{}`) and a container of the
  attribute's own. 38 kinds of composer argument, 20 undefined sources and
  29 kinds of attribute value agree with Rakudo in full (9 of the 29 did).
  t/siblings/families/array-composer-sources.txt, undefined-item-sources.txt,
  attribute-store-sources.txt.
- **Cool's methods answer for a Cool value** (2db47ea5): `(a => 1).uc` was
  `"A\t1"`, `set(1).chars` 1, `{ 1 }.lines` a Seq, `Any.uc` an empty string
  and `(1, 2).succ` 3. A string or number method on a Pair, a Set, a
  Version, a Regex, a Block, a Date, a Promise or `Any` is now
  X::Method::NotFound, and so are `succ`/`pred` on a list or a hash. Which
  names is read from Rakudo's own list of Cool's methods. 38 of 40 kinds of
  value agree with Rakudo on 25 names (13 did).
  t/siblings/families/cool-methods-by-kind.txt.
- **Only a path has a path's methods** (e2a4dd59) (#275): `(1..3).add("x")` was
  the path `1 2 3/x`, `Date.new(…).parent` a directory, `v1.2.basename` a
  file name, and `42.modified` looked for a file called 42. The guard in
  front of the IO::Path arms listed kinds of value to refuse; it now says
  what can be a path (an IO::Path, a Str, an allomorph) and refuses the
  rest with X::Method::NotFound, keeping `Version.parts`, a Buf's
  `contents`, `BagHash.add` and a handle's `open` for their owners. 37 of
  41 kinds of value agree with Rakudo on which of 40 path method names they
  have (none did). New: `IO::Path.inode` and `.dev`.
  t/siblings/families/path-methods-by-kind.txt.
- **A class that takes a core type's name is a type of its own** (32fcd90a, a6124a27):
  after `class Int { }`, `5.isa(Int)`, `5 ~~ Int` and `5.WHAT === Int` were
  True, `sub f(Int $x)` took 5, and a `multi g(Int)` beat `g(Any)` for it. A
  type was its name. Such a class is now registered under a name of its own
  and is what `Int` means only where its declaration is in scope: a `my
  class Int` in a block leaves `Int` outside it the core type. It prints as
  `Int`; `CORE::Int` is always the setting's. Typed variables, attributes,
  return types, `when` and subsets follow the scope. For a class named like
  one of the setting's types; a program that declares one runs without the
  integer kernel. A constant, a sigilless name, an enum value or a subset
  of such a name is read from the scope the same way (`my constant Int =
  Version; Int.new`), and `Int(42)` is the coercion whatever `sub Int` exists.
  t/siblings/families/own-namesake.txt, bound-type-names.txt, shadow-*.txt.
- **A user class's type object answers its own methods first** (591c50cd):
  `class Date { method today {…} }; Date.today` ran the built-in's `today`,
  and so did `allocate`, `in`, `start`, `from-list` and `interval` on a user
  class named `Buf`, `Promise` or `Supply`; only `new` had been fixed. A class
  method named like a metamodel call (`C.mro`, `C.methods`, `C.ver`, `C.can`)
  answered the metamodel's; `C.^mro` still does. An object's `handles *` and
  `FALLBACK` are asked before the path methods refuse it (`C.new.add("x")`),
  and `C.new.dir` no longer lists a directory named by the object's gist.
  A class-method call on a user class is 45% faster in a loop (it no longer
  walks the built-in ladder). t/siblings/families/user-class-first.txt.
- **A user class, method or operator answers where a shortcut used to**
  (92c4004b, d435fc87): about 90 fast paths each tested by hand whether user
  code could answer instead, and most tested only part of it. They now ask
  one shared guard (src/Pristine.h). A class named `Array`, `Set`, `Int` or
  `buffer2` answers its own `push`, `CALL-ME` and `write-*`; an object's own
  `subst-mutate` is called; `@a.name`, `Pair.freeze` and `%h.values.map`
  honour a wrapped method. `* + *` calls a user `infix:<+>` on a class or
  enum (it answered a Num); `my &prefix:<-> = -> $x {…}` is honoured;
  `[+]`, `Z+`, `X+` and `»+«` over Durations answer a Duration, not a Rat;
  `multi infix:<+>(Cool, Cool)` takes `1 + "2"`. An enum operand is weighed
  against the built-in as Rakudo weighs it: with `multi infix:<==>(Color,
  Cool)`, `Green == "1"` is the user's and `Green == 1` the built-in's.
  `@a[$i]` with an Int past 64 bits no longer answers element 0.
  `--detect-races` sees the reads of `@a.join(",")` and `@a[$i + 0]`.
  A program that declares a core operator over two broad scalar types
  (`Cool`, `Any`, `Numeric`…) pays the weighing on that operator;
  others time the same (20 kernels, old binary against new).
  t/siblings/families/shortcut-guards.txt, operator-shortcuts.txt.
- **Parameter traits take `<…>`, `{…}` and `[…]` arguments, and MAIN asks
  a module's ARGS-TO-CAPTURE** (e46aa838) (#284): `Bool :$v is option<!>` was
  a parse error, so App::Prove6's `prove6` could not start. With that
  fixed, Getopt::Long's `--no-v` still printed the usage: the auto-invoked
  MAIN parsed `@*ARGS` itself and never called the ARGS-TO-CAPTURE the
  module exports. It does now, as an explicit RUN-MAIN already did.
  t/regression/param-trait-unparenthesised-arg.raku.
- **A subset of an imported class refines that class** (f54b0673) (#278):
  `subset NotLoggedIn of UserSession`, with UserSession imported from a
  module, gave its parameters a type that named no class, so
  `.type ~~ SomeRole` was False. Cro finds a route's auth parameter that way
  and refused the route; `of Login::UserSession` worked. Both spellings do
  now. t/regression/subset-of-imported-class-param-type.raku.
- **An installed script parses knowing its module's exports** (23366987)
  (#270): `for ITEMS -> $n { … }` in a script installed with
  `rakupp install`, ITEMS a constant its own module exports, was a parse
  error unless the current directory had a `lib/` or the store was the
  default one. The script is now parsed on the search path, RAKULIB
  included, as a program given to rakupp directly is. t/install/run.raku.
- **`-c` refuses a variable a module declares but does not export**
  (72e3db13) (#282): `use Z; say $Q`, with Z's plain `our $Q`, was
  "Syntax OK" under `-c` and died X::Undeclared when run. A module with a
  `unit` package now supplies only what it marks `is export`. A module with
  no package of its own still supplies its `our` names, which Rakudo puts in
  GLOBAL. t/regression/check-only-unexported-module-variable.raku.
- **An enum member after a colonpair word is a term** (8e5485ec) (#287):
  `enum numbers << :one(1) two three >>; for one, two { … }` was a parse
  error ("Function 'two' needs parens to avoid gobbling block"): the
  colonpair that sets the starting value kept the members after it from
  being declared. They are now, and so is a double-quoted key in
  `enum E (one => 1, "two")`. t/regression/enum-colonpair-word-list.raku.
- **Statements in parens end at a line-closing `}`** (43afaabe) (#288):
  `%( my %d;⏎ for @l { … }⏎ %d )` was a parse error ("Two terms in a row
  across lines"): inside `( … )` and `%( … )`, `@( … )`, `$( … )` only `;`
  ended a statement, where at the top level and in `[ … ]` a `}` closing the
  line does too. A `for`, `if` or `given` may now also stand anywhere in such
  a list, not only first: `(for 1 {}; 5)`, `(1; if 1 { 2 })` and
  `$(if 1 { 2 })` were "expected )". t/regression/paren-statement-list.raku.
- **Cro templates with `<!DOCTYPE html>` parse** (28fc129a) (#286): any
  Cro::WebApp template holding `<!DOCTYPE html>` or `<?xml …?>` died with
  "malformed condition tag". Longest-token ranking now sees through a call
  to another proto and through a call to a parameterized rule, as Rakudo's
  does, so the template grammar tries the literal tag before the condition
  tag, whose `|| <.malformed>` used to run first. A parameter the rule's body
  reads ends the prefix there, as in Rakudo.
  t/regression/ltm-nested-proto-and-param-rules.raku.

- **`print` at the REPL prompt shows its text** (5aa572bf) (#277): on a
  terminal the line editor drew its prompt starting with `\r`, over whatever
  `print "Hello"` had left without a newline, so the Hello vanished; `say`
  and `put` were fine. The prompt now starts on a new line when the output
  did not end one. A piped or `TERM=dumb` session is unchanged (`Hello> `,
  as in Rakudo). t/regression/repl-print-keeps-unterminated-line.raku drives
  a session on a pty through script(1).
- **Path methods on values that are not paths are missing methods**
  (43558c4f) (#275): `42.add('x')` was the path `42/x`, and `.open` on a
  user object opened a file named after its address. `add`, `parent`,
  `basename`, `open` and the other IO::Path methods on Int, Rat, Bool, List,
  Hash, Pair, code or a plain object now raise X::Method::NotFound, as in
  Rakudo. A Str still works as a path.
  t/regression/path-methods-on-any-value.raku.

### Platforms and packaging

- **Release archives are also attached under a versioned name** (52e342ca):
  `rakupp-<version>-<platform>.tar.gz` (and `.zip`, `.deb`, the setup wizard)
  beside the stable `rakupp-<platform>.*`, each with its own `.sha256`, for
  installers that read the version from the file name. The stable names, which
  every installer and `rakupp upgrade` fetch, are unchanged.

### Tools

- **A sibling gate, `t/siblings/run.raku`** (04a1722e): 2,125 small programs
  in 44 families, each a behaviour that was fixed once and the same
  behaviour reached another way, compared with Rakudo's committed answer
  (stdout, exit status, exception type). It was built after an audit found
  34 of 40 recent issue fixes left a neighbour of the fixed case wrong.
  `t/siblings/known.txt` lists what diverges today (820) and only shrinks.
  docs/dev/FIXING.md is the rule it enforces; `tools/source-helpers/guards.raku`
  keeps hand-written shortcut guards from coming back.
- **`--profile` tells multi candidates apart** (606e98fe): the candidates
  of a `multi` sub or method each get their own row, named with their
  signature (`multi quicksort($pivot, *@rest)`). Before, they all showed the
  same name, and two multi methods declared on one line shared a row. Every
  row now ends `file:line`. The JSON form adds `"line"` and, for a
  candidate, `"signature"`.

- **A π benchmark** (3ccd1bca, 1f5dc0d6, 0991a484): `tools/bench/pi.raku` computes π by Machin's
  formula on plain fractions kept exact by `$*RAT-OVERFLOW = FatRat`, the
  first row of `run-bench.raku` that times FatRat arithmetic. A thousand
  digits take 0.14 s against Rakudo 2026.11's 0.27 s, 3000 take 2.98 s against
  3.90 s (Apple M4), with the same output. It prints every digit; Störmer's
  formula on integers gives the same 3000.

- **`run-bench.raku --with=OPTION`** (48056b36): runs our lanes with an option
  of ours, as in `--with=--rat=num`; `--exe` compiles with it. Rakudo and
  mutsu run as ever, so a row whose answer the option changed reads
  `≠ rakudo`. Under `--rat=num` 22 of the 23 kernels are within noise with
  the same output. The same run found `--rat=num` multiplying a division's
  operand by `1e0` when it was a Num already (numloop: 0.16 → 0.19 s); the
  rewrite now leaves such a division alone.

### Left open
