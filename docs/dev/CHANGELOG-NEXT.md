# The next release's CHANGELOG entry, collected as work lands

*Emptied at the v5.13.0 tag: everything collected here is in
[CHANGELOG.md](../../CHANGELOG.md). This is not a CHANGELOG entry yet:
[RELEASING.md](RELEASING.md) step 2 writes that at the tag, with the tag's
own gate figures. Add each item as it lands, in the CHANGELOG's own shape —
what changed, what it measured and how, with the commit — so the entry starts
from this page. Move each item into CHANGELOG.md at the tag and delete it
here.*

*Covered so far: the release and installer work of 24 December.*

---

### New

- **`rakupp install --no-deps`** installs what you name and none of its
  dependencies (github issue #409). It is for deb and rpm builds, where the
  package manager brings the dependencies and the installer used to put a
  second copy of each into the package:

      rakupp install --no-deps --to="$DESTDIR/usr/share/rakupp/site" .

  `RAKUPP_INSTALL_NO_DEPS=1` does the same for a whole build, and `--/no-deps`
  overrides it for one run. The build step and the test suite still run, with
  the dependencies found in any store `use` searches; one that no store holds
  is named in a warning. A program, or `--auto`, with `--no-deps` is refused.
  (d35a13bc)

### Faster

- **`.base`, `expmod` and `is-prime` on big numbers**, which did one long
  division a digit or a bit. They work on binary machine words now
  (`src/NumTheory.cpp`). Milliseconds, interleaved, Apple M4, Rakudo 2026.12:

  | | before | now | Rakudo |
  |---|--:|--:|--:|
  | `(3**80000).base(16)` | 3,239 | 0.80 | 14.7 |
  | `expmod`, 2048-bit | 130 | 1.2 | 1.8 |
  | `(2**1279 - 1).is-prime` | 480 | 0.61 | 21.5 |

  `%x`, `%o` and `%b` of a big Int gain as `.base` does.
- **Dividing big Ints, and writing or reading them in any base,** go by halves on
  the fast multiply; both were quadratic. Adding them is up to 6 times faster:

  | | before | now | Rakudo |
  |---|--:|--:|--:|
  | 40,000 digits `div` 20,000 | 36 | 0.62 | 2.6 |
  | `(3**80000).base(7)` | 4,597 | 2.6 | 811 |
  | `('7f' x 16000).parse-base(16)` | 109 | 1.3 | 45 |
  | the 20,000th Fibonacci number, by addition | 15.6 | 5.4 | 8.9 |
  | 600 digits of pi by the spigot | 43 | 9.6 | 11.9 |
- **Small `is-prime`:** `for 1..200_000 { $c++ if .is-prime }` takes 4.2 ms
  (69 before, Rakudo 8.4), and `grep(*.is-prime)` 17 (69, Rakudo 39).
- **A bare `.method` on a loop's topic** runs in a loop kernel, as `$_.method`
  did: `for ^N { $s += .sqrt }` was 18 ms and is 0.7.
- **Loops over numbers, in more of the shapes people write.** An array of Nums
  filled by `.push`, a hash of Nums, rows of Nums, `my num @m[R;C]`, a sieve
  storing `False`, `rand`, and `my Num $x = …` in the body all run in a loop
  kernel now. 300,000 elements, milliseconds:

  | | before | now | Rakudo |
  |---|--:|--:|--:|
  | `$s += @p[$i] * @p[$i]`, `@p` filled by `.push` | 39 | 2.0 | 66 |
  | a matrix product on `@a[$i][$k]` | 132 | 5.5 | 376 |
  | `%h{$k} += …`, Nums | 36 | 6.6 | 241 |
  | a sieve of Bools | 69 | 24 | 185 |
  | `$s += rand` | 40 | 0.74 | 28 |

- **`[+]`, `[min]` and `[max]` of a list** cost what `.sum`, `.min` and `.max`
  do, and those two are fast on Nums as well: `[max] @a` was 20 ms and is 0.09.
- **`@a».log`, `».log2`, `».log10`, `».floor`, `».ceiling`, `».round`,
  `».truncate` and `».sign`** run as `».sin` does: 14 to 68 times faster.

- **Loops over Complex numbers** run in a kernel that holds each one as two
  machine words: arithmetic, `Complex.new`, `.re`, `.im`, `.abs`, `.conj`,
  `cis`, functions such as `.exp` and `.sqrt`, and arrays and hashes of them.
  Milliseconds, interleaved, Apple M4, Rakudo 2026.12:

  | | before | now | Rakudo |
  |---|--:|--:|--:|
  | 200,000 `$z = $z * $c` | 40 | 1.1 | 19 |
  | 200,000 `$z += Complex.new(…)` | 112 | 0.75 | 43 |
  | Mandelbrot, 60×60 | 49 | 0.88 | 22 |
  | an FFT in place, 4,096 points | 23 | 2.4 | 37 |

  `.sum` and `[*]` of Complexes gain as well.
- **`.sort` of numbers** orders them by their bits. It also serves `.sort(-*)`,
  `{ $^a <=> $^b }` and a block that answers a number:

  | | before | now | Rakudo |
  |---|--:|--:|--:|
  | a million Nums | 317 | 35 | 1,978 |
  | a million Ints | 87 | 34 | 1,576 |
  | 300,000 Nums, `{ $^a <=> $^b }` | 254 | 8.8 | 751 |
- **`sin`, `cos`, `exp`, `log` and their like, called as subs,** and `pi`, `e`,
  `tau` and `i` no longer keep a loop out of a kernel.
- **`--exe` of a program with a module and an `EVAL`**, in either, is native code
  again. The C++ it wrote did not compile, so the program was bundled with the
  interpreter: right answers, and nothing of the main program compiled.

### Fixed: silent wrong answers

- **Two composites were called prime**, 318665857834031151167461 and
  3317044064679887385961981: they pass the twelve bases the test used. Past
  3.3·10²⁴ `is-prime` is a Baillie-PSW test now, which has no known exception.
- **A long number in a Str, a Rat or a Num is read whole:**

      say (2**127 - 1).Str.is-prime;             # True, was False
      say sprintf('%d', '1180591620717411303424');   # that number, was 0
      say '1180591620717411303424'.UInt;             # that number, was 0
      say (2**70 / 3).Int;       # 393530540239137101141, was 9223372036854775807

  `expmod` too. Text that is no number is an error in `expmod` and in `%d`,
  `%x`, `%o`, `%b` and `%u`, where it counted as 0. `Int.is-prime`, on the type
  itself, dies as in Rakudo; it was False.

- **`sprintf` flags on a number past 64 bits** follow the rules of a short one:

      say sprintf('%#x', 2**70);      # 0x400000000000000000, was without 0x
      say sprintf('%+x', 2**70);      # 400000000000000000, was with a +
      say sprintf('%030.25d', 2**70); # filled with spaces, was with zeros

  `%o`, `%b`, `%X` and `%B` too. Both sizes go through one formatter now.
- **`polymod` with divisors past 64 bits** cut each one to 64 bits:

      say (2**200).polymod(2**64 xx *);    # (0 0 0 256), was (2048 6144 6144 2048)
      say (2**63 - 1).polymod(2**63);      # (9223372036854775807 0), was (0 1)

- **A radix literal with a point and many digits** ran in 64 bits:
  `:16<ffffffffffffffff.8>` is 18446744073709551615.5, and the same with seventy
  binary digits was -0.5.
- **`.base` without a digit count** gives as many digits as Rakudo. A Rat with a
  long denominator was a digit short, and zeros were left at the end:

      say (1/3**39).base(10);    # 0.00000000000000000025, was 0.0000000000000000002
      say 0.1e0.base(10);        # 0.1, was 0.10000000
      say (-1/1000).base(10, 2); # -0.00, was 0.00
- **Which of several equal numbers `min` and `max` answer** is Rakudo's choice
  now, and a lone `-0e0` keeps its sign:

      say ([max] 0, 0e0, 0.0).raku;    # 0, was 0.0
      say (0e0 max -0e0).raku;         # 0e0, was -0e0
      say ([+] (-0e0,)).raku;          # -0e0, was 0e0

- **`.max` of a `my num @a`** that holds a NaN passes over it, as Rakudo's
  does: it was NaN whenever there was one.
- **`@a[$i] op= EXPR` makes the element after EXPR has run.** On a native
  array, a packed one after `.pop`, a container with `is default` and a nested
  subscript it was made first, so EXPR could count it, and an EXPR that died
  left it behind:

      my num @a = 1e0, 2e0;
      @a[3] += @a.elems;  say @a[3];                 # 2, was 4
      try { @a[9] += die 'x' };  say @a.elems;       # 4, was 10
      my %h; try { %h<a><b> += die 'x' };  say %h;   # {}, was {a => {b => (Any)}}

  A store into a nested subscript (`@g[1][2] = die`) left the row behind the
  same way. An index variable that EXPR changes is read before it does.

- **Functions of a Complex** use Rakudo's formulas and agree with it to the
  last digit, signs of zeros included. In a program compiled with `-O`,
  `log10` and `log2` of one were NaN.
- **A Str beside a Complex** is the number it spells, or an error:
  `1i + "abc"` was `0+1i`.
- **`Complex.new` takes no arguments or two Reals**, and dividing a Complex by a
  Real zero is an error, as in Rakudo: `(1+1i) / 0` was `<Inf+Inf\i>`.
- **A subclass of Num, Int or Rat with a method of its own** keeps its value:

      class N is Num { method twice { self * 2 } }
      say N.new(3e0).twice;    # 6, was 0
- **`min`, `max`, `minmax` and `sort` of a list that holds a Failure** throw
  what it carries, as in Rakudo. They passed over it or left it in the answer:

      my @o = 1e0, 2e0; my @z = 1e0, 0e0;
      say [min] (@o »/« @z);          # Attempt to divide 2 by zero using /; was 1e0
      say (@o »/« @z).sort.elems;     # the same; was 2
      say <1 x 3>.map(*.Int).min;     # Cannot convert string to number; was 1

  So do the reductions, the sub forms, `:k` and its kin, and a sort key that is
  a Failure. A Failure compared with nothing is still the answer (`(f(),).min`),
  and nothing is past an infinity: `Inf max f()` is Inf, where it threw. A
  handled Failure sorts first.
- **An operator given a Failure or a DateTime** sees one item, inside a list
  too. It worked on the slots of the hash the engine keeps them in:

      say (-*)(+"x");                                      # dies; was -2
      say (DateTime.new(0),) »eq» '1970-01-01T00:00:00Z';  # (True), was a broken DateTime
      say (1, +"x", 2) »//» 7;                             # (1 7 2)

  `^$f` and `+^$f` of a Failure die too; they were `^2` and -3. `-« (0e0,)` is
  `(-0e0)`, as `-0e0` is.
- **A prefix operator on a `*` expression in a compiled subscript** counts from
  the end, as it did interpreted. `@c[^(*-1)]` was empty:

      sub but-last(@c) { @c[^(*-1)] }
      say but-last(<a b c d>);    # compiled: (a b c), was ()

  `@c[^*]` was empty too, and `@c[+(*-1)]` and `@c[-(1-*)]` were the first
  element, to read or to write. A compiled program that takes words apart this way gave
  wrong answers in every release that compiled them; the compiled time of
  Trie-creation in Anton's benchmarks was the time of a much smaller trie.
- **A slice written with a `*` or a `^`** is a slice everywhere:

      my @c = 1..5;
      say @c[^(*-1)]:v;               # (1 2 3 4), was 1; so :k, :kv, :p, :exists, :delete
      say @c[^(*/2)];                 # (1 2 3), was (1 2)
      @c[^2] »+=» 1;                  # stored nothing
      (@c[^(*-3)], my $x) = 7, 8, 9;  # filled one element and gave $x the 8
- **`.=` on a slice** stores a value an element, as `=` does. All of what the
  method answered went into one element, and into none of a hash's:

      my @d = 1..5; @d[0, 1] .= reverse;
      say @d;                          # [2 1 3 4 5], was [1 2 (2 1) 4 5]
      my %h = a => 1, b => 2; %h<a b> .= reverse;
      say %h<a b>;                     # (2 1), was (1 2)

  `@d[0, 1]».=succ` the same. A chain, `@d[…] .= map(…) .= reverse`, runs each
  call once; the first ran twice. `@d[0;*] »+=» 1` stored nothing, and stores.
- **A list a `$` holds is one key in a compiled program too:** with
  `my $j = (0, 1)`, `@e[$j]` is `@e[2]`. Compiled, it was the slice `@e[0, 1]`.
- **A range a `$` holds is one item**, as an array or a list there is. That
  holds for a parameter, an attribute, an element and a hash's value:

      my @o = 1..3, 7; my @w = ^6;
      say @w[@o[0]];                   # 3, was (1 2 3)
      my $r = 1..3; @w[$r] = 9;        # @w[3], was @w[0]
      say [+] $r;                      # 3, how many it has; was 6
      sub f($r) { flat(0, $r).elems }
      say f(1..3);                     # 2, was 4
      sub g($r) { my @a = $r; @a.elems }
      say g(1..3);                     # 1; compiled, it was 3

  `append`, `zip`, `cross`, `Z`, `X`, `unique`, `classify`, `produce`, `rotor`,
  `:exists` and `:delete` read it the same way. `@$r` and `$r.list` are its
  elements. An attribute with an array is one item too: with `has $.l = [1, 2, 3]`,
  `my @a = $!l` has one element. It had three.
- **A store by a name that is a list is a slice.** `$_`, a sigilless name and a
  `:=` one hold a list as itself:

      my @w = ^6;
      for 1..2, 3..4 { @w[$_] = 7, 8 }
      say @w;                          # [0 7 8 7 8 5], was [(7 8) 1 2 3 4 5]
- **`xx` repeats the value, not the scalar it came from:** with `my $x = [1, 2]`,
  `($x xx 2).flat` has four elements. It had two.
- **An operator keeps its precedence and associativity in an `EVAL`**, in a
  grammar's code, in a regex's and in a string's:

      sub infix:<avg>($a, $b) is tighter(&infix:<+>) { ($a + $b) / 2 }
      say 1 + 2 avg 4;                 # 4
      say EVAL '1 + 2 avg 4';          # 4, was 3.5
      grammar G { token TOP { \d { make 1 + 2 avg 4 } } }
      say G.parse('7').made;           # 4, was 3

  A second `multi` without the trait took the operator's precedence away
  (`2 * 3 mm 4` was 10, and is 14), and a program's own `multi infix:<gcd>` made
  `1 + 12 gcd 8` 1 in place of 5. `is assoc<non>` in one block no longer makes
  an error of the same operator in the next.
  A program compiled with `--exe` gave the wrong answer in a grammar's code too,
  and died where a program's `multi infix:<gcd>` left two Ints to the built-in.
- **`make` in a `my regex` or a `my token` is that regex's.** Outside a grammar
  one value served the whole match, so the regex called had none and the match
  around it could get what was not its own:

      my regex r { \d+ { make 5 } }
      '7' ~~ /<r>/;
      say $<r>.made;                   # 5, was Nil
      say $/.made;                     # Nil, was 5
      my token t { \d { make $/ * 2 } }
      say '1 2'.subst(/<t>/, { $<t>.made }, :g);   # 2 4, was two empty strings
      '7' ~~ / (\d { make 3 }) /;
      say $0.made;                     # 3, was Nil

  It holds under an alias (`<x=r>`), for each `<t>` of `<t>+`, in a regex that
  calls another, and with `$/.make(…)`. What a lookahead or an interpolated
  `$rx` makes no longer reaches the match, and `$<k>=$rx` and `$<k>=<$rx>` keep
  the captures and the `.made` of `$rx`.
- **`%` and `&` tight before a name are operators after a term** (issue #410).
  They were read as the sigil of a variable:

      say 4%π;                         # 0.8584073464102069, was: %π is not declared
      say True&True;                   # all(True, True), was: Undefined routine 'True'
      my %π = a => 1; say 5%π;         # 1.8584073464102069, was 5

  So are `$a%y`, `f()%g()`, `@a[0] %y`, `$_.Int%π` and `.map(*%e)`. A listop's
  argument (`say %h`, `f &g`) and a typed declaration (`Str() %h`) are as they
  were. `%h<<k>> / 3` divides; it was a regex without an end.
- **`+$k`, `-$k`, `^$k` and `+^$k` of a stored WhateverCode** die, as in Rakudo:
  `my $k = * - 1; say ^$k` was `^0`. `^` and `+^` of a routine die too.
- **`.squish(:with)` of a Supply** compares each value with the one just before
  it, as `.squish` of a list does. It compared with the last one it had kept.
- **`say *<a>` and `say *+1` print the closure.** After the name of a built-in
  routine and a space, `*` was multiplication in most forms, so nothing was
  printed.
- **`* ~~ &f` is a closure.** With a `*` on the left and code on the right the
  match ran at once, on the star:

      sub f($x) { $x eq "b" }
      say <a b>.grep(* ~~ &f);                         # (b), died before

- **A `*` in a branch of `?? !!` compiles.** The whole ternary became one
  closure of two arguments: `<1 2 3>.map(1 ?? * + 1 !! * + 2)` died with
  `--exe` and was `(2 4)` with `--target=js`. It is `(2 3 4)`. A parameter
  whose default is a method on a star, `-> $z = *.a { … }`, died with `--exe`.
- `--target=js` gives the left star of `* R- *` the first argument, and
  `%(a => * + 1)` is a Hash there.

### Fixed: crashes
- **A program may end while a worker waits for a child process.** The worker
  went on with an exit code of -1 that nobody had returned, so
  `start { run 'sleep', '9' }; sleep 1` ended with "The spawned command
  'sleep' exited unsuccessfully (exit code: -1, signal: 0)" and, now and then,
  exit status 1. `shell`, `qx` and an awaited `Proc::Async` did the same. The
  program now just ends, as in Rakudo.
- **A native array as an argument of a native sub** crashed: C got the number
  of its elements as the address. An `array[T]` parameter takes it now, and
  what C writes there is in the array. `array[int]`, `array[num]` and the
  64-bit ones are not copied while they are packed. A list given for a
  `CArray`, `Blob` or `Pointer` crashed the same way, and is refused:

      sub memcpy(array[num64], array[num64], size_t) is native {*}
      my num64 @from = 1.5e0, 2.5e0;
      my num64 @to   = 0e0, 0e0;
      memcpy(@to, @from, 16);      # @to is [1.5 2.5]

### Behaves like Rakudo

- **A Failure throws once.** The use that throws marks it handled, and from then
  on it is NaN to arithmetic and `(HANDLED) …` to text. It threw at every use:

      my $f = +"x";
      try { $f + 1 };
      say $f.handled;    # True, was False
      say $f + 1;        # NaN, was: died again

  `.throw` and a method it does not have still throw. In a compiled program
  `$f // 1`, `with $f` and `without $f` mark it too, as they did interpreted.
- **Code that dies in a Supply's combinator makes that Supply quit**, whichever
  the combinator and whatever feeds it. Only `.map`, `.grep` and `.do` did; the
  rest died out of the `.tap`. A Supplier's `emit` died of any of them, and its
  other taps missed that value:

      Supply.from-list(3, 1, 2).min({ $_ == 1 ?? die('x') !! $_ })
          .tap({ .say }, quit => { say "quit: {.message}" });    # 3, then quit: x

  A `QUIT` phaser hears of it too. What came out before is kept, and a tap with
  no quit handler still gets the exception. An unhandled Failure in a `.sort`,
  `.collate` or `.minmax` of a Supply does the same.
- **A prefix operator over two stars** takes two arguments: `.map(-(* + *))`
  died interpreted. `?^*` curries too.
- **A base over 36 named inside a string** is an error: `:10(":40<11>")` was 41.
- **A body that ends in `CATCH` or `CONTROL` answers with the value before
  it**, as Rakudo 2026.12 does. It was Nil, as in Rakudo 2026.11:

      sub f { 1; CATCH { } }
      say f();                                         # 1
      say (1, 2, 3).grep({ $_ > 1; CATCH { } });       # (2 3), was ()

  The statement before the handler is still in sink context: a Failure there
  goes to the `CATCH`, and a list, a loop or an `if { … }` leaves Nil.
  `S06-advanced/return.t` needs this from Roast `71495ac0a` on.
- **A `*` under a metaoperator makes a closure**, whatever the operator is, as
  in Rakudo since 2026.11. Most did (`* X+ 1`, `* R~ "a"`); `X~~`, plain `Z`
  and `X`, `Rxx` and `R,` computed with the star itself, and the call died:

      say ((1, 5) X~~ (* > 1))(2);                     # (True True)
      say (5 Rxx *)(2);                                # (2 2 2 2 2)
      say (5 R, *)(3);                                 # (3 5)

- **A `*` closure prints as its source**, in `.gist`, `.raku` and `dd`, as in
  Rakudo; it was `WhateverCode.new`. `.Str` is empty and warns:

      my $w = * + 1;
      say $w;                                          # * + 1
      say [$w, *.uc];                                  # [* + 1 *.uc]

- **`.splice` stores what it inserts as `.push` does**, as Rakudo 2026.12
  does. A wrong type is an `X::TypeCheck::Assignment` (it was
  `X::TypeCheck::Splice`), a coercing array coerces, and a Nil in the inserted
  list becomes the array's default:

      my Int() @a = 1, 2;
      @a.splice(0, 0, "7");
      say @a[0].^name;                                 # Int

- **The metaclasses lost their `Perl6::`**, as in Rakudo 2026.12:
  `5.HOW.^name` is `Metamodel::ClassHOW`.
- `(sink for … { … })` in parentheses parses; it runs the loop and is Nil.
- **A list assigned to a `uint64` or `uint` array** may hold numbers up to
  2⁶⁴ − 1, as a single element could: `my uint64 @a = 2**64 - 1` died with
  "Cannot unbox 65 bit wide bigint". A narrower unsigned array wraps such a
  number, so it is 255 in a `uint8`.

### Platforms and packaging

- **A release becomes public complete.** Every build used to attach its own
  files, and the first to finish made the release the latest one. For v5.13.0
  the install command then answered 404 on Linux for up to an hour and on macOS
  for five. Now one job publishes when every file is there, and until then the
  installers give the release before.
- **The installers explain a missing archive.** `install.sh`,
  `install-windows.ps1` and `rakupp upgrade` say which file the release lacks,
  or that the version does not exist, where they printed curl's error. The two
  installers name the newest release that has the file:

      rakupp install: v5.14.0 has no rakupp-linux-x86_64.tar.gz.
          It may still be on its way. To install v5.13.0, which has it:
              curl -fsSL https://raku.online/install.sh | sh -s -- --version v5.13.0

- `rakupp upgrade` downloads the release it announced. It asked for "latest"
  a second time, and a release published in between was installed under the
  older one's number. A failed upgrade no longer leaves `.rakupp-upgrade` in
  the prefix.
- **`rakupp upgrade` works on Windows.** It refused every install there,
  because `install-windows.ps1` left no record for it to read. An install from
  before this release needs its last re-run of the one-liner:

      irm https://raku.online/install-windows.ps1 | iex

### Tools

### Left open
