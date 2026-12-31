# Changelog

Release notes for tagged releases. Numbers are measured, not projected;
methodology for all Roast figures is in [docs/status/COUNTING.md](docs/status/COUNTING.md).

## v6.0.0 (2027-01-01) — Raku that is even faster

v6 is about speed. On an Apple M4, each of the 30 kernels the performance gate
watches takes less time than on Rakudo 2026.12 (measured on 33bf4669 and
0fcdc737); v5.13.0 took up to 7 times Rakudo's time on some of them. Loops that
call methods, multis and subs are compiled as a whole, big numbers go through
fast algorithms, and loops over Nums and Complexes run on machine numbers. The
table under *Faster* has v5.0.0, v5.13.0 and v6.0.0 side by side. It is
everything on `main` since v5.13.0: 126 commits in a week.

**Before you upgrade:** a typed variable, attribute or native now refuses a wrong
type whichever operator stores it, so `$c.n /= 2` on an `Int` attribute stops a
program that used to go on. A list or a range that a `$` holds is one item, as an
index and as an argument. A body that ends in `CATCH` answers with the value
before it.

Roast: **all 1,425 files** of `spectest.data`, **221,040 of 221,040** declared
tests and **219,402 of 219,402** with skip and todo left out, on 0a948e82 at Roast
`f0516eb8a` (2026-11-27), with v5.13.0's file list
(docs/status/roast-lists/v6.0.0.list). That run gave each file 30 seconds. At the
usual 10, `S17-procasync/stress.t` ran out of time on this machine that night, for
v5.13.0 too. The local suite: **all 2,628 checks**. `t/exe/parity.raku`: 1,866
programs answer the same compiled and interpreted, none differ. The sibling gate
has no new wrong answer, and one probe ran past its limit (the last item of Left
open). All on 0a948e82.

**Not run** for this release: the module battery, the slim and `--cpp` builds,
the adopters' suites, the conformance and documentation sweeps, and ASan. The
ecosystem was last swept on 26 December. The performance gate's recorded times are
from v5.2.0 on another machine, so v5.13.0, timed beside this build, stood in for
them.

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

How much faster than v5, on an Apple M4, the three versions built from source and
taking turns. Each figure is the geometric mean over a whole set of programs:

| | programs | than v5.0.0 | than v5.13.0 |
|---|--:|--:|--:|
| calls, classes, text and small loops | 23 | 36× | 3.9× |
| numbers | 52 | 25× | 5.7× |
| the standard programs of `tools/bench` | 21 | 7.7× | 1.3× |

A selection, in milliseconds:

| | v5.0.0 | v5.13.0 | v6.0.0 | faster than v5.0.0 | than v5.13.0 |
|---|--:|--:|--:|--:|--:|
| a multi method | 6500 | 1500 | 63.4 | 103× | 24× |
| `self!p($a)` | 5459 | 2205 | 77.4 | 71× | 28× |
| `K.new(a => 1, b => 2)` | 4996 | 763 | 57.9 | 86× | 13× |
| a method that reads `@!a[0]` | 3116 | 1299 | 74.1 | 42× | 18× |
| a sub with native parameters, one `is rw` | 2101 | 1563 | 44.4 | 47× | 35× |
| a method call | 3159 | 70.5 | 69.2 | 46× | 1.02× |
| a multi chosen by a `where` | 8003 | 1209 | 67.5 | 119× | 18× |
| making and reading objects | 574 | 14.6 | 14.4 | 40× | 1.01× |
| `fib(29)` | 585 | 24.8 | 24.8 | 24× | 1.00× |
| `$total += $_`, a million times | 169 | 13.5 | 12.9 | 13× | 1.05× |
| sorting 50,000 Ints | 46.5 | 17.8 | 15.2 | 3.1× | 1.17× |
| 50,000 regex matches | 62.5 | 20.6 | 20.8 | 3.0× | 0.99× |
| splitting and joining text | 91.3 | 43.8 | 43.9 | 2.1× | 1.00× |
| 40,000 digits `div` 20,000 | 837 | 57.7 | 0.96 | 872× | 60× |
| `(2**1279 - 1).is-prime` | 1463 | 888 | 0.98 | 1493× | 906× |
| a loop adding Complex numbers | 240 | 127 | 1.24 | 193× | 103× |
| `$c++ if .is-prime`, 1 to 200,000 | 171 | 111 | 7.32 | 23× | 15× |
| a 120×120 matrix product | 1003 | 508 | 28.7 | 35× | 18× |
| a sieve to a million | 1579 | 356 | 118 | 13× | 3.0× |
| `.sort` of a million Nums | 755 | 482 | 62.2 | 12× | 7.7× |

Every program, the slower ones too, and how they were timed:
[V5-TO-V6-2026-12-31.md](docs/dev/findings/V5-TO-V6-2026-12-31.md). Most of the
standard programs ran as fast in v5.13.0 already. v5.0.0 was not timed on 20 of the
96 programs. x86-64 was not timed.

- **More calls run inside a loop kernel** (e9a9d6d0, 5fe70876). A loop with one
  of these in it was walked statement by statement, at up to 7 times Rakudo's
  time, and takes 0.02 to 0.20 of it now:

      self!p($a)                           # a private method
      sub f($x, :$by = 2) { $x * $by }     # a named or a defaulted parameter
      sub f(Str $s) { g($s) + 1 }          # a sub that calls another
      multi f(0) { 1 }                     # a multi chosen by a literal…
      multi method m(Int $x where * > 0)   # …or by a `where`
      method push($x) { @!a.push($x) }     # a method on a list attribute

- **A long `EVAL` is read in linear time again** (5a665e7e). The cost had grown
  with the square of the text's length: 32,000 one-line subs took 14,350 million
  instructions, and take 2,574.
- **A grammar with several parents** looks its tokens up as fast as before
  v5.13.0 (646724a6), a fifth fewer instructions on one real grammar.
- **`--exe`: a loop with `.Num`, `.abs` or `.sqrt` in it stays native code**
  (91255648). A Mandelbrot program takes 168 million instructions, and took 629.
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

- **Modules that v5.12.0 and v5.13.0 had broken work again.** A sweep of the
  whole ecosystem found 24, Cro::HTTP, URI, JSON::Native, Template::Mustache,
  GTK::Simple and Kubernetes among them. What was behind them, in a line each:

      class C does R1 does R2 is P { }     # composed only one of the roles
      @l.map({ $_ })[1;*]                  # was () on a list not read yet
      token c { <-quote -[\\]> }           # matched nothing
      'a' ~~ /a { @p.map({ say $_ }); 1 }/ # the .map never ran
- **What compares, sorts or groups goes by a value, not by the variable it is
  in** (891e6a48): `sort`, `classify`, a Set, a Bag and `(elem)` compared the
  container's text.

      my @l;
      for 100, 20, 9 { my $n = $_; my $s = "x"; @l.push: ($n, $s) }
      say @l.sort(*[0]);               # ((9 x) (20 x) (100 x)), was ((100 x) (20 x) (9 x))
- **A loop over an `@` name reads a list that is still lazy** (0f0c14fd):
  `my @a = lazy 1..3; .say for @a` said nothing.
- **A junction is one value** (dfb15e90, 127e4e5d). It threads a multi's
  dispatch and its own subscripts, and `.map`, a slurpy and `.flat` take it whole:

      multi f(@n) { 'array' }
      multi f(Int $n) { "int$n" }
      say f(1|2);                      # any(int1, int2), died before
      my $j = ([1, 2], [3, 4]).any;
      say $j[0];                       # any(1, 3), was [1 2]
- **An object hash gives a plain one the text of its keys** (10cfb676, 9715dd98):
  after `%a{Date.new('2025-04-20')} = 1`, `my %b = %a` has the key `2025-04-20`;
  it was `Date|60785`.
- **A typed place refuses what is not of its type, whatever stores it**
  (b271779b, 417713fe, 15ee698e, 7e6c8234): `/=`, `~=`, `++`, `.=`, `⚛=`, `cas`,
  list assignment, and native variables and attributes, where only `=` was
  checked. Some programs that ran will now stop:

      class C { has Int $.n is rw = 5 }
      my $c = C.new;
      $c.n /= 2;                       # refused; it stored 2.5
      my str $s = "a"; $s = 5;         # refused; it stored 5
- **`s///`, `.subst-mutate` and `.substr-rw` write through a typed `is rw`
  parameter** (6945e693); the caller's variable did not change.
- **`substr-rw` keeps the string it was made from** (60465861, b7ea116f), and a
  loop over one writes back to the string. A string that must not change is
  refused.
- **A declared container is what the name holds** (4adf293b, 21702b68):
  `has @.letters is List` is a List when `new` is given values, and a list in a
  `my %m is Map` stays a list. Both had turned into Arrays or single items.
- **`$obj<k>++` answers the value before the step** when `AT-KEY` gives a Proxy
  (0a58927e), and storing 0 under a computed key takes it out of a BagHash
  (63fcb810).
- **What is called, and the right side of an `R` operator, run first**
  (865cb48d), and of two multis that tie, the one without a slurpy answers
  (50103ad0): `multi f() { }` against `multi f(+@words, :$any) { }`.
- **An operator asks the method a `handles` supplies** (432ac23f): with
  `has $.n handles <Numeric Bool gist> = 0`, `+Count.new` is 0.
- **`::?CLASS` in a role's body is the class that composes it** (6974014f,
  4dd7ce1e), not the role.
- **An empty first item of a separated list is an item** (c93299fb): `",a"`
  matches `/^ [ (\w*) ]* % ',' $/`.
- **A method call after `"&f(…)"` in a string is run** (360148cb).
- **`--exe` gives the interpreter's answer in more places** (3725d175, 372b37a8,
  bc3f6620, 90d1fd0a): the narrowest multi method answers wherever it is
  declared, a named argument a sub does not take is refused, and a Failure that
  is dropped is thrown. A program that uses `.resume` is bundled with the
  interpreter.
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

- **Threads that write one shared variable or element** could crash the process
  later, in unrelated code (github issue #394, fa742f00). A store of Nil, list
  and slice assignment, `.=`, `s///`, `++` and `[op]=` take the lock an ordinary
  store takes. It showed as a Cro application with SQLite that died under load.
- **Threads that delete from hashes of their own no longer hang** (620df4e9).
  Two unrelated hashes could share a lock and wait for each other.
- **A `Proc::Async` made with `:w` closes the input pipe when the process ends**
  (07d4499b). One handle was lost for each, so at the usual limit of 256 open
  files no more processes could be started after about 250.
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

- **`$*RAKU.compiler.version` answers v2026.12** (5fc69007), the Rakudo this
  release is compared with.
- **`<-> $x` works on `if`, `given`, `while` and the others** (b8c93402); only
  `for` knew it.
- **`head`, `tail` and `skip` take the count first**, also when it is all they
  get (d89ebf7f), and `$.name(…)` reads its arguments as `self.name(…)` does
  (bb771166).
- **A class can find its methods by its own `^find_method`** (88df1b54), and a
  string can name an operator-like method, `$v."!="($w)` (a0e4c276).
- **`CompUnit` repositories answer as Rakudo's do** (cd0ba9d2, d0b7bed4): the
  core one holds the compiler's own distribution, and one opened on a folder
  finds the modules in it. A store named by its plain path works in `RAKULIB`,
  `-I` and `use lib` (github issue #379, 1302111e).
- **`use nqp` knows the num ops and a dozen families more** (17f39ff7, a6f10781),
  the ones modules died on.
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

      rakupp install: v6.1.0 has no rakupp-linux-x86_64.tar.gz.
          It may still be on its way. To install v6.0.0, which has it:
              curl -fsSL https://raku.online/install.sh | sh -s -- --version v6.0.0

- `rakupp upgrade` downloads the release it announced. It asked for "latest"
  a second time, and a release published in between was installed under the
  older one's number. A failed upgrade no longer leaves `.rakupp-upgrade` in
  the prefix.
- **`rakupp upgrade` works on Windows.** It refused every install there,
  because `install-windows.ps1` left no record for it to read. An install from
  before this release needs its last re-run of the one-liner:

      irm https://raku.online/install-windows.ps1 | iex
- **A workflow runs the install commands users run** (7450fd00), on Linux,
  Alpine, macOS and Windows, after each release and every night.
- **`rakupp install --to` passes the store to the tests it runs** (4e2b8e17), so
  a script that a test starts finds the dependencies just installed there.

### Tools

- **`tools/run-roast.raku --engine=PATH`** tests another engine with Raku++ doing
  the driving (71274bb6).
- **`t/oracle/hyper-bits.raku`** compares random whole-array expressions bit for
  bit, with the kernels and without (f683d126).

### Left open

- **Slower than v5.13.0:** a loop of small regex matches and a loop with a
  junction in its condition, by 7% each, from many small steps and not one
  change; of the whole-array kernels, `.sum`, `».sin` and `»*»` by 7 to 18%.
  Starting the engine takes about 2 ms longer than v5.0.0 did.
- **Three of the plan's numbers** are for a later release: `--exe` compiles 591 of
  Roast's 1,425 files natively (41%, on 33bf4669) and the plan says 90%; compile
  and load time are not halved; and `use` does not work in the web editions
  (github issue #83).
- **Deleting a hash's key while another thread stores to the same key** can still
  crash.
- **A native array that was unpacked once** never runs in a whole-array kernel
  again: `.sum` of ten million numbers takes 6 ms, and 147 after a `.head`.
- **`[(+)]` of one long list** rebuilds the bag for every element: 8,000 elements
  take 23 seconds, as in v5.13.0.

## v5.13.0 (2026-12-24) — faster everyday code, profile-guided downloads, compiled grammars, and hundreds of answers as Rakudo gives them

Everything on `main` since v5.12.0: 315 commits in fifteen days, with work on
36 reported issues. The macOS and Linux downloads are built with a profile and
run ordinary programs about a fifth faster. Calls, methods, regexes and
objects take fewer instructions, and grammars are matched by a compiled
matcher unless you turn it off. `sudo rakupp install --to=site` installs a
module for every user of a machine. Many answers that differed from Rakudo's
were found by RakuLaws and by users' reports, and agree now.

**Before you upgrade:** `--jit` is removed, and `--cnp` compiles the same
loops. Programs that relied on an answer Rakudo does not give may notice the
fixes: a `$` parameter is always read-only, a module's imports no longer reach
other files, and `1`, `"1"` and `<1>` are three elements of a Set.

Roast: **all 1,425 files** of `spectest.data`, **221,040 of 221,040**
declared tests and **219,402 of 219,402** with skip and todo left out, in one
run on c71445f3 at Roast `f0516eb8a` (2026-11-27), with v5.12.0's file list
(docs/status/roast-lists/v5.13.0.list). Roast moved since v5.12.0, which was
measured at `cf28a323c`; the four files v5.12.0 fails at the newer revision
pass. The local suite: **all 2,553 checks** on 5bbb821f. `t/exe/parity.raku`:
1,808 programs answer the same compiled and interpreted, none differ, and the
sibling gate has nothing new, both also on 5bbb821f. What follows that commit
is two build fixes, for Windows and Linux, and the version number.

**Not run** for this release: the performance gate, the module battery, the
conformance and ecosystem sweeps, and ASan.

### New

- **Modules installed once for every user** (github issue #363): `sudo rakupp
  install --to=site Foo` writes the site store, `share/rakupp/site` under the
  directory above rakupp's `bin/` (`/opt/rakupp/share/rakupp/site` for a
  rakupp in `/opt/rakupp/bin`). Every user's `use` searches it after their own
  `~/.raku`, so a module installed as root loads for everybody; before, it
  went to root's `~/.raku` and nobody else found it. `RAKUPP_SITE` names
  another directory, for a package that keeps it elsewhere. `--to=home` names
  `~/.raku`, `zef install --to=site` under rakupp writes the same store, and
  an account that cannot write the target store is told so before anything is
  fetched.

- **Raku.js transpiles a program with its modules and a source map**:
  `rakupp_transpile_js(source, name, lib_paths, map_url)` writes what
  `rakupp --target=js --standalone` writes, and refuses with the command
  line's own report. `rakupp_to_js(source)` stays as it was.

### Faster

- **The macOS and Linux downloads are profile-guided** (47ca1cd5, 49281189): the
  release build runs `t/regression` first and compiles with what it counted.
  Wall time over seven ordinary programs, against the same source built
  without a profile: macOS −19%, Linux arm64 −22% (glibc) and −18% (musl).
  Not measured on x86-64. Windows, OpenBSD and riscv64 are built as before.
  `tools/pgo-profile.sh` makes the profile for a build of your own.

- **Everyday code takes fewer instructions**, from the performance review of
  12 December (docs/dev/findings/PERF-REVIEW-2026-12-12.md). Instructions a
  call or a turn, in the interpreter without the loop kernels:

  | | before | after |
  |---|---:|---:|
  | a sub with a default, `is copy`, `:D` or a class type (d8063789) | 7,706 | 4,099 |
  | a sub with named arguments (805583d6) | 10,432 | 4,992 |
  | a pointy block in a variable (05350938) | 5,104 | 3,782 |
  | a multi (c3a55a9e) | 7,114 | 4,301 |
  | a `new` that calls `bless` (542a4cc5) | 26,838 | 10,868 |
  | `$t.contains('wor')` and other built-in methods (235b1a9a, f707c696, adaf3750) | 5,475 | 2,052 |
  | `%h.keys` on a small hash (235b1a9a, 20825e00) | 11,538 | 2,958 |
  | `$t ~~ /foo/` that matches (da57ce52) | 6,356 | 2,973 |
  | `$s++ if $i == 1\|2\|3` (3a74cf72) | 7,894 | 1,851 |
  | `next` in a `.map` block, 100 elements (75f7d5c0) | 34,120,378 | 403,023 |

  Plain stores into an element, `op=` on one, stores into a typed scalar and
  a class with a `new` of its own have short ways too (ec024499, ddba7e47,
  ce5dfe4b, 12901f8b), and a class named like a core type, such as `Order`, is
  as fast as any other (d8caeb4a).

- **Work that grew with the square of its input no longer does**: `.match` at a
  position along a string (44fb6f86), a hash whose keys come and go
  (955176e0), `.head`, `.tail`, `.first` and a Range's `.elems` in a loop
  (37265365), and loading a file that declares many types (aec22533).

- **`.sort` by a block calls it about as often as Rakudo does** (2cd1812b):
  8,879 times for 1,000 items in no order, where it was 20,906. A list that is
  already in order got slower to sort this way.

- **A `.map`/`.grep` chain over a Range, read whole, runs as one loop**
  (db11c6a9): `(1 .. 200_000).grep(* %% 2).map(* + 1).sum` went from 503 to 54
  million instructions.

- **Code in a regex and a repeated `EVAL` are parsed once** (5efdabb0):
  `/ (\d+) <?{ $0 > 5 }> /` in a loop takes 18,008 instructions a match instead
  of 58,140, `EVAL '1 + 2'` 4,774 instead of 39,857, and neither leaks.

- **A thread that waits for a Channel is woken by the send** (2f9d2a6d): it slept
  2 ms and looked again, so two threads could pass a value back and forth
  only 500 times a second.

- **Compiled objects and loops use the interpreter's fast paths** (eb61741f,
  297f56a3, 5bbb821f): objects were up to 68 times slower with `--exe` than
  interpreted. In compiled against interpreted instructions, `objects-steady`
  went from 68× to 0.97×, `objects` from 39× to 0.83×, a method call from 19×
  to 0.85×. A loop that already runs on machine words keeps its own code.
  Wall time against the v5.12.0 download on an Apple M4: `arrayidx` under
  `--exe` 103.1 → 36.4 ms, and 62.6 → 36.6 ms with `-O`.

- **Programs start faster on macOS** (e7ac013d, cdd048fe): rakupp no longer
  exports its C++ symbols, and neither does a program built with `--exe`. An
  empty program takes 2.7 ms instead of 3.2 (M4).

- **`--cnp` compiles loops over objects** (f5bca103): attributes, objects taken
  from an array, and a `for` inside a `for`. `nbody` with `--cnp`: 0.96 → 0.18 s.

- **The compiled grammar matcher is the default**: it was behind
  `RAKUPP_GRAMMAR_FAST=1` in v5.12.0. A grammar is matched by it where it can
  be, and by the interpreter's matcher otherwise, with the same Match and the
  same actions in the same order. Whole process, least of five:
  `grammar-raw` 128 → 20 ms, `grammar-lines` 130 → 45 ms, `grammar-actions`
  113 → 64 ms. `RAKUPP_GRAMMAR_FAST=0` is the interpreter's matcher alone;
  `=check` runs both on every parse and reports a difference. One thing
  differs on purpose: the interpreter's matcher gives up a rule after
  8,000,000 + 16 × bytes steps and the compiled one counts none, so a text
  that hit that limit now matches. Not run before the change: `check` mode
  over the module battery. A rule that only the program's code calls
  (`self.num` in a block or an assertion) is prepared with the rest; as the
  default first landed, such a block ended at the call when the rule had code
  of its own (`grammar-code-calls-rule`).

- **A grammar's rule table is kept between parses**: every `.parse` collected
  the grammar's rules again, through all its parents and roles, which for a
  large grammar and a short text was most of the work. The 15 names of a
  DSL::Entity::Geographics script take 5.1 ms a pass instead of 13.4. The table
  is read-only and checked on every parse against what it was built from, so a
  rule added later is seen. `RAKUPP_GRAMMAR_TABLE_CHECK=FILE` compares it with
  a new one at each use.
- **A module's source is read once for what it declares**: every file that
  used a module, directly or through another, read its source again for the
  operators, terms and subs it exports. Loading DSL::Entity::Geographics read 37
  sources 398 times, and takes 134 ms instead of 195 now. The answers are kept
  under the module's whole text, so an edited module is read again.
  `RAKUPP_MODULE_SCAN_CHECK=FILE` compares each with a new reading.
- **A `when` or `~~` between two plain Ints or two plain Strs answers at
  once**: Int.ACCEPTS is `==` and Str.ACCEPTS is `eq`, and the match went
  through some 300 lines of operator tests to say so. In a binary built with
  `--exe`, a loop of 400,000 `given $_ % 3 { when 0 { … } }` takes 186M
  instructions instead of 494M, and with three `when`s 224M instead of 721M.
  The interpreter takes the same route where the loop kernel does not run
  (1.76G → 1.44G for the first, with `RAKUPP_NO_KERNELS=1`). An enum, a mixin,
  an allomorph or a big Int still goes the full way.

- **An element of a struct's C-array member**: `$m.values[$i]` on a CStruct
  whose `values` is a `has CArray[num64]` goes to the address the struct's
  layout gives, where every `.values` used to build a handle first. Per
  element, in a loop of 50,000: a store 470 → 210 ns, a read 290 → 128 ns
  (Rakudo 2026.11: 340 and 300). Math::SparseMatrix::Native fills each matrix
  that way: a 4,062-entry `CSRStruct.new` 6.7 → 2.8 ms, and the 300
  classifications of ML::SparseMatrixRecommender's mushroom example
  3.4 → 2.55 s (Rakudo: 13.2 s).

- **Two big Ints of unequal length multiply without paying for the
  difference**: below 13,500 digits the longer one is cut into slices as long
  as the shorter, and the slice left over was padded with zeros to a whole one.
  9,009 digits by 9,000 took twice as long as 9,000 by 9,000; now it takes 4%
  longer. The halves of a product tree are never quite equal, so it shows
  there: `[*] 5..20_000` 3.4 → 2.6 ms, `[*] 1..1999` 20% less, a tree written
  in Raku 5% (1,000,000!) to 9% (10,000!) less. `+&`, `+|` and `+^` on big Ints
  multiply to convert to binary and back, and take 19% less at 110,000 bits.

- **A loop kernel compiles a chained comparison**: a bounds check written
  `0 <= $r < $h` kept its loop interpreted, where `0 <= $r && $r < $h`
  compiled. A chain now compiles link by link, stopping at the first false
  link. A chain whose inner operand has a side effect or calls something
  stays interpreted.
- **A loop kernel reads an element of a container of Bools**: a grid built
  from `$cell eq '#'` kept its loop interpreted, as the kernel took only
  containers of Ints or Strs. A loop that stores into one stays interpreted.
  With the chain above, part two of an Advent of Code 2026 day 3 solution
  (ruivieira.dev/blog/2026-12-04) went from 3.9 s to 0.19 s when this was
  written (Rakudo: 10 s).
- **A loop `--cnp` has refused stops asking**: a refusal never changes, but
  every iteration made two calls to find that out, about 1 ns each time. The
  loop now stops asking at that iteration, and later entries do not ask at
  all. Issue #47's `divisors` was 1.5% slower under `--cnp` for it.

### Fixed: silent wrong answers

- **A `Whatever` subscript takes every key, wherever it came from**: `%h{$k}`
  with `$k = *` or `$k = Whatever` looked one key up and found nothing, and so
  did `$k = Whatever` under an adverb and in `%h{'US'; $k; 'Chicago'}` and
  `@a[$k; 0]`. Assigning through one dies, as `%h{*} = …` does; it stored under
  the key `""` or `"*"`. Compiled, `%h{a; b}` answered the whole hash for any
  keys, and `@a[@i; 0]` one element; both are right now.
- **`{ x => %h{$_} }` is a block**: the topic inside a subscript's braces was
  taken for a nested block's, so `.map({ "{$c}.{.uc}" => %h{$_} })` composed a
  Hash. With the item above, DSL::Entity::Geographics answers "Chicago United
  States" as under Rakudo.
- **A module's imports are its own**: with `use A`, where A uses B and B exports
  `sub tr`, `tr/a/b/` in your file was a parse error, and so were `q{…}`, `s///`
  and `m//` after a `sub` of that name; B's constants and enum values hid your
  own subs. A name reaches your file through A only when A hands it on, in a
  `sub EXPORT` or a `package EXPORT`. `need B` and `use B ()` bring in no names
  either.
- **Compiled programs that answered differently**: `do { sub infix:<+>($, $) {
  9 }; 1 + 2 }` was 3, a Buf that a routine grew with `.append` did not change
  in the caller, and an operator imported by `EVAL 'use M; …'` lost its
  precedence. `my &f` with nothing in it read as a stub routine. These agree
  with the interpreter now.
- **`succeed` ends the block that has the `when`**: a matched `when` or
  `default`, and `succeed`, end the innermost running block with a `when` of
  its own, as in Rakudo. A `when` inside an `if` ended the whole `given`, so
  this printed only "a":

      given 1 { if True { when 1 { say "a" } }; say "b" }   # a, then b

  and in a `for` body it skipped the rest of the iteration. The other way
  round, a `given`, loop, routine or called block with no `when` took a
  `succeed` as its value: `{ succeed 5 }()` was 5 and `given 1 { succeed 5 }`
  ran on. With no such block running, `succeed` is X::ControlFlow
  ("succeed without when clause") where it runs, which a `try` catches; and
  one in a closure called from a `given` that has a `when` reaches that
  `given`. A binary built with `--exe` stopped with an uncaught C++
  exception at any `succeed` in a compiled `given`.
- **A number stored into C memory is stored as a number**: a `Str` assigned
  to an element of a `CArray[int32]` went in as the address of the string's
  bytes, so `$a[1] = "12"` read back as 1073735688, and a struct's
  `has int32 $.n` took one the same way. An element of a signed integer
  `CArray` now takes `.Int` of what it is given and a num element `.Num`, as
  Rakudo's do ("12" is 12, 2.7 is 2, an object answers its own `.Int`); an
  unsigned element takes an Int only. A `Str` that is no number, a type object
  and an Int wider than 64 bits are refused, where they stored 0 or pointer
  bits. A `CStruct` or `CUnion` number field unboxes and does not convert, as a
  native variable does: `$s.n = "7"`, `$s.n = 7.9` and `S.new(x => 3)` for a
  `num64` die as in Rakudo, where they stored garbage, 7 and 3. Only a pointer
  slot (`CArray[Str]`, a `Str` or `Pointer` field) takes an address.
- **A slice of a `CArray` and a struct's field take every assignment form**:
  `$a[0, 1] = 5, 6` stored 2 at index 2 and left the rest, `$a[*-1]` read and
  stored the first element, and `$s.n += 10`, `$!n++` and `$!n *= 3` on a
  `CStruct` or `CUnion` number field changed nothing. Each value of a slice
  now goes to its own element, `*-1` is the last element of an array built
  here, and `op=`, `++` and `--` on a field read it from C memory and store it
  there. What these forms store unboxes, as in Rakudo: `$a[0, 1] = "5", "6"`,
  a list with too few values, `$s.n ~= "5"` and `$s.n /= 2` die. A binary
  built with `--exe` hands `op=` and `++` on such a field to the interpreter;
  it answered the old value too.

- **`op=` and `++` on a NativeCall CArray's element store**: `$m.cols[2] += 4`
  on a CStruct's member and `$v[2] += 1` on a held live array changed nothing,
  and `$c[0] += 5` on a `CArray[int32].new(1, 2)` died "Cannot convert string
  to number", having taken the whole array for the target. The element is a
  container now, for every assigning operator, `++` and `--`, `.=`, `:=`, an
  `is rw` parameter and a list assignment, at every element width. A store
  through it unboxes as Rakudo's does: `$c[0] += 1.5` on an integer array
  dies, where `$c[0] = 1.5` still stores 1. In a struct's method `$!cols[1] =
  3` and `$.cols[3] = 5` were lost too. A uint64 element past 2**63 reads as
  itself (it was 9223372036854775807), and `$c[1] = "7"` on an integer array
  stores 7, not the string's address.
- **A number field of a `CStruct` or `CUnion` is a container**: `$s.x .=
  succ`, an `is rw` parameter given `$s.x` or `$!x`, `my $r := $!x` and
  `($s.x, $s.b) = 5, 6` changed nothing, and neither did `op=` or `++` once
  the struct came out of an array, a hash, a call or another struct
  (`@a[0].x++`, `%h<k>.x *= 5`, `$c[0].x += 1`, `$o.inner.x += 5`); plain
  `f().x = 5` was lost too, and `$o.ptr.x = 7` on a struct a field points at
  died "Target is not assignable". All of them store in the struct's memory
  now, and unbox as `$s.x = v` does. A field
  without `is rw` is refused from outside its class (X::Assignment::RO), where
  `$s.q = 5`, `$s.q += 1` and `$s.q++` stored. `$s.x += ($s.x .= succ)` reads
  the field after the right side has run.

- **The home, site and vendor repositories say what they hold**:
  `$*REPO.repo-chain.map(*.candidates('IO::Socket::SSL'))` found nothing in a
  store the program had not named itself, and `.files` likewise. HTTP::Tiny
  asks exactly that before an https request, so every one came back as 599,
  "IO::Socket::SSL:ver<0.0.2+> must be installed". `.candidates` takes a name
  with `:ver`, `:auth` and `:api`, or a dependency specification.

- **A slang loaded while the program runs leaves its methods alone**: after
  `require` of a module written in a slang (or an `EVAL` with such a `use`), a
  method called from inside an `if` or a loop could find the slang's `$*LANG`
  as `self` ("No such method 'n' for invocant of type 'Raku::Lang'"), and a
  `return` there left only the block. Data::Importers loads Text::CSV, which
  uses Slang::Piersing, this way.

- **A Range of integers is the range that was written, whatever the size of
  its ends**: a reduction over a range with a BigInt end folded its first
  1,000,000 elements, so `[+] 1..10**30` was 500000500000 and
  `[max] 1..10**30` was 1000000; and an Int end of 9,000,000,000,000,000,000
  or more read as no end at all, so `[+] 1..(2**63-1)` was Inf, the range
  printed as `1..Inf` and `2**63 ~~ 1..(2**63-1)` was True. Both are now the
  range as written: `[+]`, `[-]`, `[min]`, `[max]`, `.sum`, `.elems`, `.min`,
  `.max`, `.bounds`, `.infinite`, `+$range`, `~~` and `.raku` answer from the
  ends (`[+] 1..10**30` is
  500000000000000000000000000000500000000000000000000000000000), on both
  sides of zero, and `Range + n`, `n + Range` and `Range * n` move the ends as
  the Ints they are (`(1..10**30) + 5` came back as
  `6..-9223372036854775804`). A reduction that would have to visit more than
  1,000,000 elements of such a range is refused instead of answered from a
  prefix: `[*] 1..10**30` is X::Numeric::Overflow, `[~]`, a block or an
  operator the program declares is X::Cannot::Lazy. Rakudo starts walking and
  does not return. `&prefix:<[+]>(1..3, 5)` takes each of several arguments as
  one operand, as `[+] 1..3, 5` does (`6..8`, not 11). Left as it was:
  `.list`, `.Array` and assignment to an array are still lazy for a short
  range whose end is at the edge of int64 or beyond (`((2**63-3)..(2**63-1)).list`
  prints `(...)`).

- **A set operator gives back its operands' elements, however many** (fdb303c7,
  64fe98b0): in an operation over more than 4,096 elements some came back as
  Strs. `.kxxv`, `.maxpairs`, `.grab` and `.pickpairs` handed out Strs at any
  size.

- **A Set, a Bag and a Mix keep their elements apart, and count exactly**
  (a0e30404): `(1, "1", <1>).Set.elems` is 3, where it was 1, and
  `(e => 3.5).Mix<e>` is the Rat 3.5, not a Num.

- **A write through `$_` or a loop variable reaches the element**: `$_ = 9 for
  @g[0]` changes the array (e90efd37), and a bare block's topic is its argument,
  so `{ $_++ }(@a[0])` does too (a1519b78). A `CATCH` in a loop no longer
  leaves the exception in the array it walks (40473b4c).

- **A place runs each of its subscripts once** (2052f6bd, 466d4cd3):
  `@g[k()][0] = 5` called `k` three times, and `@a[$i++][$i++] = 9` stored in
  the wrong element.

- **A variable passed as an argument is read after the arguments behind it**
  (f4e6173b): in `show($x, bump($x))` the callee sees what `bump` did to `$x`.

- **`$/` and `$!` belong to their routine and their thread** (aa97b439,
  c36b8527): a compiled sub that matched a regex replaced its caller's `$/`,
  and compiled `start` blocks that read `$!` crashed about one run in three.

- **What a module imports is its own** (4132ac92, c807335c) (#319, #350, #357, #360): two
  modules that each imported a constant of the same name both got the last
  one, and a class your program imported could replace a core type inside a
  module.

- **Compiled programs run operands left to right with every C++ compiler**
  (9c5d2813): built by GCC on x86-64, `@q.shift - @q.shift * @q.shift` ran from
  the right.

- **A compiled class has every parent it names, and each class its own
  attribute** (ca547e65, c23a41a9): `class C is A is B` lost `B`, and a
  subclass's `$!x` shared a slot with its parent's. JavaScript output had the
  second fault too (318994dc).

- **A compiled `*%rest` leaves out what named parameters took** (85bbb431), a
  compiled element store asks its container (f3603601), a compiled program
  reads a Seq once (8f333003), and compiled blocks keep their variables'
  scopes (33b79086).

- **`race for` and `hyper for` use the batch and degree they were given**
  (40eac5d3) (#347), and one list's settings no longer turn up on another.

- **`next`, `last` or `return` inside a `do` block leaves at once** (ea89cb97)
  (#375), where the expression around it went on with no value.

- **A constant in a routine or a block is made once** (259a1c6a) (#374), not on every
  call.

- **A store through an accessor asks the object, however it was reached**
  (35307e92) (#342): `$p.graph.curves = (1, 2)` stored the list as one item.

### Fixed: crashes

- **Compiled programs that died**: `callsame` in a method that overrides a
  built-in one (`.gist`, `.new`, a grammar's `ws`), `callsame` without
  parentheses in a multi, a `$*C` parameter under `--exe -O`, and `EVAL 'use
  M'` where the running machine does not have M: the binary carries it.

- **A long run of a regex group gives repetitions back without overflowing
  the stack** (#250): v5.12.0 matched `[ … ]*` over 100,000 records only when
  the first attempt succeeded. `('ab' x 200_000) ~~ /^ [ab]* ab $/` died with
  SIGBUS, and so did a long frugal run, `[ab]*? c`. Past the 256th repetition
  the search now goes on in a loop, in the same order. A block in the group
  runs once a repetition, where each one past the 256th ran twice when what
  followed failed. The step budget is counted in 64 bits: a 32-bit `long`
  overflowed on a subject of 134 MB.

- **The stack ends a recursion, not a count of 100,000** (a6eb6c09, 7fd38aae): an
  integer sub can go a million levels deep, and a runaway recursion in a
  compiled program is `X::Recursion` where it was SIGBUS.

- **Suspended gathers fit under an address-space limit** (52845342) (#253): a
  handful of them under `ulimit -v` aborted the program. Now the reservation
  follows the limit, and when nothing fits the program gets an exception it
  can catch.

- **A block that stored a closure of its own is freed when it ends** (f7a18232)
  (#367). Memory grew without limit in a program that called one in a loop.

### Behaves like Rakudo

- **RakuLaws.** [RakuLaws](https://github.com/ash/RakuLaws) states Roast's tests as
  laws and tries each on many generated values. More than seventy
  commits of this release come from laws that Raku++ broke. Among the results:
  - *Objects*: built class by class from the root, so a default sees what a
    parent's `TWEAK` did (9142b125); defaults are type-checked as assignments
    (ec379f73); every walk over the parents goes in `.^mro` order (b27c7ea5);
    one attribute from two roles is a conflict (2c15ba6f).
  - *Containers*: a bind gives the name the container, and `=:=` compares
    containers (53ee1c1d, 39b0c0fa); `AT-POS`, `DELETE-KEY` and the like
    answer as the subscripts do (469de4f1); a `$` parameter is read-only
    however its value came (dcdaa7c3).
  - *`state` and `once`* belong to the block they are written in and start again
    when it is entered anew (8c057b3f).
  - *Numbers*: a Rat past 64 bits stays a Rat (efb98f2e); `...` steps exactly
    between big Ints (e4b8015a); a range's ends may lie past int64 (4104f98a,
    96329219, #349); a Complex off the real line dies when made a Num, an Int
    or a Rat (060a310b).
  - *Ranges of words* of one length run over each position under 6.d
    (a0afda31): `"aa".."ba"` is `aa ba`, not 27 words.
  - *Types*: a native type sits under its boxed type (5e940a98), a block is no
    Routine (a958a220), a regex is a Method (13bcc1da), an instance of Mu is no
    Any (7f81538f), `Set[Str]` is its own type (c780dfda).
  - *Failures and warnings*: a Failure used as a number throws, or is NaN
    once handled (1f3e9f1d); type objects and Nil warn when made a string or a
    number (ff5faff4, 09f13210); built-in exceptions carry the attributes
    Rakudo gives them (441d3df1).
  - *Regexes*: a variable's text is one atom, so `/$t+/` repeats all of it
    (19b45e40); an empty group and an unknown backslash are refused when
    compiling (6b31c780, 673980bf); `.comb`, `.subst` and `.split` read a
    regex as `~~` does (da57ce52, 5efdabb0).
  - *Dates*: weekdays before year 1 (9e5a798e), and `eqv` on two DateTimes
    compares the moment (309ddcce).
  - *Supplies*: `sort`, `max`, `rotor`, `head` and the other combinators work the
    same on a live Supply as on one made from a list (48278656).
  - *Text and source*: quotes and small lexical forms (09136bff), `wordcase`
    and `fc` (6b065357), `\c[0x41]` (603e1241), declarator comments
    (e28eecac), file handles that keep to their direction (0e94bd37).

- **Roast's four newer files pass**: tests added since `cf28a323c` ask that
  interpolation use the `infix:<~>` in scope (df8c742f), that a defined scalar
  be its own element 0 (c615127b), that a `uint8` attribute wrap (ff80dc1f)
  and that `.resolve` fold `..` past a missing directory (7f8b1e7e).

- **Multi dispatch**: a tie goes to the candidate that takes exactly the
  arguments passed (015aa00c), and `UInt` or a subset ranks as the type it
  refines (0d963f8c). Math::Regressionizer and Data::Reshapers met these.

- **Modules**: `require` finds the modules the engine answers itself (88792daa)
  and does not run `sub EXPORT` (928faad5) (#361); an imported operator or
  constant is known however its declaration is written (79130f39, fda0fed9)
  (#359, #368).

- **An object's own methods are asked**: its `sink` wherever it is thrown away
  (71e3c6e6) (#337), its `Bool` and `CALL-ME` by Test (ab495545) (#370), its
  `iterator` by the list methods (982ae380) (#341), its `READ` by `slurp(:bin)`
  (6889fa92) (#373), and `FALLBACK` for every method of a class that
  `is Mu` (c327d2f9) (#371).

- **Processes**: `$proc.ready` is a Promise that waits for the start (73d8f992),
  and a child stream's `native-descriptor` is its pipe (a7618dc3) (#331,
  #372).

- **Syntax**: a program's own `postcircumfix:<{ }>` (92a71f3d) (#369); `when` in
  parentheses (bd4c1d08) (#325); `[Z,]` and `[X,]` (25ce877a) (#366); `Ro`, `Zo` and
  `Xo` (c9daa2fd) (#353); an enum over a reversed cross (feb3a600) (#318); a
  Match unpacked in a signature (8d85e1dd) (#322); constants inside `"{ … }"`
  (fda87502) (#332); a kebab-case array in a regex (f5ce8c09) (#362), which
  Cro::HTTP needs; a grammar's `self` in its code blocks (10d472ba) (#317).

- **Math::Matrix and Chemistry::Stoichiometry install** (#320): Math::Matrix did
  not load, and seven of its eleven test files failed once it did. Five things
  were behind it, each fixed for its whole family (`t/siblings/families/`):
  - a private method stubbed in a role (`method !clone-rows {…}`) is no
    requirement on the class, which another role may satisfy
    (`private-stub-in-role`);
  - a named argument after a reduce is not an operand:
    `[+] (@d.flat), is-zero => False` (`reduce-named-arguments`);
  - an object that has its own `.list` is seen through it: `|$m`, `@$m`,
    `%$m`, `for @$m`, and the list methods of Any (`$m.elems`, `.map`, `.sum`,
    `.join`), as Rakudo writes them over `self.list` (`object-list-view`);
  - a Range bound to an `@` name stays that Range: a named `:@rows` given
    `1..*`, `my @r := 1..*`, a Range held in a `$`
    (`range-bound-to-array-name`);
  - a routine's name takes a spaced prefix as its argument's:
    `ok - $matrix ~~ …`, `abs - $v`, `sqrt + '16'`, for the setting's routines,
    Test's, a used module's subs and a `&name` (`routine-then-spaced-prefix`).

- **A CStruct with a `submethod BUILD` sets its own fields**: the named
  arguments of `.new` go to BUILD and are no longer stored into the fields
  first, as for any class. `S.new(n => 5)` with an empty BUILD leaves `n` at 0.

- **A module's own bindings and structs, as Selkie and Notcurses::Native
  use them**:
  - `long`, `size_t`, `bool` and C's other integer names are Ints, and say
    their width.
  - `sub f(CArray[uint8] $x)` takes the type object `CArray[uint8]`.
  - A NULL read from an array of pointers is the undefined element type, and
    a `CArray[Pointer]` view answers Pointers.
  - `$attr.set_value($struct, 5)` writes the struct's memory.
  - `&c-sub.does(NativeCall::Native)` is True for a native routine.
  - `class S is repr('CStruct') { ... }` may be declared ahead of its body.
  - `nqp::base_I` works.
- **`"$Foo::x"` in a string reads the package's variable**, `.clone(a =>
  $array)` on an `@` attribute takes the array's elements,
  `.^find_private_method` answers, `Distro.new(:name<x>)` builds a stand-in
  platform, and an `END` sees every name its block declares.
- **Test writes to the process's own handles**: a `$*OUT` replaced in a
  module's INIT hid every test line.

### Platforms and packaging

- **The macOS download compiles loops under `--cnp`**: it is a universal
  binary, and the build made no snippet table for one, so `--cnp` ran
  interpreted there. It carries a table for each architecture now, and `-V`
  names the one in use (`Cnp     copy-and-patch stencils for arm64`, or
  `for x86_64` on an Intel Mac or under Rosetta). Checked on a universal
  build made with the release job's configure line: `t/jit/run.raku` on the
  arm64 slice, 1,828 programs agree with the interpreter and none differ,
  42 of 42 tier-up cases enter a kernel; on the x86_64 slice under Rosetta,
  the 46 case programs agree and 42 of 42 enter.

- **The Linux x86-64 build carries a snippet table**, which it could not
  make: the compiled snippets held a jump table in `.rodata`, and with older
  Clangs a 16-byte constant for a Num's negation. `-fno-jump-tables` and a
  negation done on the bit pattern leave an object of code alone. The table
  is still refused at startup, as before, until the gate has passed on Linux
  x86-64 in CI; `RAKUPP_CNP_X86=1` uses it.

- **CI checks the tier-up**: the release job fails on macOS and both Linux
  architectures when the binary has no snippet table, and runs the tier-up's
  cases against the interpreter (`t/jit/run.raku --quick`), on macOS for
  both slices. The whole corpus runs too and reports without failing the
  build. On Linux x86-64 the cases run with `RAKUPP_CNP_X86=1` and report
  only; that run is what lifting the refusal waits for. The gate's ten
  known differences, none of them the tier-up's, are named skips, so it
  exits 0 when the tier-up agrees.

- **The Nix commands in the install guide work without a flake.lock** (cf27f8bd)
  (#321).
- **A 32-bit build compiles again** (685351c3), Raku.js included.
- **A push runs Roast; the full build runs every night** (7044af43), and by hand
  before a tag.

### Removed

- **`--jit` is gone**, with `--jit-info` and `--jit-clean`: the tier-up
  backend that emitted a hot loop as C++, ran the machine's compiler in the
  background and kept the kernel in a cache. `--cnp` compiles the same loops
  from snippets carried in the binary, with no compiler and no cache, and is
  the one tier-up there is now. Both were opt-in and marked work in progress.

  ```
  $ rakupp --jit prog.raku
  --jit was removed: --cnp compiles hot loops, with no C++ compiler and no
  cache. What --jit kept under ~/.cache/rakupp/jit can be deleted
  $ echo $?
  4
  ```

  Gone with it: `RAKUPP_JIT_THRESHOLD`, `RAKUPP_JIT_VERBOSE` and
  `RAKUPP_JIT_DIR` (`--cnp=threshold=N` and `--cnp=verbose` are the spec
  words), the `--tier=jit` lane of `t/siblings/run.raku`, and on Linux the
  export of the whole `rakupp` namespace from the executable, which a loaded
  kernel resolved against; the `rk_*` extension ABI is still exported.
  `--sandbox` takes `--cnp`, where it refused `--jit` for writing files.
  `t/jit/run.raku` has one lane, `--cnp=threshold=0`. On a build with no
  stencil table in use (Linux x86-64, Windows and OpenBSD releases
  today) `--cnp` runs interpreted, and there is no tier-up there until
  CNP-PLAN's P5.

### Tools

- **Three grammar kernels in `tools/run-bench.raku`**: `grammar-raw` (JSON, no
  actions), `grammar-actions` (JSON into data) and `grammar-lines` (5,000 short
  parses). No row ran a grammar before. `RAKUPP_GRAMMAR_FAST=0` in the
  environment times the interpreter's matcher, and the TSV header records it.
  Interpreted, default matcher against compiled: 115.8 → 18.6 ms,
  108.4 → 62.8 ms, 131.5 → 49.6 ms.

- **`rakupp --seal-report` says whether a program is sealed** (b48792f8): whether
  anything in it can change what a name means once it is parsed (`EVAL`, a
  wrapped routine, a symbol named at run time), and what the engine may settle
  early if not. It parses and prints; it does not run the program. Of 913
  programs in raku-corpus, 900 are sealed.

- **`tools/walk-guard.raku`** (6ab8a81c) holds the instruction counts of ordinary
  code, as `tools/perf-guard.raku` holds the kernels' times, and
  **`tools/kernel-report.raku`** (bc99c550) says which loops of a program a
  kernel took and why it declined the rest.

### Left open

- An imported routine is still visible to modules loaded after it, and a
  declaration beside an import of the same name is not refused.
- With `--exe -O`, a Num passed to an untyped parameter in a nested loop costs
  1.3 times the instructions it did, and `arraypush` under `--exe` peaks at
  33 MB where v5.12.0's took 14.
- Where a compiled answer still differs from the interpreter's, or either
  from Rakudo's, the known cases are listed in `t/siblings/known.txt` and
  `known-exe.txt`.

## v5.12.0 (2026-12-09) — dependency trees, exact or fast Rats, big factorials, and lists read as they go

Everything on `main` since v5.11.0: 317 commits in sixteen days, with work on
39 reported issues. `rakupp deps` and `rakupp info` describe a module before
or after it is installed. `--rat` runs a numeric program on Nums or keeps it
exact. `[*] 1..1_000_000` takes 0.12 s. `map`, `grep` and the views over them
run as their result is read, as in Rakudo. Release archives now also come
under names that carry the version.

Roast: **all 1,425 files** of `spectest.data`, **221,034 of 221,034**
declared tests and **219,395 of 219,395** with skip and todo left out, in one
run on 6a1dd90f at Roast `cf28a323c`, the revision v5.11.0 was measured on,
with the same file list (docs/status/roast-lists/v5.12.0.list). On Roast
`f0516eb8a` (2026-11-27) 1,421 files pass. The other four, 6 tests in all,
fail on tests added since, and v5.11.0 fails them too:
`S06-operator-overloading/infix.t`, `S09-multidim/XX-POS-on-undimensioned.t`,
`S12-attributes/clone.t` and `S32-io/io-path-unix.t`. The local suite: **all
2,519 checks** on 6a1dd90f.

**Not run** for this release: the performance gate, the module battery, the
conformance and ecosystem sweeps, the compiler and slim differentials beyond
what CI and t/run.raku run, t/exe/parity.raku, ASan and a second toolchain.

### New

- **`--rat-roundtrip` makes `Num.Rat` exact** (0d134015): the default epsilon
  is an absolute 1e-6, as in Rakudo, so `1e-6.Rat` is 0. With
  `rakupp --rat-roundtrip=on` (saved) or `RAKUPP_RAT_ROUNDTRIP=1` (one run),
  `.Rat` and `.FatRat` give the simplest fraction that converts back to the
  same Num. Off by default.

- **A compiled grammar matcher, behind `RAKUPP_GRAMMAR_FAST=1`** (a173a6d8
  and the commits after it): off by default and still in progress. A raw
  parse of a 201 KB JSON file went from 322 to 28 ms when it landed. What it
  cannot take runs through the ordinary matcher.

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

- **Factorials and big Int products** (80fd4ca1, af2bf7b6, b12f0275,
  0a281f53): `[*] 1..1_000_000` takes 0.12 s; 5.3 s was the time before
  big Ints were multiplied by number-theoretic transform. An Int range is
  multiplied as a balanced tree, a factorial by prime swing, and large
  products use spare cores (`RAKUPP_PARALLEL=0` keeps them on one).

- **Grammar actions** (3844691b): reading `$/` and turning a matched string
  into a number cost less. Measured with the compiled matcher on, a JSON
  parse with actions takes 8% to 25% less time.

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

- **No `whenever` body runs once its react is done** (6a1dd90f): with two
  channels in one react, a reader waiting its turn ran its body after the
  other's `done`, beside the next react's bodies. `@r[$_]++` there lost a
  count about once in 100 runs, and a heavier loop sometimes crashed; v5.11.0
  does both. A value no body saw now stays in its channel. The bodies of
  `Promise.in` and `Supply.interval` also wait their turn, as in Rakudo, and a
  react inside a timer's body, which hung, ends. Still open: a body fed by a
  Supplier or a supply block can run beside another.

- **An assignment answers its container** (069b126c, 1b659767):
  `my $n = 1; say ($n += 2) * ($n += 2)` said 15 and says 25, as in Rakudo;
  lists, arguments and reductions read the container the same way,
  interpreted and compiled.

- **A finite `xx` is not lazy** (ad565602): `my @c = 'a' xx 100_000_000;
  @c = @c.unique; say @c.elems` died "Cannot elems a lazy list". Under
  `--exe` a huge `xx` is generated as it is read instead of built whole.

- **Versions, Dates and `$*KERNEL` inside a list or hash print properly**
  (d6b52331): `(v1.2,).raku` was `("1.2",)`. A Version, IO::Path or Buf used
  as a Pair's key keeps its type.

- **The C API reads a lazy map or grep whole** (6d66b184): a host calling a
  Raku sub that returns one got an empty list.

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

- **EVAL on several threads at once** (f5507106) could free the program's
  `$=pod` twice and abort.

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

- **`$*KERNEL`, `$*DISTRO` and `$*VM` refuse methods they do not have**
  (0fef8e51, f8666104, #279): any name at all answered `darwin`, so a typo
  went unnoticed. `.raku`, `.WHAT` and `.can` answer as in Rakudo.

- **A bare `require Foo` imports nothing** (26ec71cf, #291); `require Foo
  <&foo>` still does.

- **Writing through `OUR::` creates the package variable** (fffc225d, #274):
  `package P { @OUR::B.push(5) }` died X::Undeclared.

- **Path methods on an undefined value are missing methods** (e6278cea,
  #275): `Any.add('x')` was the path `/x`.

- **Longest-token matching ends at `<:L>` and at a grammar's own `ws`**
  (78dddf6e), as Rakudo's does.

- **`--bundle`: a slang module loads without a `$*LANG` warning**
  (66446a96, #311): a bundled program using Text::CSV printed "Module
  Slang::Tuxic EXPORT failed: Dynamic variable $*LANG not found" twice on
  every run.

- **A built-in role named first in `does` is composed, not a parent** (5f7b4bd1,
  ff431446, #293): `class C does Associative { method new(*%a) { nextwith(h => %a) } }` died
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

## v5.11.0 (2026-11-23) — `--exe` compiles nested classes and allomorphs natively, `is export` names are JavaScript globals, and `Duration(120)`

Everything on `main` since v5.10.0: 14 commits in four days. `--exe`
compiles a class declared inside a routine or block, allomorph literals and
seven more constructs, and gives the interpreter's answer in more than a
dozen places where it gave another: 577 of Roast's 1,425 files compile natively, against 545. A
`my class` no longer takes a global type's name for good. `--target=js`
makes a program's `is export` names globals and its `--module` output loads
in a browser. `Duration(120)`, `Blob(1, 2)` and the other built-in coercer
calls work (#276).

Roast: **all 1,425 files** of `spectest.data`, **221,034 of 221,034**
declared tests and **219,395 of 219,395** with skip and todo left out, on
07905d50, with the same file list as v5.10.0's
(docs/status/roast-lists/v5.11.0.list). Roast is `cf28a323c`, v5.7.0's. The
local suite: **all 2,393 checks** on 07905d50.

**Not run** for this release: the performance gate and perf graphs, the
module battery, the conformance sweep, the ecosystem sweep, the compiler and
slim differentials beyond what CI runs, t/exe/parity.raku, ASan, Linux, the
JS build beyond t/run.raku's section, and a second toolchain.

### New

- **`--target=js`: a program's `is export` names are globals, and
  `--module` output loads in a browser** (631e88bc). A `--standalone` file is
  a plain script and cannot export, so `sub duct($lang, $token) is export`
  left a page's own `<script>` nothing to call. Its `is export` subs, classes
  and enums are now set on `globalThis` once its mainline has run, before
  MAIN. Under Node or Bun, such a program loaded by another script (`require`
  of the `--standalone` file, `import` of the ES-module one) no longer exits
  when its mainline ends. The ES-module runtime's `import { createRequire }
  from 'module'`, a bare specifier no browser resolves, failed the whole
  module graph; it is now a dynamic `import('node:module')` taken only under
  Node or Bun. docs/guide/JS.md's "In a browser" has the example, and why a
  page sees no globals without `--standalone` (c4be7e13).

- `--exe` compiles seven more constructs where it bundled the program: a
  class whose parent is `Exception`, `Cool`, `Numeric`, `Real`, `Stringy` or
  an `X::` type; a block or routine whose last statement is a plain
  declaration (`lives-ok { my $x = f() }`); a plain declaration as a
  `while`, `if` or `given` condition; `my @a := …` of a value nothing else
  holds, with the interpreter's own checks (bindPositional, now one function
  both engines call); `\(…)` of values; and sigilless names (`my \x`,
  `sub f(\x)`, `-> \c`). Still refused: a sigilless slurpy or capture
  parameter, a `constant` inside a routine, a slip into an `@` parameter, a
  type declared in a class body, and `.candidates`/`.cando`/`.signature` of
  a multi sub.
- `--exe` compiles a class or grammar declared inside a routine or block
  when that changes nothing a program can see (codegen/NestedClass.cpp): it
  was the first blocker of 92 Roast files, a test block's `class Dog {}` the
  commonest; 13 of them now compile natively, and the note says why a class
  stays (a role, an anonymous class, a name the code around it declares, …).
  With the allomorph literals below, 577 of the 1,425 Roast files compile
  natively, against 545 (V6-PLAN number 4: 40%).
- `--exe` compiles an allomorph literal (`<42>`, `<1.5>`, the numeric words
  of `< … >`): it was the first construct to bundle in 42 of the Roast files
  that do not compile natively, and 19 of those now compile natively (16 give
  the interpreter's TAP; the other three, main-usage.t and argfiles.t, spawn
  `$*EXECUTABLE`, which a compiled binary refuses, the same as when they were
  bundled). The fallback note names every construct in words; it said
  "an unsupported construct (NK 24)" for an allomorph literal, and the same
  "NK" form for `redo` and a subset declaration.

### Fixed: silent wrong answers

- Compiled by `--exe`, more answers that differed from the interpreter's,
  in top-level programs too: a sub checked no argument count
  (`sub f($a, $b) {…}; f($one)` ran with `$b` unbound; now the interpreter's
  X::TypeCheck::Argument, or X::Signature::ArityMismatch through a slip or a
  `&f` variable); one `$!` served the whole binary, so a `try` in a sub
  rewrote its caller's; `-> Rat $_ { $_ * 2 }` read the outer topic;
  `$buf."$write"(…)` wrote a copy; `&f.arity` counted a parameter with a
  default; `my $x := 1, 2` itemized the list; and a block whose value is a
  variable's (`{ $p }`, `{ if 1 { $p } }`, `return $p`, an `is raw` tail)
  had it sunk by the statement that called it, so a Failure detonated.
- Compiled by `--exe`, each of these answered differently from the
  interpreter, in top-level programs too (found as the files above became
  native): `$x ~~ EXPR` evaluated EXPR with the outer `$_`; `say @objects`
  ignored a class's own `gist`; `@a[lazy ^N]` gave N elements where it ends
  with the array; `5 ~~ *` was not a WhateverCode, nor `*.&{ … }`; a
  computed `self."!$n"()` called the private method; and `has Cursor $.c`
  refused a Match. A `.&` chain on a `*` (`*.uc.&{ … }.flip`) is refused
  rather than compiled wrongly.

- A Num literal compiled by `--exe` keeps its sign: `-0e0` was written into
  the C++ as the Int `-0`, so `val(<-0e0>)` was +0, and the real part of
  `<-0-0i>` lost its sign too (S32-num/negative-zero.t, 4 tests, once it
  compiled natively). `Inf` and `NaN` were written as `inf` and `nan`, which
  is not C++.

- A `my class` (or `my role`) declared in a routine or block no longer takes
  the name from a global type of the same name for good: once
  `sub f { my class Point {} }` had run, `Point` named f's class everywhere
  and the program's own `class Point` could not be reached. The type
  registry holds one type per name; the shadowed one is now put back when the
  declaring scope leaves, with its `temp`s, whether it returned or died, and
  in order through recursion and nested scopes (registerDeclaredType). A type
  declared directly in an EVAL keeps the name, as it did.
  t/regression/my-class-shadow.raku, which Rakudo 2026.09 passes too.

### Behaves like Rakudo

- **`Duration(120)` and the other built-in coercer calls** (9bcdc9e1, #276).
  `T(x)` on a built-in type ran `x.T`, and no value has a `.Duration`, so
  `Duration(120)` died with "No such method 'Duration' for invocant of type
  'Int'"; so did `Blob(1, 2)`, `Buf(…)`, `buf8(…)` and the other native-width
  names, `Range(1..3)` and `IO::Path("x")`. A Duration is built from the
  value's Real (`Duration("3.5")`), a Blob or Buf from the elements, keeping
  a parameterized type's width (`Blob[uint16](1, 2)`); a `Duration()` or
  `Blob()` parameter and a type held in a variable (`$t(5)`) coerce too; a
  value already of the type is itself; and one with no route says
  "Impossible coercion from 'Str' into 'Range'", as Rakudo does.
  `t/regression/issue276-builtin-coercer-calls.raku`.

### Tools

- t/run.raku's `--target=js` section builds the `--standalone` program a
  Node script `require`s as `g.cjs` (95a3d82f): the directory's package.json
  says `"type": "module"`, and real node loads a `.js` there as an ES module
  even through `require`. Bun did not, which is why it passed locally; CI's
  Linux and macOS legs failed on it.
- Codegen.cpp's three routine scans move to codegen/RoutineScan.cpp,
  unchanged (f88208c4).

### Left open

- A closure or method that outlives the routine which declared a shadowing
  `my class` finds the outer type under that name, where Rakudo finds the
  routine's own; and a method of the outer class, called while the routine
  runs, finds the routine's class. Both follow from one registry entry per
  name.
- What the `--exe` fixes above cost per call, measured natively against the
  build before them (alternating order, 15 rounds, instructions retired
  agreeing): a sub that contains `try`, `CATCH` or `$!` looks `$!` up once
  more to keep its caller's, ~11 ns a call (+27% on a 2M-call loop of
  `sub safe($x) { try {…}; $x + 1 }`; it was +44% with two lookups, before
  the guard kept the slot it found); the argument-count check, now inline
  (rtArityCheck, its error out of line in rtArityFail), ~20 instructions on
  a call through the boxed entry (+2-4% on 3M calls); and a block whose value
  is a variable's copies it to mark it contained, ~40 instructions (+6% on
  3M calls of `-> $x { my $p = $x + 1; $p }`). tools/bench is unchanged
  natively (fib, objects, sortby, multiwhere, strcat, regex, rats, arrayops
  within ±4% either way) and perf-guard's interpreter kernels alike, its
  red junctionwide the same on the build before.

## v5.10.0 (2026-11-19) — objects in a loop kernel, and objects and `where` multis at Rakudo's steady-state time

Everything on `main` since v5.9.0: 16 commits in two days, most of them for
V6-PLAN's number 1, the steady-state cost of objects and `where` multis
(docs/dev/plans/V6-PLAN.md). A loop that makes, reads and changes objects of
a plain class now runs in the loop kernel with each attribute in a frame
slot: `tools/bench/objects-steady.raku` takes 23 ms where v5.9.0 took 1.42 s
and Rakudo 2026.09 takes 0.91 s. Outside a kernel, seven changes to method
calls, attribute reads, construction and `where` bring `objects-steady` and
`multiwhere-steady` to 0.84× and 1.00× of Rakudo's time. `--exe` compiles an
EVAL of a literal natively.

Roast: **all 1,425 files** of `spectest.data`, **221,034 of 221,034**
declared tests and **219,395 of 219,395** with skip and todo left out, on
8ee0378b, with the same file list as v5.9.0's
(docs/status/roast-lists/v5.10.0.list). Roast is `cf28a323c`, v5.7.0's. The
local suite: **all 2,382 checks** on 8ee0378b.

Performance: no perf-guard kernel does more work than v5.9.0. Measured as
instructions retired for each kernel, this release against v5.9.0's released
macOS archive (arm64 slice), every kernel printing the same output: `method`
−96%, `multiwhere` −42%, `multimeth` −29%, `privmeth` −27%, `attrread`
−25%, `objnew` −20%, `multidecline` −10%, `strscan` −8%, `loadtime` −4%,
`junction` +0.8%, `regexloop` +0.05%, the rest 0.5–3.7% fewer. perf-guard's
`--check` is inconclusive on `junctionwide` (23.1 ms, its runs spread 8.7%)
against its baseline, the M3's of v5.2.0 (19.5 ms), as it was at v5.9.0; the
baseline was not re-recorded. run-optbench: the interpreter, `--exe`,
`--exe -O` and Rakudo agree on every program.

**Not run** for this release: the module battery, the conformance sweep, the
ecosystem sweep, the compiler and slim differentials beyond what CI runs,
t/exe/parity.raku, ASan, Linux, the JS build and a second toolchain.

### Faster

- **A loop holds the objects it makes and never lets out as slots**
  ([OBJECT-KERNEL-PLAN.md](docs/dev/plans/OBJECT-KERNEL-PLAN.md) phases 1 to 5 and 7).
  `my $p = Point.new(x => A, y => B)` in a loop a kernel runs made an object
  an iteration, 6,570 instructions each, and any class name kept the loop out
  of a kernel. For a class whose `.new` is the plain fill, the loop kernel now
  keeps each attribute in a frame slot, reads `$p.x` as the slot and compiles
  a one-expression method in place, objects passed to it and made by it
  included; an object used any other way keeps the loop interpreted. An
  object made before the loop and only read in it (phase 2) has its
  attributes copied into slots at each entry: `$acc += $p.len2` 5,181 → 123
  instructions an iteration. Such a `my` may be assigned another object of
  its class (`$p = $p.shift(1)`), `?? !!` may choose between two, and a
  method's body may be statements — `my`, `if`, `return` — when every end
  answers one kind of value (phase 3): a loop of a conditional assignment,
  a `clamp` with an early `return` and a `norm1` of two `my`s, 31.82G → 1.01G
  instructions for 1M iterations (1.32 → 0.04 s; Rakudo 2026.09 1.16 s).
  A variable made before the loop may be given a fresh object of its class
  in it (`$p = $p.step`, phase 5): the object is made once, from the slots,
  when the loop ends — 1M such steps 12.72G → 0.44G instructions (0.51 →
  0.01 s; Rakudo 0.62 s). And an object may leave the loop — `@a.push($p)`,
  `@a.push(P.new(…))`, `$outside = $named`: it is made where it is pushed, or
  where its name is declared, by the plain fill with no `.new` call; 1M
  `@a.push(P.new(…).shift(1))` 15.16G → 2.10G instructions (0.69 → 0.13 s;
  Rakudo 1.08 s). An attribute typed `Int`, `Num`, `Str` or `Bool` no longer
  keeps a class out (phase 7): the plain fill takes an argument that is
  exactly of that type and leaves every other one, with its check and its
  error, to the general construction — so a plain `.new` of such a class is
  faster outside a kernel too. `objects-steady` with `has Int $.x`: 24.82G →
  19.12G instructions with kernels off, 0.59G with them on (1.04 → 0.05 s;
  Rakudo 0.97 s). And an attribute may be written (phase 4): `$!n = …`,
  `$!n++`, `$!n += …` in a method and `$p.n = …` through an `is rw` accessor
  are stores to the slot, for an object only one name holds; an object made
  before the loop gets its attributes back when the loop ends. 1M
  `$a.add($i % 100).add(1)` on an accumulator: 16.72G → 0.46G instructions
  (0.66 → 0.02 s; Rakudo 1.03 s).
  `objects-steady` 770 → 23 ms (19.30G → 0.55G instructions; Rakudo 2026.09
  907 ms), `objects` 82 → 6.6 ms (Rakudo 197), best of six on the M4 at a load
  of 3; `multiwhere-steady`, `fib` and `loopsum` unchanged.
  `t/regression/object-kernel.raku`.
- **`--exe` compiles an EVAL of a literal natively** (0444d23b). Every EVAL
  sent its program to the bundling fallback, since the evaluated code cannot
  see a native program's variables and routines; it was the first construct
  to bundle in 265 of Roast's 1,425 files. Now only an EVAL that could ask for
  one of them refuses — code that is not a literal, reads the program's
  names, may use its operators, reads `$!`, `OUTER::` or a package-qualified
  name, or would raise an error whose wording depends on the scope — and
  `$v.raku.EVAL` round trips compile too. The note names the line and the
  reason. Roast files compiled natively: 525 → 545 of 1,425, each of the 20
  giving the interpreter's results. `t/regression/exe-eval-literal-native.raku`,
  `exe-eval-reads-program.raku`.

- **Objects and `where` multis at steady state, at or under Rakudo's time**
  (fb3f9db0 to 3b004277; V6-PLAN number 1). `tools/bench/objects-steady.raku`
  1.42 → 0.77 s against Rakudo 2026.09's 0.91 (1.56× → 0.84×; 33.07G →
  19.29G instructions retired) and `multiwhere-steady.raku` 1.33 → 0.81 s
  against 0.82 (1.64× → 1.00×; 33.45G → 20.89G), interleaved best of six at a
  load of 9–12. perf-guard against the tree before: `method` −32%, `attrread`
  −24%, `privmeth` −26%, `multimeth` −25%, `multiwhere` −43%, `objnew` −22%,
  every other kernel within the run's spread. Seven changes:
  - `my $x = <method call>` takes the declaration lane (fb3f9db0): the
    declaration alone was about 4,100 instructions.
    `t/regression/decl-call-lane.raku`.
  - A hash's entry chunks come from the slab pool (43a88ae2): a malloc and a
    free fewer for every object and small hash. `hash-chunk-slab.raku`.
  - A plain class's default construction is planned once (d190a0b6):
    `Point.new(x => 3, y => 4)` 6.97k → 5.03k instructions.
    `plain-class-new-fill.raku`.
  - `$!x` and `$.x` are read by what the node has learned of the class
    (664e8acf): about 700 instructions a read before. `attr-read-site.raku`.
  - `$obj.name(…)` on a user object skips methodCall's ladder, by the same
    per-site cache (185b0182). `method-call-site.raku`.
  - A plain method takes a lean call lane, as a plain sub does, and a sub
    called from a method body takes its own again (185b3d2a).
    `plain-method-lane.raku`.
  - `where * > 0` of an Int is compared without calling it, on a multi
    candidate and on an only method (3b004277): `method m(Int $x where * > 0)`
    12.8k → 5.6k instructions a call. `where-int-compare.raku`.

### Fixed: silent wrong answers

- **A `for` loop's `$_` parameter is the topic under `--exe`** (f6a2ecb6):
  `for 1, 2, 3, 4 -> $_, $n { say .succ }` printed 1 1 compiled, where the
  interpreter and Rakudo print 2 4 — a loop with two or more parameters bound
  `$_` but read the outer topic. Roast's S32-io/io-special.t died on it once
  compiled natively. `t/regression/exe-for-topic-parameter-native.raku`.

### Also in this release

- **The HTML pages in the repository open as pages** (f936dca6, 8ee0378b)
  (#273). GitHub shows a committed `.html` file as its source, so the slide
  deck, the talking points and the eclipse, fourier and orbits showcase books
  could only be seen by downloading them. README.md, TALKS.md,
  presentation/README.md and the showcase READMEs link the deck and the
  talking points through htmlpreview.github.io, and the three books at
  raku.online/showcase/<name>/book/, which serves them as they are committed
  here.

### Left open

- The loop kernel does not notice a `sink` method that `augment` gives a
  class after a loop that drops that class's objects was compiled (4ae87480).
- `my class Point` declared in a routine replaces a global `class Point`
  once the routine has run. Found while writing the object kernel and not
  touched.

## v5.9.0 (2026-11-17) — a Raku program on a BBC micro:bit, JSON Lines, and Rakudo's issue tracker run under both engines

Everything on `main` since v5.8.0: 186 commits in five days. All 3,222
rakudo/rakudo issues were classified and the code from 2,017 of them run
under Rakudo 2026.09 and Raku++ (docs/dev/findings/RAKUDO-ISSUES-2026-11.md; nothing
was posted to the tracker). Twelve batches of fixes followed
(docs/dev/plans/RAKUDO-ISSUES-PLAN.md): of the 1,777 snippets whose answer
can be compared, 1,264 gave Rakudo's answer before the first batch and
1,368 after the twelfth. Beside
them: `--target=microbit` puts a Raku program on a BBC micro:bit V2;
JSON::Native reads and writes JSON Lines in one C++ pass; a drained Seq and
the file and process readers keep a window instead of everything read; and
the seventeen findings of a Codex review of `src/` and Raku.js are fixed.

Roast: **all 1,425 files** of `spectest.data`, **221,034 of 221,034**
declared tests and **219,395 of 219,395** with skip and todo left out, in
three runs alike on 2dfa37bf, and again on 8378f148 and a3a0fb5d after the
two performance fixes below, every run with the same file list as v5.7.0's
(docs/status/roast-lists/v5.9.0.list). Roast is `cf28a323c`, v5.7.0's. The
local suite: **all 2,366 checks** on 2dfa37bf and on 8378f148, and all 2,367
with the installer fix of issue #272, which touches no code Roast runs.

Performance: no kernel does more than 2.8% more work than v5.8.0. perf-guard
found two regressions, and both are fixed. `privmeth` was 6.2% slower than
v5.8.0, from the private-call fix for rakudo#2663 (91033936), whose test sat
at the top of every method call; it is now made where a user object's own
methods are looked up (8378f148), and `privmeth` is 2.6% more instructions
than v5.8.0. `junctionwide` had been 28% more work since v5.8.0 (e99c5e25,
bisected), because a junction matcher smartmatched every eigenstate the slow
way; two plain scalars take the fast lane again (a3a0fb5d), and it runs in
22 ms, as v5.7.0 did, where v5.8.0 took 30. Measured as instructions retired
for each perf-guard kernel, the release against a local build of v5.8.0:
`junctionwide` −22%, `junction` −4.4%, `substrloop` +2.8%, `privmeth` +2.6%,
the method and dispatch kernels +1–2%, the rest within ±0.2%. The
wall-clock times on this Apple M4 spread up to 20% between runs of one build,
so they are not quoted. perf-guard's `--check` still fails on `junctionwide`
(22.4 ms) against its baseline, which is the M3's of v5.2.0 (19.5 ms) and
which v5.7.0 does not meet on this machine either; `--record` refuses here,
because the runs spread past the 5% tolerance, so the baseline was not
re-recorded.

**The whole-ecosystem sweep ran** on this release's commit (a1404917), the
first since v5.0.0: **1,182 of 2,584** distributions pass their own test
suites, where v5.0.0 passed 1,019 of 2,547. That is 198 conversions, 53
regressions and 18 passes among 38 new dists. About eleven of the regressions
are native libraries missing from the sweep machine's Homebrew. The other 42
fail under a v5.8.0 build too, so none is new in this release; they broke
between v5.0.0 and v5.8.0, and the clusters are listed in
[ECOSWEEP-2026-08.md](docs/dev/findings/ECOSWEEP-2026-08.md) (sitting eight).
Four DuckDB dists were left out: Alien::Libduckdb compiles DuckDB with ten
parallel jobs, more than a 120 s budget can hold. Every verdict is at
[raku.online/modules/ecosystem](https://raku.online/modules/ecosystem/).

**Not run** for this release: the module battery, the conformance sweep, the
compiler and slim differentials beyond what CI runs, and a second toolchain.

### New

- **JSON Lines: `from-jsonl` and `to-jsonl`** (00fd7af9, c6fc0096, bb96d037,
  b7b1d252, 2a2e4f9b, a901b708, a012e226) (issue #268). `use JSON::Native`
  and `use Data::Native <json>` hand them out beside `from-json` and
  `to-json`. `from-jsonl` takes a Blob or a Str, splits it as `.lines` does,
  skips blank lines and gives an Array (a List under `:immutable`); a refused
  line raises X::JSON::Native::Line with its number. `to-jsonl` ends every
  value with a newline. The engine reads a window of lines in one C++ pass,
  with no Str and no Raku frame per line; anything it does not cover goes
  whole to JSON::Native::Raku, the pure-Raku reference every path is tested
  against, which is now always the copy this rakupp bundles. On 125 MB of
  700,000 lines, `from-jsonl` takes 0.64 s against 1.40 s for the issue's
  Raku loop, and `to-jsonl` 0.85 s against 1.9 s for `map`/`join`. A compile
  searches the `rakulib/` beside the running rakupp, as the interpreter does.
  JSON::Native's interface version is 0.2.0 and Data::Native's 0.0.2, in step
  with the distributions. docs/internals/JSON.md has the contract.
  `t/regression/json-lines.raku` (41 checks, on Raku++ and on Rakudo) and
  `json-native-jsonl.raku`.
- **`--target=microbit`: a Raku program on a BBC micro:bit** (364ac7b2,
  MICROBIT-PLAN.md phase M0 with parts of M1; #226). The program becomes one
  C++ file for the micro:bit V2's own runtime, CODAL, whose build makes the
  `.hex` the board takes: the mainline runs in `main()` after `uBit.init()`,
  the top-level `loop { }` is a C loop there, and `use MicroBit` names the
  board by MicroPython's names spelt as Raku — `display.show`, `.scroll`,
  `.set-pixel`, `button-a.was-pressed`, `pin-logo.is-touched`,
  `accelerometer.x` and `.was-gesture('shake')`, `compass.heading`,
  `temperature`, `pin0` to `pin20`, `pause`, `randint`, and MicroPython's 64
  pictures as `Image.HEART`. `image` makes a picture while building, and the
  display's text is joined as the board runs from literals, integers and
  Bools. A program runs with no board: `rakupp prog.raku` on a simulated
  micro:bit (the serial port on stdout; each picture, text and pin on
  stderr; buttons, tilt, gestures and sensors from the environment, in real
  or virtual time), and `--target=microbit --sim` compiles the C++ against a
  simulated CODAL. t/microbit/run.raku holds ten programs to their goldens
  and each one's C++ to the interpreter byte for byte, with 21 refusals (45
  checks, ~7 s). It is the Arduino target's emitter, made the boards' shared
  one (25c5b064), with every Arduino sketch byte for byte what it was. A
  walkthrough of eight programs is examples/microbit/, beside a guide and a
  FAQ (3c0f0f43). Every gate program and example builds with CODAL into a
  `MICROBIT.hex`, with no warning from the program (`--codal=DIR`, gcc 7.2.1,
  the Arduino IDE's; cc4825e4). Two examples are for a real board:
  `pictures.raku` shows all 64 pictures with each name on the serial port,
  and `buttons.raku` is a counter on the LEDs (185fd7d7). A MicroBit stub
  module for other implementations stops a program at `use MicroBit` and
  says it needs Raku++ (6af3ac81). MICROBIT.md walks from the generated C++
  to the board (51f19567, f2b0bb57). See docs/guide/MICROBIT.md.

- **`.AST` of a grammar rule, and DEPARSE of it as Rakudo renders it**
  (657626c7) (rakudo#5479, #5978, #5991). It said "`.AST` does not yet build
  a view for a grammar rule", unless the rule's whole body was one quoted
  literal. The view now parses the rule's text into Rakudo's `Regex::`
  nodes: literals and quotes, character classes, anchors, groups and
  captures, named and look-around assertions, enumerated classes, `:my`,
  code blocks, modifiers, quantifiers with their backtrack suffixes and
  separators, and the four branchings. Anything else is refused by name.
  DEPARSE gives Rakudo 2026.09's text for 33 probe bodies. A `unit` package
  deparses as one, a package's parts come back in source order, and a
  rule's `#|`/`#=` docs are its WHY. `t/regression/rakuast-grammar-rule-view.raku`.
- **`nqp::time_n`** (a397987e): the seconds since the epoch as a Num, which
  GLib::Timeout reads; it died "Undefined routine 'nqp::time_n'".
  `t/regression/nqp-time-n.raku`.

- **`use Telemetry`** (fcc6d577) (rakudo#1513, #3844, #5144): Rakudo's core
  module for measuring a program, ported to plain Raku and carried by the
  binary. `T<max-rss>`, `snap`, `snapper`, `periods` and `report` give
  Rakudo's columns and report. It was "Could not find Telemetry".
  `t/regression/telemetry-module.raku`.
- **`use trace`** (3a3fc21e) (rakudo#5546): each statement is announced on
  $*ERR as it runs, numbered and placed as Rakudo announces it.
  `t/regression/use-trace-pragma.raku`.
- **`Routine.prec`, `.precedence`, `.associative`, `.thunky`, `.iffy`**
  (bec86076) (rakudo#4780): an operator's precedence properties, Rakudo's
  for the built-ins and as `is equiv`/`tighter`/`looser`/`assoc`/`prec`
  make them for a declared one. `t/regression/routine-prec.raku`.
- **`IO::Socket::Async.listen-path` and `.connect-path`** (9a6eeb85)
  (rakudo#5358, #5359): UNIX-domain sockets. On Linux the server end names
  no peer, as on macOS (e73e61ee).
  `t/regression/async-socket-unix-path.raku`.
- **IO::Socket::INET over IPv6** (a247fad2) (rakudo#1879): `:family(PF_INET6)`
  died "only PF_INET". `t/regression/socket-inet-ipv6.raku`.
- **The EnumHOW protocol** (2eafbb23) (rakudo#2165): `E.HOW.add_enum_value(E,
  key => value)`, `enum_values`, `enum_value_list`, `enum_from_value`.
  `t/regression/enum-how-add-enum-value.raku`.

### Faster

- **`Blob.decode` normalizes only what is not NFC already** (2dfa37bf), as a
  file read does. It ran the normalizer over every decode: 0.52 s of 0.59 s
  decoding a 36 MB JSON Lines file with non-ASCII throughout, changing
  nothing. The decode is 0.07 s, and `from-jsonl` of that file as a path or
  a Blob takes 0.41 s and 0.28 s where both took about 1 s. The BOM is still
  stripped, U+2126 still decodes as U+03A9, and malformed UTF-8 is still
  refused.
- **A drained Seq and a large file's text readers hold a window, not
  everything read** (477a7194, 9cc330f2) (issues #262, #263). A Seq drained by
  the one thing that holds it (`for gather {…}`, `for Seq.new($iterator)`,
  `Seq.new($iterator).iterator`, a lazy map or grep over one) drops what it
  has handed out: 2 million Hashes peaked at 540 MB, now 14 MB, flat as
  Rakudo. A Seq a variable still holds keeps every value. `.get`, `.lines`,
  `.getc` and `.readchars` on a file over 256 KiB read it a window at a time
  instead of decoding all of it into the handle: at 100 MB `.get` 634 → 14 MB
  and `.readchars` 3.9 GB → 22 MB (Rakudo 159 and 624). Such a handle seeks
  and tells by bytes, which also puts `.tell` right after a CR LF line.
  `t/regression/seq-drained-keeps-nothing.raku`,
  `t/regression/handle-text-window.raku`.
- **The other readers and producers keep nothing they have read either**
  (5ee977c9, 48c5ea64, 41e0b608) (issues #262, #263). `$path.lines`,
  `lines($path)`, `$path.words`, a handle's `.words`, `$fh.lines.map(…)` and
  `.grep(…)`, `$*IN.lines`, `lines()`, a child process's `.out.lines` and
  `$fh.Supply(:size)` read as they go: 20 MB of text cost 154 MB through
  `$path.lines` and 579 MB through `.Supply(:size)`, now under 25 MB. A `for`
  that ends with `last` over `1, 2 ... *`, a closure generator, `1 xx *`,
  `Seq.from-loop`, `.kv`, `.pairs`, `.keys`, `.skip`, `.flat`, `.rotor`,
  `.batch`, `Z` or `X` held every value (2 million Ints, about 70 MB) and now
  peaks near 10 MB. `for (^3).map({…})` runs the block as the loop reads, in
  Rakudo's order (`m0 b0 m1 b1 m2 b2`, not `m0 m1 m2 b0 b1 b2`): 4 million mapped Hashes
  1.2 GB → 13 MB, at the same speed. `t/regression/io-readers-stream.raku`,
  `t/regression/seq-producers-keep-nothing.raku`,
  `t/regression/for-over-range-map-streams.raku`.
- **A sequence whose generator outgrows a double, and big-Int addition**
  (02b24803) (rakudo#2844). `1, 1, * + * ... *` to 40k terms took 0.92 s,
  against Rakudo's 0.07. Each step numified the last element for a step the
  closure does not use, through the decimal string, and an Int past 1e315 is
  now ±Inf without one. BigInt addition carries with a compare and allocates
  once: 40k terms 0.03 s, and 200k Fibonacci steps in a loop 2.46 → 0.71 s
  (Rakudo 0.79). `t/regression/sequence-generator-over-huge-ints.raku`.
- **`my $ = …` and a ternary on the right of a declaration** (9e948ff3)
  (rakudo#1416). An anonymous `my $` missed the declaration lane and the loop
  kernel a named one takes. `for ^3_000_000 { my $ = 1 }` went from 0.48 s to
  0.003 s. `my $x = COND ?? A !! B` over variables and literals takes the
  lane: `my $ = $n ?? 1 !! Nil` 0.54 → 0.21 s (Rakudo 0.22).
  `t/regression/anonymous-my-and-ternary-on-declaration-lane.raku`.

### Fixed: silent wrong answers

- **`from-json` reads a path, not its name** (e52dc567) (issue #267).
  `from-json("doc.json".IO)` parsed the string `doc.json` and pointed its
  error at the `d`. The codec reads an IO::Path, and an IO::Handle to its
  end leaving it open, and so does `from-jsonl`; JSON::Native::Raku reads
  them too. `t/regression/json-native-reads-paths.raku`.
- **An `--aot` binary's trace shows no line from a stranger's file** (8f78649f)
  (#265). The excerpt under the origin frame was read by opening the script's
  name against the working directory, so a binary run beside another file of
  that name printed that file's line as its own (the reporter's was an
  executable: kilobytes of machine code as "line 729"). The binary carries the
  tree, not the text, and now shows no excerpt, as Rakudo shows none.
  `t/regression/aot-excerpt-not-from-cwd.raku`.
- **`-c` and `--lint` refuse an undeclared routine** (a9c5615f, 1a5145f1)
  (#264). `say "start"; no-such-routine(1)` passed `-c` with "Syntax OK" and
  exit 0, and `--lint` with "no issues found", and failed to compile when run.
  `-c` now makes the run's pre-run check and prints its report byte for byte,
  exit 1, as Rakudo's `-c` does; `--lint` gives one `undeclared-routine` error
  per routine on the line it is used at, with Rakudo's suggestions, and exits
  2; `--json` carries the same finding from both. `t/regression/check-mode-undeclared-routine.raku`.
- **A lazy Seq is read past its millionth element** (dbe463ff, 07e2372e).
  Every read of one stopped at 1,000,000 without a word: `(gather { take $_
  for ^1_500_000 }).elems` was 1000000, and `.sum`, `.grep`, `.join`, `my @a
  = gather …`, `1 ... 1_500_000`, `(^Inf).map(…)[1_500_000]` and a `for $fh.
  lines.map(…)` over a longer file lost the rest. A `for` over `(^Inf).map(…).
  grep(…)` ended by `last` ran 500000 times where it should run 1500000.
  Element N is read however far it is and an eager read a program asks for
  goes to the end; only all of a source that may not end stops at a million,
  and `.sum` or `.elems` of an endless grep now refuse as Rakudo's do. (The
  interpreter's own reads of a gather still running keep the million: dbe463ff
  had dropped it there too, and `flatmap` of an endless gather grew past 70 GB
  until 07e2372e.) `t/regression/lazy-seq-past-a-million.raku`.
- **`--mcp` and `--jupyter` read JSON numbers by JSON's grammar** (e374baff).
  `"id":1e+` was run as a request with id 1, `1.2.3` as 1.2, `-+5` as 0 and
  `1e999` as Inf; each is now a parse error. An unpaired surrogate escape
  (`"\ud800"`) came back as the bytes ED A0 80, which a strict UTF-8 client
  cannot decode; it is U+FFFD there and in `--lsp`, whose parser also turned
  `"\ud800A"` into U+2441. From the Codex review of 2026-11-14 (13, 14).
  `tools/mcp-smoke.raku`.
- **`--lsp` refuses a body that is not JSON** (222424a1). A message missing its
  closing brace was answered as an `initialize`, one with trailing junk as a
  `shutdown`, and a missing `:`, an unknown escape or a malformed number was
  read past. The server now parses with JsonLite, as `--mcp` and `--jupyter`
  do, and answers -32700 with a null id. From the Codex review of 2026-11-14
  (15). `t/regression/lsp-rejects-malformed-json.raku`.
- **`--target=js` handles answer as the interpreter's do** (7f8773e2): `.getc`
  is a grapheme, where an emoji came out as half a surrogate pair; a closed
  handle throws X::IO::Closed, where `.get` read on; a Proc killed by a signal
  has that signal, where it was always 0 with exit code 1; and a short write to
  stdout or stderr is finished, where the rest of the buffer was dropped. From
  the Codex review of 2026-11-14 (08, 10, 11, 12).
  `t/regression/handle-closed-getc-astral-proc-signal.raku`.
- **`--target=js` keeps a react or supply block working past an `await`**
  (7386791f): a `whenever`, `emit` or `done` after `await` died "outside the
  lexical scope of a react/supply block", and a `whenever` body that awaited
  was cut off when its source finished. `.list` on a supply that finishes
  later ran the supply's body twice, and came back as an unawaited Promise
  unless the program mentioned a Channel. `Supply.from-list([42])` emits 42.
  From the Codex review of 2026-11-14 (05, 06).
- **`--target=js` reads bytes and keeps paths across `chdir`** (fa8d1ea7):
  `.read(n)` returned the whole rest of the input, decoded as text, whatever n
  was; it now hands out n raw bytes. A relative `IO::Path` made before a
  `chdir` resolved against the new directory; it keeps the one it was made
  in, as in Rakudo. From the Codex review of 2026-11-14 (07, 09).
  `t/regression/supply-await-list-read-chdir-path.raku`.
- **A file handle has one position for `.read` and the text readers**
  (27e35b21): `.get` after `.read(3)` answered the first line whole, and
  `.read` after `.get` or `.getc` started again at the top of the file. Each
  reader now goes on from where the other stopped, a CR LF counts both bytes
  for `.read` and `.tell`, and `.tell` after `.getc` is a byte offset where it
  was 0. `--target=js` counts `.tell` and `.seek` in bytes and gains
  `.readchars`. Found while fixing the Codex review's finding 07.
  `t/regression/handle-read-get-one-position.raku`.

- **Three from re-reading the UNCLEAR issue threads** (e2981dc5):
  - `(1, 2) X~~ -> $ { True }`, `Z~~`, `»~~»`, `[~~]` and `infix:<~~>`
    called never called a Callable matcher, and answered False
    (rakudo#6793).
  - `"中".encode("gbk")` handed back UTF-8 bytes for any name it did not
    know. It dies X::Encoding::Unknown, as Rakudo does (rakudo#4102).
  - `.base(10, 20, :no-trailing-zeroes)` ignored the flag; a Rat now drops
    its trailing zeroes (rakudo#1872).

  `t/regression/unclear-reread-fixes.raku`.
- **`--exe`: `CArray[size_t].new(5, 6)` is a CArray** (901a4cca), where a
  natively compiled binary answered Nil and passed NULL to the C function,
  which then segfaulted (#261). NativeCall's C type names (`size_t`, `ssize_t`,
  `long`, `ulong`, `bool`, …) were read as a subscript of `CArray`, not as its
  type parameter. A type parameter that arrives at run time (`CArray[$T]`,
  `Array[$T]`, `Buf[$U]`) was Nil compiled too. `t/regression/exe-carray-c-int-param.raku`.
- **`--exe`: `(1, 2) X~~ *.so` matches each element** (7df13701), as the
  interpreter does, where compiled code curried the whole expression into one
  WhateverCode. The codegen's smartmatch rule named only `~~` and `!~~`.

- **A phaser used as a value runs at its phase** (b980a365) (rakudo#4351, and
  the 23 issues that time themselves with `now - ENTER now`). What was
  wrong:
  - `say "body"; my $x = INIT say "init"` said body first, and so did
    BEGIN, CHECK and ENTER, in block and expression form;
  - `say now - INIT now` printed about −0.00003;
  - `CHECK <expr>` and `FIRST <expr>` were "Undefined routine";
  - `FIRST { … }` used as a value in a loop ran on every iteration;
  - an INIT parameter default ran on every call.

  Now BEGIN, CHECK and INIT run before the code around them, the top level
  included; ENTER runs at each entry of its block; FIRST runs at a loop's
  first iteration, and every iteration reads its value. At the top level of
  a program or an EVAL, the FIRSTs and then the ENTERs run on entry, as
  Rakudo runs them: EVAL'd code ran even a statement-form ENTER in place. A
  program that uses a value phaser bundles with the interpreter under
  `--exe`, which had compiled it in place. Every snippet of those issues
  now prints a positive time, except one that calls `nqp::time_n`.
  `t/regression/value-phasers-run-at-their-phase.raku`.
- **A set or bag operator op-assigned to an undefined target starts empty**
  (00c30ed1). `my $s; $s ∪= 0` was Set.new(Any, 0), where Rakudo gives
  Set.new(0): the undefined target joined in as a value. So did `(-)=`,
  `⊖=` and `⊎=`. The target now starts from set() or bag(), and so does a
  reduce over nothing: `[∪] ()` and `[⊎] ()` were Any.
  `t/regression/set-op-assign-starts-empty.raku`.

- **`is cached` caches** (cee2cd42) (rakudo#4665, rakudo#4666). The trait
  was accepted and did nothing: `pow2(10)`, recursing twice per level, made
  2,047 calls where Rakudo makes 11. A call is keyed on the gist of its
  Capture, as Rakudo keys it, and every closure of one declaration shares one
  cache. `samewith` goes through the cache too (Rakudo's skips it), and a Set
  argument is one key whatever its order. Under `--exe` such a program
  bundles with the interpreter.
  `t/regression/is-cached-answers-a-seen-call.raku`.
- **`self!name` reaches the private method of the package it is written in**
  (91033936) (rakudo#2663). With `(Puppy.new but Violinist) but Diva`,
  Puppy's own `greet` bowed as the Diva, and so did the Violinist's
  `fiddle`. A class's method now reaches its class's `!name`, and a role's
  method the class the role was composed into, as in Rakudo. A compiled
  `$o!Pkg::name` had died "No such private method".
  `t/regression/private-call-resolves-in-its-package.raku`.
- **The program's `multi infix:<op>` meets its own classes' type objects**
  (bdb022c4) (rakudo#6860). With `multi infix:<~>(Str() $a, A $b)`,
  `"A: " ~ A` printed "A: " where Rakudo prints the candidate's answer; an
  instance already met it. `t/regression/user-infix-takes-a-type-object.raku`.
- **A typed hash's Pairs check what `.value` is given** (a64cd841)
  (rakudo#2068): `my Int %h = :42foo; %h.map: { .value = 'meows' }` stored
  the Str. `t/regression/typed-hash-pair-value-checks-type.raku`.
- **`.assuming` keeps a remaining parameter's `.default`** (29f64dcc,
  38cb1d1e) (rakudo#4553): it was the Code type object, where Rakudo answers a
  block that gives the default. Under `--exe` a routine whose defaults the
  program reads with `.default` runs in the interpreter, since a compiled
  signature carries only the default's text.
  `t/regression/assuming-residual-default.raku`.
- **A `multi submethod` is a submethod** (2987aab9) (rakudo#3976): it was in
  `.^method_table` and missing from `.^submethod_table`, and a plain
  submethod was in both. `t/regression/submethod-table-and-method-table.raku`.
- **R reverses an operator's associativity as well as its operands**
  (521d34ae) (rakudo#4757): `2 R- 3 R- 4` grouped from the left and gave 3,
  where Rakudo groups `R-` from the right and gives −1, as `[R-] 2, 3, 4`
  does. `t/regression/r-metaop-flips-associativity.raku`.
- **R composes over a zip or a cross** (8c513f23, 585a8ee1) (rakudo#6128,
  rakudo#1616): `(1,2) RZ+ (10,20)` read the `+` as a prefix of the right
  operand and gave ((2 1)), where Rakudo gives (11 22). `(1,2) RZ (3,4)`
  died "Undefined routine 'RZ'", `[RZ] (1,2),(3,4)` was an array holding
  the name, and `&[RZ,]` and `ZR-` were refused.
  `t/regression/r-metaop-over-zip-and-cross.raku`.
- **`reduce` with a built-in comparison chains, as `[op]` does** (a0437c10,
  703198f5) (rakudo#4128): `reduce &[>], 6, 5, 4` folded `(6 > 5) > 4` and
  gave False, where Rakudo answers `6 > 5 > 4`, True.
  `t/regression/reduce-with-chaining-operator.raku`.
- **A set relation reduces as a chain** (2416bbe5): `[⊆] ()` was Any and
  `[∈] (1,)` was 1, where both are True; three operands test each adjacent
  pair. `t/regression/set-predicate-reduce-chains.raku`.
- **Set membership reads a Range as the Set of what it iterates** (cb91f67b)
  (rakudo#2217): `½ ∈ ^2` was True, because the Range was asked whether ½
  lay between its ends, and `"aa" ∈ "a".."c"` was True by string order. Over
  an endless range `(elem)` now dies X::Cannot::Lazy, as in Rakudo; it
  answered True. `t/regression/range-is-the-set-of-its-elements.raku`.
- **`roundrobin` follows the single-argument rule** (133560ad)
  (rakudo#1447): `roundrobin ((1, 2, 3), (4, 5), (6, 7, 8, 9))` took its one
  argument as one list and answered nine rounds of one.
  `t/regression/roundrobin-single-argument.raku`.
- **A Callable count to `.head`, `.tail` and `.skip` counts from the end**
  (ad10ad81) (rakudo#2485): it was called with the element count, so
  `<a b c>.head(*.elems - 1)` was () where Rakudo takes all three. `*-N`
  answered the same either way.
  `t/regression/head-tail-callable-count-from-end.raku`.
- **`.combinations` reads a Rat range of sizes as Rakudo does** (3db5cae5)
  (rakudo#1629):
  `<a b c>.combinations(2.3..^3.6)` dropped (a b c).
  `t/regression/combinations-rat-range-sizes.raku`.
- **`EXPR for 1..*` runs as long as the range does** (c109e8ec)
  (rakudo#1399, rakudo#1398): the statement modifier stopped after 10,000
  iterations, so `.sink for 1..*` returned at once.
  `t/regression/modifier-for-over-endless-range.raku`.
- **`[»op«]` over one operand is the inner operator's one-argument form**
  (cfbda86a) (rakudo#5951): `[»+«] [[1,2],]` handed back [1 2] where Rakudo
  numifies it to 2, and `infix:<~>(<a b>)` was "a b" where Rakudo joins it
  to "ab". `t/regression/hyper-reduce-one-operand.raku`.
- **A lone Array bound through a `+` slurpy keeps its elements' containers**
  (ccda30e9) (rakudo#1355): `-> +l { l }([1, (2, 3)])` was `(1, (2, 3))`,
  where Rakudo keeps `(1, $(2, 3))`.
  `t/regression/plus-slurpy-keeps-array-containers.raku`.
- **`.=` into a `$` variable itemizes what it stores, as `=` does**
  (1c4da191) (rakudo#3621): `$x .= split(',')` held a bare Seq, so `.raku`
  lost its `$( )` and `for $x` walked the elements.
  `t/regression/dot-assign-itemizes-into-scalar.raku`.
- **A compiled reduction over one Array takes its elements one level deep**
  (1ba950a5): in a `--exe` binary `[+] [[1,2],[3,4]]` was 10 where it is 4,
  `[»+«] @a` summed every number, and `[Z]` of a matrix zipped one flat
  row. The interpreter was right. `t/regression/reduce-lone-array-operand.raku`.
- **A hyper operator's answer takes its left operand's container** (57b07f65)
  (rakudo#5951): `my @r = [»+«] @a` held the summed row's elements, where
  Rakudo holds the row as one item, `[[5, 7, 9],]`, and `$[1,2] »+« $[3,4]`
  was `[4, 6]` where Rakudo answers `$[4, 6]`.
  `t/regression/hyper-reduce-one-operand.raku`.
- **A compiled hyper operator is the interpreter's** (9bb82a6c): in a `--exe`
  binary `%h »+« %g` was `(2,)` where it is `{:a(3)}`, and every array answer
  came back a List. `t/regression/hyper-reduce-one-operand.raku`.
- **`$x ~~ TR///` answers the transliterated Str** (6b709af5) (rakudo#1551):
  `'hello' ~~ TR/e/1/` was False, the result smartmatched against 'hello',
  where Rakudo answers "h1llo". A tr/// StrDistance's `.gist` and `.raku`
  are `StrDistance.new(before => …, after => …)`, as Rakudo's.
  `t/regression/tr-smartmatch-answers-the-string.raku`.
- **`.parse` and `.subparse` start at `:pos`** (31206e76) (rakudo#1243):
  `G.subparse("ABCDE", :pos(4))` matched all five letters. A failed
  `.subparse` answers a failed Match, `#<failed match>`, where it was Any.
  `t/regression/subparse-pos-and-failed-match.raku`.
- **A bounded quantifier repeats a zero-width item** (a2fcf5bb)
  (rakudo#4752): `'00000' ~~ m{^ 0 <same> ** 2..4}` never matched; Rakudo
  matches with four `same` captures.
  `t/regression/bounded-quantifier-zero-width-item.raku`.
- **A grammar's parse target is its first positional argument** (e9aaf6b3)
  (rakudo#2791): `Chord.subparse(:rule<bare-key>, 'C#')` parsed the `:rule`
  Pair, so the issue's `<!before \S>` rules never matched. An undefined
  target dies, as Rakudo's does.
  `t/regression/grammar-parse-named-before-target.raku`.
- **An actions class's FALLBACK is called, and `ws` actions fire**
  (2137a05d) (rakudo#2059): FALLBACK was never called, `rule TOP { a b }`
  never fired `method ws`, and `<.q>` over `token q { 'q' }` never fired
  `method q`. `t/regression/grammar-actions-fallback-and-ws.raku`.
- **`\c[NAME]` in a regex takes the name in any case** (d45f616e)
  (rakudo#5799): the lower-case name resolved to nothing, so
  `/o\c[combining ring above]/` failed against "o̊" and
  `/.\c[combining ring above]/` matched it.
  `t/regression/regex-char-names-any-case.raku`.
- **Every routine is its own `.WHICH`** (9e693ab0): two closures of one
  `sub { … }` had one identity, so a Set of them held one element.
  `t/regression/my-token-closes-over-its-frame.raku`.
- **`return` takes its value as a list operator** (f9028851) (rakudo#2129):
  `return 0 or 5` returned 5; it is `(return 0) or 5`, and answers 0.
  `t/regression/return-is-a-list-operator.raku`.
- **An operator named by a quoted word is that word** (ce72763f)
  (rakudo#1264): `sub infix:«"z"» (…)` declared an operator named `"z"`,
  quotes and all, so `42 z 42` gave 42 and the operator was invisible to
  EVAL. `t/regression/operator-name-quoted-guillemet-word.raku`.
- **An item in a `has (…)` list keeps its own traits** (f102e0f5)
  (rakudo#2078): `has ($.z is rw = 42)` declared a read-only `$.z` with no
  default. `t/regression/has-list-item-traits.raku`.
- **A gather block's last statement is sunk** (b590c1ec):
  `gather { take 1; Failure.new }` handed back [1], where Rakudo throws, and
  `gather { Sinker.new }` took nothing.
  `t/regression/for-as-block-value-is-not-sunk.raku`.
- **A sigilless name in a list assignment holds a list as it is** (d77e1185)
  (rakudo#5027): `my (\a, \b) = (1, 2), 3` made a `$(1, 2)`.
  `t/regression/sigilless-names-token-and-destructure.raku`.
- **A hyper method call interpolates in a string** (6b8c1d1a) (rakudo#1460):
  `"%add».sort.map(*.fmt("%s %s"))"` stayed literal text.
  `t/regression/interpolated-hyper-method-chain.raku`.
- **An anonymous state variable in a string's `{ … }` is fresh each time**
  (7e5a643e) (rakudo#1961): `"count {$++}" for ^3` counted 0 1 2, where
  Rakudo prints count 0 three times. `t/regression/string-block-anonymous-state.raku`.
- **A leap second stays one in a timezone of odd seconds** (bfd530f9)
  (rakudo#2097): `DateTime.new('2016-12-31T23:59:60Z').in-timezone(514)` gave
  00:08:34, where Rakudo keeps the second, 00:08:60.
  `t/regression/leap-second-in-timezone.raku`.
- **A built-in exception's `.raku` is Rakudo's** (eb482a9f) (rakudo#2434): it
  showed a `message => …` attribute, which is a method in Rakudo, and
  X::Numeric::DivideByZero's attributes in the order they were thrown.
  `t/regression/dd-failure-not-sunk-and-exception-raku.raku`.
- **`CALLERS::<$_>` reads a calling routine's `$_` under `--exe` too**
  (62ada605): a compiled program answered Any, where the interpreted one
  answered the routine's `$_`. A program that reads its callers' lexicals
  keeps its routines interpreted. `t/regression/callers-call-form.raku`.
- **`return not $x` returns the negation** (e89cc6a7): it returned Nil since
  f9028851, with `not $x` left as a statement of its own. Found with
  `GLOBAL::<x>:delete`, whose `:delete` was a sunk Pair that deleted nothing,
  and `$x or last LOOP`, which left the innermost loop instead of LOOP.
  `t/regression/strict-separation-false-positives.raku`.
- **A picked member of a Str-valued enum keeps its value** (2eafbb23)
  (rakudo#2165): `enum Chain (A => "T", …); Chain.pick.value` was 0, as was
  every `.roll`. `t/regression/enum-how-add-enum-value.raku`.
- **X::Method::NotFound and X::Numeric::DivideByZero made with `.new` have
  their message** (251842c2): `.message` was Any, and a second `.new` of one
  died "Default constructor … only takes named arguments".
  `t/regression/exception-new-message.raku`.
### Fixed: crashes

- **An assignment's answer is copied under the slot's lock** (f36e238b). The
  fast lanes for `=`, the fused typed stores, `~=`, the compound operators and
  attributes stored under the stripe and copied the slot after letting it go,
  so another thread's store could free what the copy was counting. A `for`
  that is a block's value is no longer sunk (6fcd9181), which exposed it: on
  a TSan build `t/stress/private-for-rw.raku` died 21 runs in 30, and now 0
  in 40.
- **An atomic op on a plain Int writes only the integer** (b71b48fe). The
  whole-value store rewrote the tag bytes as well, while another thread's
  lookup read them with no lock. TSan reported 8 warnings a run in
  `t/stress/tracked-release-race.raku`, and none in 5 runs after.
- **`try $p.sink` catches a failed Proc** (69e90f7a). `.sink` handed the Proc
  back and the statement sank it once the `try` was over, so the program died
  with the X::Proc::Unsuccessful it meant to catch. Found while fixing the
  Codex review's finding 11. `t/regression/proc-sink-throws-inside-try.raku`.
- **An object released on two threads at once is no longer read after it is
  freed** (912cf744). A release that left a tracked object alive dropped its count
  and then handed the object to the cycle collector's candidate buffer, so a
  last release on another thread in between freed it first. It is now noted
  before the count goes. Instructions retired move by under half a percent.
  From the Codex review of 2026-11-14 (01). `t/stress/tracked-release-race.raku`.
- **`rk_free` no longer frees an interpreter its workers still run on** (d4a3b66c).
  It waited for pooled workers only and freed the interpreter after two
  seconds, so a `start` still running wrote into freed memory while the host
  went on. It now stops and joins every worker, as a program's end does, and
  keeps the interpreter if one will not stop. From the Codex review of
  2026-11-14 (02). `tools/embed/embed-host.c`.
- **An extension's element handle survives the array growing** (0ab4bfc7).
  `rk_at_pos` returned the element's own address, so an `rk_push` that grew
  the array left the handle pointing at freed storage within the same call,
  though the ABI promises a handle for the whole call; `rk_val_at` likewise
  across a deleted key. Both now hand out arena copies. From the Codex review
  of 2026-11-14 (04). `tools/embed/embed-host.c`.
- **`--jupyter` cannot be wedged by a frame length** (43509bec). A frame
  claiming 2^64 - 9 bytes wrapped the bounds check, and the kernel looped on
  the same header, queueing messages until memory ran out, before any
  signature check, for any process that could reach the port. A message is
  now held to 256 MB and an over-long frame drops that peer. From the Codex
  review of 2026-11-14 (03). `tools/jupyter-smoke.raku`.
- **Two latent lifetime defects closed** (2529675a, 4a2e4fec). Move
  assignment of the reference handles released the destination before
  reading a source it may have owned (`node = std::move(node->next)`); no
  caller had that shape yet. A thread that only freed pool blocks never
  registered its exit drain and leaked up to 64 blocks per size class. From
  the Codex review of 2026-11-14 (17, 16).

- **A regex value that names itself is a recursive pattern, not a crash**
  (041789fd) (rakudo#3775). `my $r; $r = / a <$r>? /` matches "aaa" in
  Rakudo; in Raku++ every recursive spelling took SIGBUS before a character
  was matched: `<$r>`, `<x=$r>`, a bare `$r`, and two values naming each
  other. Expanding `<$r>` pasted $r's source, and its own `<$r>` pasted it
  again. Now a value's reappearance inside its own expansion is called when
  the match reaches it, as Rakudo resolves it. A rule that calls itself
  before consuming anything (`/ <$r> a /`, `token TOP { <TOP> a }`) cannot
  end: Rakudo hangs, and Raku++ throws X::Recursion where it took SIGBUS.
  `t/regression/regex-value-naming-itself.raku`.
- **An index no machine could reach is refused, not grown into**
  (147d0b95) (rakudo#5835). `my $b; $b[1e18] = "meow"` grew the array a slot
  at a time until memory ran out: eight gigabytes in six seconds. So did
  `.ASSIGN-POS`, `.BIND-POS`, a slice, a `:=` bind and a nested `[0][i]`.
  Rakudo refuses each with "Unable to allocate an array of N elements"
  (X::AdHoc), and Raku++ now does too. It refuses when the slots alone would
  outweigh the machine's memory, so an ordinary large array still grows.
  `t/regression/huge-array-index-refused.raku`.
- **A user class may be called Rat** (7fc5b00b) (rakudo#5537).
  `class Rat is Quadruped { … }; Rat.new` took SIGBUS. Whether a class does
  Rational was also asked by its name, and for a class called Rat the core
  Rat answered. Its `.new` then boxed a `Rat.new` that was itself.
  `t/regression/user-class-named-rat.raku`.
- **Two ways a `react` never ended** (b4f6e472) (rakudo#4853, rakudo#3686).
  - `whenever $ch.closed { done }` never fired when the channel closed
    after the react started. Closing kept `.closed` for `await`, but never
    ran the continuations a react listens through. The reader behind
    `whenever $ch` took the last value of a closed channel without keeping
    `.closed` at all.
  - A `whenever $promise` body waits until no other body of its react runs,
    and that reader counted as running for as long as it polled. So beside
    an empty channel, the promise's body never ran.

  The issue's own program, a react re-entered once per value until a
  promise says stop, now reads all 100 values from each channel. That is
  what rakudo#3686 asks for: Rakudo 2026.09 loses values there and Raku++
  used to hang. `t/regression/react-channel-closed-and-turns.raku`.
- **A generator sequence stops at an excluded endpoint however it is read**
  (7dc4809d) (rakudo#3881): `say { $++ * ($ *= -1) } ...^ 21` never ended.
  The 21 was dropped and the walk went on for `.gist`, `.join` and an array
  assignment, though `.elems` and indexing stopped. A Range on the right of a
  lone generator is now a list, its first element the endpoint and the rest
  following, as in Rakudo: `{ $++ } ... ^5` is (0 1 2 3 4).
  `t/regression/sequence-generator-exclusive-endpoint.raku`.

### Behaves like Rakudo

- **`$*RAKU.compiler.version` is `v2026.11`**, Rakudo's release of this
  week, where it was `v2026.09`. It names the Rakudo era a module may gate on.
  This release's comparisons with Rakudo, the issue snippets and the
  regression tests that run both engines, were made against 2026.09 and were
  not repeated against 2026.11.
- **A module used in a bare block still sees the packages it loaded after the
  block ends** (5f000351). `my $S; { use ZB; $S = ZB::S }; $S.new.m`, where
  ZB's method names ZA::Z from its own `use ZA`, died "Could not find symbol
  '&Z'". Data::Native's zlib tag hit this, and its suite now passes on Raku++
  as on Rakudo. The program's own `ZB::S` after the block is still refused,
  as Rakudo refuses it. `t/regression/block-use-module-sees-its-deps.raku`.
- **A socket error carries libuv's words on every libc** (846087b3), as
  Rakudo's does: musl's strerror says "Address in use" for EADDRINUSE, so the
  busy-port message (rakudo#1266) differed on the musl legs.
- **The `RakuAST::` names need no pragma** (e60a6163) (rakudo#6134, #6137).
  Rakudo 2026.08 refused them under 6.d without `use experimental
  :rakuast`, and Raku++ followed; 2026.09 refuses nothing. `RakuAST::Sub.new(…).EVAL`
  runs, and `::('RakuAST::Node')` is the type where it was a Failure. The
  pragma is accepted and changes nothing. `t/regression/rakuast-needs-no-pragma.raku`.
- **Error wording the closed issues settled** (13902c52):
  - `42.abs += 42` says "Cannot modify an immutable Int (42)", naming the
    method's answer, where it said "Target is not assignable" (rakudo#1987).
  - `MixHash.grab` answers a Failure, ".grab is not supported on a MixHash"
    (rakudo#2109).
  - A subset return type names the value it refuses: "got Rat (1.8)"
    (rakudo#2595).
  - `(Inf .. 5) / 0` says "divide Inf by zero"; the empty Range printed as
    nothing (rakudo#3598).
  - A busy port says "address already in use (address: localhost:11111)",
    an X::AdHoc (rakudo#1266).

  `t/regression/error-messages-rakudo-settled.raku`.

- **`$.x` in a method is `$(self.x)`** (4f507a0f) (rakudo#5908, rakudo#6113,
  rakudo#4463). Through a read-only accessor, `$.b = 666` refuses with
  "Cannot modify an immutable Int (42)", and `$.n++`, `$.n += 1` or an
  autovivifying `$.h<k> = 1` change only a copy, as in Rakudo. All of them had
  written the attribute. `is rw`, the class's `is rw` and a user method that
  is rw still write. Assigning from outside (`$o.b = 5`) names the value in
  its refusal too. `t/regression/dot-attr-through-read-only-accessor.raku`.
- **Two multi candidates that tie are ambiguous with sigilless, `is raw` or
  `is copy` parameters too** (401e19e8) (rakudo#1286): `multi f(Int \a, Any
  \b)` beside `multi f(Any \a, Int \b)` quietly took the first for
  `f(42, 42)`, where Rakudo dies X::Multi::Ambiguous.
  `t/regression/multi-tie-sigilless-raw-copy.raku`.
- **Assigning to a sigilless name bound to an object with STORE calls it**
  (b66ccda3) (rakudo#3292): `my \foo = HistoryVar.new; foo = 1` died "Cannot
  modify an immutable HistoryVar". `t/regression/sigilless-object-store.raku`.
- **A multi's `where` check reads its defaults in the candidate's scope**
  (6eef76fd): Data::Dump's every `Dump(…)` was X::Multi::NoMatch since
  v5.3.0. Checking an unsupplied named's `where` evaluated the defaults before
  it in the caller's scope, where Data::Dump's module-level `my %defaults` is
  not. Found by the module battery.
  `t/regression/multi-where-default-in-candidate-scope.raku`.
- **`try EXPR` is a frame of its own, as in Rakudo** (ecaee71c): Log::Async's
  `trace` died "No such method 'file' for invocant of type 'Any'". It drops
  the `try`'s frame as the exception's own and reads the caller from the
  next, and the statement form had none. The short printout now leaves out
  the frames of `try`, `do` and `quietly` blocks, as Rakudo's does; a warning
  still names its block. Found by the module battery.
  `t/regression/try-statement-is-a-block-frame.raku`.
- **`&postcircumfix:<[ ]>` and `&postcircumfix:<{ }>` are routines**
  (22520fae) (rakudo#2000): both were Any, so `&postcircumfix:<{ }>(%h, 'a')`
  died "Undefined routine". Named arguments are the adverbs (`:exists`,
  `:delete`, `:kv`), and a third operand is assigned, as Rakudo's assign
  candidate does. `t/regression/postcircumfix-routines-by-name.raku`.
- **`eager` runs an unconditioned `Seq.from-loop` to its `last`** (c47aa1ea)
  (rakudo#1692): `eager Seq.from-loop: { $i++; last if $i > 5; $i }` died
  "Cannot eager a lazy list". A body whose value is Empty adds nothing.
  `t/regression/eager-from-loop-runs-to-last.raku`.
- **An Attribute with a role mixed in reaches the role's attributes**
  (24256603): AttrX::Mooish's trait died "No such method
  'get_attribute_for_usage' for invocant of type 'Attribute'" on its first
  option. `.^get_attribute_for_usage('$!name')` answers the role's
  attribute, and its `.get_value` and `.set_value` read and write the slot.
  Past this, AttrX::Mooish needs Rakudo's MOP internals. Found by the module
  battery. `t/regression/mixed-in-attribute-meta-access.raku`.
- **The reduce metaop over a built-in operator's Callable folds it**
  (1f205847) (rakudo#4128): `[[&infix:«>»]] 6, 5, 4` died "Unsupported
  operator", where Rakudo folds ((6 > 5) > 4) and answers False.
  `t/regression/reduce-with-chaining-operator.raku`.
- **A compiled program calls a built-in infix by its name** (eca56b5a):
  `infix:<~>("a", "b")` died "Undefined routine 'infix:<~>'" in a `--exe`
  binary. It is the operator, as `&infix:<~>` is.
  `t/regression/hyper-reduce-one-operand.raku`.
- **A `my token` returned from a sub closes over its call** (9e693ab0)
  (rakudo#6810): `<{$re}>` inside it died "Variable '$re' is not declared"
  once the sub had returned `&FULLRE`. Each call's routine is its own, by
  `===` too; Rakudo 2026.09 shares one between the calls.
  `t/regression/my-token-closes-over-its-frame.raku`.
- **`self` in a standalone token's code is its cursor** (edc8bf39)
  (rakudo#3410): `token { 'a' <?{ say self.pos }> 'a' }` died "'self' used
  where no object is available". `t/regression/self-in-token-code-block.raku`.
- **A ｢…｣ quote in a regex holds any bracket, and `<&?BLOCK>` recurses**
  (1ea5c984) (rakudo#3775): `[｢{｣ <&?BLOCK>? ｢}｣]?` died "Unable to parse
  regex; couldn't find final ')'", and `<&?BLOCK>` matched nothing.
  `t/regression/regex-corner-quotes-and-block-recursion.raku`.
- **An anonymous class that opens a statement is a term like any other**
  (70ee4e8b, 9badbec4) (rakudo#1360, rakudo#2078): `class { … } for ^5` died
  "Missing ';' before 'for'", and `class { … }.new.z = 42` "unexpected
  operator in term position".
  `t/regression/anon-class-statement-takes-infix-and-modifier.raku`.
- **A `for` that is its block's value does not sink its iterations**
  (6fcd9181) (rakudo#1360): `{ Failure.new for ^5 }()` threw, where Rakudo
  answers Nil; compiled code agrees.
  `t/regression/for-as-block-value-is-not-sunk.raku`.
- **A block phaser takes a statement modifier** (b1040540) (rakudo#2243):
  `LEAVE { say 42 } if False;` was refused at parse time. The phaser stays
  declared, as a declaration does. `t/regression/phaser-block-takes-statement-modifier.raku`.
- **A name that starts with `token`, `rule` or `regex` is a name** (d77e1185)
  (rakudo#5027): `-> \labels_, \token_ { … }` failed to parse, `token_ {`
  read as a regex declaration.
  `t/regression/sigilless-names-token-and-destructure.raku`.
- **A `&` item in a declaration list takes a signature** (953adf0a)
  (rakudo#2336): `my (&op:(Int, Int --> Int)) = …` failed to parse, and
  `my (&op) = …; op(2, 3)` was "Undeclared routine".
  `t/regression/declaration-list-routine-items.raku`.
- **`enum E does R <a b>` parses** (73357985) (rakudo#3376), and an enum's
  archetypes say it is composalizable, as Rakudo's 1/0 integers.
  `t/regression/enum-does-role-and-archetypes.raku`.
- **`say *>>.fmt("%02x")(42)` parses** (fdaa60ec) (rakudo#5901): a tight
  hyper method call on `*` after a list operator is a WhateverCode.
  `t/regression/whatever-hyper-method-after-listop.raku`.
- **Every `;` segment of a parenthesised list takes a statement modifier**
  (f8b5555c): `($n++; last if $n > 3) for 1..*` was "Two terms in a row".
  `t/regression/paren-segment-statement-modifier.raku`.
- **A declaration called at once takes a postfix chain** (f9028851):
  `sub foo { 7 }().say` printed (Any). `t/regression/return-is-a-list-operator.raku`.
- **`dd` answers Nil** (eb482a9f) (rakudo#2434): `dd $x % 0e0` printed the
  Failure and then threw it, because dd handed its argument back to be sunk.
  `t/regression/dd-failure-not-sunk-and-exception-raku.raku`.
- **`Parameter.twigil`** (41150ad1) (rakudo#2275), and `.sigil` of a sigilless
  `\g` is `\` and of a capture `|c` is `|` (they were `g` and `c`).
  `t/regression/parameter-twigil-and-sigil.raku`.
- **The atomic family is complete** (ea466f67) (rakudo#6873): `⚛−=` with a
  Unicode minus parsed as nothing, and `&prefix:<⚛>`, `&prefix:<++⚛>`,
  `&postfix:<⚛++>` and their kin were Any. `$x ⚛== 1`, which Rakudo reads as
  a write, is refused with a pointer to `⚛$x == 1`.
  `t/regression/atomic-callables-and-unicode-minus.raku`.
- **`CALLERS::('$_')`, `CALLER::(…)`, `M::(…)`** (ef2e778b) (rakudo#2639):
  they called a sub named `CALLERS::`. CALLERS reaches a routine's own `$_`,
  not a `given` or `for` topic, as in Rakudo.
  `t/regression/callers-call-form.raku`.
- **`role A[::T] does array[T]` declares** (112a0cdb) (rakudo#4361): it died
  "Invalid typename 'array'". `t/regression/role-does-native-array-generic.raku`.
- **`name{…}` subscripts what the call answers** (fcc6d577): `T{"max-rss"}`
  passed the block to T. `name {…}`, with a space, still passes it.
  `t/regression/brace-subscript-after-routine-call.raku`.
- **Code Rakudo refuses is refused** (R10; the battery scan against v5.8.0 is
  green, 2,775 module files):
  - Test's and NativeCall's routines with no `use` of the module (1f3377ea)
    (rakudo#1631, #3607, #4967, #1612, #2191). A module the program `use`s
    that may re-export them keeps them, and so does a caller's `use` for an
    EVAL.
  - `use v6.e` without `.PREVIEW` (9f94cac7) (rakudo#2783).
  - `is cached` without `use experimental :cached` (2fe0aeeb).
  - `has $.x!`, `sub ($!x)` outside a method, `-> < 1/2>`, a default on a
    required positional, a placeholder in a method, and a CStruct with no
    attributes (8f7ac1df) (rakudo#1427, #1828, #1426, #2320, #2673).
  - A Regex given to `substr`, `self."!$name"()`, `Lock.new.protect({})`,
    `(0...∞).chrs` (6de9d27b) (rakudo#3802, #1644, #2742), and a `return` in
    a mainline `start` block (ce54f928) (rakudo#2753).
  - An unquoted `,`, `=`, `-`, backtick or non-word symbol in a regex
    (d3059bf5) (rakudo#3775, #4927).
  - A phaser's name called like a routine, `FIRST($x)` (f1491b3e).
  - `42:foo` and `say 1, 2, and 3` (06212d97) (rakudo#1476, #3426, #4107).

  The tests are `t/regression/use-v6e-needs-preview.raku`,
  `is-cached-needs-experimental.raku`,
  `test-and-nativecall-routines-need-use.raku`,
  `declarations-rakudo-refuses.raku`, `calls-rakudo-refuses.raku`,
  `return-in-mainline-start-block.raku`,
  `regex-unquoted-symbols-refused.raku`,
  `phaser-name-called-like-routine.raku` and
  `adverb-on-literal-and-word-infix-after-comma.raku`.
- **`method !q { … }` declares `!q`** (6de9d27b): the `q {…}` lexed as a
  quote, so the method never existed.
### Platforms and packaging

- **The slim hello budgets are 13.5 MB with `-all` and 13.75 MB bare**
  (be6aca55): the release's 116 commits of Rakudo-issue fixes grew a slim
  hello by 1.14%, spread thin, the largest piece `.prec`'s operator table.

### Tools

- **battery-scan, battery-use-smoke and cpp-build-check run again**
  (a213ccad): each passed `:env` a List of Pairs, which no longer binds to
  `:%env`, so the battery scan died on its first file.
- **`rakupp install` counts a module the engine answers as installed**
  (issue #272): a dist declaring `"depends": ["Data::Native"]` installed, but
  the plan said `skipped: Data::Native — not in the ecosystem index` and the
  run closed with a warning that a module was not installed. Data::Native,
  JSON::Native, CSV::Native, Digest::Native and Compress::Zlib::Native are
  now satisfied by the engine when no dist of that name is published, as long
  as the dependency asks for no newer version than the engine implements.
  Declaring the dependency stays the honest META: on Rakudo it makes zef stop
  early.

### Left open

- `--exe` does not sink a failed Proc that a `try` block answers:
  `sub bye() { try { run 'false' }; say 'left' }` prints `left` compiled,
  where the interpreter and Rakudo throw; and a compiled `die` prints no
  frames (TODO-FOLLOW-UPS.md).
- From the Rakudo issue sweep (RAKUDO-ISSUES-PLAN.md): nested coercion types
  (rakudo#4517) are not started; `(1..*).Slip.is-lazy` (rakudo#5138) was
  reverted, because slipping a lazy list into a list literal lost its
  laziness; a `.race` over `but role` mixins (rakudo#5868) waits for a lock on
  the type tables; and rakudo#1416's `nqp::if` loops are not yet fast.

## v5.8.0 (2026-11-12) — `--exe` gives the interpreter's answer, and twenty-two reported issues fixed

A quick release of everything on `main` since v5.7.0: 111 commits in two
days. A program built with `--exe` now answers as the interpreter does on
all 1,573 programs in `examples/` and `t/regression/`, where on 2026-11-11
143 answered differently and 14 did not build, and `t/exe/parity.raku` keeps
it that way. Twenty-two reported issues are fixed, four of them `--exe`'s,
and so is the `.write` an open pull request reported.

Roast: **all 1,425 files** of `spectest.data`, and all 2,259 checks of the
local suite, as recorded on 9c45b83d — the tag's code less the version bump
and the release's own documents. Roast is `cf28a323c`, v5.7.0's. The
assertion counts were not re-measured: the README's v5.8.0 column carries
v5.7.0's 219,395 of 219,395 and says so, `docs/status/` gives them under
v5.7.0's name, and no file list is archived for this tag. CI passed every
build leg on 56aec789, the commit under the version bump.

**Not run** for this release: the benchmarks, perf-guard, the compiler and
slim differentials beyond what CI runs, a second toolchain, the
installed-binary gate, the module battery, Raku Koans, the adopters' suites
and the conformance sweep. raku.online — its playground engine, dashboard
and performance graphs — is not republished for this tag.

### New

- **`t/exe/parity.raku`: a compiled program behaves as the interpreted one, or
  the gate fails** (5f0da948, a7fab7cb). Every program in `examples/` and
  `t/regression/` — 1,573 — is built with `--exe` and run against its
  interpreted run, stdout and exit status; one that does not build fails too.
  The old `t/exe/run.raku` compared `-O` with no `-O` and only counted the
  binaries that disagreed with the interpreter, so on 2026-11-11 143 programs
  answered differently compiled and 14 did not build. The binary is built
  beside its source and run with `RAKUPP_EXE_INTERPRETER`, which a compiled
  binary's `$*EXECUTABLE` answers, so the 284 programs that spawn "the
  interpreter" compare too. `t/exe/parity-known.txt` lists what is left: empty.

### Fixed: silent wrong answers

- **`--exe` gives the program the interpreter gives** (the `--exe` parity
  round: 75425e0a … 00938a8e, four merged branches). From 160 divergences to
  none on `t/exe/parity.raku`. The silent ones included: a block a module
  routine hands another module's routine read the wrong `my constant` and died
  on its own private subs (#240, #242); `say %h<missing>` printed Nil, not
  (Any); `%h<k> = @x` stored three items, not one; `multi f(Mu)` beside
  `multi f(Any)` took Mu for everything; a typed `has Int:U $!u` or a `buf8`
  parameter took what it should refuse; `is rw` writes were lost in several
  call shapes; Cro's router pushed a whole Junction (routes answered 404);
  `temp` in a routine was never undone. Where the native code now calls the
  interpreter's own function it computes the same answer; where the meaning is
  the interpreter's alone (`EVAL`, pseudo-packages, most of `.^`, `callframe`,
  KEEP/UNDO, `.wrap`, a capturing nested sub that escapes) the program bundles
  with the interpreter, slower but the same — except an `EVAL` under
  `--slim=-eval`, which compiles to the X::Feature::NotBuilt it throws, since a
  bundle needs the parser the cut removed. `.map(|*.list)` curries (#243).
  A program whose generated C++ does not compile bundles instead of leaving no
  binary (88264aeb). `$s = $s ~ X` in a loop is linear compiled too (160k
  appends: 1.4 s → 5 ms). Reported by Zer0-Tolerance (#240, #242, #243).
- **Getopt::Long's `get-options` works compiled with `--exe`** (c31bc9eb)
  (#255): it died "Type check failed in binding to parameter '@args'". A
  compiled program never bound `@*ARGS` where a module routine reads it, and
  once it did, no option arrived: a native method's `$!values{$!key} = $v`
  overwrote the binding Getopt::Long makes for each `"name" => $var` instead
  of writing through it. `t/regression/exe-args-in-a-module.raku`,
  `t/regression/exe-pair-containers-through-a-module.raku`. Reported by
  bigopensky.
- **A junction matcher smartmatches a stored Whatever as a value**
  (e99c5e25): `my $w = *; $w ~~ any(Pair, Int)` was True; Rakudo's False.
- **`s///` decodes `\x41`, `\x[…]`, `\o101`, `\c65` and `\c[NAME]` in its
  replacement** (59e9d3aa) (#236): it dropped the backslash and put in the
  rest as text, so `s/X/\x41/` gave `ax41b` where Rakudo gives `aAb`; `S///`
  and `s{…} = "…"` alike. A single-quoted `s[…] = '…'` is literal again: it
  lost its backslash the same way.
  `t/regression/subst-replacement-codepoint-escapes.raku`. Reported by
  Offizin.
- **A Str holding a quote, interpolated into an `s///` pattern, matches as
  text** (e5b2b6c8) (#237): `s/$q$q/Q/` with `$q = '"'` found an empty match
  at 0 and gave `Qa""b`, where `m//` and `.subst` gave `aQb`. The pattern's
  variables are now quoted as `~~` quotes them, every ASCII punctuation
  character escaped. `t/regression/subst-interpolated-quote-char.raku`.
  Reported by Offizin.
- **`Blob.new` and `Buf.new` of a Seq nothing has read yet are filled**
  (c68ec738) (#241): `sub f { (^3).map({ $_ + 1 }) }; Blob.new(f())` was
  `Blob:0x<>`, and a gather's the same; a 5.6.0 regression, since a
  routine's `.map` became lazy. `t/regression/blob-new-of-lazy-seq.raku`.
  Reported by Zer0-Tolerance.
- **`RakuAST.EVAL` keeps the tree's grouping** (58e2fdd4) (#247): it compiled
  the deparsed text, which writes no parentheses, so the tree for
  `(not 0) && (not 1)` ran as `not (0 && not 1)` — True where Rakudo says
  False. `.DEPARSE` still writes Rakudo's text byte for byte.
  `t/regression/rakuast-eval-keeps-tree-grouping.raku`. Reported by
  Zer0-Tolerance.
- **`.delayed` delays done and quit as well, as Rakudo's does** (ac81f621): a
  quit cut off the value still waiting (`$s.emit(1); $s.quit(…)` on a
  `.delayed(0.3)` delivered nothing, Rakudo's 1 and then the quit), and an
  empty source was done at once, not after the delay.
  `t/regression/supply-delayed-delays-done-and-quit.raku`.
- **`$0`, `$1`, … read the `$/` in scope** (33351b91) (#256): a `my $/`, a `$/`
  parameter, a pointy block's and an action method's `$/` saw the captures of
  the last `~~` anywhere visible, since each match also wrote `$0..$N` as
  variables of their own. JSON::Tiny guards on `$0.Str ne '"'`, so after any
  capturing `~~` every key it parsed gained a prefix (`{"a":1}` → `Za`). They
  are `$/[N]` now, as `$<name>` was; a regex code block's `$/` is the cursor
  even under a `$/` parameter, and `$/ = Nil` leaves Nil.
  `t/regression/capture-var-reads-scoped-match.raku`. Reported by Offizin.
- **`.write` takes a Blob and refuses a Str** (7800a133): every handle's
  `.write` took text and sent the engine's UTF-8 whatever its `:enc` said —
  `$fh.write("é")` on a Latin-1 handle wrote (195 169), where Rakudo refuses
  the call and `.print` writes (233) — and took an Int, a List, no argument
  or two. Rakudo's binding errors now, on files, `$*OUT`/`$*ERR`, a Proc's
  stdin, sockets, Proc::Async and IO::Handle subclasses.
  `t/regression/handle-write-binds-a-blob.raku`. Reported by the open pull
  request #257, whose change is not used.
- **An unclosed character class is refused at compile time** (9c45b83d) (#254):
  `m/<-[W]*/`, the `>` left out, matched "Hello " where Rakudo dies
  "couldn't find final '>'"; so did `m/<[a]/`, `rx//`, `m{}`, a `regex`
  declaration and `s///`. A bare `/<[a]/` said it could not find the closing
  `/`. `t/regression/regex-class-assertion-needs-its-close.raku`. Reported by
  WeirdAnalyst.

### Fixed: crashes

- **A long run of a quantified group no longer overflows the stack**
  (abfea750) (#250): `[.*? 'Hello' \s* '=' \s* $<result>=(\d+)] *` over
  100,000 records died with SIGSEGV on a Raspberry Pi 5 and SIGBUS on macOS,
  each repetition costing stack even on the main thread's 1 GiB. At the
  256th repetition the engine makes the recursion's own first attempt in a
  loop, and falls back to the recursion only if what follows fails. The
  step budget against catastrophic backtracking, a fixed 8M that made
  400,000 such records answer no match, grows by 16 steps a byte: 1,000,000
  records match in 0.9 s, and a failing pathological search on a long
  subject runs that much longer before it gives up (14 s against 10 s on
  200,000 bytes of `[a|aa]* <?{ False }>`).
  `t/regression/regex-long-group-repetition.raku`. Reported by WeirdAnalyst.
- **`.match(:c)` and `:p` start where asked under `:m` / `:ignoremark`**
  (dec6d962) (#246): the search began at 0 every time, so the usual
  `while $s.match($rx, :$c) { $c = $/.pos }` walk found its last match
  forever. `t/regression/match-continue-ignoremark.raku`. Reported by
  Zer0-Tolerance.
- **`run(:in("x"), "cat", :out)` no longer deadlocks** (5b6a2753) (#258): every
  truthy `:in` opened a stdin pipe nothing closed. As in Rakudo, only True is
  that pipe, the Str '-' inherits, and anything else — False, a Str, a number,
  Any, Nil — closes the child's stdin. `shell(…, :in)` pipes too, where it
  gave the child our stdin. `t/regression/run-in-non-handle-closes-stdin.raku`.
  Reported by Offizin.

### Behaves like Rakudo

- **A `<<` word boundary followed by a space opens no word list** (15997e10)
  (#239): `/ (<< [unit\s+]? [class|role] \s+) (Test) >> /` died "couldn't
  find final ')'" at compile time, the second `<` read as a `< … >` list
  that ran to the `>>`. `t/regression/regex-word-boundary-in-group.raku`.
  Reported by kliklamala.
- **A `my` is declared before it runs** (71451a61) (#248, #249): in the
  right side of `||`, `&&`, `//`, `or`, `and`, `^^`, `xor`, `andthen`,
  `notandthen` and `orelse` that never ran, it was X::Undeclared later — rak
  picks its context option with `my $c := (my $a := …) || (my $b := …)` —
  and in a sub body `my $c := do { $c := 2 }` died the same way, which took
  out App::Rak's --sourcery. A `my` in an `andthen`/`orelse` right side
  lands in the scope around it, not the topic's; and in the REPL (8a11fb4d) such
  a declaration is still there on the next line, as a skipped modifier's and
  an untaken ternary side's now are too.
  `t/regression/my-in-short-circuit-and-do-init.raku`,
  `t/regression/repl-hoists-branch-declarations.raku`. Reported by
  Zer0-Tolerance.
- **A stash term before a block or pointy block is a term** (19078698)
  (#238): `for A::, B:: -> $pkg { … }` and
  `for Foo::EXPORT::DEFAULT::, Bar::EXPORT::DEFAULT:: -> $pkg` died "Function
  'B::' needs parens to avoid gobbling block"; a 5.6.0 regression. One
  nothing declares is still refused, and a lone `for A:: -> $p` walks the
  stash's entries as a hash's. `t/regression/stash-term-before-pointy-block.raku`.
  Reported by Offizin.
- **A package's constant before a statement's block is the constant**
  (d36fb3fa): `for RakuPress::Schema::WP-TABLES -> $t { … }` was refused at
  compile time, "Function 'RakuPress::Schema::WP-TABLES' needs parens to
  avoid gobbling block", where Rakudo reads the constant. A name whose
  package does not resolve is still refused, as on Rakudo.
  `t/regression/qualified-constant-before-block.raku`.
- **`UNIT::{'&name'}:exists` and `:p` inside `sub EXPORT` see the module's
  symbols under an import list** (9338d1b1) (#245): they answered False and
  `()` while a plain `UNIT::{'&name'}` found the sub; `UNIT::{'&EXPORT'}:exists`
  was False either way. `t/regression/unit-stash-exists-under-import-list.raku`.
  Reported by Zer0-Tolerance.
- **`Uni.encode` is a `Buf`** (1d8f1495) (#251): `$s.NFD.encode("utf8")`,
  the other normal forms' and a bare `Uni.new(…)`'s answered `utf8` (or
  `Blob[uint8]` for latin-1), as `Str.encode` does, so `~~ Buf` was False and
  a `--> Buf` return check died. The codepoints encode as they are, so an NFD
  stays decomposed. `t/regression/uni-encode-is-a-buf.raku`. Reported by
  Offizin.
- **`Unicode.version` and `Unicode.NFG`** (fd3fda0f) (#252), on the class and
  on `Unicode.new`, were X::Method::NotFound: a program could not ask which
  Unicode the engine knows. They answer `v18.0` (Rakudo 2026.09: `v17.0`)
  and `True`. `t/regression/unicode-version-and-nfg.raku`. Reported by
  Offizin.
- **`my %h = Nil` is the odd-number error** (d1e39cb5) (#259), as the Nil docs
  say: Nil takes one slot in a list, and a hash store needs an even count. It
  and `%h = $was-set-to-Nil` were an empty Hash. `%(Nil)` and `%(Any)` are
  `.hash`, the empty Hash (`%(Any)` had thrown).
  `t/regression/hash-store-of-nil-is-odd.raku`. Reported by Offizin.
- **A malformed `{…}` in a string is refused at compile time** (64e4c44f) (#260):
  `say "{1 2}"` printed 2, `"{\\hsize=100pt}"` died at run time as "Target
  is not assignable", and `-c` passed both. An interpolated block has an
  EVAL snippet's rule, two terms in a row, and its parse errors point into
  the string. `t/regression/interpolated-block-two-terms.raku`. Reported by
  Offizin.

### Tools

- **How to see what `--exe` compiled natively** (ed8a1923): NATIVE.md and
  the compiling FAQ describe `RAKUPP_AOT_REPORT` — which routines ran native,
  which interpreted and why, which were delegated — with the other switches.

## v5.7.0 (2026-11-11) — a `Value` of 32 bytes, arrays of Ints and Nums kept as machine words, `--doc-links`, and Wi-Fi on the Uno R4

A quick release of everything on `main` since v5.6.3: 317 commits in five
days. A `Value` is 32 bytes where v5.6.3's is 80, with every reference count
kept. An untyped array of plain Ints or Nums keeps them as 8-byte words.
`rakupp --doc-links` links every construct of a program to its page on
docs.raku.org. `use Arduino::WiFi` puts an Uno R4 WiFi on a network. Natives
in multi dispatch are ranked as Rakudo ranks them. Most of the fixes come
from a review of src/, an audit of all 217 closed issues, and the items of
TODO-FOLLOW-UPS.md.

Roast: **all 1,425 files** of `spectest.data` and **all 219,395** of its tests
with skip and todo left out (221,034 of 221,034 counting them as passes), in
one run on 3ea02ec5, the tag less the release's own documents. The file list is v5.6.0's, archived as
v5.7.0.list. Roast is `cf28a323c`, three commits past v5.6.0's `da425eb92`:
it declares one test more, in `S13-overloading/operators.t` behind a
`#?rakudo skip`, and loosens five type checks in `S32-list/sort.t`. One run,
not three, so no union list is archived.

The local suite passes all 2,209 checks on 3ea02ec5, with the
`--target=js` checks skipped for want of node on this machine; CI's legs run
them. 7ad1c88e, two commits before it, passed every t/race gate and
perf-guard as it landed. CI was red on `main` now and then through the
cycle, on one check of a Linux leg each time; 3ea02ec5 fixes its cause
(under Fixed: silent wrong answers). Measured
on the Apple M4 that measured v5.5.0 and v5.6.0.

**Not run** for this release: the benchmarks, so BENCHMARKS.md's tables are
still v5.5.0's and the figures under Faster are the ones each commit
measured as it landed; perf-guard against a v5.6.3 build; the compiler and
slim differentials; a second toolchain; the installed-binary gate; the
module battery; Raku Koans; the adopters' suites; the conformance sweep.
The module battery, documentation-example and ecosystem figures in the
README and `docs/status/` are the older ones they name.

### New

- **`rakupp --doc-links prog.raku`: every construct of a program, linked to
  the page on docs.raku.org that documents it** (a516dd92, b4bf1dc9).
  Keywords, routines and methods, operators, types (native types too: `int`
  to its own page, `int64` or `size_t` to its table on the native-types
  page), special variables, quoting forms and regex constructs, as a list grouped by kind with the lines that use
  each; `--html` writes the program as one self-contained page with every
  construct a link, `--ansi` prints it in the terminal with clickable OSC 8
  links, `--json` gives each link's span and URL. `rakupp doc prog.raku` is
  the same list. Nothing runs and nothing is fetched (50 ms for the
  3,111-line tools/install.raku). The parser decides what a word cannot: a
  prefix from an infix `-`, an item from a list `=`, the program's own class
  from a built-in. A method links to its invocant's type when that is known
  without running the program — a literal, a declared type, a sigil, `T.new`,
  a chain with fixed result types (`$text.lc.comb(…).Bag` is a Bag) — and to
  the type up the chain that documents it (`.total` on a Bag is Baggy's);
  otherwise to the page listing every type's version, with the types named.
  The links come from a committed copy of the docs site's own search index
  (src/raku_docs_index_gen.cpp, 5,251 entries of 2026-11-07, regenerated by
  tools/gen-raku-docs-index.raku), because anchors cannot be derived from
  names; 383 anchors on 131 live pages were checked and all exist. The
  playground's output pane has a **Docs** tab on the same code
  (`rakupp_doc_links()` in Raku.js): the editor underlines what has a page,
  the construct under the cursor is named with its link, Cmd/Ctrl-click
  opens it, and `&docs=1` in a link opens the tab. The playground was
  exercised against the native binary; the wasm build was not run.
  t/regression/doc-links.raku pins 33 constructs to their label and URL and
  holds every link over examples/ to its source bytes.

- **`use Arduino::WiFi`: an Uno R4 WiFi joins a network** (a47fc18c,
  d3ca553d, 6c3e145e). The name and password are read by the build, from
  the environment or a file; the board answers its status and prints its
  address, on both simulated boards byte for byte and in a sketch
  arduino-cli builds for the R4 with no warning. `WiFi.begin` waits until
  the router has given the board an address (WiFiS3 answers WL_CONNECTED
  before that, so a `say WiFi.localIP` straight after printed 0.0.0.0), and
  `WiFi.getTime` answers the network's time as seconds since 1970, so a
  board has the time of day with no UDP; the simulators answer
  `RAKUPP_ARDUINO_TIME`, or this computer's clock. The gate's `--arduino15`
  builds the R4's own sketches, matrix and network, whole with its core.

### Faster

- **Less memory: a `Value` is 32 bytes, not 64** (2073eec8; VALUE32-PLAN, the
  four steps of 2026-11-10). Every reference count is kept. On 64-bit macOS
  and Linux:
  - the tag block is 4 bytes: a native width is held in bytes, in 4 bits;
  - an enum's name and type, a Junction's kind and a Blob's subtype live in
    the cold block, which copies share;
  - the payload and the cold block are reached by 32-bit handles into one
    reserved region, which the new `BodyPool` allocates from in 64 KB spans
    and gives back to the system as they empty;
  - a Str of up to 7 bytes lives in the value's 8-byte string slot, and a
    longer one is a handle to a shared body. A Str of 8 to 15 bytes costs an
    allocation where it cost none.

  Windows, a 32-bit target and an AddressSanitizer build keep pointers and a
  48-byte `Value` (`-DRAKUPP_BODY_HANDLES=0` chooses that anywhere).

  Peak memory, against the commit before:
  - a million Ints built by `.map`: 134.6 → 73.8 MB;
  - a million short Strs: 134.5 → 73.7 MB;
  - a million Rats: 211.4 → 150.0 MB;
  - 200,000 two-element arrays: 70.7 → 46.2 MB;
  - 200,000 two-attribute objects: 122.5 → 94.4 MB;
  - `hashfill`: 44.6 → 33.2 MB.

  A small program peaks about 0.25 MB higher: the region's first spans.

  Instructions retired over perf-guard's 27 kernels, 32 bytes against 48: 18
  within ±0.6%, the call and string kernels +1.1% to +1.8%, `junctionwide`
  +4.7%. The steps from 64 to 48 lowered them on most kernels (to −4.7%).
  Over the tools/bench programs, 21 of 23 are within ±1.7%.

  `t/run.raku` 2,174 of 2,174; Roast 1,425 of 1,425, and again with handles
  off; the ThreadSanitizer stress matrix 37 pass, 14 known-bad, none new.
  **Not run:** Linux, an ASan build, the module battery.

- **Less memory: a `Value` is 64 bytes, not 80** (02e52fa2; VALUE32-PLAN
  design C). A Str of up to 15 bytes now lives in the value's own 16-byte
  string slot, and a longer one is a pointer to a shared body. The slot held a
  32-byte `std::string` and a pointer before. Peak memory, measured against
  the commit before:
  - a million Ints built by `.map`: 164 → 134 MB;
  - a million short Strs: 164 → 134 MB;
  - a million Rats: 242 → 164 MB;
  - 200,000 two-element arrays: 82 → 72 MB;
  - `hashfill`: 52 → 45 MB.

  perf-guard is level (geomean −0.49% over 27 kernels; instructions −0.04%).
  Roast's allocations are within run-to-run noise. A string of 16 to 22 bytes
  now costs an allocation where it cost none: `textsplit`, which keeps 20,000
  of them, uses 26.3 MB where it used 23.6, and runs 9% faster.
  t/run.raku 1,992 of 1,992; Roast 1,425 of 1,425; Roast under ASan finds
  nothing new.
- **A string literal is built once** (5d52a248). Its value is made on the
  literal's first evaluation and copied after that, so a literal over 15 bytes
  no longer allocates each time it runs. Evaluating a 36-byte literal 200,000
  times takes 200,000 fewer mallocs and 12–19% fewer instructions in the
  interpreter. Loops the integer kernels compile are unchanged: their string
  lane still makes a new value per element stored. perf-guard is level, and
  `prepend` gets back the 2% of instructions the 64-byte `Value` cost it.
  `t/regression/str-literal-shared-value.raku` checks that a write through a
  copy never reaches the literal.
- **A long string stored many times is stored once** (f0376fa6).
  - The integer kernels used to build a new string for every element they
    stored. Now they share the one they read, from a variable, an element or
    a literal.
  - A double-quoted `"…"` with nothing interpolated is now the cached literal
    as well; until this change only `'…'` was.
  - Pushing a 36-byte literal 200,000 times takes 4,536 mallocs where it took
    404,533, 5.9 ms where it took 15.3, and 23 MB of memory where it took 48.
  - `"…" xx 200_000` takes 6.3 ms where it took 27.8.
  - perf-guard −1.32% (`prepend` −19.7%, `sharedappend` −19.0%).
- **`%h.elems` is the hash's size** (9b294b72). `.elems`, `.end` and `.Numeric`
  of a hash built a Pair for every entry to count them, one allocation each,
  on every call. `say %h.elems` of a 200,000-key hash makes 4,595 mallocs
  where it made 204,626. A Map, Set, Bag or Mix, a role mixed in, a subclass
  and an augmented `Hash.elems` answer as before.
  `t/regression/hash-elems-size.raku`.
- **An untyped Array of Nums keeps them as doubles** (a3246b12;
  docs/dev/experiments/SELFPACK-EXPERIMENT.md). JavaScriptCore keeps a JS
  array of doubles that way, and checks the kind once in compiled code
  (docs/dev/findings/JSC-VALUES-2026-11-07.md). Here:
  - `my @a = LIST` of 8 or more plain Nums stores their bits, in the packed
    body a `my num @a` has, and `my @v = @u` copies them.
  - The interpreter's loop kernels and `--exe -O`'s unboxed loop lanes read
    and store those words. Each array is checked once on entry, and a bail
    puts back the words a loop stored.
  - Storing anything that is not a plain Num, a bind, an `is rw` element and
    every path that knows nothing of words unpack the array into the Array it
    would have been.
  - `RAKUPP_NO_SELFPACK=1` turns it off.

  ns per operation for the perf review's untyped kernels, off → on:

  | kernel | interpreted | `--exe -O` |
  |---|--:|--:|
  | dot | 100 → 4.9 | 25.7 → 0.48 |
  | matmul | 216 → 9.3 | 34.8 → 1.10 |
  | stencil | 272 → 7.1 | 39.2 → 2.56 |

  Bun's top tier runs the same three at 0.69, 0.81 and 0.79 ns.
  - Peak memory is not lower: the words are built beside the Values.
  - The tree-walker alone, where no kernel takes the loop, runs matmul 16%
    slower.
  - `src/Codegen.cpp`'s ceiling is 10,620 lines, up from 10,500, for the
    lane code.

  t/run.raku passes 1,997 of 1,997, and 1,997 of 1,997 with
  `RAKUPP_SELFPACK_MIN=1`, which packs every Num array. `t/exe/fuzz.raku`
  passes 326 of 326, 70 of them new array programs held to the interpreter with
  packing off. `t/regression/selfpack-arrays.raku` agrees with Rakudo.
- **A loop in a top-level block knows the top level's types** (59764c5a).
  Under `--exe -O`, a loop in a bare block, or in a `do` or `try` block, at
  the top level now types the program's top-level variables as a loop at the
  top level does. `my $a = 3e0` is a Num there, so `$a / $b` is a float
  division and the loop takes the unboxed lane.
  - Before, a bare block refused the lane or kept an Int lane whose guard
    never held.
  - A `do`/`try` block lost its lane when it became a scope of its own
    (37935a34): `t/exe/fuzz.raku`'s 20 `div0` programs, whose loops sit in
    `(try { … })`, have it back (207 lanes of 326, from 187).
  - A block's own `my` of the name still shadows it, in that block and the
    blocks inside it.

  `t/regression/exe-lane-top-types-in-blocks.raku`.
- **A loop that stores into a big packed array no longer logs every store**
  (b9e35683). A loop kernel or `-O` lane that bails puts back the array
  elements it stored, so it logs what each store overwrote. The log used to
  switch to a copy of the arrays only once it held more entries than they hold
  words. Now it switches at a sixteenth, since copying a word costs a fraction
  of logging one.
  - FORTRAN-LESSONS' axpy, `c[i] = 2*a[i] + b[i]` over ten million doubles:
    26.4 → 13.8 ms compiled and 82.3 → 71.4 ms interpreted. gfortran takes
    2.55 ms.
  - A loop that stores a few elements still only logs.
  - docs/dev/findings/FORTRAN-PACKING-2026-11-07.md has the kernels against
    gfortran 16.2.

- **An untyped Array of plain Ints keeps them as 8-byte words** (6501ade2;
  docs/dev/experiments/SELFPACK-EXPERIMENT.md), in the interpreter, as one
  of Nums keeps doubles, and `my @a = LO .. HI` fills the words from the
  Range without building a Value. None of a `my int @a`'s rules shows: a
  Bool stays a Bool, a result past 64 bits is a big Int, a gap is holes,
  and each of those unpacks the array. Against 62474b1f, interpreted, least
  of 7 runs: a sieve to 2M 2,396M → 1,395M instructions and 197.8 → 107.2
  MB; `my @a = 1..2_000_000` summed by index 617M → 378M and 72.1 → 24.5
  MB. A million Ints through `.map`, `.sort` and `.grep` cost more, 3,974M
  → 4,075M and 192.5 → 207.8 MB: the array packs and unpacks. Compiled code
  packs Nums only. `RAKUPP_NO_SELFPACK_INT=1` turns the Int kind off alone.
  An Array also keeps its `.WHICH` when its storage changes form, which a
  Num array refilled with more elements did not.
  `t/regression/selfpack-int-arrays.raku`. No array packs itself while
  worker threads run (00b2cafa, 7ad1c88e, under Fixed: crashes).

- **A method nothing takes, `.throw` and `die` cost less** (104ce4d2,
  9debac5c). X::Method::NotFound is thrown after the dispatch chain has
  returned, and `.?`, `».?`, `.*` and a coercion's other routes take the
  miss back unthrown: `try { Int.no-such-method }` 1,583K → 602K
  instructions, `Int.?nope` 1,244K → 20K, a `Foo()` coercion through COERCE
  1,186K → 38K. `.throw` and the built-in `die` are raised where the frames
  are small: `.throw` 4.0M → 0.6M instructions, a `die` in a method 1.5M →
  0.96M; perf-guard's method kernels −0.5 to −0.8%. With 104ce4d2, a hyper
  call over an Array or a Hash stores a Nil answer as Any, as Rakudo's does.

- **A call inside a `--cnp` kernel passes a native as a native** (a7d16c43).
  The kernel boxed each argument plain, so `f($n % 3)` with `my int $n`
  took a multi's `Int` candidate from the tier-up on, where the interpreter
  and Rakudo take `int`, and missed the dispatch cache the interpreted
  iterations had filled: `multiwhere` under `--cnp` 288 → 188 ms
  (interpreted 191), `multiwhere-steady` 2,130 → 1,382 ms. And `+$n` of a
  native boxes, as Rakudo's does.

### Fixed: silent wrong answers

- **`%%` with a width pads its percent sign** (a8f46ba4): `sprintf("%5%|%-5%|")`
  was "%|%|", where Rakudo has "    %|%    |"; `%05%` zero-pads. Finding E8 of
  the review of src/. `t/regression/sprintf-percent-takes-width.raku`.
- **An `exit` in a regex's code block ends the program** (1fae9cc8): `"abc" ~~
  / a { exit 3 } b /; say "still running"` said still running and ended with
  0 — in a `{ }` block, a `<?{ }>` assertion, a `<{ }>` pattern and a grammar
  rule alike. Finding A3 of the review of src/.
  `t/regression/regex-block-exit-leaves.raku`.
- **`polymod` treats a divisor the same whatever the invocant** (9454d20f):
  `(2**70).polymod(0)` and `5.polymod(0 xx *)` are refused, where they were
  (2**70) and (); `(2**70).polymod(1, 10)` ends at the 1; `(2**100).polymod(
  2**70)` divides by 2**70, where it divided by the int64 maximum. Finding D5.
  `t/regression/polymod-divisor-rules.raku`.
- **`.pick(-1)` and `.combinations` over a Range of sizes** (6f4bee22):
  `(1..5000).pick(-1)` is empty, where it was all 5000; `(1,2,3).pick(-1)` is
  refused, where it was an empty Seq; `(1,2,3).combinations(
  -9223372036854775808..1)` is the 4 there are, where it did not come back.
  Findings D8 and D7. `t/regression/pick-negative-and-combinations-range.raku`.
- **`nqp::div_i` and `nqp::mod_i` of the int64 minimum by -1** (3178a8ca)
  answer the minimum and 0 on every machine, where x86-64 trapped. Finding E5.
  `t/regression/nqp-div-mod-by-minus-one.raku` (which an arm64 machine passed
  before too).
- **A string escape past the last codepoint is a compile error** (91f64325),
  as on Rakudo: `"\x[110000]"` was a Str of four bytes that are no UTF-8.
  Finding G8. `t/regression/string-escape-past-last-codepoint.raku`.
- **A `**` count that no native integer holds is a compile error, and so is
  `**^0`** (03b3879f): `/a ** 2..99999999999999999999999/` matched ｢aaaa｣,
  `/a ** 99999999999999999999/` nothing, and `**^0` was read as `*`. Finding
  F5. `t/regression/regex-quantifier-count-edges.raku`.
- **An error a user `infix:<OP>` raises reaches the caller of `OP=`**
  (31565ae4): `sub infix:<+>(A $a, $b) { die "boom" }; my $x = A.new; $x += 1`
  dropped the boom, ran the built-in `+` and left $x a Num. Only a call the
  operator declined falls back now. Finding A4 of the review of src/.
  `t/regression/op-assign-infix-error-propagates.raku`.
- **sprintf's integer directives at the edges** (a8ac64a6): `sprintf("%d",
  1e30)` is 1000000000000000019884624838656, where it was the int64 maximum
  (and `%x`, `%o`, `%b`, `%u` the same); an infinite or NaN argument is refused,
  where it printed that maximum and 0; `%c` refuses -1 and 0x110000, where each
  became four bytes that are no UTF-8. Findings E2 and E3.
  `t/regression/sprintf-integer-directive-edges.raku`.
- **`chrs` refuses what is no codepoint** (3d5ae806), as `chr` does: `chrs(65,
  -1)` and `(65, 0x110000).chrs` were Strs of invalid UTF-8. Finding E3.
  `t/regression/chrs-refuses-non-codepoints.raku`.
- **A string's `:N<…>` radix that no int holds is no number** (ab615543):
  `+":4294967298<11>"` was read in base 2 and answered 3. Finding B2.
  `t/regression/radix-prefix-too-long-is-no-number.raku`.
- **`--target=js`: a NUL before a digit, and a Num from 1e15** (44502bd4):
  `"a\x[0]1b".ords` was (97 1 98) and `say 1e15` 1e+15; both are the
  interpreter's answers now. Findings H2 and H3.
  `t/regression/js-nul-before-digit-and-num-boundary.raku`, which
  `t/js/run.raku` transpiles.
- **A `temp` or `let` of an enclosing block is restored when an inner block's
  LEAVE dies** (fbfa041a): `my $x = 1; try { { temp $x = 2; { LEAVE { die "L" };
  die "B" } } }; say $x` said 2 — the inner block left without closing its
  scope, and the enclosing one drained its restores against it. Finding A10 of
  the review of src/. `t/regression/temp-restored-when-leave-dies.raku`.
- **`$blob[0] += 1` is refused** (9d2cf3bf), as `=` is: the in-place lane for a
  Buf element took a Blob too, and changed it. Finding A9.
  `t/regression/blob-element-op-assign-refused.raku`.
- **A subrule's action method sees the span its `<(` or `)>` marks, once**
  (016f8d57): `token x { a <( b }` over "abc" called `method x` with "bc" from
  1 to 0, then again with the right match. Finding F1.
  `t/regression/subrule-action-sees-capture-span.raku`.
- **`.log(0)`, `.log(1)`, `.words(-1)`, `.lines(-1)` and a `.substr` length
  near the int64 maximum** (6d62482c): `5.log(0)` is -0 and `5.log(1)` a
  division by zero, where both took a base of 0 for none; a negative limit is
  no words or lines, where it was all of them; and `"abc".substr(1,
  9223372036854775807)` is "bc", where it was empty (Rakudo dies there, on the
  overflow this had). Findings D3, D4 and D1.
  `t/regression/method-argument-edges.raku`.
- **`[max]` and `[min]` over an Int Range that excludes the int64 minimum as
  its end** (96c81b9a) are -Inf and Inf, where the end wrapped and they were
  9223372036854775807 and the start. Finding B1.
  `t/regression/range-reduce-excludes-int-minimum.raku`.
- **A `use` that failed fails again** (7e9c0387): `try EVAL 'use No::Such';
  EVAL 'use No::Such; say "alive"'` printed alive — the name was entered as
  loaded before the search, and stayed. Rakudo dies both times. Finding C2 of
  the review of src/. `t/regression/failed-use-fails-again.raku`.
- **`-$obj` negates what the object's `Numeric` answered as what it is**
  (0c64680d): a `Numeric` of 2**100 gave -9223372036854775807, one of 1/3 a
  Num, one of 1+2i a real. Finding C3.
  `t/regression/prefix-minus-object-keeps-numeric-kind.raku`.
- **`return-rw` wrote into, or read from, the frame it had just left**
  (7a09c596). When a routine returns, its frame goes back to a pool and its
  variables are cleared. Two paths used one of those variables afterwards.
  - Assigning through an `is rw` call wrote the value into the returning
  routine's own copy of a sigilless parameter.
  `sub raw-id(\c) is rw { return-rw c }; sub set(\c, $v) { raw-id(c) = $v; c }`
  does that.
  - A `return-rw` of the routine's own local was read back only after the
  frame had been cleared.

  On most systems the freed memory still held the old bytes, so nothing
  showed. musl's allocator reuses it sooner:
  `t/regression/rw-sub-lvalue.raku` crashed with SIGSEGV on linux-aarch64-musl
  in CI. Both bugs are older than this release's other changes, and ASan
  found them only once it could see the engine's own pools free memory
  (f3096c7d: an ASan build now hands every slab and list block back to the
  allocator).
- **Right after `await start {…}`, a worker still exiting counted as running
  code** (578572c6). For as long as its thread took to tear down:
  - `my $b := $a` would not share `$a`'s cell, and `$b.VAR.default` died;
  - a callee did not see a `my $*X` declared later in its caller's frame.

  Both depended on timing, which is why CI's Linux legs failed
  `scalar-alias-keeps-type.raku` or `dynamic-var-memo.raku` now and then.
  The checks that ask whether another thread can be running code now count
  worker bodies, which end when the body returns.
  `t/regression/worker-teardown-is-not-a-running-body.raku` makes the
  teardown slow on purpose (`RAKUPP_WORKER_EXIT_DELAY`).
- **Under `--exe`, a `do { … }` or `try { … }` block in an expression was not
  a scope of its own** (37935a34), as a bare block is. Two things came of it:
  - At the top level, a `my` inside one that shared a top-level variable's
    name assigned that variable. `my $j = 7; my $r = do { my $j = 100; $j }`
    left `$j` at 100 compiled, and at 7 interpreted.
  - A C-style `loop (my $a = 0; …)` inside one did not build, with or without
    `-O`: the generated C++ assigned `v_sa` and never declared it.

  A top-level `do` block that declares a dynamic (`my $*x`) now runs bundled
  with the interpreter, as a bare block there already did. Compiled natively,
  it died with `Undefined routine` when the block also declared the sub that
  read the dynamic. `t/regression/exe-do-try-block-scope.raku`.
- **A `for` loop over an array that another thread was pushing to could crash**
  (9b7a9824). Before looping, `for` checks the list for a literal `IterationEnd`.
  It read the array without the lock `push` takes, so a push that moved the
  buffer left the check reading freed memory. The values a loop sees while
  another thread grows its array are still unspecified, but the runtime no
  longer crashes. It crashed now and then on linux-aarch64-musl in
  `t/stress/ub-iterate-during-push.raku`, and an ASan build with the pools off
  reported it in 1 of 12 runs; it now runs 40 of 40 clean.

- **A `constant` naming a type is that type in a signature** (28257097;
  issue #220). `my constant Alias = Foo::Bar; sub g(Alias $x) { }` gave a
  parameter whose `.type` was a type named Alias, `=== Foo::Bar` False,
  and a signature rendered `:(Alias $x)`; Rakudo resolves the constant at
  compile time and answers Foo::Bar. The binder and the return check
  already resolved the name per call; `.type`, the parameter's and the
  signature's rendering, `--> Alias`, `.returns` and `.signature.returns`
  now resolve it in the routine's closure too, so a role's method in `class
  RI does R[Int]` has an `Int $x`. Found beside it, the binder dropped a
  parameterization: `constant AI = Array[Int]; sub f(AI $x)` took an untyped
  Array, and `multi m(AI $x)` won over `multi m(@x)` for one; both refuse
  it now, as Rakudo does. t/regression/constant-type-alias-in-signature.raku
  agrees with Rakudo 2026.09, interpreted, under `--jit`, `--cnp` and
  `--exe`.

- **`Array.WHICH` and `List.WHICH` are identity, as `===` is** (266d37c6,
  92561fe1; issue #221). They were the type and the elements joined by a space:
  `@a.push(3)` moved `@a.WHICH`, two arrays holding 1, 2 had one WHICH and
  were one element of a Set or a Bag, and `[1,2]`, `["1","2"]` and
  `["1 2"]` were all `Array|1 2`. An Array, a List or a Seq now identifies by
  its payload, which every copy shares and a push or a refill leaves in
  place; a typed one is `Array[Int]|…`, `Empty` is still one object, and a
  Capture and a Junction are still values. An identity is a serial now, not
  an address, which the next body took once a temporary was gone: `(1,2).WHICH
  eq ('1','2').WHICH` was True, as were two temporary objects, Hashes, Bufs
  and Instants. A Set of 200,000 objects takes 0.058 s where it took 0.050,
  and each live body asked for its WHICH holds about 42 bytes more. Found beside it, `(elem)`
  flattened the list it searched: `@b (elem) (@b.item,)` was False and
  `2 ∈ (1, (2, 3))` True. `t/regression/issue-221-array-list-which-identity.raku`.
- **`Positional[Int] ~~ Positional[Mu]` is True** (28824bb7; issue #222).
  Two type objects of a built-in parameterized role matched only with
  identical arguments, which is right for a class (`Array[Int] !~~
  Array[Numeric]`) and wrong for a role: Rakudo asks each argument on the
  right to accept the one on the left. A `:D` argument on the right takes
  only itself, since the left one is a type object; a nested
  parameterization asks again a level down. PDF::COS::Tie's
  `$att.type !~~ Positional[Mu]` warned four times on `use PDF::Content`.
  `t/regression/issue-222-parameterized-role-arguments-smartmatch.raku`, 52
  rows against Rakudo 2026.09.
- **A `--> Int:D` after a parameter is checked** (32b1ea01). Only a `-->`
  that opened the signature kept its smiley, so `sub j($p --> Int:D) { Int }`
  returned the type object Rakudo refuses, and the signature read
  `($p --> Int)`. `t/regression/signature-text-names-types-as-raku.raku`.
- **A sub beside a routine its scope imports is a redeclaration**
  (eb574770; issue #230). `unit module Mine; use Other; sub run-word {…}`,
  where Other exports a `run-word`, compiled and kept the local sub; Rakudo
  refuses it with "Redeclaration of symbol '&run-word'.", and in the
  reporter's 2,000-line module calls reached the imported one, so the output
  changed with nothing said. Every import road stepped aside for the local
  name, and a `sub EXPORT`'s map was bound over it. Now it is
  X::Redeclaration in either order: for `sub`, `my sub` and `our sub`; in a
  module, the mainline, a block, a routine body, or a class or package body;
  after `import`; for a `sub EXPORT`; and in `--aot` and `--exe` binaries.
  The error names the `use`'s file and line. A multi beside an imported sub,
  or a proto written after the import of a group, is `Redeclaration of
  routine 'f'. Did you mean to declare a multi-sub?`, as on Rakudo; a proto
  written before it takes the imported candidates (f395b6eb: eb574770 had
  refused it too, and Roast's S11-modules/import-multi.t with it). Two
  multis still merge, a local sub still completes an imported stub, and a
  selective export the `use` did not ask for, `need`, `use M ()` and a `use`
  in another scope still clash with nothing. It is raised when the `use` runs, so there is no
  `===SORRY!===` header, and a `use` in a routine body reports it at the
  routine's first call. `t/regression/import-over-local-routine.raku`, 38
  checks against Rakudo 2026.09.
- **A colonpair in a `«…»` or `qww` word list keeps its value** (5f6d78e4;
  issue #231). `« :x[1, 2] »` was the two words ":x[1," and "2]", where
  Rakudo has `:x([1, 2])`: the word ended at the first blank, so the pair
  never formed. PDF::Content's `my Array enum ColorName « :Aqua[0, 1, 1] … »`
  died on a type check, so `use PDF::Content` failed on its first line; an
  untyped enum or a hash took the fragments for its names. In every
  quote-protected list (`« »`, `<< >>`, `qww`, `qqww`, `Qww`, `q:ww`, `Q:ww`
  and a `%h«…»` subscript) a colonpair is now code, as Rakudo lexes it. A
  value group glued to the key, `(…)`, `[…]`, `{…}`, `<…>`, `<<…>>` or `«…»`,
  belongs to the pair, blanks and quotes and nested brackets included, and is
  code even in `qww`, which leaves bare words alone. A pair may start mid-word
  (`a:b` is ("a", :b)), pairs may chain (`:x:y`), and the next character after
  the value starts a new word (`:x[1,2]y` is (:x([1, 2]), "y")). A lone pair
  is that Pair (`qww<:x>` is `:x`). `qw`, `q:w`, `qq:w` and `<…>` still split
  at blanks. The pair is read by the ordinary colonpair parser, which brought
  four fixes to every colonpair: `:x<1/2>` is a RatStr and `:x<1+2i>` a
  ComplexStr (both were plain numbers); `:x<<a>>` is "a" (it was "<a>");
  `:x«a :b»` holds a Pair and splits what it interpolates; and `:!x[1]` and
  `:42x<a>` are Rakudo's compile errors, where they indexed the pair at run
  time. `t/regression/wordquote-colonpair-bracket.raku`, 124 checks against
  Rakudo 2026.09.
- **`--> Buf` refuses a Blob, `--> Hash` a Map and `--> Rat` a FatRat**
  (56a7962d), as Rakudo's return check does, interpreted and compiled. The full
  check took each sibling for the type; the compiled fast check
  (rtTypedFast's Rat) took a FatRat too, and so `my Rat $r = FatRat.new(1, 2)`
  stored. A `Buf` or `Hash` parameter still takes a Blob or a Map (left open).
  `t/regression/return-type-sibling-refused.raku`.
- **A `rule { … }` or `token { … }` kept in a variable, or passed to a
  routine, matches as one** (c2ec4411): `my $r = rule { a b }; 'a b' ~~ $r` was
  Nil and 'ab' matched, in both engines; a written value lost its kind on
  the way into the variable or the argument list.
  `t/regression/anon-rule-value-keeps-sigspace.raku`.
- **`%h{@b.item} = 1` stores one key** (6e8cdfbe), as the read and `%h{$x} = 1`
  did: the assignment's slice branch took any list a method answered for
  many keys. `t/regression/itemized-list-hash-key-assign.raku`.
- **`run` and `shell` refuse a named argument they do not take** (db0fdbca):
  `run(…, :ENV(%env))` ran the child with this process's environment, and a
  whole FatRoast campaign ran against the wrong directory unnoticed. It is
  X::Multi::NoMatch with Rakudo's candidate, as on Rakudo; `run(:timeout)`,
  rakupp's own, stays, and Proc::Async's `.start` is lenient in both
  engines. `t/regression/run-refuses-unknown-named.raku`.
- **`* ~~ D` curries for a user class with its own ACCEPTS** (b9c337a0), as `* ~~
  Int` does: it asked D.ACCEPTS(*) and answered a Bool, so `.map(* ~~ D)`
  died. `t/regression/whatever-curry-past-user-accepts.raku`.
- **A ternary statement's regex branch matches `$_`** (5d7e8be9): `False ?? /q/
  !! /c/;` left `$/` untouched in the interpreter, where Rakudo and `--exe`
  match. `t/regression/sunk-ternary-regex-matches.raku`.
- **A `let` is undone when a LEAVE dies while its routine unwinds** (2a32bb59),
  for a sub and a method; it kept the new value.
  `t/regression/let-undone-when-leave-dies.raku`.
- **A class's candidate overrides a role's only when the required named
  arguments match too** (370e0b4d): `m($a)` in the class replaced the role's
  `m($a, :$cast!)`. `t/regression/role-candidate-required-named-key.raku`.
- **An unpassed optional parameter typed by a subset is checked** (7c69a48c): it
  holds the subset's nominal type object, which the `where` must accept,
  with Rakudo's message; it bound the subset's own type object unchecked.
  `CN ~~ CN` is True. `t/regression/optional-subset-param-default.raku`.
- **A native return type is checked** (393aa64e), interpreted and compiled:
  `sub f(--> num) { "s" }` answered "s", where Rakudo cannot unbox it; a
  NumStr answers its Num and a Bool its Int.
  `t/regression/native-return-type-checked.raku`.
- **A numeric operator on a Whatever value dies** (1f5ed33a), "Cannot resolve
  caller Numeric(Whatever:D: )", as on Rakudo: `my $w = *; $w + 1` was 1 and
  `-$w` -0. `t/regression/whatever-value-not-numeric.raku`.
- **A Pair passed to `run` as a positional is an argument** (04db6160), "a\t1";
  it was read as an adverb and dropped.
  `t/regression/run-positional-pair-argument.raku`.
- **`%h{(1..2).item} = 1` stores one key** (2cbd6521), as `%h{$(1..2)}` does.
  `t/regression/itemized-range-hash-key.raku`.
- **`--exe`: `constant @L = (2, 4)` is a List** (84afd3c1), where it said Array
  and printed `[2 4]`. `t/regression/list-constant-native.raku`, built
  natively by t/run.raku.
- **`exit` runs no LEAVE phaser** (50f0b0bd), interpreted or compiled: `for ^2 ->
  $i { LEAVE { say "leave$i" }; exit 0 if $i == 0 }` printed leave0, where
  Rakudo runs the END phasers and ends. `t/regression/exit-runs-no-leave.raku`.
- **A typed `$` parameter's `.VAR` is its value** (019f922c): `sub t(Channel $in)
  { $in.VAR.^name }` said Scalar, Rakudo Channel; an Iterable is still
  itemized. `t/regression/typed-param-var-is-value.raku`.
- **A Whatever held in a variable stays a Pair's key** (ae41bc63): `($w => 1).raku`
  was `"*" => 1`. `t/regression/whatever-value-pair-key.raku`.
- **A Pod block's `.Str` and `.raku` are Rakudo's** (7279b2ad), `Pod::Block::Named<…>`
  and the constructor that builds it, where both were its text; `V<…>` is
  text run into its neighbours. `t/regression/pod-block-str-and-raku.raku`.
- **A supply whose own code dies runs its CLOSE phasers before the tapper's
  quit** (e9bb987d), in every whenever arm, and a `done` in it before the tapper's
  done; a source's quit passing through still reaches the tapper first.
  `t/regression/supply-close-before-quit.raku`.
- **Code cued on the scheduler that dies is reported and ends the process**
  (d3ab58de), status 1, as Rakudo's scheduler does; it was silent and the
  program ran on. `t/regression/scheduler-cue-die-reported.raku`.
- **A phaser written last makes the value Nil** (592afa33): `sub f { 42; LEAVE { }
  }` answered 42 and `(1, 2).map({ $_ * 2; LEAVE { } })` (2 4).
  `t/regression/phaser-written-last-is-nil.raku`.
- **A native int operator wraps with a folded literal** (e82801e8), interpreted
  and compiled: `$x * 2**62` on a native 3 answered 13835058055282163712, where
  Rakudo folds `2**62` and wraps. `t/regression/native-int-folded-literal.raku`.
- **A value-parameterized role matches its type** (1c681ec5): `R2[1] ~~ R2[Int]`,
  a class doing R2[1], and `.does(R2[1])` were False.
  `t/regression/value-role-argument-accepts.raku`.
- **`callsame` from a role's method stops at a role it does** (d6c9e30c), as
  Rakudo's: it called the composed-away method. `t/regression/role-callsame-skips-composed-role.raku`.
- **`.^find_method` and `.can` on Promise, Channel, Supply, Lock, Semaphore,
  Thread and the code types answer from Rakudo's table** (cd191fb1): any name was
  found; `Cool.can('chars')` was empty. `t/regression/find-method-from-table.raku`.
- **An itemized Range is one element** (21111219): `my @a = (1..2).item`, `[$(1..2)]`
  and `.flat` spread it, and a destructuring spread an inner Range.
  `t/regression/itemized-range-stays-one.raku`.
- **A `fail` in a `start` block breaks its promise** (fa0cc7aa); it was kept with the
  Failure. `t/regression/fail-in-start-breaks-promise.raku`.
- **A sunk `start` that dies is reported and ends the process** (bc6faf15), status 1,
  as Rakudo's; it was silent. `t/regression/sunk-start-reported.raku`.
- **A tapper that dies on an interval's or a Channel's value goes to the
  scheduler** (ea460d2a), reported with status 1 or to `uncaught_handler`; it quit
  the supply. `t/regression/tapper-death-to-scheduler.raku`.
- **A `$var` in a `regex`, `token` or `rule` value matches its value** (c7c4e564):
  `my $w = "b"; "ab" ~~ regex { a $w }` was Nil, and so was a token a sub
  returned over its parameter. `t/regression/regex-value-variable-atom.raku`.
- **An anonymous `rule` or `token` keeps its adverbs in `<$r>` and `/ $r /`**
  (853b606b): `"x a b" ~~ /<$r>/` over `rule { a b }` matched nothing; its `.raku`
  is `rule { a b }`. `t/regression/anon-rule-interpolated-keeps-kind.raku`.
- **A FALLBACK does not take a method Any has** (34e48087): `W.new.first` and
  `.elems` answered "fb:first" and "fb:elems"; `.throw` and its kin go to
  the FALLBACK of an object that is no Exception.
  `t/regression/fallback-after-any-methods.raku`.
- **A FIRST or INIT written last is the block's value** (8e5b2dc0), on every pass:
  `(1, 2, 3).map({ $_; FIRST { 7 } })` was (1 2 3); a FIRST runs before an
  ENTER in a called block. `t/regression/first-init-written-last-value.raku`.
- **A `fail` in a block written at the mainline throws** (8f0b138e), where it
  returned a Failure from the routine that ran the block.
  `t/regression/fail-in-mainline-block-throws.raku`.
- **Closing a supply block's tap calls no `done`** (e1bd580c), as Rakudo's; the
  inner taps the close ended called it. `t/regression/closed-tap-calls-no-done.raku`.
- **`~` of two buffers of one type keeps it** (a72b133c): utf8 ~ utf8 was a Buf,
  Blob ~ Blob a Buf, and a utf16 beside another buffer a Str or an error;
  any other pair is a plain Buf, and `~=` answers the same.
  `t/regression/buffer-concat-keeps-type.raku`.
- **A program's `multi` on a built-in prefix joins the built-in** (25f02957):
  `multi prefix:<->(Str $x)` was never asked for `-"a"`, which died, and
  `prefix:<->(3)` reached it alone; `&postfix:<++>` and its kin were Any.
  `t/regression/user-multi-on-builtin-prefix.raku`.
- **Two imports of one name in a block keep the last** (b8d8799d), as the
  mainline did: `{ use A; use B; f() }` called A's.
  `t/regression/block-import-last-wins.raku`.
- **A block's or an EVAL's `constant` does not shadow a CORE term outside it**
  (1c8c779c): after `{ constant Less = 42 }`, `Less` was 42 everywhere.
  `t/regression/block-constant-not-over-core-term.raku`.
- **An INIT in a routine runs once, at program start** (a5cb94fa), though it reads
  a mainline variable with an initializer: `my $n = 0; sub g { INIT { $n++ } }`
  ran it on each call. `t/regression/init-in-routine-runs-once.raku`.
- **A built-in that takes a slurpy or Mu takes a Junction whole** (3f7f2856):
  `@b.append(1|2)` appended 1 and 2, `Set.new(1|2)` was a junction of Sets.
  `t/regression/builtin-takes-junction-whole.raku`.
- **`.map` binds an `is rw` parameter to the element** (0579b6c2): `@a.map(&inc)`
  and `@a.map(&postfix:<++>)` left @a as it was.
  `t/regression/map-rw-param-binds-element.raku`.
- **A Nil through an untyped element's alias resets it to Any** (649cb2b1):
  `my $e := @p[0]; $e = Nil` left Nil in @p, and a Hash's value the same.
  `t/regression/element-alias-nil-resets.raku`.
- **A list assignment into a typed variable declared before checks it** (73940d6e):
  `my Int $a; ($a, $z) = "la", 2` stored "la", and a `:D`, a `where` and a
  coercion were passed over too. `t/regression/list-assign-checks-typed-scalar.raku`.
- **`.first`'s `$_` is the Array's element** (ba6f7edf): `@a.first({ $_ = 9; True })`
  wrote nothing and answered 1. `t/regression/first-topic-aliases-element.raku`.
- **A typed element written through `.hyper.map`, `.hyper.grep` or a `.kv`
  loop answers to its type** (4c47943e), and a typed Hash's value under `.kv`:
  each stored "x" into a `my Int @a`. `t/regression/typed-element-alias-guards.raku`.
- **`.polymod` takes a Junction divisor whole, and a Real stops at 1** (fd4495e3):
  `1.polymod(2 & 3)` is `(all(1, 1) 0)` where it threaded the call, and
  `2.5.polymod(1, 2)` is `(2.5)` where it was `(0.5 0 1)`.
  `t/regression/polymod-junction-and-real-steps.raku`.
- **An element type with a smiley is checked whole** (3341d028): `my Int:D @d;
  @d.push(Int)` stored the type object, and an `Array[Str:D]`'s element
  took one or a Nil; a refusal says "expected Int:D".
  `t/regression/smiley-element-type-checked.raku`.
- **`%h.values.map` binds an `is rw` parameter to the hash's value** (07e940ce):
  `-> $v is rw { $v++ }`, `&inc` and `-> \v` left %h as it was.
  `t/regression/hash-values-map-rw-param.raku`.
- **`andthen`'s `$_` answers to a typed variable's type** (43dbcefb): `my Int $x;
  $x andthen $_ = "s"` stored the Str, as `with` once did.
  `t/regression/andthen-topic-typed-variable.raku`.
- **A role a role does is asked about a multi beside an only** (57dad570): `role
  R does S` bringing an only `m` beside S's multi `m` was taken, and two
  parameterizations are named `(A, A)`. `t/regression/role-clash-through-role.raku`.
- **A Date or DateTime field that is no number is refused** (e8a8ba53):
  `Date.new(2015, "x", 1)` was month 0, an hour "x" midnight, and a Str
  timezone beside a timestamp a number. `t/regression/temporal-str-field-refused.raku`.
- **An `exit` on a worker thread runs the END phasers** (e205f9ae), and so does an
  unhandled error in cued code; `start { exit 3 }` ended the process with
  none run. `t/regression/worker-exit-runs-end.raku`.
- **An assignment through a list literal's item answers to the variable's
  type** (d5186165): `my Int $a; ($a, 2)[0] = "l"` stored the Str, and a Nil
  reset it to Any, not its default. `t/regression/list-literal-item-typed-assign.raku`.
- **A `where` clause is asked of a store through an alias** (5932b773): `my $w :=
  $wh`, `with $x { $_ = … }` and an `is rw` parameter stored past it.
  `t/regression/where-alias-checked.raku`.
- **`for $=pod` takes one block at a time** (3d4a3a91), where it made one pass
  with the whole list. `t/regression/for-over-pod-variable.raku`.
- **`=finish` is no block of `$=pod`** (57cc8291): one pod block and a `=finish`
  section made two. `t/regression/pod-finish-not-a-block.raku`.
- **A `flatmap` block that answers a `gather` spreads its elements** (0d87a53e;
  issue #235). `(1, 2).flatmap({ gather { take $_ } })` was `()`: flatmap read
  the result's element buffer, which a gather nothing has pulled from yet
  leaves empty. Getopt::Long makes a flag's receivers with `gather for` and
  collects every option's with `.flatmap`, so it refused each declared flag
  ("Unknown option --version") and its own test suite died on its first line.
  `t/regression/flatmap-of-gather.raku`.
- **`flatmap` is `map` then `.flat`** (5a0e9868), as Rakudo defines it. It
  spread each result one level its own way: a nested list stayed nested
  (`(1, 2).flatmap({ ($_, ($_,)) })` was `(1, (1,), 2, (2,))`), an itemized
  list, an Array's element and an Array inside an Array were spread where
  `.flat` keeps them whole, and a Hash stayed one element where `.flat` gives
  its pairs. `t/regression/flatmap-is-map-then-flat.raku`.
- **A `#=` after a routine's or package's closing brace documents it** (983b9524):
  `~&f.WHY` of `#| a` / `sub f {` / `}` / `#= b` was "a", not "a\nb". A
  declarator block's `.raku` is its constructor, naming its declarand, and a
  `#|{ … }` folds its lines. `t/regression/declarator-doc-after-body.raku`.
- **The JavaScript runtime's `substr` reads a start and a length as Rakudo
  does** (b07f37e2): `"abc".substr(-2)` answered "bc", and `"abcd".substr(1, *-1)`
  "bcd". `t/regression/substr-start-and-length.raku`.
- **`.flat` keeps an itemized Hash whole** (689728bf): `my $h = %(b => 2); ($h,
  1).flat` was (:b(2), 1), where Rakudo keeps `${:b(2)}`; a Hash a list holds
  bare still spreads. `t/regression/flat-keeps-itemized-hash.raku`.
- **The JavaScript runtime's Set iterates as its Pairs** (8f55e40a), as a Bag does:
  `set(3).map({ .key })` was (Any,), and `for set(3)` saw 3. Its `.flat`
  takes `:hammer`. `t/regression/set-iterates-pairs.raku`.
- **A compiled program steps a Buf's byte as the interpreter does** (9b0073c8)
  when the subscript counts from the end or the Buf is an element:
  `$b[*-1]--` died "Index out of range", and `@a[0][0]++` made the Buf an
  Array. `t/regression/exe-buf-element-step.raku`.
- **A class's `does W['B']` composes the candidate the arguments fit**
  (c0aa3e0e). With `role W['A']` beside `role W['B']` the class got W['A']
  and none of W['B']'s methods: a literal parameter took any value of its
  type, and the earliest candidate won (a run-time `but W['B']` was right).
  The choice is Rakudo's multi-dispatch over the candidates' signatures now:
  the narrowest types (an untyped role parameter is Mu), then a literal,
  `where` or captured type that accepted, in declaration order, then the one
  taking exactly that many arguments; none that fits, or two still tied, is
  X::Role::Parametric::NoSuchCandidate, where `does W['C']` and
  `role R[$x]` beside `role R[$y]` were taken silently.
  `t/regression/role-group-candidate-by-value.raku`.
- **An `@` parameter that is `is copy` refuses what its sigil refuses** (63b92af7):
  `sub c(@a is copy) { }; c(1)` made a one-element Array of the 1.
  `t/regression/copy-array-param-refuses-scalar.raku`.
- **A compiled routine binds an `@` or `%` parameter as the interpreter
  does** (ae3321f2), with or without -O: `sub u(@a)` given an Int held the Int,
  an unpassed `@a?` held Any, and an `is copy` one shared the caller's
  Array, its push reaching the caller. `t/regression/exe-sigil-param-binding.raku`.

- **Natives in multi dispatch are ranked as Rakudo ranks them** (52dc8d0c,
  a1706cb7, 3be0a0dd). A native parameter takes a native of its own family
  and never one of another (a `my uint` is no `int`, a `my int` no `uint`);
  a native argument takes its family's candidate over every boxed one,
  whatever `where` or smiley that has; a boxed value takes any boxed
  candidate over a native one, and a lone `multi z(int $x)` is
  X::Multi::NoMatch for a boxed 3. Before, `multi e(int)` lost `e($n)` to
  `multi e(Int $x where * > 0)`, and a boxed 3 took `multi f(int $x)` over
  `multi f($x)`. A native array's element handed to a routine is the native
  it holds: `f(@a[$i])` of a `my int @a`, and what `.map`, `.grep` and
  `.first` give their block. Compiled dispatch under `--exe` guards a
  native parameter the same way, where it sent a `my int` to `multi a(Int
  $x)`. Probed against Rakudo 2026.09 with each native kind.

- **A `*@` slurpy flattens a Hash into its Pairs** (b245ef4e), on every
  backend, and a compiled one flattens at all: `sub f(*@a) {…}; f(%h)` bound
  one Hash where Rakudo binds its Pairs, as did `+@a`'s single-argument
  rule and the implicit `@_`. Found by showcase/ledger, with three more:
  `.nude`, `.numerator` and `.denominator` belong to a Rat only; `$*USAGE`
  lists every alias, in Rakudo's order; and `--lint` reads a class past its
  forward declaration.

- **The statements after `await start {…}` no longer run as if a thread
  were live** (3ea02ec5), now and then. A `start` block's worker settled its
  Promise and only then gave back its count of running bodies, so `await`
  could return with the count still 1: `my Int $d is default(7) = 1; my $db
  := $d` then shared no cell and `$db.VAR.default` died "No such method
  'default' for invocant of type 'Int'". The same symptom as 578572c6's, for
  the body's return rather than the thread's teardown, and what failed
  t/regression/scalar-alias-keeps-type.raku or
  worker-teardown-is-not-a-running-body.raku on one Linux leg of CI in some
  runs. The count goes back before the Promise reads as settled.
  `RAKUPP_WORKER_EXIT_DELAY` holds a worker in that window too: with it and
  without the fix both files fail every run.

- **A compiled loop binds a sub-signature's named parameters** (2a6d5752;
  issue #162): `for (b => 2,) -> (:$key, :$value) { … }` said `Nil Nil`
  under `--exe`, with and without `-O`, where the interpreter and Rakudo
  say `"b" 2`. The compiled loop took every name by position; it binds as
  the interpreter's binder does now, through one shared function.

### Fixed: crashes

- **`.base`'s digit count and `.indent`'s amount are capped** (33adda5f) at
  what a Str has graphemes, as Rakudo caps them and in its words:
  `255.base(16, 99999999999)` and `"abc".indent(99999999999)` filled memory
  until the process was killed. Finding D2 of the review of src/.
  `t/regression/base-indent-count-is-capped.raku`.
- **`to-json` of a structure that contains itself is refused** (853fc96e), and
  one nested past the 20000 levels `from-json` reads back: `my @a; @a[0] = @a;
  to-json(@a)` wrote brackets until it was killed (JSON::Fast under Rakudo
  does the same). Finding E1. `t/regression/to-json-of-a-cycle-is-refused.raku`.
- **Ref, PayRef and PRef read the source's pointer before releasing their own**
  (7e251a18) in a copy-assignment: the source may live in what the target alone
  owned, and was read after that was freed. Hidden by the slab pool's free
  list; no test shows it without the pools off. Finding I3.
- **A `<{ code }>` pattern that calls a rule of its grammar parses a second
  time** (9c5c4d82): `grammar G { token TOP { <{ '<foo>' }> }; token foo { a } };
  G.parse("a"); G.parse("a")` died with a segfault at the second parse — the
  pattern's regex is compiled once and kept, and its `<foo>` remembered where
  the first parse's matcher, destroyed since, had found foo. Finding F2 of the
  review. `t/regression/dynamic-subrule-second-parse.raku`.
- **`+<` refuses a count past 2**31** (c6791c72), as Rakudo does and in its
  words ("Error in mp_mul_2d: Value out of range"): `1 +< 9223372036854775807`
  ran, taking memory, until it was killed. Finding A8.
  `t/regression/shift-left-count-is-bounded.raku`.
- **A shaped parameter's dimension past an int64 compiles** (60e9df1f):
  `sub f(@a[99999999999999999999]) {}` ended with "Internal error: stoll: out
  of range". The dimension is the literal's value now, not its spelling, so
  `@a[0x10]` is 16, where it was 0, and `@a[1_0]` 10, where it was 1. Finding
  G2. `t/regression/shaped-param-dimension-is-its-value.raku`.
- **An array element written after code that grew the array is still the
  element** (d389b329): `my @a = 1,2; @a[0] += do { @a.push($_) for ^100000; 5 }`
  left @a[0] at 1, where Rakudo has 6, and the process died at exit — the store
  went through a pointer into the block the pushes had freed. The same for
  `||=` on a computed index, `(temp @a[0]) +=`, a `given` or `with` block that
  assigns its topic (a segfault), and `temp`/`let` of an element with an
  assignment (a segfault at the restore). Findings A1, A2 and C1 of the review;
  20 shapes compared with Rakudo 2026.09, Roast 1,425 files and `t/run.raku`
  2,150 checks pass. `t/regression/element-target-survives-array-growth.raku`.
- **A sub-signature on a routine's or a pointy block's parameter no longer
  stops `--exe`** (9102ff01): `sub f(($a, $b))` and `.map(-> ($k, @n) { … })`
  were C++ that clang refused, and no binary was written; the program is
  bundled with the interpreter now. `t/regression/exe-sub-signature-param.raku`.

- **A compiled program's `start` blocks have a `$/` of their own**
  (86a5058f): `my $t = start { for ^10000 { 'a1' ~~ /\d/ } }; for ^10000 {
  'b2' ~~ /\d/ }; await $t` died with SIGSEGV in every run of its `--exe`
  binary, with and without `-O`; interpreted it was fine. A compiled
  closure makes no scope when it is called, so a worker's matches wrote
  `$/` and `$0` into the scope that spawned it while the main thread wrote
  the same slot. Every worker starts in a routine frame of its own now.
  Found by the audit of issue #209, whose program (three workers and the
  main thread walking one directory through one sub) died 20 runs in 20
  and passes 20 in 20. `t/regression/threads-own-match-var-native.raku`,
  `t/race/match-var-threads.raku`.

- **A shared Array refilled from worker threads** (00b2cafa, 7ad1c88e).
  Eight `start` workers each refilling one array with `@shared = ^20` died
  in about 125 runs of 200 (SIGSEGV, SIGTRAP, SIGABRT) once an Int array
  packed itself (6501ade2), and the same program refilling Nums 94 runs in
  100 before that, since a3246b12; a `my int @shared` filled
  before the workers started died every run, where Rakudo 2026.09 prints
  `bad: 0`. No Array packs itself or fills its words from a Range while
  workers are live, and a refill writes back the variable's own body and
  its own `of` block. `t/race/array-refill-shared.raku` refills an untyped
  Int, an untyped Num, a `my int @` and a `my num @` array: 0 deaths in
  1,000 runs.

- **An assignment's result is copied under the slot's lock** (295617a3).
  The store had let its stripe go by then, so beside a second thread's
  store the copy counted a body already freed. Under TSan
  t/stress's private-eval reported it 1 run in 8 and once died in the
  allocator; 62 runs after show neither. A Str of 8 to 15 bytes has a body
  since the 32-byte Value, which is how a plain `$v = "o-" ~ $n` came to
  allocate there; an Array's body was open to the same before.

- **`$b[*-1]` of a Buf under `--exe`** (8913094c; issue #163): `my $b =
  Buf.new(1, 2, 3); say $b[*-1]` died "Index out of range. Is: -1" in a
  compiled program, for a Blob too and for a store `$b[*-1] = 30`, where
  the interpreter and Rakudo answer 3. A `*-2 .. *-1` slice still bundles
  the interpreter.

- **`@!xs = …` in a method compiles under `--exe` again** (5913bf30), as do
  `@.xs = …`, `@!xs .= sort`, a dynamic `@*d = …` and a native `$*n = …`:
  the generated C++ named each through a local that does not exist, since
  500c29e2. `t/regression/attribute-array-assign-native.raku`.

- **`--exe` builds a sub that reads `@_` or `%_`** (fe5426ca). Its C++ named
  `@_` without declaring it, and the build failed outright instead of
  falling back to bundling. Such a sub has the `*@_` and `*%_` they mean
  now, natively, and `.signature` says `:(*@_)`. The interpreter's `@_` is
  lazy when an argument is, as Rakudo's is.

### Behaves like Rakudo

- **Two PDF::Content declarations compile** (1a3f36d1; issues #223 and
  #224), so `use PDF::Content`, and PDF::Lite above it, gets past them. A
  named sub nested in a method takes a `$!attr` parameter
  (`sub STORE($, $!text) { … }`, handed to a Proxy), binding into the
  method's `self` as an anonymous `sub ($!x)` there does; a sub at the top
  level or in a class body is still refused. `my subset S of ::?ROLE:D is
  export(:S) where { … }` reads the enclosing type, where the `::?ROLE:D`
  became a statement of its own and `is export(…)` a call to a routine
  named `export`. `t/regression/issue-223-224-pdf-content-declarations.raku`.
- **A class's FALLBACK answers `.name` again** (e7bbb97c; issue #225, a
  regression since 5.0.0). The built-in arm that makes `42.name`
  X::Method::NotFound threw before the unknown-name path, where FALLBACK has
  run since 0cc5b2bd moved it there; on a user class the arm now hands the
  name on to `handles *`, FALLBACK and `.^add_fallback`.
  `t/regression/issue-225-fallback-gets-name.raku`.
- **A signature names NativeCall's types as their `.raku` does** (32b1ea01;
  issue #220's follow-up): `sub f(Pointer $x)` is
  `:(NativeCall::Types::Pointer $x)`, as on Rakudo, while the type itself
  is unchanged. A coercion renders its target's smiley first,
  `Str:D(Int) $y` (it was `Str(Int):D`), and `--> Str()` as `--> Str(Any)`.
- **A program ends at once past a worker blocked in a read** (17d28f81;
  issue #229). `exit`, or the mainline's end, while a `start` waited on
  `$*IN.read`, `.get`, `.slurp` or an `is native` read(2) that nothing would
  satisfy took 2.2 s: drainWorkers waited out its whole 2 s grace for a
  worker that could not see the shutdown flag, then abandoned it anyway. A
  worker parked in such a call is now counted, and the drain stops waiting
  once every live worker is one: 0.25 s, where Rakudo 2026.09 takes
  0.32-0.44 s. `t/regression/issue-229-exit-past-blocked-read.raku`.
- **A type object where a needle goes is X::Multi::NoMatch** (c73d0b8d):
  `.index(Str)`, `.indices`, `.rindex`, `.contains`, `.starts-with` and
  `.ends-with` died X::TypeCheck::Binding::Parameter about a `$needle`
  parameter. The capture in every X::Multi::NoMatch message now names the
  invocant's definedness (`m(A:D: Str:D)`, where it said `m(A: Str:D)`) and
  a Bool argument as its adverb (`:i`, not `:i(Bool)`).
  `t/regression/needle-type-object-no-match.raku`.
- **A qualified enum's type object gists by its short name** (ced6a8ef),
  `(Idx)` for `B::Idx`, as a class's does.
- **`now` is an exact Rat of nanoseconds** (4c49bc3e), as Rakudo's is, so its
  `.raku` reads back `eqv`: it was a Num, `Instant.from-posix(1793331244.935708e0)`.
  A binary can embed `constant T = now` now. `t/regression/now-is-exact-rat.raku`.
- **`Str.new(1)` dies "Default constructor for 'Str' only takes named
  arguments"** (122eae41), as do Any, Cool, Match, Exception, Capture and
  Signature with a positional, and `"x".new(:value<a>)` is "a".
  `t/regression/default-constructor-positional.raku`.
- **`~` and `sprintf('%s')` of a built-in exception made with `.new` are its
  message** (46c4e957), as `.Str` was: `~X::AdHoc.new(:payload<boom>)` was "" with
  a warning. One with no message says "Something went wrong in (E)".
  `t/regression/builtin-exception-stringifies.raku`.
- **`for Empty -> $x { }` runs** (e00e905c): `Empty` is a term before a block or
  a pointy, as `rand` and `now` are.
- **`$b[1]++` steps a Buf's element** (5ae92da8), wrapping at its width, where it
  died "Index out of range"; one past the end grows the Buf, and a Blob's
  element is refused as Rakudo refuses it, compiled too.
- **An infix on a Whatever value is applied to it** (2d078a02): `my $w = *; $w ~
  "a"` is "*a" and `5 ~~ $w` True, where both curried; only a written `*`
  curries, as for methods. A `.&` call on a written star builds its own
  WhateverCode now (`*.uc.&{ $_ ~ 'one' }`), where it ran the block on the
  star and leaned on that curry. `t/regression/whatever-value-infix-does-not-curry.raku`.
- **Mixing two list-associative operators is refused** (a7739c52): `1 or 0 xor 1`,
  `1 || 0 ^^ 1`, `1 and 0 andthen 1` say "Only identical operators may be
  list associative…", as Rakudo does; `1 min 2 max 3` has Rakudo's message.
- **A signature returns the type of a written return value** (8fbd9e08):
  `sub f(Int $x --> Nil)`'s `.signature.returns` is Nil (it was Mu), `-->
  True` Bool, `--> 42` Int, and `&f.signature ~~ :(Int)` is False.
- **`loop(…)` calls a `&loop` parameter** (6497dca5), as it called a `sub loop`;
  without one, `loop(…) { … }` is refused, as Rakudo does.
- **`=for para` and `=begin para` are a Pod::Block::Named called "para"**
  (a3f00087) holding the Para, as `=para` was, and `--doc=Text` renders a `para`
  block as its paragraphs, not under its name.
- **A Vow's `.keep` and `.break` take their value** (b4cb4a06): `$vow.keep` kept
  the promise with True, where Rakudo dies "Too few positionals passed".
- **`.slurp` of a directory dies "Tried to open directory <path>"** (23822660),
  X::AdHoc as on Rakudo, and `.lines` of one is X::IO::Directory, where it
  answered no lines. `t/regression/directory-slurp-and-lines.raku`.
- **A subset declared in a package is named for it** (5f78f1f3), `my` or not:
  `K::S`, where it said `S`. `t/regression/subset-named-for-package.raku`.
- **A subset's unknown trait is refused** (f59ff84c), X::Inheritance::UnknownParent
  (when the declaration runs; Rakudo refuses it at compile time), and
  `SubsetHOW.new_type(:name<User>)` on a taken name answers `User`, not
  `User+1`. `t/regression/subset-unknown-trait-and-new-type-name.raku`.
- **`.AST.DEPARSE` of a `start` block leaves out its implicit `$/` and `$!`**
  (88751a81), which grew by a pair each round.
  `t/regression/rakuast-start-block-deparse.raku`.
- **Three package gaps** (85a90672): `GLOBAL::.keys` lists the package-scoped
  names (it was empty), a second `module A`, a `module` before a class and a
  `package` after a role are redeclarations, and `P.new` on a package says
  "You cannot create an instance of this type (P)". `t/regression/package-gaps.raku`.
- **A variable inside a string is reported on its own line** (728cf9cb): past
  line 200 it was line 1, and `$?LINE` after a newline in a string, or in a
  heredoc, was a line off. `t/regression/interpolated-variable-line.raku`.
- **`--doc` renders the Pod and runs nothing past INIT** (07dc2ee9), as Rakudo's
  does: it ran the program first. A `DOC` phaser runs only under `--doc`,
  `DOC BEGIN` included. `t/regression/doc-renders-without-running.raku`.
- **X::Str::Numeric and X::OutOfRange made with `.new` have Rakudo's
  messages** (0f3b9feb): the first was (Any), the second wrote its range `1 2`.
  `t/regression/exception-new-messages.raku`.
- **`use Test; sub ok(…)` is a redeclaration** (483370b7), "Redeclaration of
  symbol '&ok'.", and every routine declared twice gets Rakudo's one
  wording, "… Did you mean to declare a multi-sub?".
  `t/regression/test-routine-redeclaration.raku`.
- **An undeclared type-like name before a statement's block is refused at
  compile time** (422df3d1), "Function 'Foo' needs parens to avoid gobbling
  block", for every xblock (`if`, `for`, `when`, …), not only in an EVAL.
  `t/regression/gobbled-block-refused-at-compile-time.raku`.
- **`.AST.DEPARSE` writes `start 5` as written** (a63dab44), not as a block.
  `t/regression/rakuast-start-expression-deparse.raku`.
- **An unknown parent is reported in Rakudo's words** (53837aa5), "'C' cannot
  inherit from 'nosuch' because it is unknown.", and a role's unknown `is`
  is one too, where it was dropped. `t/regression/unknown-parent-message.raku`.
- **`substr`'s out-of-range messages are Rakudo's** (8660ca95): a start past the
  end hints "use *-10", a negative length is the "Number of characters
  argument". `t/regression/substr-out-of-range-hint.raku`.
- **`is hidden-from-backtrace` hides the routine's frame** (fa865d47), which was
  printed; `.backtrace.list` keeps it with `.is-hidden` True.
  `t/regression/hidden-from-backtrace-frames.raku`.
- **A built-in operator called by its name is the operator** (75326b8b):
  `prefix:<->(3)`, `postfix:<++>($y)` (which steps $y),
  `postcircumfix:<[ ]>(…)`, `infix:«<=»(1, 2)` died or did not parse.
  `t/regression/builtin-operator-called-by-name.raku`.
- **A type argument keeps its smiley** (a797a3c6): `Positional[Int:D].^name` said
  `Positional[Int,D]`, and `R[Int:D] ~~ R[Int]` is True.
  `t/regression/type-argument-smiley-name.raku`.
- **A parse error shows its line and a `^` under `-e`, `-c` and `--lint`**
  (6c0c4fa1), as a file run did, and most errors name a column.
  `t/regression/parse-error-excerpt-everywhere.raku`.
- **A runtime error in a string's `{…}` names the block's line** (e89a0e1e), where it
  named the statement's first. `t/regression/interpolated-block-error-line.raku`.
- **A `Buf` parameter refuses a Blob, a `Hash` one or variable a Map** (79b70d34),
  and `.Buf`/`.Blob` coerce a buffer (a utf8 had no `.Buf`).
  `t/regression/buf-param-refuses-blob.raku`.
- **A binding failure says Rakudo's whole message** (0cee5c8f): "Earlier failure:"
  and the Failure's `.mess` before a type check that refused one, and the
  typed-array hint for a Hash, a Map or a Pair given to an `@` parameter.
  `t/regression/binding-failure-priors-and-hint.raku`.
- **A parameter refuses what its sigil or type refuses** (0ca4968e): `sub f(%h is
  rw)` at compile time, a named `&c` given an Int, `Int %h` given an untyped
  hash, `given 5 -> @a`; `%h is copy` is a plain Hash, and `my %h := (a =>
  1)` binds the Pair. `t/regression/params-refuse-what-sigil-refuses.raku`.
- **A call with a named argument and the wrong positionals is refused in the
  run's words** (cae1cb63), "Too few positionals passed; …", where it said
  Rakudo's compile-time "will never work".
  `t/regression/arity-with-named-arg-at-run-time.raku`.
- **A compile-time X::AdHoc does X::Comp** (c2dcfeb9), `X::AdHoc+{X::Comp}`, and
  `class GLOBAL {}` is refused as every pseudo-package is.
  `t/regression/compile-adhoc-does-x-comp.raku`.
- **A package declaration is a term an infix may follow** (01673b79): `class A {}
  === A` and `class D {} ~~ D` were refused.
  `t/regression/package-declaration-is-term.raku`.
- **Two roles' clashes are refused in Rakudo's words** (846ae003): the roles last
  first, a multi by its signature (X::Role::Unresolved::Multi), and an only
  method beside a multi, which was taken. `t/regression/role-conflict-message.raku`.
- **X::Cannot::Map's message ends with its suggestion** (1695a062).
  `t/regression/cannot-map-message-suggestion.raku`.
- **A misspelled type's suggestions take in the native types and `Inf`** (75213a10):
  `Strr` suggests str too. `t/regression/type-suggestions-native-and-terms.raku`.
- **A plain object answers Any's list methods** (586a7f14): `P.new.max`, `.Seq`,
  `.is-lazy`, `.AT-POS`, `.classify` … died "No such method"; `.invert` says
  "… in invert". `t/regression/plain-object-any-list-methods.raku`.
- **A Failure answers `.backtrace` and `.mess`** (1c32f010), and an exception never
  thrown has no backtrace; "Earlier failure:" is the Failure's `.mess`.
  `t/regression/failure-mess-and-backtrace.raku`.
- **What dies at BEGIN time is Rakudo's X::Comp::BeginTime** (d9fb551b), worded as
  Rakudo's, an EVAL's statement-form BEGIN and CHECK and a dying constant
  included. `t/regression/begin-time-failure-wrapped.raku`.
- **An undeclared variable gets Rakudo 2026.09's suggestions or hint** (2108a08b),
  "Perhaps you forgot a 'sub' …", at compile time too.
  `t/regression/undeclared-variable-hint.raku`.
- **Date and DateTime strings take any decimal digit** (de67ca59), and
  X::Temporal::OutOfRange carries `.got` Int and `.comment`; a timezone's
  minutes are "minutes of timezone". `t/regression/temporal-string-digits-and-ranges.raku`.
- **A `:D` or `:U` refusal is worded as Rakudo's** (868dbe53): "… but got Int
  (Int) (perhaps Nil was assigned to a :D which had no default?)", where it
  said "but got Nil" or "but got Int". `t/regression/smiley-refusal-wording.raku`.
- **A typed Array's `.raku` writes an undefined element as its type** (564eec50):
  `Array[Cool].new(Cool, 1)`, where it was `Array[Cool].new(Int, 1)`.
  `t/regression/typed-array-raku-undefined-element.raku`.
- **A `:D` or `:U` element type stays on the container** (a776b42a): `my Int:D @d`
  is an Array[Int:D] and `my Int:D %h` a Hash[Int:D], where both were typed
  Int, and `@d[0] = Nil` is refused. `t/regression/smiley-element-type-kept.raku`.
- **Any's mutators and `.sum` on a plain object are Rakudo's X::Multi::NoMatch**
  (a343a825): "Cannot resolve caller push(P:D: Int:D); …", where they died "No
  such method". `t/regression/plain-object-any-mutators.raku`.
- **An OP= refused into a typed element names the container** (e56816cc): `@a[0]
  ~= "x"` says "of @a", where it said "of @a[0]"; `//=` keeps the element.
  `t/regression/op-assign-element-refusal-name.raku`.
- **`.^roles` lists a class's roles last-declared first, a value argument by
  its type** (0d6168fb): `R2[Int]` for `does R2[1]`, and `R2[1].^roles` is
  empty. `t/regression/roles-order-and-value-arguments.raku`.
- **A class or role refused for an unknown parent leaves nothing behind**
  (cd1e7aa9): `class C {}` after it was a redeclaration.
  `t/regression/refused-parent-leaves-no-type.raku`.
- **`.polymod` answers a Seq** (add45aeb): `(1, 1, 1).Seq`, where it was a List.
  `t/regression/polymod-answers-seq.raku`.
- **An undeclared variable in a declaration's initializer is refused at
  compile time** (024a0905): `my $y = "a $x b"` ran what came before it.
  `t/regression/undeclared-in-declaration-initializer.raku`.
- **`.AST.DEPARSE` writes `{ }`, `-> { }` and `sub { }` as Rakudo does** (f371f8b2):
  an empty body was "{\n}", and a pointy block with no parameters a plain
  one. `t/regression/rakuast-empty-and-pointy-blocks.raku`.
- **`.AST.DEPARSE` keeps `is export`, `is DEPRECATED`, `is default` and
  `handles`** (e4ec869c), each dropped before.
  `t/regression/rakuast-declaration-traits.raku`.
- **A multi method's refusal lists the candidates' signatures** (07dd7b4a), as a
  multi sub's did: `(A $:: Int, *%_)`, a role's named for its class.
  `t/regression/multi-method-nomatch-signatures.raku`.
- **An explicit `::?CLASS` invocant is typed by the class** (793c6d61):
  `(E:D $:: $y, *%_)`, where it was `Mu:D`. `t/regression/class-invocant-typed-by-class.raku`.
- **A typed `where` variable refuses what its type refuses as its subset**
  (edc36182), "expected <anon>": `my Int $x where * > 0; $x = "s"` died
  converting the Str. `t/regression/typed-where-variable-refusal.raku`.
- **`q;…;`, `q,…,` and `q.….` are quotes** (c1c8743d), as Rakudo reads them, where
  `say q;abc;` called a routine `q`; a sigilless term named q is still the
  term. `t/regression/q-quote-semicolon-comma-dot.raku`.
- **An undeclared variable's suggestions take in the routines in scope** (628ad9cb),
  scored as Rakudo's: `$prnt` suggests `&print`, `$frob` beside `sub frob`
  `&frob`. `t/regression/undeclared-variable-routine-suggestions.raku`.
- **A routine named by its `&` and declared nowhere is refused at compile
  time** (49808203), as a call to it is: `say "hi"; say &nope` printed hi first.
  `t/regression/undeclared-routine-reference.raku`.
- **An EVAL's undeclared routines are reported in Rakudo's words** (25975633),
  "Undeclared routine:\n    prnt used at line 1. …", every name at once.
  `t/regression/eval-undeclared-routine-report.raku`.
- **The JavaScript runtime has `flatmap`** (2867e40e), `map` then `.flat` and as
  lazy as the map, where it died "No such method 'flatmap'"; its `.flat`
  spreads a Hash a list holds bare. `t/regression/flatmap-spreads-lazily.raku`.
- **A sub-signature's arity refusal is Rakudo's** (f907b840): "Too many positionals
  passed to 'f'; expected 2 arguments but got 3 in sub-signature", "or
  parameter @x", "1 or 2 arguments", and the phrase again for each nesting
  level. `t/regression/sub-signature-arity-message.raku`.
- **A role with a Method::Also `is also` method composes again** (6004f84a):
  every class doing one died "Dynamic variable $*TYPE-ENV not found" since
  0b29ef00. rakupp called the role metaobject's `specialize_with` hook on
  its own, where Rakudo calls it from the metaobject's `specialize`, which
  Method::Also overrides to declare that variable; a metaobject that
  overrides `specialize` too is not called there now (rakupp runs no user
  `specialize`; the aliases are its own). The suite's Method::Also case was
  skipped wherever the module was absent, the suite's machines included;
  `t/regression/role-how-specialize-wraps-specialize-with.raku` is that
  shape with no module. Reported by Offizin in pull request #234.
- **`role W { }; role W['X'] does W { }` declares a candidate of W's group**
  (f11a9f04) over the W declared before it, where it was refused "Role 'W'
  cannot inherit from / compose itself", and a run-time `$obj does W['X']`
  gets the bare W's methods and attributes. PDF::Content declares its
  XObject['Form'] so and mixes it in at run time.
  `t/regression/role-group-candidate-does-bare-role.raku`. Reported by
  Offizin in pull request #232.
- **A method's `handles` delegation implements a role's stub** (88f81c1f), as
  an attribute's did: `class C does R { method Pages handles <page> { … } }`
  died "Method 'page' must be implemented by C", whether the delegation was
  the class's own, inherited or a role's; PDF::Lite answers
  PDF::Content::API that way. A role's method delegation in a later `does`
  slot, and any delegation from a second parent (`class D is B is A`), is
  dispatched too, where it was "No such method".
  `t/regression/handles-delegation-satisfies-and-dispatches.raku`. Reported
  in part by Offizin in pull request #233.
- **A class's own method named as a composed role's Method::Also alias is
  X::Method::Duplicate** (655d13dd), "Package 'WithOwn' already has a method
  'zed' …", as on Rakudo; the class's method won.
  `t/regression/method-also-role-composition-2026-09-02.raku`, whose other
  non-Rakudo expectation, calling a proto through one of two aliases, it no
  longer asks (Rakudo answers "Ambiguous call" there, from Method::Also).
- **A heredoc's body is no code** (f929935a): one carrying a program's `sub q($x)
  { … }` made a later `q[…]` in the file a call, "Undefined routine 'q'".
  `t/regression/heredoc-sub-text-not-declared.raku`.

### Platforms and packaging

- **`raku++` is a command of its own in every distribution** (e1245a6c,
  6785ecda). The product is Raku++; the command was only `rakupp`.
  `rakupp` is still the one engine binary, and `raku++` is a symlink to it
  or nothing, never a copy or a hard link. `cmake --install` now puts
  `bin/raku++`, a relative link, beside the binary, so every POSIX archive,
  the `.deb` (`/usr/bin/raku++`), the Docker image, Nix, Guix and a source
  install have it, and `raku++ --exe` compiles as `rakupp --exe` does.
  Nothing else claims the name, so unlike `raku` it is not a question. The
  Windows zips carry none, a zip storing no links: `install-windows.ps1`
  (with mklink), the wizard (with CreateSymbolicLinkW) and `rakupp upgrade`
  make the symlink, which Windows allows an ordinary user only with
  Developer Mode on; without it, or on a filesystem with no symlinks, the
  install goes ahead without `raku++` and says how to get it. `install.sh`,
  the Dockerfile and `rakupp upgrade` make the link when an older archive
  has none. Found on the way: `rakupp upgrade` run as `raku` on Windows
  looked in the zip for a `bin\raku.exe` it never had, and remade the
  `raku` name with `cp -p`, which plain Windows cannot run; it looks for
  `rakupp.exe` and uses the engine's own hard link and copy now.
  t/unix/install.sh passes 47/47 here against a tarball packed from the
  build; `rakupp upgrade` was run end to end against local archives, with
  and without a working `ln`. The PowerShell scripts, the wizard, the
  `.deb` and the image were not run here; CI's legs run each. The Homebrew
  tap's prebuilt formula installs `bin/rakupp` alone and is unchanged.

### Tools

- **The LSP's JSON reader checks the word of a literal** (6cb23670): `t`, `f`
  and `n` each skipped four or five characters whatever followed. Finding I6
  of the review of src/; checked by hand, no test.
- **A JIT kernel that failed to compile is seen as one** (cfa535d7): the
  command's status was that of the `rm -f` it ended in, always 0. Finding H6;
  no test (nothing here makes a compile fail).
- **`rakupp install` cleans up without `rm`** (20f0691d; issue #228). Its
  three scratch directories were removed with `rm -rf`, so on Windows every
  distribution printed "'rm' is not recognized" and the last cleanup died
  in an END with X::Proc::Unsuccessful, though the installs succeeded. They
  are removed in Raku now: a symlink unlinked and never followed, a
  read-only file made writable first. Found beside it, the directory an
  install from a URL unpacks into was never removed, on any platform; it
  goes at the end too. Not run on Windows.

- **Regression tests for fourteen closed issues that no test named**
  (ca60fcc7). An audit of all 217 closed GitHub issues found 171 with a
  test naming them, 21 that are questions, install reports or platform
  notes, and 25 code issues with none. Seven of the 25 had a test of the
  same behaviour under another name; #162 and #163 still failed under
  `--exe` and the #209 audit found the `start`-block crash, all three
  fixed above; the rest have tests now, each matching Rakudo 2026.09.
- **Gate 6b runs koans.app's Raku koans** (44459155):
  `tools/koans-gate.raku`, natively and on a Raku.js bundle.
- **`tools/run-bench.raku` times a slow lane once and kills a lane that
  does not finish** (bff5b5f6).

### Left open

- Found with c0aa3e0e and 88f81c1f, each the same before them
  (TODO-FOLLOW-UPS.md): a method's renaming delegation, `method x
  handles(:page<pg>)`, is not parsed; `.can` and `.^methods` list no
  delegated name; and X::Role::Parametric::NoSuchCandidate lacks the
  "Cannot resolve caller" / "Ambiguous call" line Rakudo adds.

- Found with 0d87a53e, the same before it (TODO-FOLLOW-UPS.md): `--exe`
  compiles a sub-signature in a pointy block or a sub,
  `.map(-> ($k, @n) { … })` or `sub f(($a, $b))`, by bundling the
  interpreter. (Building it at all, where clang refused it, and
  `--target=js`'s `flatmap` are fixed by 9102ff01 and 2867e40e, above.)
- Found with 689728bf to 9102ff01, the same before them (each in
  TODO-FOLLOW-UPS.md): a JavaScript block's itemized result loses its
  container, and `sub q(($a, $b)) { }; q("xy")` lives where Rakudo refuses
  to Capture the Str. (A JavaScript Set's iteration and `.flat(:hammer)`,
  and a sub-signature's arity wording, are fixed by 8f55e40a and f907b840, above.)
- Found with f907b840 to 9b0073c8, the same before them (each in
  TODO-FOLLOW-UPS.md): a nested sub-signature's refusal leaves out an outer
  parameter's "or parameter @o"; under `--target=js` a sub-signature takes
  any number of positionals, and `set(set(1, 3))` has the inner Set's
  elements where Rakudo has the Set.
- Found with 63b92af7 and ae3321f2, the same before them (each in
  TODO-FOLLOW-UPS.md): a compiled routine's `&` parameter takes anything,
  and an unpassed `:&c` is a Sub where the interpreter's is Callable; under
  `--target=js` an `@` or `%` parameter takes anything.

- Found with 5f6d78e4, the same before it (TODO-FOLLOW-UPS.md): four
  word-list spellings still read differently from Rakudo, `« :x\<a »`,
  `« infix:<+> »`, `« :$x:y »` and an unclosed quote in a qww word.

- Found with eb574770, the same before it (each in TODO-FOLLOW-UPS.md): a
  `my &f`, a `my $v` or a class beside an import of its name compiles, where
  Rakudo refuses it. (`use Test; sub ok(…)` and two imports of one name in
  a block are fixed by 483370b7 and b8d8799d, above.)

- Found with 28257097, the same before it: an attribute typed by a
  parameterized alias, `constant AI = Array[Int]; has AI $.a`, takes an
  untyped Array (the attribute resolver keeps the bare name, which
  NativeCall's `Pointer[void]` aliases lean on), and `my AI $z` answers
  `.VAR.of` AI where Rakudo says Array[Int]. `multi n(Array[Int] $x)`
  written out never takes a typed array, where Rakudo's does. A role
  method's signature leaves out its invocant (`:(Int $x, *%_)` against
  Rakudo's `:(RI $:: Int $x, *%_)`), and `&c:(Foo)` renders as `&c`.
- Found with issues #221-#229, the same before them (each in
  TODO-FOLLOW-UPS.md): a `my subset` in a `unit role`'s file is not named
  for its package. (`R2[1] ~~ R2[Int]` and `Positional[Int:D].^name` are
  fixed by 1c681ec5 and a797a3c6, and the FALLBACK's methods by 34e48087,
  above.)
- Found with c73d0b8d to db0fdbca, each the same before it and each in
  TODO-FOLLOW-UPS.md: compiled, a multi dispatch no candidate takes says
  "No matching multi-method candidate". (Five more found there are fixed by
  b9c337a0 to 84afd3c1, a Blob for a `Buf` parameter and `<$r>` of a rule
  by 79b70d34 and 853b606b, and `$b[*-1]--` and `@a[0][0]++` on a Buf by
  9b0073c8, above.)
- Found with b9c337a0 to 84afd3c1, the same before them (each in
  TODO-FOLLOW-UPS.md): a WhateverCode gists as `WhateverCode.new` where
  Rakudo shows its source. (A multi-role conflict's message is fixed by
  846ae003; `start 5`'s deparse, the unknown-parent wording, a Whatever
  key and `.substr`'s messages are fixed by a63dab44, 53837aa5, ae41bc63 and
  8660ca95, an itemized Range and a `{…}`'s line by 21111219 and e89a0e1e,
  above.)
- Found with 483370b7 to e9bb987d, the same before them (each in
  TODO-FOLLOW-UPS.md): an unknown parent is refused when its declaration
  runs, where Rakudo refuses it at compile time. (An `exit` on a worker
  thread and `for $=pod` are fixed by e205f9ae and 3d4a3a91; a sunk `start`
  that dies, and a tapper that dies on an interval's or a Channel's value,
  by bc6faf15 and ea460d2a; a declarator block's `.raku` and a `#=` after a
  routine's `}` by 983b9524, above.)
- Found with 592afa33 to ea460d2a, the same before them: none left open.
  (`.^roles` of a class doing a value-parameterized role, an element store
  into `Array[Str:D]`, a FIRST or INIT written last, and a user `multi` on
  a built-in operator are fixed by 0d6168fb, 3341d028, 8e5b2dc0 and 25f02957, above.)
- Found with 853b606b to c7c4e564, the same before them (each in
  TODO-FOLLOW-UPS.md): a `for` loop's `-> @a` still binds an Int. (Any's
  mutators and `.sum` on a plain object are fixed by a343a825; `~` of two
  utf8 values, the named-argument arity message and a compile-time
  X::AdHoc's X::Comp are fixed by a72b133c, cae1cb63 and c2dcfeb9, and Any's
  list methods on an object, a Failure's `.mess` and an INIT in a routine
  by 586a7f14, 1c32f010 and a5cb94fa, above.)
- Found with cae1cb63 to 75213a10, the same before them (each in
  TODO-FOLLOW-UPS.md): a module's exported variables and types reach past
  the block that `use`d it. (What dies at BEGIN time, `.map` with an `is rw`
  routine, an undeclared variable's message and an only beside a multi a
  role's role brings are fixed by d9fb551b, 0579b6c2, 2108a08b and 57dad570,
  above.)
- Found with 586a7f14 to de67ca59, the same before them (each in
  TODO-FOLLOW-UPS.md): a Range of objects is `0..0`. (A Hash's `.values.map`
  with an `is rw` parameter, `polymod` with a Junction and an undeclared
  variable inside a string are fixed by 07e940ce, fd4495e3 and 024a0905, above.)
- Found with 868dbe53 to 4c47943e, the same before them (each in
  TODO-FOLLOW-UPS.md): a Proxy bound to a variable answers `.VAR` as its
  value. (A `:D` element's type refusal is fixed by 3341d028, above.)
- Found with fd4495e3 to 07e940ce, the same before them (each in
  TODO-FOLLOW-UPS.md): `.push` and its kin name "the container" in a
  refusal, as `.map` does, where Rakudo names `@a`; an `Array[T].new`'s
  element refusal names the variable it is bound to, where Rakudo names
  none ("in assignment to ;"). (`.polymod`'s List is fixed by add45aeb, above.)
- Found with add45aeb to 024a0905, the same before them (each in
  TODO-FOLLOW-UPS.md): a role a role does lists its multi candidate twice
  in `.candidates`. (An undeclared variable's suggestions of routines are
  fixed by 628ad9cb, above.)
- Found with e205f9ae to e4ec869c, the same before them (in TODO-FOLLOW-UPS.md):
  `.AST.DEPARSE` writes a one-statement block over three lines and leaves
  out the `;` after a statement that ends in a block, where Rakudo writes
  `say -> { 1 };` (the program is the same).
- Found with 07dd7b4a to d5186165 (in TODO-FOLLOW-UPS.md): a multi method's refusal,
  which lists the candidates since 07dd7b4a, lists only a role's when the class
  has its own beside them, the group the dispatch reports being the role's.
- Found with 5932b773, the same before it (in TODO-FOLLOW-UPS.md): a `where`
  variable's `$x = Nil` resets it to Any, where Rakudo resets it to the
  anonymous subset. (`my Int $x where * > 0; $x = "s"`, which died
  converting the Str, is fixed by edc36182, above.)
- Found with 628ad9cb, the same before it: none left open. (An undeclared
  `&nope`, and an EVAL's undeclared routines, are fixed by 49808203 and 25975633,
  above.)
- Found with 983b9524, the same before it (in TODO-FOLLOW-UPS.md): a `$=pod`
  declarator block names its declarand only once `.WHY` is asked, and a doc
  after a multi-line body is an entry of its own there; a Sub's `.raku` is
  `&f`; a `#|{ … }` followed on its line by its declarand documents nothing.
- Found with d389b329, the same before it: `for @a[0] { $_ = 42 }` does not
  write the element (`@a[0]` stays as it was, where Rakudo has 42) — only a
  `$`-variable source is aliased; no crash.
- Found with 96c81b9a, the same before it: a Range that ends past 9e18 or
  starts below -9e18 is taken for an endless one — `[max]
  1..9223372036854775807` is Inf and `[min] -9223372036854775807..5` -Inf,
  where Rakudo has the endpoints. The mark is a value (9000000000000000000 in
  76 places), not a flag.
- Found with 31565ae4, the same before it: `OP=` falls back to the built-in
  operator when a user `infix:<OP>` declines the operands, and a plain `$x + 1`
  does too — `class A {}; sub infix:<->(A $a, Str $b) { 1 }; my $z = A.new;
  $z -= 1` makes $z a Num, where Rakudo dies with
  X::TypeCheck::Binding::Parameter (an only-sub shadows the built-in).
- Found with a8ac64a6, the same before it: `sprintf("%c", 0xD800)` encodes the
  surrogate, where Rakudo refuses it.
- Found with 1fae9cc8, the same before it: a `last` or `next` in a regex's
  code block is swallowed where the `exit` was — `my $n = 0; for 1..3 { "abc"
  ~~ / a { $n++; last } b / }; say $n` says 3, where Rakudo has 1. And the
  Supply taps of BuiltinsSupply.cpp still run inside 42 catches of everything,
  which take a `die` and an `exit` in a tap (finding K4.1, not run).
- From the review of src/, probed against Rakudo 2026.09 and left as they
  were:
  - a Pair that holds an Array has its payload's ADDRESS for a WHICH, which the
    next such Pair gets — `(^5).map({ (a => [$_]).WHICH }).unique.elems` is 1,
    where Rakudo has 5 (finding I2). A serial per Pair is not the cure: tried,
    it failed S32-list/pick.t, S32-list/roll.t and the `Pair.freeze` group of
    6.c/APPENDICES/A03-older-specs/01-misc.t, because a Pair taken from a hash
    entry is identified by the entry's value container, which two takes share.
    The serial has to be that container's;
  - `(k => $o) === (k => $o)` for an object $o is True, where Rakudo has False;
  - a `die` in a Supplier's tap is dropped — `$s.Supply.tap({ die "boom" });
    try { $s.emit(1) }` leaves $! empty, where Rakudo raises it at the emit —
    and a `die` in a Supply's `.map` ends the program, where Rakudo hands it to
    the tap's `quit` (finding K4.1; an `exit` in a tap does end the program).

## v5.6.3 (2026-11-06) — Arduino sketches the Arduino IDE compiles, leaner objects, hashes and Rats, and the program's own operator in a metaop and in `~`

A technical release, cut from `main` mostly so that a released binary
writes Arduino sketches the Arduino IDE compiles. Every sketch v5.6.0
through v5.6.2 writes stops the IDE with `'T' does not name a type`, on
every board, so until now a board meant building rakupp from `main`, or
putting the sketch in a `.cpp` file beside an empty `.ino`. It also carries
everything else that landed on `main` since v5.6.2, below: it is not a
fix-only patch from a release branch.

Roast was not re-run, and its figures are v5.6.0's: 1,425 of 1,425 files and
219,395 of 219,395 tests on Roast `da425eb92`. The local suite passes all
1,965 checks on 94ee8944, and `t/arduino/run.raku --arduino15` all 44,
building every sketch but the two LED-matrix ones for a Due through the
IDE's own .ino step. With that binary, arduino-cli 1.5.1 builds
examples/arduino's blink and fade for an Uno and an Uno R4 WiFi, and its
raku-icon and t/arduino's fib for the R4, with no warning from the sketch.
No performance gate was run: the benchmarks, perf-guard and the other gates
were not re-run, and the figures under Faster are the ones each commit
measured as it landed, not measured again at the tag.

### Platforms and packaging

- **A `--target=arduino` sketch compiles in the Arduino IDE** (ab86fea9).
  Every sketch failed there, blink included, on every board: the IDE writes
  a prototype for each file-scope function of a .ino and dropped the
  `template<...>` of the runtime's helpers, so `static T rk_flash(const T*
  p);` stopped the build. The helpers sit in a namespace now, which the IDE
  leaves alone. Every t/arduino case builds with arduino-cli 1.5.1 for an
  Uno, an Uno R4 WiFi and a Due, with no warning from the sketch; the gate's
  `--arduino15` check now goes through the IDE's own .ino step when
  arduino-cli is found, and uses the Due's own gcc 4.8.3 where a newer one
  is installed beside it.

- **An Arduino sketch carries only the helpers its program calls**
  (73559a27). Every sketch had the whole board runtime above `setup()`, 95
  lines of it, whether the program called one helper or none; now it has
  the ones its code names and the ones those call, read off the helpers
  themselves. Blink, which calls none, is its includes, `setup()` and
  `loop()`: 21 lines where it was 116, as the IDE's own Blink is; the other
  t/arduino sketches lose 10 to 61 lines each. The firmware is the same
  byte for byte (the compiler had dropped the unused helpers already), and
  every case still builds with arduino-cli for an Uno, an Uno R4 WiFi and a
  Due.

- **A walkthrough for Raku on an Arduino** (2fa4629a),
  [examples/arduino/](examples/arduino/README.md): from a blinking LED on
  the simulated board, through a button and a sine table computed while
  building, to the Uno R4 WiFi's LED matrix, with a program for each step,
  each built for an Uno, an Uno R4 WiFi and a Due. And t/arduino gains a
  second LED-matrix case (64114798), Fibonacci numbers in a 3×5 font whose
  frames the board composes as it runs, scrolling up to F(92). The
  walkthrough's `fade.raku` stopped the showcase grammar of Raku at
  `(pi * 2)`-shaped code, which read `pi` as a call on `* 2`; a term word
  never starts a call there now (94ee8944), and every examples/ file parses
  again.

### Faster

- **Objects and hashes take less memory** (a90fb35e). Every hash carried
  48 bytes for an aliasing generation and object keys almost none has, and
  every object 24 for a boxed value and a monitor's lock; both are behind
  one pointer now. An entry's dead flag moved into its hash (120 → 112
  bytes), and an object's attribute table holds exactly its attributes where
  it rounded up to a power of two. 200k two-attribute objects 609 → 512 bytes
  each (Rakudo 494); five attributes 1,444 → 1,009; two-key hashes 769 →
  663 (Rakudo 746). t/regression/hash-exact-first-chunk.raku agrees with
  Rakudo 2026.09; Roast 1,425 / 1,425.

- **A Rat takes 163 bytes, not 437** (300832c7). Its numerator and
  denominator were two separately allocated BigInts reached through the
  200-byte block every Value with a cold field carries; they are one 80-byte
  body of their own now, shared by every copy of the Rat, with the FatRat
  flag in it. 1M kept Rats: 437 → 163 bytes an element (Rakudo 211), one
  allocation each where there were three; that block is 168 bytes, not 200,
  for every other value. Rat arithmetic costs what it did (perf-guard's
  `rats` kernel unchanged), and keeping 300k Rats from a `.map` takes 24%
  fewer instructions. t/regression/rat-body-shared-and-written.raku agrees
  with Rakudo 2026.09; Roast 1,425 / 1,425.

- **A native array built by a loop keeps its elements as machine words**
  (fb43011a). Only `my int @a = ^N` and other list assignments made the
  packed form; a `my int @a` (or `num`) declared empty and grown by `push`
  or by index stayed 80-byte Values. It is packed from its declaration now,
  and a store at or past its end grows it. 1M pushed Ints: 87 → 24 MB peak,
  7.44G → 2.60G instructions; 1M stored by index 6.99G → 1.75G; the
  pushed row of tools/run-memory.raku 83 → 17 bytes an element, against
  Rakudo's 63. t/regression/native-array-grown-stays-packed.raku agrees
  with Rakudo 2026.09, interpreted, compiled and under `--cnp`.

- **A multi whose candidates all decline goes straight to the built-in**
  (5ebbe282; issue #47). Math::NumberTheory adds six `infix:<gcd>`
  candidates, none for two Ints, and every `$_ gcd $n` in its euler-phi
  scored all six before the built-in answered. The multi-dispatch cache now
  remembers "no candidate takes this shape", and takes candidates typed
  `Rat`, `FatRat`, `Complex` or `Bool`. euler-phi over 1 .. 3000 3.37 → 1.39 s
  (Rakudo 1.54); the issue #47 driver in run-bench 4.11 → 2.21 s interpreted
  and 3.23 → 1.29 s under `--exe`, against Rakudo's 3.33 s.
  t/regression/dispatch-cache-builtin-answers.raku agrees with Rakudo
  2026.09; perf-guard's new `multidecline` kernel 170 → 83 ms.

- **A `multi infix:<+>` over the program's own class no longer slows every
  Int `+` in the program** (00734769). Its candidate is noted when the sub
  is hoisted, above the class it names, so the class could still have been
  a subset of Int, and every core-operand `+` went through the candidates'
  scoring: 3.8× on a `$t = $t + $_` loop, 2.3× in `[+]`. The operator is
  now decided again once the class or subset is declared. Retired
  instructions, before / after / with no such multi: the loop over 5M Ints
  31.4G / 8.17G / 8.20G, `[+]` 21.0G / 8.87G / 8.89G; perf-guard's new
  `userplus` kernel 259 → 73 ms. A subset of Int a hoisted candidate names
  still keeps the operator armed (t/regression/user-infix-filter-after-
  declarations.raku, green on Rakudo 2026.09).

### Fixed: silent wrong answers

- **A reduce or a zip meets the program's own candidate for a built-in
  operator** (c43f88fa). With `multi infix:<lcm>(Rat:D, Int:D)` declared,
  `2.0 lcm 6` took the candidate but `[lcm] 2.0, 6` was the built-in's 6,
  and so were `[gcd]`, `[\lcm]`, `[+]`, `[max]`, `Z+` and `X+` over any
  candidate the built-in could also answer for, a `where` candidate over two
  Ints among them. Each step of a metaop now does what the operator written
  out does. Math::NumberTheory's `carmichael-lambda(360)`, which ends in
  `[lcm]` over a Rat, is 12.0 as on Rakudo, not 12.
  t/regression/metaop-core-operands-user-infix.raku agrees with Rakudo
  2026.09, interpreted and compiled; `[+]` over Ints keeps its fold, also in
  a program whose `+` candidates take its own classes.

- **`~` written out takes a user candidate over an object or an enum**
  (c77f05e7). With `multi infix:<~>(Rt $a, Int $b) { "rt-cat" }` declared,
  `Rt.new ~ 1` was `Rt<…>1`, and a `(Color, Str)` candidate left `Red ~
  "x"` as "Redx": the arm for `~` concatenated an object through its Str
  before anything looked, where `**`, `+`, `[~]`, `Z~` and `~=` took the
  candidate. Where none takes the operands, they concatenate as before.
  t/regression/cat-user-candidate-object-operand.raku agrees with Rakudo
  2026.09.

### Left open

- Found with a90fb35e, the same before it: a class deriving Int loses its
  value in arithmetic — `class D is Int { method double { self * 2 } }`
  gives `D.new(21).double` 0 and `D.new(3) + 4` 4, where Rakudo 2026.09
  gives 42 and 7 (TODO.md, Correctness).

- Found with 5ebbe282, the same before it: a user candidate exactly as
  narrow as a core one is taken, where Rakudo calls the two ambiguous —
  `multi infix:<gcd>(Int:D $a, Int:D $b) { "mine" }; 4 gcd 6` is "mine",
  and Rakudo 2026.09 dies "Ambiguous call to 'infix:<gcd>(Int, Int)'"
  (TODO.md, Correctness).

## v5.6.2 (2026-11-05) — v5.6.1, correctly named: `is copy` of a constant, `--cnp` and a method that changes its invocant, and the Raku.js archives

A patch release on v5.6.0, and v5.6.1's source with the version added. The
v5.6.1 tag was cut on 52f31000, before `project(RakuPP VERSION …)` and the
three package files moved from 5.6.0, so every v5.6.1 binary reports 5.6.0,
its Python wheels are `rakulang-5.6.0-…` (which the PyPI workflow refuses for
the tag v5.6.1), and its Raku.js engine would announce 5.6.0 in the
playground: the v3.20.0 mistake again. A published tag is never moved, so
v5.6.2 is that release built from the commit that names it (5fe10487).
Install this one; everything in v5.6.1 is in it.

v5.6.1's tag run left out two more things: its linux-aarch64 job failed the
example and showcase suite, which the same commit's `main` run passed, so the
release has no glibc aarch64 Linux archive and no aarch64 wheel, and the
Docker image, which waits for that job, was not built. PyPI still serves
5.5.0, because v5.6.0's wheels were never uploaded.

Roast was not re-run, and its figures are v5.6.0's: 1,425 of 1,425 files and
219,395 of 219,395 tests on Roast `da425eb92`. The local suite passes all
1,958 checks on 5fe10487. The benchmarks, perf-guard and the other gates
were not re-run.

- **The Raku.js archives are built again** (52f31000). v5.6.0's wasm job
  failed its Node smoke test: the grammar case wrote its two tokens with no
  `;` between them, which Rakudo and Raku++ both refuse. So v5.6.0 has no
  `rakujs-*.zip`, no Excel add-in and no Google Sheets download, and
  raku.online's playground stayed on v5.5.0's engine. The case now has the `;`.

### Fixed: silent wrong answers

- **Under `--cnp`, a method that changes its invocant changes the loop's
  variable** (b1b35cd7; issue #219). A kernel ran a method call with the
  invocant copied into a scratch scope, and a Buf's `push`, `append`,
  `prepend`, `unshift`, `pop`, `shift`, `splice` and `reallocate` write
  through the method's lvalue — the copy — so every write the kernel made
  was lost: `while $k >= 0 { $b.push($k); $k = $k - 1 }` kept the one push
  made before the loop tiered up. A loop variable invocant is now the
  variable itself, and a `my` of the loop's own is written back from its
  copy. t/cnp/cases/mutating-invocant.raku agrees with Rakudo 2026.09,
  interpreted and under `--cnp`, each of its twelve loops in a kernel.

### Fixed: crashes

- **An `is copy` parameter given a constant is writable, in every shape**
  (39f73f24; issue #218). `my constant X = 500; sub f($n is copy) { $n =
  $n - 1 }; f(X)` died "Cannot assign to a readonly variable or a value":
  a constant's value is readonly, as a sigilless `\y` parameter's is, and
  the mark came along into the copy. The simple path `is copy` joined in
  5321f41c kept it, b7c47a57's native wrap put it back (`int32 $n is copy
  = X`), and a named parameter, a default and a slurpy (`*@`, `+@`, `**@`,
  `*%`) never cleared it, so a sub, a method, a multi, a pointy block and a
  `for` loop's all died, and `sub g(\y) { f(y) }` on any argument.
  t/regression/is-copy-of-a-readonly-argument.raku agrees with Rakudo
  2026.09, interpreted and under `--exe`.

### Left open

- Found with 39f73f24, the same before it: a slurpy hash's values are
  writable, so `sub f(*%h) { %h<a> = 1 }; f(:a(5))` lives where Rakudo dies
  "Cannot assign to an immutable value"; and a constant handed to a slurpy
  that is not `is copy` dies "Cannot assign to a readonly variable or a
  value" when its element is assigned, where Rakudo, and rakupp for a
  literal, say "Cannot assign to an immutable value".
- Found with b1b35cd7, the same before it: under `--cnp`, a sub that
  changes a Buf argument (`sub f($x) { $x.push(9) }` called as `f($b)` in
  a compiled loop) still loses the write, through the scratch argument its
  parameter links back to; interpreted, and in Rakudo, `$b` takes it. And,
  interpreted, `my $d = $b; $d.push(1)` leaves `$b` as it was, where a
  Rakudo Buf is one object both names share.
- Why v5.6.1's linux-aarch64 example suite failed is not known: its log
  needs a GitHub sign-in, and the same job passed on `main` at the same
  commit.

## v5.6.0 (2026-11-04) — Arduino sketches, `--detect-races`, programs run from a URL, and native types at the untyped code's speed

Roast: **all 1,425 files** of `spectest.data` and **all 219,395** of its tests
with skip and todo left out (221,033 of 221,033 counting them as passes), on
Roast `da425eb92` — the same Roast and the same file list as v5.5.0, archived
as v5.6.0.list. Two of the three runs gave 1,425; the third lost
`S17-promise/nonblocking-await.t` to the crash it has had since v5.0.1 at
least (below, under Left open), and the union of the three is the same 1,425. The 188
tests more than v5.5.0's 219,207 are all `S32-str/indices.t`'s, and they mean
**v5.5.0's 1,425 files were 1,424**: v5.5.0 died at that file's line 29, and
the harness of the time scored it `[PASS] 18/18` (316e5855, below). It runs
206 tests now; Rakudo runs 294, because the file tries its `:ignoremark` cases
only on MoarVM.

The other gates, on the tag's own build unless named. The local suite passes
all 1,957 checks, and perf-guard against a v5.5.0 build is under Slower,
below. On d252f389, the tag less the version bump, the emit wait of 1979aacc
and 50a0d8a3, and one test's timing (d9d21499): the compiler agrees with the
interpreter on every `-O` kernel; the slim size checks pass, at budgets raised
to 13.0 MB for `--slim=-all` and 13.25 MB for a bare `--slim` (624b1f5d: the
`-all` hello went from 12,762,920 bytes at v5.5.0 to 13,419,640, +5.15%,
spread over the cycle's work and led by InterpreterBinding.cpp and
InterpreterCalls.cpp); t/aot passes 18 of 18; the installed-binary gate passes
its 13 offline checks; and Raku Koans fails the three koans it has failed since
v5.3.0, whose solutions Rakudo refuses too. On 3a9c1b6f: `--cpp` output fails
to compile for 57 accepted programs, 55 of them at v5.5.0 too and the other 2
new test files that reach older gaps; the slim differential finds 1,290 of 1,324
programs identical slim and full, and no slim cut that changes one (of the
rest, 1 prints a timing, 20 do not compile, 11 differ from themselves run to
run, and 2 need a server or the network); and the adopters' suites are where
v5.5.0 leaves them on this machine (iz4's t/07-install fails under both). CI
is green at the tag on every job, the GCC and MinGW builds among them. Not
run: the module battery, the DBIish leg of the installed-binary gate and the
conformance sweep. The module battery, documentation-example, `-O` harness and
ecosystem figures in the README and `docs/status/` are v5.5.0's or older, as
labelled, and BENCHMARKS.md was not re-measured.

**Measured on the M4 again.** The machine of record, an Apple M3, is still out
of reach, so the gates ran on the Apple M4 that measured v5.5.0, against a
v5.5.0 build on the same machine.

### Faster

From docs/dev/findings/FLOAT-HEAVY-ISSUES-2026-10-22.md, issues 9, 11, 16, 18,
19 and 20. Figures are ns per call of that file's probe scripts, best of 3,
against a build of v5.5.0 in the same sitting, `--exe -O` unless they say
interpreted.

- **A lexical `my sub` is called directly** (d7c6d9d5). Every call, its own
  recursive ones included, found `&name` in the runtime env and went through
  callCallable; now a call site in its scope reaches the body through a weak
  handle, and takes the old path once that scope has gone. A recursion of
  2**10 leaves 210.6 → 42.5 µs (a top-level sub: 39.9).
- **Native types compile at the untyped code's speed** (d7c6d9d5). `+ - * /` on
  natives have a helper per operator instead of rtNativeArith's dispatch on
  the operator's text, a typed parameter that already conforms is not moved
  or looked up, and a native store compares no type names: `(num $a, num $b
  --> num)` 29.1 → 10.0 (untyped 9.7), `(Num $a, Num $b --> Num)` 22.3 →
  9.7, `num < num` 19.5 → 6.2, `(int $m --> int)` 10.6 → 5.5, a `num` float
  loop 28.5 → 9.5 (untyped 8.7).
- **`.elems`, `.defined` and a one-argument `.push` are answered at the call
  site** (d7c6d9d5), by the same tests methodCall's own first arms make:
  `@a.elems` 24.9 → 8.0, `$x.defined` 9.7 → 6.4, `my @a`, three `.push` and
  return 89.8 → 54.1.
- **A sub with a plain `@` or `%` parameter takes the direct call**
  (d7c6d9d5): `sub (@x)` 16.8 → 3.9 (`sub ($x)`: 3.8). Summing 10 Nums with
  `for @a -> $x` 168.6 → 148.8, with `while` and `@a[$i]` 170.6 → 155.2.
- **Prefix `-` has a Num and machine-Int arm in both engines** (d7c6d9d5): `-$x`
  12.9 → 5.2 compiled (`0e0 - $x`: 6.5), 143.5 → 128.6 interpreted (126.9).
- **A top-level `constant` holding a machine Int is a literal to the int
  kernels** (d7c6d9d5), compiled and interpreted: two constant references in a
  sub 9.2 → 1.5 compiled, 213.9 → 5.7 interpreted (two literals: 1.7 / 5.5).
- **A sub typed `num`, `int`, `Num`, `Int` or `Str` takes the interpreter's
  lean call path** (3e97932e; issue 17), when each argument already is of its
  parameter's type, and an argument that is not goes the general way. Against
  d7c6d9d5, interpreted: `(num $a, num $b --> num)` 387.1 → 152.6 (untyped
  144.8), `(Num $a, Num $b --> Num)` 360.8 → 148.3, `num < num` 245.2 → 143.1.
- **A loop kernel takes `int` and `num` variables** (3e97932e; issue 17), at
  full width: it bails where a result leaves int64, and the native path then
  wraps. Interpreted, the issue-15 float loops 1,024 → 292 and 2,332 → 581
  (untyped 282 and 407), and perf-guard's strscan, which counts in a `my
  int`, 96.4 → 6.0 ms.
- **`for ^$n -> int $i` and `-> Int $i` run as `-> $i` does** (07775af3;
  FORTRAN-LESSONS-2026-10-15 item 1a). A typed loop variable bound each
  iteration through the general binder and reached no kernel; a lone `int`,
  `int64` or `Int` parameter over an integer Range now takes the counted
  path, the loop kernels and the `--cnp` site, keeping what the binding
  gave it (read-only, and a native `int` wraps). Against a87a6b73, best of
  3: `$s = $s + $i` over 10M, interpreted, 1.211 → 0.018 s with `-> int
  $i` (untyped 0.017); a hash-increment body no kernel takes, 1M, 0.217 →
  0.023 s (untyped 0.020); the findings file's `--cnp` dot loop over 10M
  `num`s 1.860 → 0.144 s (untyped 0.143).
- **`--exe -O` gives `for ^$n -> int $i` and `-> Int $i` the unboxed loop
  lane** (c95d9332), as it gives `-> $i`; the typed loop ran boxed through
  the typed binder. `$s = $s + $i` in a sub over 10M, against a87a6b73, best
  of 3: 60.6 → 2.2 ms (untyped 2.2).
- **`--exe -O` gives a `my int` / `my num` declared in a loop header the
  unboxed loop lane** (d0ba733b; FORTRAN-LESSONS-2026-10-15 item 1b). `loop
  (my int $i = 0; …)` ran boxed, because the name outlives the loop and the
  lane's store-back lost the native's width; it now rebuilds the native, so
  `$i` after the loop still wraps. The findings file's `sub f(int $nn -->
  num)` over 10M, against a87a6b73, best of 3: 240 → 5.1 ms (untyped 5.1).
- **`--exe -O` gives a `my num` the loop writes, and a `my num` in a sub, a
  float lane slot** (b81021ba; PERF-REVIEW-2026-11-02 §6 item 1). The lane
  typed a slot by what reached it inside the loop, so `$g = -$g` left a
  `my num $g` an Int slot whose guard failed on every entry, and the loop
  ran boxed. A slot now takes the type the parser resolved its declaration
  to. The review's numloop-n over 200M, against fe9237a8, best of 3: 7.82 →
  0.162 s (C at `-O2`: 0.158 s; untyped 0.169 s).
- **`--exe` compiles a routine with a `:D`/`:U`, `where` or subset variable,
  each store asking the check inline** (762ce0e2). A routine declaring a
  `:D`/`:U` or `where` variable ran interpreted, and a subset's store ran
  its `where` through the interpreter. The parser now gives each use its
  declaration's smiley and `where`, and a compiled store asks the `where` (a
  WhateverCode's body or a block's one expression inline, anything else
  smartmatched), the smiley and the type, in the interpreter's order. A
  `where` that reads another variable, and a write that would skip the check
  (a list assignment, a binding, a `cas` or `⚛=`, an `is rw` write-back),
  still run interpreted. 3M iterations of `$s += 3` in a sub, against
  576cfe1b, best of 3: `my Int:D $s` 0.34 → 0.008 s,
  `my Int $s where * < 10**12` 1.19 → 0.065 s, a subset's 0.97 → 0.057 s
  (Rakudo 0.77, 0.87, 0.88 s). t/regression/exe-constrained-var-native.raku
  agrees with Rakudo 2026.09, whole and bundled.
- **A packed `int` / `num` array keeps its words under a computed key**
  (5e5d80ec). `@a[$i + 1]`, read or stored, unpacked the array for good in
  the interpreter, so a `--cnp` loop entered after it read boxed Values. The
  key is still evaluated once.
- **`--cnp` reads and writes a packed array's word with no call** (4405241a;
  FORTRAN-LESSONS-2026-10-15 item 2), its fixed facts checked once as the
  register is loaded. Against a87a6b73, best of 3, 10M iterations: the
  findings file's dot loop 140.9 → 58.6 ms, one read 80.7 → 45.7 ms (no
  read: 42.2), axpy 178.5 → 64.5 ms, a three-point stencil over 1M 103.8 →
  33.9 ms, and its flat 200×200 matmul 419.0 → 60.4 ms (with 5e5d80ec).
- **`my num @c = @b` copies a packed array's words** (7fcca8a8) and leaves
  @b packed; it read @b's Values, which unpacked it for good. Against
  a87a6b73, best of 3, 10M elements under `--cnp`: the findings file's
  axpy-loop, which starts that way, 403.3 → 64.7 ms, and reading @b after the
  copy 258.6 → 44.9 ms.

The next nine entries measure `--exe -O` against the build before each commit,
best of 5 interleaved, on one program of three routines (a recursion of
about 500 calls over four native parameters updating file-scope tables at
its leaves, a loop over one array, and an integer routine), its arrays
plain before 500c29e2 and native from it, unless they say otherwise.

- **A bundled program's routine that steps or stores into an outer variable
  stays native** (42f79e98). `$n++`, `$n = $n + 1` and the like under -O, and
  any store into a native outer, named a C++ local a routine of a bundled
  program has not got, and the routine ran interpreted; the recursion ran
  2.3× faster.
- **Native `%`, `div`, and a `num` stored into an `int`, are inline in
  compiled code** (42f79e98): `%` and `div` built a string from the operator
  on every call, and the store took the general conversion. An Int or Str
  subscript key makes no call. A routine of `int` locals doing integer
  arithmetic on a `num` argument: 2,659 → 1,459 instructions a call.
- **A compiled native store of a native `+ - *` skips the store's checks**
  (b9108e1d) when the value can only be a fresh number of the target's kind:
  that routine 1,459 → 1,317 instructions a call (untyped 1,294).
- **A sub whose parameters are all full-width `int` / `num` compiles to a
  plain C++ function over int64_t and double** (0b9950b1), beside its Value
  function; a call of another such sub is a direct C++ call. A statement
  whose native operation could answer other than a number keeps the boxed
  form. The recursion 110.3 → 59.8 µs a call (plain `--exe` 220.5 → 64.0),
  the integer routine 134.5 → 75.0 ns; untyped code retires the same
  instructions.
- **`my num @a` / `my int @a` compile under `--exe`** (500c29e2): a typed `@`
  declaration bundled the whole program with the interpreter. A full-width
  native array is built and filled as the interpreter does (one routine for
  both engines now), keeps its words, and an element read or store uses them
  while the array is packed. The recursion over native arrays 371.7 → 33.3 µs
  a call, the loop 6.64 → 1.07 µs, the integer routine 580.8 → 72.0 ns; the
  binary 29.91G → 3.06G instructions. A `num @x` parameter still bundles.
  Every compiled store into an element (`=`, `op=`, `++`) converts, wraps or
  refuses as the interpreter's does (80ea9030): until then one the word could
  not take went to the element's place, which took a Str, a Rat, a Failure or
  an Int too wide, kept a Bool, and did not wrap a step.
- **A native routine reads and writes a native array's element as its word**
  (1b182b8e), and a `/` with a Num on either side divides as a double, behind
  the runtime tests that make that the answer (the array packed, the index in
  range, a divisor not zero); otherwise the statement runs boxed, as before.
  A routine ending in a loop gets its native function. The recursion 33.5 →
  14.9 µs a call, the loop 1.10 → 0.64 µs; the binary 3.06G → 1.48G
  instructions. The same program over plain arrays, and untyped, retire the
  same instructions as before.
- **A native routine's read of a file-scope native and its element tests are
  inline, and it makes no `$_` it does not read** (828e52d5): the read's
  conversion sat in the same function as its test, which clang called out of
  line, and every call built and destroyed the routine's own `$_`. The binary
  1.500G → 1.225G instructions.
- **A native loop checks its arrays' facts once, on entry** (4d1c7cc3): what
  an element's test asked at every access (packed, of its kind, no default,
  no worker running) is asked as the loop starts and again after anything
  boxed or a native call runs in it, and an element's test is its index
  against the length kept. While a worker runs, the per-access tests answer,
  as before. The recursion 12,892 → 8,604 ns a call, the binary 1.215G →
  0.851G instructions.
- **A top-level `loop` or `while` over native arrays, or calling a native
  routine, compiles as a native routine's loop does** (d972abe7): native
  locals for its header's `my int`, the facts on entry, direct calls. A
  statement in it that runs boxed may declare nothing, and a program with a
  CATCH, LEAVE or END at its top level keeps its loops as they were. The
  loop 589 → 55.2 ns a call, the integer routine 75.0 → 14.6 ns (over plain
  arrays 58.0 → 14.2), the binary 0.853G → 0.767G instructions.
- **`next`, `last`, `redo` and `return` written as an operand set the flag
  the statement form sets** (48b76d56; issue #195): `my $x = f($i) // next`,
  `f($i) or next`, `my $x = f($i) // return 0`, a ternary branch. Each threw
  a C++ exception through the interpreter's frames, which macOS's unwinder
  makes 30-65 µs a jump. The walk that decides now goes on past a call on
  the left, and the general assignment path stores nothing once the flag is
  up. µs per skipped iteration, the issue's script, interpreted, against
  4083b26b: `// next` 67.4 → 0.7, `or next` 33.7 → 0.4, `// return` 62.9 →
  0.8 (`next without`, the statement form, 0.9). That script's `--exe`
  fell back to the interpreter, so it gained the same. Still thrown: a block
  inside the statement (`try { … } // next`), a compound or list
  assignment and a call argument; compiled code, until aa0f3618 below.
- **`--exe` compiles `next`, `last` and `return` written as an operand to
  the statement form's own jump** (aa0f3618; issue #195): `my $x = f($i) //
  next` is `$tmp = f($i); if (!rtIsDefined($tmp)) continue;` and then the
  store, `f($i) or return 0` a C++ `return`, a ternary branch an `if`. A
  `next` there was an exception (rtThrowNext), and a `return` was refused,
  which sent the whole program to `--aot` and kept a module's routine
  interpreted. µs per skipped iteration, the issue's script, compiled, plain
  and `-O`: `// next` 0.2 / 0.1, `or next` 0.1 / 0.1, `// return` 0.2 / 0.1
  (`next without` 0.2 / 0.1). Before, that script bundled, and `// next`
  compiled on its own cost ~3. A `redo` keeps the exception.
- **`read-uint64` and the other `read-*` methods of a Buf copy nothing**
  (18ef8f73; issue #178). Each call copied the whole buffer when another Value
  shared it: on an 8 KB, 800 KB and 8 MB Buf a call cost 0.38, 11.35 and
  116.33 µs, and costs 0.31, 0.29 and 0.27 µs now (Rakudo 2026.09: 0.29,
  0.66, 0.22; the issue's script, interpreted).
- **Passing a Blob or a Buf to a routine costs nothing** (55565059; issue
  #177). The snapshot taken to copy a write to a Buf or Blob parameter back
  to the caller was compared with it byte by byte when the call returned:
  1.2 ms a call for 16 MB. A Blob, which is immutable, is not snapshotted,
  and a Buf the callee did not write is told by its body's pointer. ms per
  call, 1 MB / 16 MB: a Blob 0.046 / 1.199 → 0.001 / 0.000, a Buf 0.050 /
  1.229 → 0.000 / 0.000 (Rakudo 2026.09: 0.000). `subbuf-rw` refuses a Blob,
  as in Rakudo. t/regression/blob-param-costs-nothing.raku agrees with
  Rakudo 2026.09.
- **`.read($n)` reads $n bytes of the file** (ad2bba29; issue #176). The
  first `.read` on a handle read the whole file into it, and `.seek` and
  `.eof` did too; a handle opened to read a regular file reads with pread at
  its cursor now. The first `.read(8)` of 64 MB / 256 MB: 224.3 / 903.7 ms →
  0.5 / 0.2 (Rakudo 2026.09: 0.5 / 0.1); each later one 0.001 ms, before and
  after. A read sees bytes appended since the one before, as in Rakudo.
  Write and update handles and Windows keep the copy.
  t/regression/handle-read-reads-what-it-asks.raku agrees with Rakudo
  2026.09.
- **A non-ASCII string's grapheme table and `.chars` take one walk over its
  bytes** (308aecdf; issue #179). The table `.index` and `.substr` read was
  built by decoding the string, indexing its codepoints and mapping cluster
  starts back to bytes, 17 ms a MB, and `.chars` decoded it too; one pass
  over the UTF-8 does each now, and a pair of codepoints below U+0300 skips
  the property lookups. 16 MB with an é every eight characters: `.chars` 226
  → 13 ms, the first `.index($n, $pos)` 271 → 25 ms. The issue's script on 4
  MB with é: 0.136 → 0.013 ms a call (Rakudo 2026.09: 0.001). 800 random
  strings over every cluster rule split the same before and after.
  t/regression/grapheme-table-one-walk.raku agrees with Rakudo 2026.09.
- **Mathematica::Serializer's encoders run faster than Rakudo's** (608774f1,
  5321f41c; issue #217), where they took twice its time. `when Pair` / `$x ~~
  Int` against a core type keeps its answer per value kind, type and symbol
  generation (never for a name a subset or class of the program's has
  taken), and so does `.isa(Whatever)`; `--> Str` and the other core return
  types accept a plain value without resolving the name; a bare core type
  name answers from its node, `WhateverCode` too while no scope binds such a
  name; `Buf.new` and a `.subst` that finds nothing are answered before the
  method chain; a plain method call skips evalMethodCallExpr's arms; and an
  `Int:D` or `is copy` parameter binds on the simple path. The encoders over
  the R datasets' metadata, s per encode: WL 0.169 → 0.079, WXF 0.416 →
  0.209 (Rakudo 2026.09: 0.089, 0.232). A nine-arm `given` of type `when`s
  1,463 → ~330 ns, `5.isa(WhateverCode)` 332 → 70, `Buf.new(1, 2)` 435 →
  167, `'abc'.subst(:g, '"', '\\"')` 341 → 109, `sub (Int:D $v is copy -->
  Blob)` 511 → 411. t/regression/core-type-shortcuts.raku and
  t/regression/method-call-lean-path.raku agree with Rakudo 2026.09.

- **`EXPR.return` as a whole statement is `return EXPR`** (d54cc3ba): about
  1 µs a call instead of about 160 µs, the cost of unwinding an exception out
  of a method call. Cro picks every message body's parser with `.return if
  .is-applicable($message)`. t/regression/method-return-as-statement.raku
  agrees with Rakudo 2026.09.
- **A channel's send and close wake its parallel-mode readers** (c91a94fb)
  instead of their next 5 ms look: a value from `$channel.Supply` arrives in
  about 0.6 ms on an idle machine (4 to 6 ms before). Cro::WebSocket keeps a
  connection's close promise one such hop after it answers the close frame.
- **A promise's continuation runs on a pooled worker** (a11aa7ab), as
  Rakudo's do: a `.then`, or a `whenever` over a promise that settles later,
  started a thread each. 2000 `whenever $socket.write(…) {}`, Cro's TCP
  replier's shape, take 19 to 27 ms (50 to 72 before), and 2000 `.then`s 14
  ms (32). Such a whenever's delivery into a supply block busy on another
  thread queues behind that body instead of holding its worker.
  t/regression/promise-continuations-reuse-threads.raku agrees with Rakudo
  2026.09.

### Slower

Against a v5.5.0 build on the same M4, five interleaved rounds of perf-guard
at the tag put no kernel more than 5% behind on the gate's measure, each
kernel's best run. The furthest are `subcall` +4.5% (median +2.7%),
`sharedappend` +3.8% (+4.3%) and `strpass` +3.1% (+2.4%). `asg`, which
7a419af4 made 13% slower with not an instruction of its loop changed, by
moving the int kernels' code along, is level again since d252f389: timed
alone, 15 runs each, its median is v5.5.0's within 0.1%. Ahead of v5.5.0:
`exprnext` −98.8% (`next` and `return` written as an operand, 48b76d56),
`strscan` −93.6% (a loop kernel's `int` variables, 3e97932e), `substrloop`
−8.8%, `objnew` −7.8% and `mainnext` −5.0%.

`junctionwide` is accepted 4–5% slower, inside gate 3's 5% on the minimum.
At the tag it is +2.0% (median −0.5%), but the gate's sittings on d252f389
put it at the edge, and at a hundred times the kernel's size, interleaved,
the best of nine was 1,687 ms against 1,617 (+4.3%) and the median +5.9%.
The build before d252f389 (3a9c1b6f) is +4.9%, with the junction code at
the same address in both, so it came earlier in the cycle; it is not
bisected. At the gate's own size its runs span 7.8%, so `perf-guard --check`
calls it inconclusive rather than slower.

The perf-guard baseline is still the one recorded on the M3 for v5.2.0, so
the comparison above is an A/B on one machine, as at v5.5.0.

### New

- **`--target=arduino`: a Raku program as an Arduino sketch** (56309f17,
  ARDUINO-PLAN.md phase A0). The mainline before the top-level `loop { }` is
  `setup()`, one iteration of that loop one call of `loop()`, and
  `use Arduino` names the core's API; the sketch is C++11 that names no
  runtime, and a construct outside the board's subset is refused with its
  line. Every `constant` and top-level `BEGIN` runs while building, so
  `(^32).map: { … sin … }` reaches the board as 32 bytes in flash. A program
  runs with no board: `rakupp prog.raku` on a simulated board built into the
  engine (Serial on stdout, one line per pin change on stderr, real or
  virtual time, fixed inputs), and `--target=arduino --sim` compiles the
  sketch against the same board in C++. t/arduino/run.raku holds seven
  programs to their goldens and each sketch to the interpreter byte for byte,
  and eleven refusals to their messages (27 checks, ~5 s); with
  `--arduino15=DIR` every sketch also compiles for an Arduino Due under
  `-Wall -Werror` — blink is 102 bytes of code. Not yet tried on an AVR board
  or real hardware. See docs/guide/ARDUINO.md.
- **`use Arduino::LEDMatrix`: the Uno R4 WiFi's 12×8 LED matrix** (34d05b96).
  `frame` packs a picture — eight rows of twelve, `#` lit and `.` dark — into
  the three 32-bit words the core's Arduino_LED_Matrix library takes, while
  building, so the board gets twelve bytes; Arduino's tutorial heart packs to
  the tutorial's own words, `3184a444 44042081 100a0040`. `LEDMatrix.begin`,
  `.show(@frame)` and `.clear` become the library's calls, and both simulated
  boards draw each new picture on stderr. A compile-time error now stops an
  Arduino build with its message. None of the backend reaches an `--exe`
  binary whose program does not `use Arduino`: fibonacci's has no trace of it
  at `--slim=safe` or `auto`, which t/run.raku now checks. Not yet compiled
  against the real R4 core.
- **A program can be run from a URL** (636f69d0): `rakupp
  https://github.com/antononcube/Raku-Mathematica-Serializer/blob/main/examples/Serializer-profiling.raku`.
  curl fetches it, as it fetches for `rakupp install`, so the engine still has
  no HTTP or TLS code; the arguments after the URL reach `@*ARGS`, and
  `$?FILE`, `$*PROGRAM-NAME` and backtraces name the URL. A GitHub file page
  is read as the file (`/blob/` → `/raw/`, GitHub's Raw button); any other web
  page is refused rather than parsed, and so is plain `http://`, and a
  redirect down to it. `-c`, `--lint` and `--exe` take a URL too (`--exe`
  names the binary after the file); `--watch` refuses one. The missing-module
  hint names the URL, and both commands it offers work: `rakupp install URL`
  reads the program at the URL and installs what it uses, and `rakupp --auto
  URL` installs all of it on the first miss, in one installer run. Checked
  offline with `file://` URLs and a stand-in curl: 8 checks in t/run.raku, 5
  in t/deps/run.raku. That gate had been dying at its RAKUPP_OPT check, which
  passed a List to a `%env` parameter (Rakudo refuses that too); it now runs
  to the end.
- **The subset metamodel** (0abc0b39; issue #77): `Metamodel::SubsetHOW
  .new_type(:name, :refinee, :refinement)`, also asked of a metaclass made
  from SubsetHOW; `.^refinee` and `.^refinement`; a `.HOW` of each subset's
  own, so what a role mixes into it sticks and `S.^m` reaches the methods
  it brings; and a subset's user traits, which went to no `trait_mod:<is>`
  before. Red's sub-models (`User.^submodel(…)`, `subset Administrator is
  sub-model of User where …`) stand on all of it. The module cache is
  format v56 (SubsetDecl.traits). t/regression/subset-metamodel-for-sub-models.raku
  agrees with Rakudo 2026.09.
- **The NQP exception ops and `nqp::where`** (aa309270; issue #77):
  `nqp::newexception` with `setmessage`/`setextype`/`setpayload` and their
  `get` forms, `nqp::throw` — a CONTROL_WARN one is a resumable warning
  that reaches CONTROL with its payload — `nqp::where`, and the
  `nqp::const::CONTROL_*` values. Red raises its "pending Promise" warning
  through them and compares shared query ASTs by `where`.
  t/regression/nqp-exception-ops-and-where.raku agrees with Rakudo 2026.09,
  and as `--exe`.
- **`rakupp install` tests a suite that stops on `$*VM.name` once more as
  `moar`** (38fe9757), and installs it if that passes, saying so.
  LibraryMake, whose own test dies *Unknown VM; don't know how to build*
  on `cpp`, installs without `RAKUPP_VM_NAME=moar`, so `rakupp install cro`
  gets past it. Programs, and a suite failing for any other reason, still
  see `cpp`. docs/guide/faq/unknown-vm.md says what changed.

- **`--detect-races` reports data races between threads** (12af490d;
  docs/dev/plans/RACE-DETECTOR-PLAN.md). `rakupp --detect-races prog.raku`,
  or `RAKUPP_RACE=1`, watches scalar variables, array elements and lengths,
  hash entries and keys, and attributes. It reports each pair of accesses
  from two threads, at least one a write, that no `await`, `Lock`,
  `Channel`, `Supply` or `⚛` orders. Each report goes to stderr once, when
  the program ends, with both sites, the threads, a backtrace of the later
  access and every name the location was reached by; a run that raced
  exits 66. It is a FastTrack happens-before detector, so it also reports
  races that gave the right answer. The flag is refused with the compilers,
  `--target=js`, `--jit` and `--cnp`, and it turns the loop kernels off.
  Detector off, the hooks cost within about ±0.7% instructions and cycles
  on the benchmarks measured. t/race-detect/ is its gate (134 checks at 20
  runs each). tools/race-sweep.raku runs files plain and under it: Roast
  S17 and four distributions reported 11 races, each one in the test, none
  the detector's own mistake
  (docs/dev/findings/RACE-SWEEP-2026-10-25.md). guide/CLI.md, "Finding data
  races", and faq/threads.md have the user's side.
- **The Jupyter kernel reads Jupyter::Kernel's cell magics** (5d0e7ce9;
  issue #203), so that kernel's notebooks run unchanged. `#% html`,
  `#% markdown` (`md`), `#% latex`, `#% latex(ENV)` and `#% js` publish the
  cell's value under that MIME type. `#% > TYPE` holds what the cell prints
  and publishes it as one display when the cell ends, in order with any
  `jupyter-display` call. `#% javascript` sends the cell to the frontend
  unevaluated. `%% bash` runs it in bash with its output streaming, and a
  non-zero exit fails the cell. `%% run FILE` evaluates FILE's code, then
  the cell's, as one cell. `%% always prepend|append|show|clear` wraps every
  Raku cell. A `#%` line that is not a magic stays a comment, and an unknown
  `%%` line is an error that lists the magics. tools/jupyter-smoke.raku has
  22 new checks, 17 of which fail on the previous binary.
  guide/integrations/JUPYTER.md, "Cell magics", has the user's side.
- **A cell value that begins with `<svg` renders as an image, and one that
  begins with `<img` as HTML** (170802d4; issue #203). This is
  Jupyter::Kernel's one guess about a value no magic typed. Only the first
  four characters are read, case aside, so any other value is text as
  before, and a cell with a type magic is never guessed. Five gate checks.
- **`--jupyter-install` warns when it replaces another kernel** (cb7933f3;
  issue #204). `raku` is Jupyter::Kernel's kernelspec name too, so the
  default install takes the Rakudo kernel's place, and it used to do so
  silently. The warning goes to stderr, under `-q` too, names the program
  the old kernel.json launched, and offers `--name=rakupp` to keep both; a
  reinstall over the same binary stays quiet. JUPYTER.md, "It replaces
  another Raku kernel", also gives
  `raku-jupyter-kernel --generate-config --force` to hand the name back.
- **The Wolfram binding prints what Raku prints, in a notebook too, and
  `RakuEval` follows the REPL's rule** (fb9009bc; issue #56).
  `RakuEval["say 3 ** 2"]` wrote 9 to the kernel's stdout, which a notebook
  never shows, and returned True. Raku's output is now captured with
  `rk_set_output` and a `ForeignCallback` and printed by the kernel when
  the call returns, in the order written: print cells in a notebook,
  stderr in red, and the same UTF-8 text on stdout and stderr in a script.
  Code that wrote to stdout returns Null, as `Print` does; `RakuCall` keeps
  its value. An eval that prints nothing measured 49 µs against 44 µs, and
  printing costs about 14 µs a write (20,000 `say`s: 0.28 s against
  0.02 s). bindings/wolfram/tests/output.wls is a new Wolfram leg of
  tools/bindings-smoke.raku, which the old package fails. The RakuppLink
  paclet carries the fix from version 1.0.3 (2026-10-31).
- **The bindings' guides give three ways to get librakupp, and the loaders'
  not-found errors print the commands** (62e16b9e). A release archive
  carries the library (every one but OpenBSD's), a fresh checkout builds it
  as before, and beside a static development `build/` it is built alone:
  `cmake --build build-shared -j --target rakupp_shared` in a
  `-DRAKUPP_BUILD_SHARED=ON` directory of its own, named with `RAKUPP_LIB`.
  The Python, JS and Wolfram errors print those commands;
  bindings/README.md, section 1, has the rest.
- **`.DEPARSE("RU")` renders the tree in Russian** (3431c375), and in any
  language whose L10N dist is installed: `Q[my $x = 1; say $x].AST.DEPARSE("RU")`
  is `мой $x = 1;` and `скажи $x`. It ignored its arguments and rendered
  English. The spellings are the dist's `RakuAST::Deparse::L10N::RU` role,
  whose `xsyn` method is asked at every keyword with the category Rakudo's
  deparser asks it with, so `.DEPARSE` takes a role of the user's own too.
  A language that is not installed is X::CompUnit::UnsatisfiedDependency, as
  upstream; a role that highlights (`hsyn`) is X::NYI, where Rakudo colours
  the output. L10N::BG, LV, RU and UK 0.0.2 now pass their test 15 outright,
  which their suites ran under a `todo` here. Which keyword is asked, where,
  and under which category is tools/rakuast-deparse-l10n-spec.raku, 23 cases,
  and t/regression/rakuast-deparse-l10n.raku holds it to Rakudo 2026.09
  (docs/dev/findings/rakuast/deparse-l10n-2026.09.tsv); it also renders a
  fixture language by name and reads it back with `.AST("ZZ")` as the same
  program.
- **The Python binding takes a module's name with dots, and walks a long
  name a part at a time** (992c75cf, 3072c3a5). `raku.use("JSON.Fast")`
  loads JSON::Fast, adverbs and import arguments included
  (`"JSON.Fast:ver<0.19+>"`); the name stopped at the dot, and
  `raku.use("Outer.Inner")` died "No such method 'Inner' for invocant of
  type 'Any'". After `raku.use("Outer::Inner")`,
  `raku.main.Outer.Inner.hi()` calls `Outer::Inner::hi`, through the
  package Outer that the engine now declares (see Behaves like Rakudo). A
  name missing from `raku.main` raises "Raku MAIN has no …", where the name
  was blank. bindings/python/tests has two new tests, and the README's
  modules section shows both.

### Fixed: silent wrong answers

- **A routine compiled in a bundled program judges a store into a native
  array's element as the interpreter does** (166334a9). Compiled on its own,
  with no view of the program's declarations, it wrote the element's place:
  a Str, a Rat or a Failure into an `int` or `num` array, and an Int into a
  `num` one, were stored, `@w[$i] += 2.5` left 2.5, a Bool stayed one, `++`
  at int64's top and an `int8` past its range did not wrap. Each module's
  routines now know its native `@` names, of any width, and a store into one
  asks the array whether it is native before taking the native path.
- **A compiled store into a native array's element through a parameter, a
  block's parameter, a `$` variable or an attribute is judged too**
  (29b10450): `sub f(@a) { @a[0] = 2.5 }` given an `int` array stored 2.5,
  and so did `$x[0] = 2.5` with `$x` holding one. Such a store asks the array
  at run time; one into an array declared plain never asks, and programs
  storing only into those compile to the same C++ as before.
- **A compiled `op=`, `++` or int lane into a typed scalar is checked as `=`
  is** (6617859d). Only `=` checked the declaration: `my Small $x = 5; $x +=
  100` held 105 under `--exe` and `--exe -O`, where Rakudo dies with
  X::TypeCheck::Assignment, `my Int $i = 1; $i += 1.5` held 2.5 and `$i ~=
  "a"` "1a", and a UInt's `--` went below 0. Under `-O` the int lanes did the
  same: `my Num $g = 5e0; $g = $one` held 1, and a loop's store-back wrote
  past a subset (`while $y < 300 { $y += 100 }` on a `my Small $y` ended at
  305). A subset bundles the program, and a bundled program's routines get
  lanes without `-O`, so plain `--exe` lost the check too. Each of those
  stores now goes through the check, and a loop lane refuses a slot whose
  type checks more than its guard does (a subset, UInt, a class), so that
  loop runs boxed. Untyped, `my Int`, `my Num` and `my Str` slots keep their
  lanes, and an untyped store compiles to the same C++ as before.
- **A variable's `where` is checked in a routine, in a compiled routine and
  from the parse cache** (d23c2ed8). An untyped `my $x where * < 10` in a sub
  or an inline block took any value interpreted (`$x = $one + 100` held
  101). The parse cache did not write a variable's `where`, and a bundled
  program's routines are compiled from it, so a compiled routine never saw a
  local's: `my Int $x where * < 10 = 5; $x += 100` held 105 under `--exe`
  and `--exe -O`, where Rakudo dies with X::TypeCheck::Assignment, and a
  module read from the parse cache took any value from its second run on.
  Nor did a compiled routine see an outer one's in an untyped `op=` or `++`,
  or in a loop lane, untyped or `my Int`. The cache now writes the `where`
  (version 58), a routine that declares one runs interpreted, and a compiled
  routine checks every store into an outer variable declared with one and
  gives it no lane; an outer variable without one keeps its lane.
- **A variable's `:D` and `:U` are checked from the parse cache, in a compiled
  routine and in an interpreted `op=`, `++` or `cas`** (0d9ea1ca). The parse
  cache did not write a variable's smiley, and a bundled program's routines
  are compiled from it: `my Int:D $x = 5; $x = $int` held Int under `--exe`
  and `--exe -O`, where Rakudo dies with X::TypeCheck::Assignment, and `my
  Int:U $x; $x = $five` held 5. A compiled routine's store into an outer `my
  Int:D $c` took Int too, and a Nil reset it to Int. Interpreted, `=` checked
  the smiley, but `cas`, `⚛=`, `op=`, `//=` and `++` did not: `my Int:U $x;
  $x++` held 1. A module read from the parse cache lost five more of a
  declaration's fields: a Rat was coerced into a `my Int(Str) $x`, `(state @s)
  = 1, 2` was assigned on the first call only, a `my constant` became a
  package symbol, `my ::foo $x` held Any and a bare `my S $s` of a subset with
  no type object to start from held one. The cache writes all six (version
  59), a routine that declares a smiley runs interpreted, and each of those
  stores checks it.
- **Compiled `try` consumes a live Failure** (42f79e98), as interpreted: a block
  that returned one handed the Failure back and left `$!` unset; now `try`
  answers Nil, sets `$!` and marks the Failure handled.
- **A Failure already handled passes through `try`** (42f79e98), as its value
  with `$!` Nil, as in Rakudo 2026.09, in both engines; it was consumed like a
  live one.
- **Compiled `-$x` on 0e0 is -0** (d7c6d9d5), as interpreted and in Rakudo; it
  was `0 - $x`, which is +0. An object's `-$o` asks its `.Numeric`, not its
  `.Bridge`, as the interpreter does.
- **A List kept from a literal is written through in compiled code**
  (d7c6d9d5). `f(($a, 2))` with `sub f($x) { $x[0] = 5 }` writes $a. Three ways
  it did not: bundled for it, the program's routines were still native, and
  stored into the List's item instead of through it (a second write then died
  "Cannot modify an immutable List"); a native program handing such a List to
  a module's routine built it of values (the call now bundles the program);
  and a module routine keeping one did the same (it stays interpreted).
- **`fail` in a compiled routine returns its Failure** (d7c6d9d5). The builtin
  decides by the interpreter's routine frame, which compiled code never has,
  so every compiled sub that failed died with the exception: `q(-1) //
  "failed"` printed it and exited 1, with or without -O. In a block closure
  it is aimed at the routine's frame, as `return` is, and while a compiled
  `try` runs it still dies, so `(try q(-1)) // "caught: $!"` catches it.
- **`Num.Rat($epsilon)` walks as Rakudo's does** (d7c6d9d5): `1e-300.Rat(0)` was
  0/1 (Rakudo: 1/10**300), a fractional part below 1e-18 stopped a convergent
  early, and b/d past 2**53 was rounded twice. Where Rakudo's walk never ends
  (`7.01492021304424e-06.Rat(0)` grows Ints until memory runs out) this one
  answers the double's exact value. `.Rat(0)` is not the exact value in
  either engine: `0.1e0.Rat(0)` is 1/10, as in Rakudo, which the findings
  file had wrong. 13,222 (input, epsilon) pairs agree with Rakudo 2026.09.

- **A `$` store in compiled code resets on Nil and checks a declared type**
  (3e97932e), as `=` does interpreted: `my $r = try die "x"` left Nil (Any),
  `my @a = Nil` was `[]` (`[Any]`), `my Int $x; $x = "a"` stored the Str and
  `$x = Nil` the Nil. In a bundle, a module-mode routine's store into one of
  the interpreter's variables asks its declaration.
- **`-O` answers as plain `--exe` and the interpreter do** (3e97932e): `~` and
  an interpolation join two Strs NFC (`"e" ~ "\x[301]"` was two code points);
  `my ($a, $b) = $j` iterates the List in `$j` (it bound it to `$a`) and a
  Hash gives its pairs; `!=` between an unsigned native and a negative signed
  one is False, as in Rakudo; `my $bound := $q` is no longer compiled as a
  copy (it bundles).
- **Instant and Duration arithmetic answer Rakudo's types** (3e97932e):
  `-$duration` and `abs $duration` are Durations (were Rats), `0 - $duration`
  and `7 % $duration` Nums (were Durations), `-$instant` a Num; compiled, no
  operator kept the tag (`$d - 0` was a Rat).
- **`.push($s)` and `.unshift($s)` slip a Slip held in `$s`** (3e97932e), as
  Rakudo does; the `unshift` sub is the method (it answered the new length,
  slipped nothing and checked no element type).
- **`my ($k, $v) = %h` takes the pairs** (3e97932e); `$k` held the Hash.
- **`fail` in a block that another routine runs returns from the routine it
  was written in** (3e97932e), as a `return` does, in both engines: `sub q {
  ap({ fail "z" }); … }` returned the Failure from `ap`, and `q` sank it and
  died.
- **`f(($a, 2))` writes `$a` from a sub's second call on** (3e97932e): the
  interpreter's lean call path dropped what keeps the List's containers, and
  `$x[0] = 5` died "Cannot modify an immutable List".

- **A compiled routine applies its `--> T`** (e30e2827): `sub r(--> Int) {
  "x" }` answered "x" with or without -O, `--> Str()` did not coerce and
  `--> Int:D` passed Int. Every way out is checked, in top-level, lexical and
  anonymous subs, multi candidates, methods and pointy blocks, as the
  interpreter checks it; a value of a core type passes inline, at no cost
  measurable against the unchecked call (`--> Num` -O: 10.6 → 10.3 ns).
- **A write through a kept List into a typed variable is checked**
  (e30e2827), in both engines: `my Int $a; sub f($x) { $x[0] = "s" };
  f(($a, 2))` stored the Str, and a Nil there stayed Nil instead of
  resetting to the default.

- **A compiled loop's Num division by zero fails** (e24f05f1), as interpreted
  and in Rakudo, with X::Numeric::DivideByZero. The unboxed loop lane, on with
  `-O` and without, divided doubles and answered Inf: `while … { $t = 1e0 /
  $x }` with `$x` 0e0 returned Inf, and `$s = $s + 1e0 / $x` ran on where it
  dies. The lane bails on a zero divisor now, -0e0 and an Int 0 included.
- **A compiled loop of Nums alone leaves its lane correctly** (e24f05f1). A
  lane with no Int slot had no landing for a bail, so a Num `**` that
  underflows ended the loop with the values it held at that point: `$t = $x
  ** ($k + 1e0)` with `$x` 1e-200 answered 1e-200, where Rakudo gives an
  X::Numeric::Underflow Failure.
- **A `<name>` that calls a `my token` matches in .comb, .split and
  .contains** (8644846a). Compiled code declares its tokens where .comb did
  not look, so with -O and without `'abq xyzq aq'.comb(/ <?after <two>>
  'q' /)` (`my token two { 'ab' | 'xyz' }`) answered three q's and
  `.comb(/<two>/)` twelve empty strings. .split and .contains missed one in
  both engines: `'zzz'.contains(/<two>/)` was True, `'zz'.split(/<two>/)`
  cut between every character. Rakudo 2026.09 agrees but on the
  lookbehinds, where it matches the subrule against the reversed text.
- **A compiled regex literal is the Regex where its value is taken**
  (74806a6d), natively with -O and without, as interpreted: a Pair's key
  (`'a b c'.trans(/\s/ => '_')` changed nothing), a ternary's branch
  (`.grep(True ?? /c/ !! /a/)` kept everything, `return True ?? /b/ !! /q/`
  was Nil) and `/x/ xx 2` (two Nils); `m//` is the match (`my $m = m/c/`
  stored the Regex). A regex asked for its truth in a compiled loop matches
  the loop's topic: `for <xa yb ab> { say $_ if /a/ && /b/ }` printed xa and
  yb, judged against the program's `$_`.
- **A `for` over a Range with a BigInt end walks its real integers**
  (e614993a), interpreted and natively with -O and without. The counted loops
  walked the saturated int64 fields beside the carried ends: `for 2**64 ..
  2**64 + 2 -> $i` ran once, at 9223372036854775807 (Rakudo: three times from
  2**64), `9223372036854775806 .. 9223372036854775808` stopped one short, and
  `-2**64 - 1 .. -2**64` ran once at int64's min. `2**64 .. *` carried no
  start at all, so its .raku said 9223372036854775807..Inf; it walks lazily
  now, until its `last`.
- **`++` and `--` in a `--cnp` kernel store .succ and .pred** (de2e08d4), as
  interpreted. Anything but a machine number was stepped by `+ 1`: `my $b =
  False; $b++` counted to 3 where the interpreter and Rakudo answer True,
  `$s++` on "a" died "Cannot convert string to number", and `@flags[$i]++`
  made a Bool element an Int. A FatRat whose parts fit two words ran on the
  Rat lane, so `$fr * 3 + 0` answered a Rat; it stays boxed now.
- **A subscript's key is evaluated once** (769ed705), as in Rakudo. A key
  that was no machine Int was evaluated by evalIndex's fast arm and again by
  the general path: with `my @a = 10, 20, 30`, `@a[$i++ + 0.5]` read 20 and
  left $i at 2 (Rakudo: 10, and 1), `@a[($i++, 1)]` read (20 20), and
  `@a[key()]` called key() twice.
- **A Failure used as a subscript throws what it carries** (85d56001), as in
  Rakudo, where it indexed as the 2 its hash holds: with `my $f = 1 div 0`,
  `@a[$f] = 5` stored into @a[2], `@a[$f]:exists` was True and `%h{$f} = 5`
  made a key of the Failure's fields. Slices, junctions, `++`, `:delete`,
  native arrays and the AT-POS / *-KEY methods throw too, interpreted,
  compiled and in a `--cnp` kernel.
- **A store into a native array's element converts or refuses as Rakudo's
  does** (960e8aed). An `int` element held True, 1.5 or 2**70 as it came, an
  int8 one 300 and a uint8 one -1, `@a.push(1)` put an Int into a num array,
  and `@a[0] += 1.5` left 3.5. True is 1 now, 300 into an int8 is 44, and a
  Rat dies with the X::TypeCheck or unbox message Rakudo gives for that store
  (`=`, `+=`, a slice, push, append, splice). A store answers what it was
  handed, `(@u8[$i] = -1)` is -1, and a slice an `array[int]` of those. 103
  probes of the forms agree with Rakudo 2026.09. Bools keep a packed array
  packed: `@a[$i] = $i %% 3` under `--cnp` takes 8.1 ms over 1M, from 30.9
  on a87a6b73 (best of 3).
- **A store through an alias of a native array's element converts or
  refuses as Rakudo's does** (273863ac). `my $x := @n[1]; $x = 1.5`, `for @n
  { $_ = 1.5 }`, `given @n[0] { … }`, an `is rw` or `\a` parameter, a `.kv`
  value, `(@n[0], @n[1]) = …` and `@a[0] := @n[0]` took what they were
  given, so an int8 held 300 and an int array 1.5, and `@n[0] ||= Nil`
  stored Nil. True is 1 now, 300 into an int8 is 44, and 1.5, "7", Nil or a
  big Int dies as an unbox, as `@n[0] += 1.5` already did. A native
  variable refuses a Str as an unbox too, and `$i ||= Nil`, `$i .= Str` and
  the Any a `$` holds for Nil are refused, as Rakudo refuses them. Through
  an alias of any array's element, `$x ||= 5` now stores. An interpreted rw
  loop over a native array pays a few nanoseconds an iteration for it
  (`for @ints { }` over 2M: 69.4 → 76.9 ms against 74895cce).
- **C's `cond ? a : b` is a compile error, as in Rakudo** (93f9a4af). A lone
  `?` ended the expression and `? a` began a new statement, so
  `my $s = $n > 2 ? "many" : "few"` set `$s` to True; other shapes died of
  "Malformed radix number" or "expected )". It is now Rakudo's X::Obsolete,
  "Unsupported use of ? and : for the ternary conditional operator".
- **A store reaches the container an element is bound to** (84add3b1).
  After `@b[1] := my $c`, `@b[1] = 9` left $c as (Any): the bind looked $c up
  before the declaration made it. `$x := my $c` was the same, and
  `@b[1] := my $c = 4` died on the store. A slice (`@b[1, 2] = …`,
  `%h<a b> = …`) or list assignment (`($c, @b[1]) = …`) replaced a bound
  element instead of storing into it, and `.VAR` of one was its value's type.
  22 shapes agree with Rakudo 2026.09; a list assignment into a Proxy now
  runs its STORE.
- **A routine named after a block prefix gets its arguments** (08a17d21).
  `sub start($x) { $x + 1 }; say start(5)` said 1: the prefix handed the sub
  its thunk as a Block, and `start(2, 3)` died. `do(5)`, `try(5)`,
  `quietly(5)` and `once(5)` never called the routine, and `gather(5)` was
  empty. Glued to its paren, such a name is now the routine's call (`react`
  and `supply` too), while `start { … }` and `start 5` stay the prefix. A
  routine declared below its call counts, which also fixes `say repeat(5);
  sub repeat($x) {…}`, a parse error before.

- **A package's `our` variable reads through its Stash** (5d31d4a2; issue
  #202). `Circle::{'$pi'}` answered (Any) where `$Circle::pi` and
  `Circle::<$pi>` answered 3.14, and so did a computed key, `.AT-KEY`,
  `.pairs`, `.values` and a Stash held in a variable: `.WHO` copied the
  variable's cell holder, which reads as nothing, into the Stash. The Stash
  holds the variable's container now, as Rakudo's does, so
  `Circle::{'$pi'} = 3` assigns to `$Circle::pi`. Compiled, `Circle::.keys`
  was (): the native bareword lookup made a type object named `Circle::`
  where the interpreter answers the package's stash.
- **A module's importer takes its variables, constants and enums by tag**
  (aff5032b; issue #202). Only a routine's `is export(:tag)` was read: a
  plain `use` brought in `our $tv is export(:vt)` and `constant TK is
  export(:ct)`, `use M :vt` brought in M's DEFAULT variables, constants and
  enum members too, and `need M` its constants and enum members. A constant
  or enum a `unit module` declared without exporting it reached the
  importer all the same (`use NC; say ha`). Every declaration keeps its
  tags now (AST cache v51), a load imports what the module exported by
  tag, and `require M <C $x>` by name. An exported `our` variable is its
  package's one cell, which the importer is bound to. `import G` brings in
  G's exported variables and constants, and a `sub EXPORT` handing over a
  Stash's variable binds its container (roast's gh2979.t). The orbits and
  fourier showcases used four constants their libraries never exported;
  those are `is export` now, and both showcases run under Rakudo too.
- **`(return 5) or say 'x'` returns 5 without running the `say`** (48b76d56;
  found fixing issue #195), as in Rakudo. The cooperative `return` counted
  a left operand as on its way to the end of the statement, handed `or` an
  Any, and `or` went on to its right side.
- **`f($i) or return "no"` returns "no"** (a348489b; found fixing issue
  #195), as in Rakudo. A `return` written as an operand ended before a
  keyword by reading the next token's TEXT, a string literal's contents
  included, so "no", "or", "and", "xor", "if", "my" and `q/or/` went: the
  routine returned Nil and the string became a statement of its own. So did
  `return not 1`. The statement form was right.
- **`--exe` runs a LEAVE however its block is left** (fc262224; found fixing
  issue #195), as interpreted and in Rakudo. A block's LEAVE ran after its
  last statement only, so a `next`, `last`, `redo`, `return` or exception
  that left early skipped it: `for ^3 -> $i { LEAVE { … }; next if $i ==
  1; … }` ran two of three. It is a scope guard now, and a death in it
  propagates, so a routine's `LEAVE { die "x" }` dies as interpreted. A
  LEAVE that reads its block's variables beside a CATCH bundles the
  program; its C++ did not compile before.
- **A string that is not an ISO 8601 date or timestamp is
  X::Temporal::InvalidFormat** (0f19ab0e; issue #208), as in Rakudo.
  `DateTime.new('')` was 0000-01-01T00:00:00Z, so a missing timestamp read
  from a file (`%h<at> // ''`) gave an age of about 2026 years. The string
  constructor refused only a string with no `-` after its first character
  and read the rest with sscanf: `2020-01-01 `, `2020-1-1`, `999-01-01`,
  `2020-01-01T10:00`, `2020-01-01 10:00:00`, a bare `T`, `UTC`, `.5,5` and a
  13-digit fraction were dates, and `Date.new` took a whole timestamp and
  kept its day. A string has Rakudo's grammar's shape now before it is read,
  in `Date.new`, `DateTime.new`, `.Date`, `.DateTime` and `Date()`; the
  exception's `.format` for a DateTime is Rakudo's text, not "an ISO 8601
  timestamp" alone.
- **A junction invocant threads before a junction argument** (f483f0e6;
  issue #192), as in Rakudo. `so @paths.all.starts-with('/etc/' |
  '/var/lib/')` was False where every path starts with one of the two
  prefixes: the argument threaded first, so the answer was an any of alls,
  any(all(True, False), all(False, True)). The invocant threads first now,
  whatever the two junctions' kinds, and the arguments inside each call.
  Among the arguments an all/none junction threads before an any/one, as a
  sub's already did: `'abc'.substr(0|1, 1&2)` was any(all(a, ab), all(b,
  bc)), and is all(any(a, b), any(ab, bc)).
- **An alias of a typed container's element keeps the container's type**
  (17e33a45; issue #184), as in Rakudo. `my Int @a = 1, 2, 3; my $e :=
  @a[1]; $e = 'foo'` stored the Str, and `$e.VAR.of` died "No such method
  'of'". A type here lives with the variable's name, which an alias does not
  share; each alias of an element now carries the container's guard, so a
  store through it refuses what the element type refuses, converts for a
  coercion type, and resets the element on Nil (which it stored as Nil):
  `:=` and `\x` binds, `is rw` and sigilless parameters, `for` over the
  array, its views and `%h.values`, `given`, and `.map`'s and `.grep`'s `$_`,
  for arrays, hashes and attributes' elements. `$x := @a.AT-POS(1)` and
  `%h.AT-KEY("k")` alias the element, where they bound a copy, and
  `@a[0].VAR` answers the element type, its default and the container's
  name (`@a`; it was `element`). An untyped container's aliases cost what
  they did; a typed one's are checked now: 300k `:=` binds and stores 135 →
  192 ms, a `for` writing 1M elements 169 → 199 ms.
- **An alias of a typed scalar keeps its variable's type** (5f87f445), as in
  Rakudo, which names the variable: `my Int $a; my $b := $a; $b = 'x'`
  stored the Str, as did a store through `my \s = $a`, an `is rw`, `is raw`,
  sigilless or named `is rw` parameter given `$a`, `-> $x is rw`, `for $a`,
  `for $a <-> $v`, `for $a, $c` and `given`/`with $a`; Nil through one stored
  Nil, and `$b.VAR.of` was (Mu). The alias of a typed variable is a Proxy
  over its cell carrying the variable's type, smiley, coercion and default
  now, made once per variable and kept in its scope; `.VAR` through it, and
  the variable's own `.VAR.of` under `is default`, a smiley or a coercion,
  answer as Rakudo's. An untyped variable's aliases cost what they did
  (within 3%); a typed one's are checked: 300k `f($a)` into an `is rw`
  parameter 94 → 130 ms, `:=` and store 70 → 115 ms.
- **A module keeps its own `is` trait after `use NativeLibs`** (0e44c5a6;
  issue #211). A module that declared `multi trait_mod:<is>(Routine,
  :$zapped!)` and then imported NativeLibs lost `is zapped` without a word:
  the `&trait_mod:<is>` NativeLibs' EXPORT sub hands back was bound over the
  module's own group. A multi an EXPORT sub returns joins a same-named group
  the importing scope declared now, as an exported `multi` already did.
- **A CArray subscript is evaluated once** (357cb4bb; issue #187): `$c[$i++]`
  read the element after the one asked for and left `$i` at 2, interpreted
  and compiled. t/regression/carray-index-once.raku agrees with Rakudo
  2026.09.
- **`"<$k>"` in a regex matches the text `<abc>`** (6eddeeb5; issue #188).
  Inside a double-quoted atom the angles around a variable were read as
  the `<$var>` assertion, so `/ "<$tag>" (.*?) "</$tag>" /` found nothing.
  t/regression/regex-quoted-angle-var.raku agrees with Rakudo 2026.09.
- **`for` over a value in no container walks its `.list`** (c50eb3b8; issue
  #146): a typed `Channel $in` parameter, a call answering a Channel or a
  Supply, a Match, an object of a class with its own `list`. Each ran once,
  with the value itself, so `sub drain(Channel $in) { for $in -> $v { … }
  }` saw the Channel and not its values. A `$` variable is still one item,
  and so is a typed parameter holding something Iterable. The module cache
  is format v53 (VarExpr.bareParam). t/regression/for-over-listing-value.raku
  agrees with Rakudo 2026.09.
- **A `return` passing through a block or routine runs its UNDO** (09018c67;
  issue #77, FCO's item 6). `sub wrap(&b) { KEEP …; UNDO …; b() }; wrap {
  return 42 }` ran wrap's KEEP. Rakudo runs KEEP only in the routine the
  return leaves, and UNDO in every `if`, `for`, bare or pointy block, sub
  and method it unwinds, undoing their `let`s and still checking their
  POSTs; so does Raku++ now. Red's transactions committed where they should
  have rolled back. t/regression/return-through-block-undo.raku agrees with
  Rakudo 2026.09.
- **An object hash copied into another keeps its keys as the objects they
  were** (9695e120; issue #77, FCO's item 3). `my %copy{K} = %original`,
  typed or not, in a declaration or a later assignment, answered "(K)", a
  Str, for each key: the copy took the entries but not the table of the
  objects they were subscripted with. A plain hash still stringifies them.
  Red keys query branches by AST objects. t/regression/object-hash-copy-keeps-keys.raku
  agrees with Rakudo 2026.09.
- **A role's own multi candidates join those of a role it does**
  (1d5e98c0; issue #77, FCO's item 5). Through `role SQLMapping does
  BaseMapping` a class found SQLMapping's group and stopped there, so
  BaseMapping's `('int' --> 'integer')` lost 'int' to `(Str $value)`, and
  any literal or `where` candidate one role in to a plain type one role
  out. Red's SQL type aliases came back untranslated, and SQLite refused an
  auto-incrementing key typed `int`. t/regression/role-in-role-multi-candidates-join.raku
  agrees with Rakudo 2026.09.
- **A named `@`/`%` parameter refuses a type object that is no
  Positional/Associative** (c423e9db; issue #77). `:to(Str)` reached Red's
  `inflate(Str $value, :@to!)` and died binding it, where Rakudo takes
  `inflate(Any $value, Any :$to)`; `:to(Array)` still binds. t/regression/named-positional-param-refuses-type-object.raku
  agrees with Rakudo 2026.09.
- **`.^find_method` on a built-in type answers no for a name it does not
  have** (3f0baa68; issue #77, FCO's item 4). Some forty built-in types —
  Set, Bag, Mix and their mutable forms, Range, Pair, Seq, Rat, Complex,
  Buf, Blob, Version, Duration, Instant, IO::Path, Uni, and the roles Cool,
  Real, Numeric, Stringy and Iterable — answered a method object for any
  name, and Red called the "red-type-db-methods" it found on a Set column.
  `.can` shares the new sentinels, so `Set.can('elems')` and
  `Version.can('parts')` answer yes. t/regression/builtin-type-find-method-answers-no.raku
  agrees with Rakudo 2026.09.
- **An X::TypeCheck built by hand renders its message** (52426690; issue
  #77). `X::TypeCheck::Assignment.new(symbol => '$x', got => 42, expected =>
  Str).message` was undefined, and so was every hand-built member of the
  family; they now read as Rakudo's `method message`s do (Assignment,
  Binding, Binding::Parameter, Return, Splice, Argument and the base
  class). Red builds the Assignment one for a column refusing a value.
  t/regression/typecheck-exception-built-by-hand.raku agrees with Rakudo
  2026.09.
- **A method called on a Whatever value is called on it** (34168c0e; issue
  #77). `my $w = *; $w.grep({ True })` answered a Sub: every method on a
  Whatever VALUE curried, behind the evaluator that curries a written
  `*.grep(…)` already. Its list methods now see `(*,)` and `.ACCEPTS` is
  True, as in Rakudo; Red walks an AST whose nodes may hold a `*`.
  t/regression/whatever-value-method-does-not-curry.raku agrees with Rakudo
  2026.09, and as `--exe`.
- **A module does not see the operators the main program imports or
  declares** (8a6c9d9a; issue #77). The program's top scope is global_,
  every module's hung from it, and so `use Red;` in a test put
  Red::Operators' `eqv` in front of Red's Case optimizer, which imports no
  operators: its `where { [eqv] |%when.values, $else }` answered an AST,
  and `.grep(…).map(*.id)` sent SQLite `CASE WHEN  THEN "bla".id END`.
  Module scopes now hang from a scope that holds a hole for each operator
  the program defines, so a module finds its own import or the built-in;
  the program keeps its own. Red's suite: 40 of 126 files pass, 50 with
  this, none lost, and no file meets the empty WHEN. Roast's spectest list
  passes as in v5.5.0. t/regression/module-sees-not-the-programs-operators.raku
  agrees with Rakudo 2026.09, and as `--exe`.
- **`.can` on a Failure answers Failure's own methods and Any's**
  (ad7f05dc; issue #77). The probe that answers `.can` for a built-in value
  calls the method, and a Failure throws what it holds at any call, which
  read as "found": `$failure.^can('anything')` was True. With no
  `$*RED-DB`, Red's `try $*RED-DB.^can("table-name-formatter")` took its
  branch and died "Dynamic variable $*RED-DB not found" there, in eight
  test files. t/regression/failure-can-is-failures-own.raku agrees with
  Rakudo 2026.09.
- **A dynamic variable no caller declares is GLOBAL's before it is an
  error** (e6777420; issue #77). `%*RED-DEFAULT-DRIVERS` reads the
  `%GLOBAL::RED-DEFAULT-DRIVERS` Red's `red-defaults` writes, as Rakudo's
  lookup does (S02), so a test that sets its database that way no longer
  dies "$*RED-DB wasn't defined". Only a `GLOBAL::` write or a top-level
  `our` counts, not a top-level `my`; a caller's own `my $*x` still wins.
  Red's suite: 50 of 126 files pass before these two, 58 with them, none
  lost. t/regression/dynamic-falls-back-to-global.raku agrees with Rakudo
  2026.09.
- **A Buf is written in place** (18ef8f73; issue #186). In a binary built with
  `--exe`, a natively compiled module routine's `$b.write-uint16(…)` and
  `$b[2] = 3` on a Buf it was passed left the caller's Buf as it was, and in
  any compiled code `$b[1] = 5` turned the Buf into an Array (`[(Any) 5]`).
  Interpreted, `my $c = $b; $c.write-uint16(…)` left `$b` as it was. A write
  within a Buf lands in the storage every holder of it shares now,
  interpreted and compiled. t/regression/buf-write-in-place.raku agrees
  with Rakudo 2026.09, and t/aot/cases/buf-args prints Rakudo's output in
  all three of its modes.
- **A sunk `if`, `given` or CATCH sinks its block's value, and so does a tap
  or a whenever** (640accf3; issue #60). A lazy value a call handed back — a
  gather, a map whose block `return`s — never ran under `f() if $c`, at the
  end of an `if`/`else`/`with`/`given` block, in a matched `when` or
  `default` (in a given, a loop or a CATCH), or as a tap's or whenever's
  block; a Failure there was dropped instead of detonating. Each is sunk now,
  as in Rakudo, and a value that is kept (`my $x = do given …`) is kept
  unrun. t/regression/sunk-construct-sinks-its-value.raku agrees with Rakudo
  2026.09.
- **A class's second parent seeds its attributes** (2b82edd7; issue #60). In
  `class X is A is B` every default of B's came back undefined, and in
  `class F does R is A`, where the role took the first parent slot, every
  default of A's did; methods, `.^mro` and named arguments were right, so
  the object looked whole until a default was read. A second parent's `is
  required` was not checked either. Every parent seeds now, in the order
  `.^mro` reports (a diamond's base once), and every parent is checked.
  FunctionalParsers' MermaidJS actions, `does … is Raku::AST`, had none of
  their actions; FunctionalParsers 0.1.11 now passes all 18 of its test
  files. t/regression/second-parent-attribute-defaults.raku agrees with
  Rakudo 2026.09.
- **A slice bound to a `$` or sigilless name is the List of those
  elements** (820388ce; found with issue #215). `my \x = @a[0, 2]` bound 30
  and `my \w = @a[0..1]` bound 10: the subscript was read as one index, a
  list's length or a Range's first element. `my \x = %h<a b>` bound Any and
  made an entry under the key "a b". A list, a Range, `*` or `@keys` binds
  the List of those elements' containers now, as `my @s := @a[0, 2]` did:
  a write through it reaches the array or hash, a write to them shows
  through it, a refill leaves it the elements it had, and a typed container
  still checks what it takes. A place past the end reads Any without making
  it. `--exe` bundles a program that binds an element or a slice and writes
  the array, where a compiled `my \x = @a[1]` missed the write too.
  t/regression/bound-slice-is-a-list.raku agrees with Rakudo 2026.09.
- **`--exe`: an unpassed `:@a` or `:%h` is an empty container of its type**
  (a1bb0e7b; issue #191). Every natively compiled routine bound it to Any:
  `sub MAIN(Str :@mode)` given no --mode had Any, and `@mode.push` died. It
  is `Array[Str].new()`, `[]` or `{}` now, as interpreted and in Rakudo.
  t/regression/named-container-param-absent-native.raku, which t/run.raku
  compiles natively, agrees with Rakudo 2026.09.
- **Arithmetic on a Match numifies the text it matched** (7f28cba0; issue
  #189). A Match operand took the double path: `0 + $0` of ｢42｣ was 42e0,
  and compiled code, which writes `+$0` as `0 + $0`, failed a `--> Int`
  return with it. It takes a Str's exact arm now, an Int, Rat or Num by the
  literal. t/regression/match-numifies-exact-native.raku, which t/run.raku
  compiles natively, agrees with Rakudo 2026.09.
- **A map or grep a routine returned is read whole by the built-in subs
  and operators** (c5fd7f1d). Since c0691dff made such a map lazy,
  `flat(f(), $x)`, `slip`, `cache`, `zip`, `cross`, `any`, `first`, infix
  `X` and `[\+]` saw it empty: Cro's ConnectionConditional ran none of its
  transforms. Every built-in sub now drains a finite lazy argument, as the
  methods already did, and so do Z, X and the reduce; a returned map's
  `.head` still runs one block.
  t/regression/returned-map-read-by-builtins.raku agrees with Rakudo 2026.09.
- **A module loaded from the parse cache keeps the flags the parser set on
  its calls** (d4ed6cac; issue #60). With `--precomp-modules=on`, every
  load after the first ran a returned map's every block where `.head` reads
  one, called one candidate for `.+m`, curried on through `((*.flip))`, and
  threw the Failure `so f()` tests under `use fatal`: the AST cache wrote
  none of those flags (AST cache v55). `rakupp install FunctionalParsers`
  failed its t/06 that way, once 00-sanity had cached the module. The
  install trace now records the parse-cache setting and where it came from.
  t/regression/precomp-method-call-flags.raku, three runs against one cache,
  agrees with Rakudo 2026.09.
- **A module's name stays the module beside a type inside it whose name
  ends with it** (480f6850). The tails of a class's qualified name are
  short aliases, and `Cro::RPC::JSON.^name` answered X::Cro::RPC::JSON, the
  role that dist declares. t/regression/module-name-not-taken-by-nested-type.raku
  agrees with Rakudo 2026.09.
- **`sprintf('%s', $e)` prints an exception's message** (594d4aac), as `~$e`
  and `$e.Str` do, when its class writes only `message`: `%s` asked an
  object for its Str only when the class writes `Str`, and printed
  `X::FieldNotFound<4365607088>`. Template::Mustache logs every warning that
  way. t/regression/sprintf-s-exception-message.raku agrees with Rakudo
  2026.09.
- **An element bound to another reads as its value everywhere**
  (594d4aac). After `%specs<x> := %data<tests>`, prefix `+` and `-`, the zen
  slices `<>` and `[]`, and `@(…)` read the binding's Proxy record, so `+`
  of four tests was 3 and `for %specs<x><>` walked the record; they now read
  through it as `~` does, and through a user's Proxy (its FETCH) the same
  way. Template::Mustache's spec runner planned 3 tests for each file of 11.
  t/regression/bound-element-reads-through-proxy.raku agrees with Rakudo
  2026.09.
- **`.AST.EVAL` runs the declarations a program wrote** (acf27e4b): the view
  built them without what they say beyond their name, and rendered valid
  Raku meaning something else. `has $.x is rw` came back as `has $.x`, whose
  accessor does not assign; `sub f($a is rw)` as `sub f($a)`; `class C is Int
  does R` as `class C`; `our sub f` as `sub f`, unreachable from its package;
  `if $x -> $y { … }` (and `elsif`, `else`, `with`, `given`) with no binder;
  `for @a -> Int $i` and `for @a -> ($p, $q)` with no signature at all; `no
  strict` as `use strict`; `use lib "x"` with no path; `$x.=abs` as `$x.abs`,
  which leaves `$x` alone. Each now renders as Rakudo 2026.09 writes it, and
  in a localization too. A `<->` block renders `-> $x is rw`, the same block,
  as the parse records no more than that. `sub f(Int)` no longer renders
  `sub f(Int )`. `no` with a module, a `.=` through `>>.`, `.?`, `!` or `.^`,
  and a sub-signature with `-->` are refused by name, as before for anything
  without a view. t/regression/rakuast-view-declarations.raku runs each shape
  both as `EVAL $src` and as `$src.AST.EVAL` and agrees with Rakudo 2026.09's
  rendering of each. The round-trip harness, which asks only that the text
  parse again, had passed all of them, and counted examples/dirstat/dirstat.raku and
  examples/factorize.raku as round-tripping while a pointy block in each lost
  its destructuring binder.
- **`.AST.EVAL` keeps the parentheses a program writes** (586c5160):
  `Q[(1 + 2) * 3].AST.EVAL` was 7, where Rakudo answers 9. The view built a
  Circumfix::Parentheses only for a list, so `(-$y) ** 2` was -9, `($t ?? 10
  !! 20) + 1` was 10, `(1 .. 4).sum` a Range and `(1 + 2; 3 + 4)` 7; every
  parenthesized expression now renders and runs as written. The parse
  records the parentheses on every expression for this (in spare bytes, so no
  node grows); the AST cache format moves to version 56, and a cached module
  is parsed once more after an upgrade. With them, `%h<a>` no longer renders
  as `%h<"a">`, a lookup of the key with its quotes, nor `%h<a b>` as `%h<["a",
  "b"]>`, and a subscript keeps its adverbs: `%h{"a"}:delete` deleted
  nothing, `@a[0]:exists` read the element, `%h<>:k` came back as `%h<*>`.
  tools/rakuast-roundtrip.raku reports `reparse 0`: showcase/eclipse and
  showcase/fourier rendered `(0 max 5) min 3` without its parentheses, which
  does not parse. t/regression/rakuast-view-parentheses.raku agrees with
  Rakudo 2026.09's rendering of 17 shapes and runs 13 of them both ways.
- **A `my token` held in a variable matches in `<$var>`** (89d80faa).
  `my $p = &NAME` binds the routine the declaration made, not a Regex
  value, and `<$p>`, a bare `$p` in a regex and `<{ &NAME }>` read its
  `.Str` as the pattern: `/<$p>/` matched nothing and said nothing, where
  `<&NAME>` and `~~ $p` matched. Each now matches the declared source as
  its kind does: a token does not backtrack, a rule's whitespace is
  significant. URL::Find chooses its tokens that way (`my $base = $ascii ??
  &baseascii !! &base`), found no URL at all and failed its suite, so
  Data::ExampleDatasets, which needs it, would not install, and
  Mathematica::Serializer's examples/Serializer-profiling.raku, run from
  its GitHub URL, could not start. An install of Data::ExampleDatasets into
  an empty store now runs and passes all 29 suites, and the script reads
  the same 1,745 rows and writes the same WL and WXF text as Rakudo
  2026.09. t/regression/regex-routine-in-a-variable.raku agrees with Rakudo
  2026.09.
- **`--exe` reads a placeholder through its bare name** (9326ca7e). `$^c`
  declares the block's `$c`, which the body may name without the twigil
  after its first mention, and the C++ backend gave the two spellings two
  locals: `{ print $^c; say $c }` under an outer `my $c = 100` printed 100
  where Rakudo prints 42, and `sub f { $^x ~ $x }` or the same block without
  the outer `$c` did not compile, so `--exe` failed with no fallback. The
  same at v5.5.0; roast/S32-io/IO-Socket-INET.t reached it once 762ce0e2
  compiled its `:D` variables. A placeholder is now named by its bare name,
  as the interpreter binds it, and a block that declares that name again
  bundles. `tools/cpp-build-check.raku` goes from 59 accepted programs that
  do not compile to 57, none newly failing;
  t/regression/codegen-sub-placeholders.raku carries the cases, with
  Rakudo 2026.09's output.

### Fixed: crashes

- **Two candidates of one role that differ only by a named both survive
  composition** (4df715fc; issue #77). Red::AST::Infix's `new($l, $r,
  :$cast!)` and `new($l, $r)` share the positional key composition dedupes
  by, so a class adding its own `multi method new` dropped the plain one
  and `Red::AST::Concat.new($left, $right)` died "Default constructor for
  'Concat' only takes named arguments"; a role composed by copy dropped it
  too, and a second role with any `new` made the pair a conflict.
  t/regression/role-multi-siblings-differing-by-named.raku agrees with
  Rakudo 2026.09.
- **A return type check sees through a bound attribute's Proxy**
  (5ebfc05f; issue #77, FCO's item 2). `method model(--> Mu:U) { $!model :=
  $type; $!model }` died "expected Mu:U but got Proxy (BoundType)"; a
  smiley or a built-in return type now judges what the cell holds, and the
  container still goes back for `is rw`. Red resolves its lazy
  relationship models this way. t/regression/return-check-sees-through-bound-attribute.raku
  agrees with Rakudo 2026.09.
- **`Lock.condition` is a Lock::ConditionVariable** (57a9a792; issue #77).
  It was a kind named LockCondition, and `Lock::ConditionVariable` named
  nothing, so Red's Transaction::Guard died declaring `has
  Lock::ConditionVariable $!available`. t/regression/lock-condition-variable-type.raku
  agrees with Rakudo 2026.09.
- **A bare block's implicit `$_` parameter answers `.named_names`**
  (3c62ef44; issue #77, FCO's item 1), and the other fields every Parameter
  has; `{ .say }.signature.params[0].named_names` died NotFound. Red reads
  a transaction callback's parameters this way. t/regression/implicit-topic-parameter-introspects.raku
  agrees with Rakudo 2026.09.
- **A worker thread's teardown no longer races the cycle collector**
  (e30e2827). A worker gave its count back at the end of its body, before its
  closure, ExecContext and frame pools were let go, and a collection on the
  main thread could walk containers that teardown was freeing: Roast's
  S07-hyperrace/basics.t segfaulted about one run in six. 300 runs, none.
- **`-O` compiles a `--> Int` sub of no parameters that is an int kernel**
  (e30e2827); its kernel guard named an `__a` its direct overload has not got.
- **Compiled `$failure.handled = True` works** (42f79e98); it died "Target is
  not assignable".
- **Workers auto-extending one array by index no longer realloc its buffer
  at once** (90bc6e23). Four workers storing `@r[$w * 10_000 + $_]` into an
  empty array died 8/8 in parallel mode (SIGABRT, SIGBUS, SIGSEGV); the
  growth now takes push's stripe, and t/stress/ub-indexed-grow.raku stages it.
  2/40 still crash: see Left open.
- **Compound assignment to a shared container no longer crashes**
  (12af490d). `$s ~= "a"` from two threads appended into one buffer at once,
  a double free on every run at 3,000 appends each. The other `OP=` arms
  computed from the slot and stored back unstriped: a Rat or a big Int
  `+=`, `,=`, `~= $obj`, a typed or subset variable, `Z~=`. Every arm now
  computes from the slot or a copy taken under its stripe and stores under
  it, and the generated accessor's fast reads take the stripe too. Of 48
  shapes, each run by two threads on one container, 33 crashed before and
  none do now. t/stress/ub-opassign.raku.
- **`push @a, …`, `pop @a` and `shift @a` from two threads no longer crash**
  (12af490d). The sub forms changed the array in place without the stripe
  the methods take: 3 runs in 6 crashed. t/stress/ub-array-push.raku has a
  sub-form phase, which crashed every run before.
- **Threads reading one shared hash no longer corrupt it** (b05e989b; issue
  #193). A plain Hash's Pairs hold its own containers, and the first Pair a
  hash handed out moved its entries into the generation the Pairs co-own, so
  `.pairs` was a write: eight `start` blocks taking it on one shared hash read
  it as `{}`, read its values as Nil, or died (SIGSEGV), and `run` copying
  %*ENV while another thread did `%*ENV.grep(…)` read it mid-move. That is
  `iz4 status`'s shape, which died about one run in a hundred naming a sub's
  own parameter. The entries stay where they are now until the hash lets them
  go, and the generation is made once, under a lock. A sub's lean call lane
  is published release/acquire too, so a thread no longer takes it with the
  slot layout another thread's first call is still building.
  t/race/shared-hash-pairs.raku: 36 runs in 50 failed at 5.2.1, none in 200
  now; t/stress/shared-hash-pairs.raku runs ThreadSanitizer-clean.
- **`%h{"k$i"} = $i` in a loop no longer crashes a GCC 15 build** (079427c0;
  issue #175). The loop kernel compiler read an interpolated string part's
  type before computing it, an order C++ leaves open: GCC 15.3 at `-O3`
  took it the wrong way round, and the kernel read an Int as a string
  (SIGSEGV, every run). The Clang builds never crashed.
- **Two threads refilling one array no longer abort the process**
  (c9560e0d; found with issue #215). Eight `start` workers each running `@a
  = …` on one array died every run, SIGTRAP or SIGABRT with nothing on
  stderr: the in-place refill move-assigned into the array's storage, and
  the second thread freed the buffer the first had freed. The refill takes
  the storage's stripe now. t/race/array-refill-shared.raku: 50 runs in 50
  died before, none in 200 now, in parallel mode and under RAKUPP_GIL=1.
- **`--exe` builds for another macOS deployment target beside a cached
  header** (d1c84b6b; issue #199). The precompiled header's name left out
  the target, which clang also takes from MACOSX_DEPLOYMENT_TARGET, so a
  build for 13.0 after one for 11.0 failed "PCH file was compiled for the
  target …". The name holds the compiler's predefined macros now, so each
  target gets a header of its own; t/run.raku builds for 11.0 and 13.0 with
  one cache on macOS.
- **A utf8-c8 string holding a stray continuation byte answers positions on
  every call** (94172cb6). The empty table cached to mean "no grapheme
  table" was handed back as a table from the second call on: `.index` from a
  position missed, `.substr` saw -1 characters, and `.rindex` died of
  SIGSEGV. t/regression/utf8-c8-stray-byte-positions.raku agrees with Rakudo
  2026.09.
- **`--exe` and the other compile modes embed a module the program finds
  through its own `use lib`** (392873ab). The module graph was collected
  from the command line's search path alone, so such a module was left on
  disk and loaded at run time, interpreted, and a binary moved without it
  died. Issue #189's program was built that way. t/run.raku builds two such
  programs and runs them with the module's directory gone.
- **Two threads no longer replace one `$/` at once** (a92d9cfd). A subset's
  `where /…/` checked off the main thread set the `$/` of the scope the
  subset was declared in, which every thread shares, and a grammar's inline
  block saved and restored `$/` past its routine: the old value was freed
  twice. Cro::HTTP checks such a subset for each request it builds, and its
  session test, whose two clients run at once, crashed in about one run in
  four. t/regression/match-var-shared-scope-across-threads.raku agrees with
  Rakudo 2026.09.
- **Four more races under Cro's WebSocket and session tests** (0d089427),
  found with ThreadSanitizer: an exception type made on the fly went into
  the class table that other threads read without a lock (a lookup lost in
  the rehash made `DeepCompareRec.new` die "No such method 'new'"); a tap
  record gained a key while another thread read it; and a supply's
  completion flags and the cycle-break counter were plain fields several
  threads changed, so two of them could both fire a supply's `done`.

### Fixed: what FatRoast found

FatRoast's fattened Roast (strings-v1.mixed, names-v1.mixed, ops-v1; Roast
da425eb92) through tools/run-fatroast.raku, rakupp against Rakudo 2026.09
run the same way. Every fattened file Rakudo passes now passes here; fully
passing, before → after (Rakudo): strings-v1 537 → 539 (507), names-v1 933 →
951 (933), ops-v1 428 → 428 (418; infinity.t gained, one S17 file lost to
the 10 s limit under -j load in each run). What is left fails on Rakudo too:
the v1 transforms broke it, and their v2 (the last paragraph) does not.

- **A variable named beyond ASCII interpolates into a pattern and a
  replacement** (9d48b3b5): `/$é/`, `/@𝐯/`, `/"$ч"/`, `<$甲>`, `/$*ж/`,
  `s/q/$ч/`, `%ü<k>` and `@é[1]` in a replacement. Each scanner read `$é` as
  `$` and a literal `é`.
- **A twigil takes a name in any script** (9d48b3b5): `has $.ч` made no
  accessor, `$!ч` was "Two terms in a row", `$*ч` not assignable, `$^ч` and
  `$:ч` routines.
- **A type named beyond ASCII is a type to the parser's guesses** (9d48b3b5):
  `Éx:D` was the call `Éx(:D)`; `Ро[Int]`, `Éx .new`, `new Еx:` and
  `handles Бэк` likewise.
- **`万` and the other CJK ideographs with a numeric value are letters**
  (9d48b3b5), as in Rakudo: `my class 万 {}` was "Undefined routine 'class'" and
  `sub 万` the number 10000.
- **A name that starts with a quote word and goes on beyond ASCII is that
  name** (9d48b3b5): `class Q̲x` made every later `Q { … }` a type name, and
  `Q̲x.^name` a Q quote; `?&е` was the infix `?&`.
- **`.samecase`, `s:ii` and `:ignoremark` work by grapheme in any script**
  (9d48b3b5): a combining mark took a pattern position, `s:ii` was ASCII-only,
  `m:m/ w̲x /` never matched and `:i:m` folded ASCII only.
- **EVAL refuses an undeclared variable before an undeclared routine**
  (9d48b3b5), as Rakudo does: `EVAL '{ my $v = 1 }; nope $v'` is X::Undeclared.
- **`my Int $x = ∞`'s exception carries Inf** (9d48b3b5), and says so; `.value`
  was Any.
- **`/:my $x = 1; a/` compiles** (9d48b3b5); a leading `:my` was taken for an
  adverb and the `;` refused.
- **`--highlight` reads the Unicode quotes, hyper operators, word lists
  after a listop and in `<<…>>`/`«…»`, the Whatever `*`, ranges, shifts,
  `q(…)` calls, a routine named `s`, `:sym<…>` token names and radix
  numbers** (184c423c). FatRoast places its edits by these spans: `“…”`,
  `‘…’` and `｢…｣` were no strings, `is <a b>` no word list, `>>+<<` began a
  `< … >` word list that swapped strings and code to the end of the line,
  and a `"…"` ended at a quote inside its `{…}` block. Fattened again with
  this build, the v1 files `rakupp -c` refuses while their plain form
  compiles go 61 → 55, 49 → 48 and 8 → 7; FatRoast's v2 transforms bring
  each to 0.
- **`val('NaN+Inf\i')`, `val('Inf\i')` and `val('NaN\i')` are ComplexStr**
  (72e0c5fb), as in Rakudo; they were Str, refused for carrying no digit. And
  a word-list word reads Inf and NaN as val() does: `<0+NaNi>` was a Complex
  where Rakudo keeps a Str.
- **A Complex and a plain Str order as strings** (72e0c5fb): `"abc" cmp
  <0+0i>` was Same; and `1 before <1+0i>` follows its own `cmp`.
- **`IntStr.new` and the other allomorph constructors check what they bind**
  (72e0c5fb): `IntStr.new("x", "y")` made an IntStr of two Strs, where Rakudo
  dies.
- **`.indices` reads a Cool number as its Str** (72e0c5fb): `422.indices(2)`
  was "No such method". Roast's S32-str/indices.t died there and had been
  counted passing; see the next entry.
- **run-roast counts a run that printed no plan as no pass** (316e5855): a file
  that died before its `done-testing`, every test so far passing, was
  PASS. Raku++'s S32-str/indices.t was a false `[PASS] 18/18` in every run of
  Roast, and Rakudo's fattened S32-str/val.t `[PASS] 93/93`.

FatRoast's v2 transforms (strings-v2, names-v2, ops-v2, made in the FatRoast
repo beside these fixes) leave alone what v1 broke on every engine. Fully
passing under the corrected harness, Raku++ / Rakudo 2026.09, v1 → v2:
strings 538 / 507 of 1413 → 675 / 648 of 1414; names 951 / 933 of 1181 →
1022 / 1010 of 1166; ops 429 / 418 of 446 → 422 / 420 of 422. Plain Roast:
1419 / 1396 of 1419. In none of the seven does Rakudo pass a file Raku++
does not.

### Behaves like Rakudo

- **A Jupyter cell that printed to stdout shows no value** (3c80bc24), the
  rule the rakupp prompt has followed since issue #66 and Rakudo's REPL
  follows: `say 42` shows 42, not 42 and then True. The bytes decide, so
  `print ""` still shows its value and stderr does not count. A typed
  value (`#% html` and the like) is shown regardless, because the magic
  asked for it, and a printing `%% always` entry is the cell printing.
  tools/jupyter-smoke.raku, 62 checks, pins each case.
- **An undeclared routine in the main program is a compile-time report with
  its line** (c7a12943): `say length("Riga")` printed a run-time "Undefined
  routine 'length'" at line 0, and now prints Rakudo's ===SORRY!===
  "Undeclared routine: length used at line 1. Did you mean 'elems', 'chars',
  'codes'?", every such name at once, with Rakudo's fixed hints (`local`,
  `foreach`, `quit`, a phaser in lower case, …). `len` is no longer "Did you
  mean 'leg'?".
- **A source read live but finite is not lazy** (12af490d). `Channel.list`,
  a handle's `.lines` (standard input included), a process's output and a
  `Seq.from-loop` with a condition answered `.is-lazy` True, and an Array
  assigned from one stayed lazy; Rakudo says False and reads them to the
  end. A `for` still walks them one item at a time, and `lazy` still
  declares one lazy. t/regression/live-finite-sources-not-lazy.raku agrees
  with Rakudo 2026.09.

- **A module that exports nothing has no EXPORT package** (5d31d4a2; issue
  #202). Every loaded module named `Mod::EXPORT`, so `Circle::.keys` was
  ($pi EXPORT) where Rakudo says ($pi). Only a unit that declares something
  `is export` (a routine, variable, constant, type, enum or subset) or an
  `EXPORT::` package of its own has one now; a subset's `is export` is
  recorded for it (AST cache v50).
  t/regression/issue-202-stash-our-variable-lookup.raku agrees with Rakudo
  2026.09.
- **EXPORT holds every exported symbol, under each of its tags** (aff5032b;
  issue #202). `Mod::EXPORT::DEFAULT` and `::ALL` listed only routines, a
  tagged routine sat under DEFAULT, and no tag package of its own existed.
  A symbol is in each tag it names (DEFAULT when none) and ALL now, the tag
  packages are listed in `Mod::EXPORT`, and a variable's entry is its
  container. A package declared in the program, a class, and every package
  around an exporting one have an EXPORT, as Rakudo installs a symbol in
  the EXPORT of each package it is declared within.
- **A package's Stash lists its subsets and modules, and `Foo::<$x>` takes
  every adverb** (aff5032b; issue #202). `Foo::<$x>:p` was the value and a
  Pair `p => True`; `:k`, `:v`, `:kv`, `:!p`, a slice and `:delete` work as
  on `Foo::{…}`, and `:delete` removes the symbol from the package
  (`M::<$x>:delete` was a parse error).
  t/regression/export-tags-and-package-stashes.raku agrees with Rakudo
  2026.09.
- **A file required by its path is that file, and its `sub MAIN` runs**
  (cb5b360a). `require "/abs/Build.pm6"` loaded nothing and said nothing:
  the path was looked up as a module name. `require "path"` and `require
  Stub:file(path)` now load the file named (an absolute path as it stands, a
  relative one under each search-path directory) and run its `sub MAIN` on
  @*ARGS after its mainline, once; a `use` of it still does not, and a
  missing absolute path is X::NotFoundInRepository. `rakupp install` runs a
  `Build.*` hook with zef's own command, which requires it by path, so a hook
  that is only a `sub MAIN` script runs (Timezones::ZoneInfo's died with
  "Undeclared name 'Build'").
- **`:4m, :5s` is two pairs** (cb5b360a): after the digits of a `:4m` pair
  the lexer opened an `m,…,` match (`rx,` too), "Malformed radix number".
- **`samewith` works in a routine that is not a multi** (cb5b360a), calling
  the routine it is written in again with the new arguments, as Rakudo
  does; it died with X::NoDispatcher.
  Timezones::ZoneInfo 0.5.0 now builds, passes its suite and installs. The
  three t/regression files (require-path-loads-file-runs-main,
  colonpair-digits-regex-key, samewith-only-routine) agree with Rakudo
  2026.09.
- **A module may extend the core DateTime in place, and `rakupp install
  DateTime::Timezones` installs** (d5184116). `CORE::DateTime` is the
  setting's DateTime, as a term and as a parameter type, whatever the scope
  has made of the short name; `class DateTime is DateTime` in a module is a
  subclass of the core one (only `class A is A`, with nothing outside, is
  refused); `.wrap` of a core method's object
  (`DateTime.^find_method('in-timezone').wrap(…)`) wraps it for every
  DateTime, where it was accepted and ignored, and `callsame` reaches the
  core method; a sub called with a method call's invocant first (a
  `.^add_fallback` method, `$d.&up`) takes the invocant's container, so an
  `is rw` parameter assigns the caller's variable and a multi picks its
  `is rw` candidate only for one (`3.&m`, `my \d = DateTime.new(…)` take the
  other). A class deriving DateTime keeps its class through `±` a Duration
  (`$dt - $day` was a Num), and through `.later`, `.in-timezone`, `.clone`
  and kin; a difference is a Duration, `$dt + 60` an Instant, and
  `DateTime but R` keeps its role. DateTime::Timezones 0.4.2 installs with
  its suite green, and a program using it prints what Rakudo prints from the
  same store. t/regression/core-class-extended-in-place.raku agrees with
  Rakudo 2026.09.
- **What was found beside it** (50aebf54), each the same on v5.5.0 before.
  An engine object kept in a hash (a DateTime, Date, Promise, Channel, Lock,
  …) is ONE element: `my @a = DateTime.new(0)` held eight Pairs, a Lock
  none, and `.elems` was 8; a Set, Bag or Mix in a `$` parameter or loop
  variable is one item. A DateTime against a plain number is its Instant:
  `$d + 60` is Instant:70 (it moved the date), `$d * 2` 20 (it was 0), `$d
  == 10` True; a Duration still moves it. `sub f(CORE::Int $x)` checks its
  argument, at compile time too, and its `.signature` is `:(Int $x)`
  (Param.typeIsSetting, AST cache v52). `&?ROUTINE` is the routine a block is
  written in, after it returns and from a `start` block as well (it named
  whichever routine ran the block), and `samewith` calls that one. `my \x =
  @a.first`, `$x := @a.tail`, `for @a.head(2) { $_ = 7 }` and
  `@a.grep(…).first` reach the elements' own containers. A top-level `class
  DateTime is CORE::DateTime`, the core class's own name outside a package,
  is refused as X::NYI where it crashed. The five t/regression files
  (engine-objects-list-as-one, datetime-number-is-instant,
  core-qualified-parameter-type, routine-is-lexical,
  array-ends-are-containers) agree with Rakudo 2026.09.

- **A capitalized sub takes a block as its argument** (67a2fe76; issue
  #198). `sub Foo(&bar) { bar }; Foo { say "bar" }` died "Calling Foo()
  will never work with declared signature (&bar)" where `foo { … }` worked:
  every capitalized name before a `{` was read as a type with a block after
  it, so Foo was called with nothing and the block ran on its own. A name
  the unit declares a routine of, above or below the call, or a `use`d
  module does, and no type has, is now the listop Rakudo reads, in an
  interpolated `"{ … }"` and an EVAL too. `when Int { }` and `if $x ~~ Pt
  { }` keep the type. t/regression/issue-198-titlecase-sub-block-arg.raku
  agrees with Rakudo 2026.09.
- **A listop before a block in a statement condition takes it, as Rakudo's
  xblock does** (4af53b07). In `if`, `unless`, `elsif`, `with`, `without`,
  `while`, `until`, `repeat while`, `for`, `given` and `when` the first
  block after a condition's listop was always the statement's: `if foo { 1
  } { say "yes" }` called foo with nothing, and `if bar { say "t" }`, `for
  lines { .say }` and `for foo -> $x { }` ran where Rakudo refuses them.
  `whenever` read its supply as a plain expression, so `whenever tick { … }`
  handed tick the block and died at run time. The listop now takes the
  block or pointy, the statement's own comes after it, and with none the
  program is refused at compile time by Rakudo's group:
  X::Syntax::BlockGobbled ("Function 'bar' needs parens to avoid gobbling
  block", with "or perhaps it's a class" only for a type-like name), naming
  the innermost listop, and X::Syntax::Missing. A term, a type (a native
  one too) and a statement prefix keep the block for the statement (`if
  now`, `if rand`, `if i`, `for buf8 -> \bt`, `for uint64 -> \T`, `for
  gather { … } { }`), and so does a class a `use`d module exports, which
  67a2fe76 had counted among its subs, harmlessly until now
  (Statistics::Distributions's `when $_ ~~ Generic { }`).
  t/regression/xblock-listop-in-condition.raku agrees with Rakudo 2026.09.
- **A `%` parameter takes an Associative and nothing else** (3ddcd58b; issue
  #207). `sub g(:%env) { say %env<LC_ALL> }; g(:env(LC_ALL => 'C', LANG =>
  'C'))` printed C where Rakudo dies at the call: a List of Pairs is no
  hash, and Rakudo builds none from one, so a test file written that way
  passed here and died partway there. A named `%` parameter made a Hash of
  whatever came (an Int, Nil, a Range, a Match, an object that is no
  Associative), a positional one refused only a definite scalar, a default
  was never checked, and `for`, `given` and `with … -> %h` bound by name
  only, which left a List in `%h`. Each now refuses, `is copy` too, with
  Rakudo's message: the type alone, the "You have to pass an explicitly
  typed hash" hint for a List, an Array, a Range or code, word-wrapped where
  Rakudo wraps it. What does bind is itself: a Pair stays a Pair (`for
  %h.pairs -> %p`, as in Rakudo), and neither an Associative object passed
  by name nor an Associative type object (Pair, Bag, a class that does
  Associative) is made a Hash any more. A loop with a `%` parameter now
  binds each element through bindParams, as a typed or `is copy` one does:
  `for @h -> %h { $s += %h<a> }` over 200,000 hashes, interpreted, best of
  3 against a build of 170bb19a, 0.022 → 0.048 s (`-> $h`: 0.021).
  t/regression/issue-207-hash-param-takes-associative.raku agrees with
  Rakudo 2026.09.
- **A block's `}` ends a statement only at the end of its line, in a file
  too** (2b9494ae; issue #206). `given $x { when 'a' { 'A' } when 'b' { 'B' }
  }` on one line ran here where Rakudo refuses to compile it, so a module
  that passed its whole suite here failed to load there. An EVAL already
  refused it; a file skipped the check, and a class, role, grammar or module
  body had none at all (`class A { method a { 1 } method b { 2 } }`). Each
  is now refused at compile time as X::Syntax::Confused, in words of our own
  rather than Rakudo's "Strange text after block (missing semicolon or
  comma?)": `Missing ';' before 'when': a block's '}' ends a statement only
  at the end of a line`, with a `^` under the excerpt where the next
  statement starts. An infix after a package declaration still parses
  (Roast's `class {} − class {}`). Six of this repository's files were
  written so, and Rakudo refused each: showcase/python/python.raku, two
  t/regression files and three t/cnp and t/jit cases have their `;` now. A
  `-c` scan of 3,736 files (Roast, the modules installed for both engines,
  Rakudo's core setting, this repository) finds no other file refused.
  t/regression/issue-206-text-after-block.raku agrees with Rakudo 2026.09.
- **NativeLibs loads quietly beside Cro** (0e44c5a6; issue #211). A Cro
  app using DBIish printed "Module NativeLibs EXPORT failed: No such method
  'dispatcher' for invocant of type 'Any'" once per `use NativeLibs`:
  its EXPORT looks for the `is native` candidate among
  `&trait_mod:<is>.candidates`, which listed only Cro::HTTP::Router's `is
  query`/`is auth` multis once they were in scope. A user `trait_mod:<is>`
  group lists the engine's own trait candidates ahead of its own now, as a
  Rakudo multi joins CORE's group, each with that group as its
  .dispatcher. t/regression/issue-211-trait-is-candidates.raku agrees with
  Rakudo 2026.09.
- **`rakupp install AttrX::Lazy` installs** (8c871a25). A metaclass
  `compose` that asks `.^method_table`, `.^method_names` or `.^methods`
  before its `callsame` sees the methods the class declared and no
  attribute accessors, as in Rakudo, which makes those in the base compose.
  AttrX::Lazy's `is lazy` checks the table there to tell a user's `method
  bar` from a lazy `$.bar`, so its own suite died on its first class with
  "A method 'bar' already exists"; AttrX::Lazy 0.0.3 now passes its three
  test files and installs. t/regression/how-compose-sees-declared-methods.raku
  agrees with Rakudo 2026.09.
- **A LEAVE that dies while a method unwinds leaves its caller's scope in
  place** (099a2055; issue #205). The caller's CATCH ran in the method's scope
  and died with X::Undeclared naming the CATCH's own variable; it handles
  the LEAVE's error now, as a sub's caller already did.
  t/regression/method-leave-dies-unwinding.raku agrees with Rakudo 2026.09.
- **`rakupp install https://github.com/antononcube/Raku-Woxi` installs**
  (642a320a). A `try` or `quietly` hands its block's value on in its
  container, as `do` does, so `try { $result = await $proc; CATCH { … } }`
  no longer sinks a failed Proc after the try. And a CATCH or CONTROL
  written last is a block's last statement, as it already was a
  routine's: what precedes it runs in sink context inside the block, into
  that CATCH, and the block answers Nil. `try { await $killed; CATCH {
  default { } } }` threw the killed child's X::Proc::Unsuccessful from
  outside the try, and `(1, 2).map({ $_ * 2; CATCH { … } })` answered
  (2 4) where Rakudo answers (Nil Nil). Woxi 0.0.1 now passes its 14 tests
  and installs. t/regression/try-block-sink-and-trailing-catch.raku agrees
  with Rakudo 2026.09.
- **`<42>.parse-base(16)` is 66, and a number matches on its Str**
  (62a3d9a5; issue #212). An allomorph (IntStr, RatStr, NumStr) had no
  `.parse-base`, and `.match` with a literal needle answered a Str only, so
  `42.match("4")` died, and so did a MAIN argument that looked like a
  number. Cool.match is `self.Str.match` now, as in Rakudo, and a needle
  that is no Regex is matched as its Str.
  t/regression/allomorph-str-methods.raku agrees with Rakudo 2026.09.
- **`IO::Path.chown` and `chown`** (17a71667; issue #213). An id left out keeps
  the file's own, the method answers True, and a missing file or a refused
  chown(2) is a Failure carrying X::IO::Chown with Rakudo's message; the
  sub answers the paths it changed. The sandbox counts both as writes.
  t/regression/io-path-chown.raku agrees with Rakudo 2026.09.
- **A module's own `sub q` stays its own** (46c4ef60; issue #194). A module's
  non-exported `sub q`, `sub s` or `sub tr` made `q{…}`, `s///` or `tr///`
  a call in every file that used it, and so did one a module further down.
  Only a sub the import can bring in shadows a quote word now: one marked
  `is export`, or any of them when the module has an EXPORT sub.
  t/regression/module-quote-word-sub-scope.raku agrees with Rakudo 2026.09.
- **`proto f(|)` keeps its signature beside a declared `infix:<(|)>`**
  (cbbeeb07; issue #60). With the operator declared anywhere in the file, or
  imported, `(|)` after a routine declarator or glued to a name lexed as that
  operator, so the proto took no arguments and every call died "will never
  work with signature of the proto ()"; `sub g(&)` beside `infix:<(&)>` broke
  the same way. A declared `(…)` spelling yields where the built-in set
  operators do now. FunctionalParsers 0.1.11 loads again: 5 of its 18 test
  files pass, the rest on faults of their own.
  t/regression/paren-signature-beside-declared-set-op.raku agrees with Rakudo
  2026.09.
- **A code constant exported under a tag comes in by that tag** (55e91563;
  issue #60). `constant &sp is export(:shortcuts) = &drop-spaces` had no tags
  on record, so it was taken for a plain `is export`: `use Mod :shortcuts`
  left it out ("Undefined routine 'sp'") and a bare `use Mod` let it in. A
  code constant or `our &var` is held to its own tags now, as a sub is.
  FunctionalParsers 0.1.11 passes 13 of its 18 test files with this, up
  from 5. t/regression/tagged-code-constant-export.raku agrees with Rakudo
  2026.09.
- **A map or grep a routine or closure returns is lazy** (c0691dff; issue
  #60). `sub f { @a.map(…) }; f().head` ran the block over every element;
  it runs it once now, a Seq kept from `f()` runs as it is read, and a sunk
  one still runs where it stands. `.is-lazy` says False for a map or grep
  over a finite list, as Rakudo's does, `.append`/`.prepend` read such a
  Seq to its end, and `.sum`/`.min`/`.max` fold it in place. perf-guard
  within noise; a returned map's `.head` is 89% faster and `[+]` over one
  ~10% slower. A map written where it is stored, and `for` over a map,
  stay eager (TODO.md). FunctionalParsers 0.1.11 passes 14 of its 18 test
  files. t/regression/returned-map-is-lazy.raku agrees with Rakudo 2026.09.
- **`&{ … }` is a term** (bf64a45d; issue #60), the block itself, as `&( … )`
  is its contents: `my &f = &{ $_ * 2 }` was "unexpected operator in term
  position", and after a listop the `&` was the infix junction (`say &{ 42
  }()` said an empty line). Braces that are a hash stay one (`&{ a => 1 }`),
  and after a term `&` is still a junction. FunctionalParsers 0.1.11 passes
  15 of its 18 test files. t/regression/amp-brace-term-is-the-block.raku
  agrees with Rakudo 2026.09.
- **A backslash in an operator's name escapes an angle bracket** (12015e48;
  issue #60). `sub infix:<(\<&)>` declares `(<&)` and `infix:<(&\>)>`
  declares `(&>)`, as in Rakudo, where `1 (<&) 2` was a word-list parse error
  and `&infix:<(\<&)>` an undefined routine; `\\` is `\`, and any other
  backslash stays (`infix:<\o/>`).
  t/regression/escaped-operator-name.raku agrees with Rakudo 2026.09.
- **An imported operator lexes whole, as the file's own declaration does**
  (25781bde; issue #60). The lexer learned which spellings to read whole from
  the file's own declarations only, so a spelling the built-in rules split
  stayed split when a module exported it: `1 (<&) 2` was a word-list parse
  error, `(+&)`, `⨁⨁` and `√√` were "unexpected operator in term position",
  `1 +++ 2` read as `1++ + 2`, and a circumfix `[[ ]]` silently made the
  array `[6]`. A `use` that brings such a spelling in lexes the rest of the
  unit again knowing it, once, as an imported `sub tr` already did; a module
  that exports none costs nothing. That re-lex keeps an L10N rewrite now,
  where `use L10N::XX` before a module exporting `sub tr` left the
  keywords after it untranslated, and a slang's re-lex keeps the imported
  quote words and operators. FunctionalParsers' t/01 and t/12 parse now, and
  fail on the operators' traits, the next entry.
  t/regression/imported-operator-spellings.raku agrees with Rakudo 2026.09.
- **An imported operator keeps its precedence and associativity traits**
  (f417ab7e; issue #60). The importing file took a module's operators by name
  only, so each bound at the default additive precedence, left-associative:
  an exported `is assoc<right>` nested left, and `is equiv(&infix:<&&>)`
  under `is equiv(&infix:<||>)` made one long left-nested chain. `is
  tighter`, `is looser`, `is equiv` and `is assoc` are read off the module
  now, by the reader the file's own declarations use. With it, declared in
  the file or imported, `is equiv(&[**])` binds as `**` (it stayed
  additive), and a `sub` that gives a built-in spelling traits, such as
  `sub infix:<(&)> is equiv(&infix:<&&>)`, binds as its traits say instead
  of as the set operator; a `multi` candidate leaves the built-in alone.
  FunctionalParsers 0.1.11 passes 17 of its 18 test files, up from 15.
  t/regression/imported-operator-traits.raku agrees with Rakudo 2026.09.
- **An enum's type object called from a variable or a container coerces as
  its name does** (f3fb83e3; issue #216). `MyEnum(2)` was CCC, but the same
  type object taken out of a Hash, an Array element, a Scalar, a parameter
  or an attribute and called, `$r<x>(2)` or `$t(2)`, died "No such method
  'CALL-ME' for invocant of type 'MyEnum'". It answers the member now, or
  the X::Enum::NoValue Failure the call by name gives. Held in a Scalar, the
  type object is the type to everything else that asks too: `$t.raku` is
  MyEnum (it was the pair list behind it), `$t ~~ Int` is True, `.^mro`
  starts with MyEnum, and `my Int $i = $t` no longer dies.
  t/regression/enum-type-called-from-a-container.raku agrees with Rakudo
  2026.09.
- **An enum's type object is one undefined item, not the list of its pairs**
  (5e611fa3; issue #216). Nested in a list, a hash or a pair it rendered as
  `[AAA => 0 BBB => 1 …]`, and `say %(x => MyEnum)` with it; interpolated,
  joined or concatenated it was "AAA\t0 BBB\t1 …"; `.elems` was 4, `my @a =
  MyEnum` took four Pairs and `for MyEnum` ran four times; it was True, `+MyEnum`
  was 4, and `.pop` took a member out of the enum for good. It gists as
  `(MyEnum)` and `.raku`s as `MyEnum` wherever it is, is "" in string context
  with the uninitialized warning, is one element, False, refuses to be a
  number (X::Constructor::BadType, or X::Numeric::Uninitialized under an
  infix) and refuses `.push` and `.pop`, as in Rakudo; `.keys`, `.pairs`,
  `.pick` and the rest of Enumeration still read the members. A declared
  enum's or subset's name before `~` is a term now, as a class's was: `MyEnum
  ~ "x"` was the coercion `MyEnum(~"x")`, the first member.
  t/regression/enum-type-object-is-one-item.raku agrees with Rakudo 2026.09.
- **A kept `@a.head(n)` or `@a.tail(n)` holds the array's elements**
  (67c35490; issue #215). `my \h = @a.head(2); @a[0] = 42` left `h` as
  (1, 2), and so did `my $h = @a.head(2)` read before the write: `.head`
  copied the elements when it ran. Assigned or bound to a variable, a name or one
  element, it holds the array's positions now, as Rakudo's holds its
  Scalars: a write to the array shows through it, a write through it
  (`$h[0] = 5`, `for h { $_++ }`) reaches the array, and a typed array's
  element still checks what it takes. `@a = …` makes new containers in
  Rakudo, so a refill leaves the Seq the elements the array had, and two
  Seqs over the array keep sharing them. A `.head(n)` nothing keeps (summed,
  passed on, assigned to an `@` array) copies as before. `--exe` bundles a
  program that keeps one and writes the array.
  t/regression/array-head-keeps-element-containers.raku agrees with Rakudo
  2026.09.
- **A constant's initializer or a BEGIN block that calls a routine declared
  further down is "Undeclared routine"** (f303f0c0; issue #196). Such a call
  ran, with the routine rakupp had already declared, and read whatever it
  read that was not set yet as Any; Rakudo refuses the file before running
  any of it. The call check finds it now, as far as Rakudo looks: what the
  initializer names outside a nested block, run or not, and what the body of
  a routine above it that it surely calls names. A `-c` scan of 3,489 files
  refuses none for it.
  t/regression/issue-196-compile-time-call-declared-later.raku agrees with
  Rakudo 2026.09.
- **Compiled prefix `+` of a string or Match that is no number is a
  Failure** (43341539), as interpreted and in Rakudo, where it died "Cannot
  convert string to number"; the interpreter's `+` of such a Match is that
  Failure too, where it was Any.
  t/regression/prefix-plus-failure-native.raku, which t/run.raku compiles
  natively, agrees with Rakudo 2026.09.
- **A grammar's HOW is a Metamodel::GrammarHOW** (78c4f478), which is a
  ClassHOW, as in Rakudo: `G.HOW ~~ Metamodel::GrammarHOW` was False and its
  `.^name` said ClassHOW. Found checking issue #214.
  t/regression/grammar-how-is-grammarhow.raku agrees with Rakudo 2026.09.
- **A binary carries its constants and what its BEGIN blocks computed, as a
  precompiled Rakudo module does** (946d29e4; issue #190). `--exe`, `--aot`
  and `--bundle` ran a constant's initializer and the BEGIN blocks when the
  binary started, so a constant that `slurp`s a file read it on the machine
  running the binary, and died where it was missing. The build runs the
  program's compile-time part now — BEGIN, CHECK, `use`, declarations,
  top-level constants, no mainline — and the binary carries each constant's
  value, each BEGIN value, and what the top-level BEGIN blocks left in the
  program's variables, written as Raku; none of that code runs at start. A
  value that is not plain data reading back `eqv` through its `.raku` (an
  object, a closure, a lazy list) is computed at start as before, and the
  build names it; so is a constant that reads the program's own variables or
  sits in a routine, and a BEGIN that reaches past them (EVAL, a package's
  stash) keeps them all running.
  docs/guide/CLI.md says what a build computes.
  t/regression/issue-190-binary-embeds-compile-time.raku checks all three
  modes with the files gone.
- **A supply whose tapper dies on an emit no longer quits or closes**
  (e9455bfa). The error comes out of `emit`, where a CATCH in the whenever
  body still gets it, and goes back to whoever delivered the value: a
  Supplier's `.emit`, the caller of `.tap`, or nobody for a Promise; the
  supply's next values still arrive, as in Rakudo, whose block CATCH cannot
  see what the tapper throws. IO::Socket::Async::SSL's listener lost every
  connection after one whose tap block died, which stopped `rakupp install
  cro` at its client-server test. A react tapping a supply now dies of its
  own whenever body's death itself, and that whenever's QUIT no longer sees
  it. t/regression/supply-tapper-death-is-not-a-quit.raku agrees with
  Rakudo 2026.09.
- **`whenever $obj` taps the Supply of a user class with a Supply method
  of its own** (be510e3a), as in Rakudo; the body ran once with the object
  as its value. IO::Socket::Async::SSL's upgrade test reads a line with
  `whenever $conn.head` and got the socket. With e9455bfa its suite is
  green under `rakupp install`.
  t/regression/whenever-coerces-user-class-supply.raku agrees with Rakudo
  2026.09.
- **An enum a module declares outside any package is `our`** (5801c286):
  the program reaches its type and its members by their qualified names,
  where `use C; C::Idx::NotIndexed` was "Could not find symbol", and `enum
  G::Idx` inside `unit module G` is G's own Idx, not G::G::Idx, as in
  Rakudo. HTTP::HPACK's encoder test, which stopped `rakupp install cro`,
  passes. t/regression/module-enum-is-our.raku agrees with Rakudo 2026.09.
- **A class, role or grammar a `use`d module declares is a type while the
  importing file is parsed** (7aa4256c): `for Cro::Iri -> $p { … }` was
  "Function 'Cro::Iri' needs parens to avoid gobbling block", which kept
  Cro::Core's uri test from compiling. A name nothing declares is still that
  error, as in Rakudo. t/regression/module-type-before-pointy-block.raku
  agrees with Rakudo 2026.09.
- **A BUILD's attributive parameter that nobody passed stores its default
  in the attribute** (c4df7b96), through the attribute's type check, as in
  Rakudo: `has Str $.s` with `submethod BUILD(:$!s)` refuses the Any, and an
  attribute's own default is not applied after it. Cro::HTTP::Cookie.new
  lived without a name or a value, which stopped `rakupp install cro` at
  Cro::HTTP. t/regression/build-attributive-param-unpassed.raku agrees with
  Rakudo 2026.09.
- **An enum a module declares outside any package publishes its members'
  bare names to the program** (67b676cf), named or anonymous, as in Rakudo,
  and a `my enum` publishes nothing. Cro::HTTP2's `PROTOCOL_ERROR` and
  `data` were undeclared outside their modules, failing five of Cro::HTTP's
  test files. t/regression/module-enum-is-our.raku agrees with Rakudo 2026.09.
- **A routine `is export` declared in a module's BEGIN block reaches the
  importer** (a81b6f91), joining a same-named multi there, and
  **`Metamodel::ClassHOW` is the setting's** even with a dist's own
  `…::Metamodel::ClassHOW` loaded. Cro::RPC::JSON declares its `is json-rpc`
  traits that way, and they were silently no traits at all.
  t/regression/module-trait-exported-from-begin.raku agrees with Rakudo
  2026.09.
- **`nqp::defined` exists under `use nqp`** (bd8936e7); Cro::RPC::JSON's
  metaclass roles died "Undefined routine". t/regression/lizmat-nqp-ops.raku
  agrees with Rakudo 2026.09.
- **A Pair does not bind a named sub-signature that wants a positional, and
  `Hash:D(List:D(Pair:D))` is a nested coercion** (0938078e), not a type with
  a sub-signature: `is json-rpc(:async)` died "expected Str but got Pair".
  t/regression/named-subsig-pair-and-nested-coercion-smiley.raku agrees with
  Rakudo 2026.09.
- **Multi dispatch ranks three more pairs as Rakudo does** (858a037e):
  `:ws(:web-socket($websocket))` takes no `:websocket`; an `&block`
  parameter is a Callable, narrower than `Any:D $obj`; and a smiley weighs
  only once every type has tied, so `($j, @x)` beats `(Any:D $j, Any $x)` for
  a Positional type object. Each sent a Cro::RPC::JSON call to the wrong
  candidate. Roast's dispatch directories pass the same 188 files.
  t/regression/multi-callable-alias-and-smiley-ranking.raku agrees with
  Rakudo 2026.09.
- **`|@a` passes an Array's list and hash elements as items** (21c37405), so
  a `*@` slurpy keeps them whole: `f(|@a)` for `@a = 1, [2, 3]` is `[1, [2,
  3]]`. t/regression/slip-array-elements-stay-items.raku agrees with Rakudo
  2026.09.
- **A role's own metaobject keeps a mixin and hears of each class that does
  the role** (0b29ef00): `$*PACKAGE.HOW` in a role body is one
  ParametricRoleHOW per role, traits on the role declaration and
  `.^candidates[0].HOW` reach it, and a `specialize_with`, `add_method` or
  `incorporate_multi_candidates` that a mixin supplies is called as a class
  composes, as Rakudo does. A trait that dies in a class body no longer
  leaves the package prefix behind. Cro::RPC::JSON's trait and auth tests
  pass. t/regression/role-metaclass-mixin-hooks.raku agrees with Rakudo
  2026.09.
- **A role mixed into a routine keeps the attributes its methods write, and
  a subclass's dispatcher called directly reaches its parents' candidates**
  (9b3fbb8a): `meth does R; meth.set-name(…)` and `$obj.&m()` with `&m =
  Kid.^find_method('foo')`.
  t/regression/routine-mixin-attribute-and-direct-dispatcher.raku agrees
  with Rakudo 2026.09.
- **Dispatch asks a nested coercion's whole source chain** (de0d04e5): a
  bare `is json-rpc-actor` goes to `Bool:D :$json-rpc-actor!`, not to
  `Hash:D(List:D(Pair:D)) :$json-rpc-actor!`.
- **The core `trait_mod:<is>` candidates include `:$test-assertion!`**
  (3e15da85), so Test::Assertion adds none of its own and its suite
  passes. t/regression/core-trait-candidates-test-assertion.raku agrees with
  Rakudo 2026.09.
- **A typed `@` parameter's type names its class's own element type, and an
  Array held in a Scalar binds to `@` as itself** (2df02ed1):
  Positional[K::In], not Positional[In], and `Int @x` takes `@args[0]`
  holding an Array[Int]. t/regression/typed-positional-param-element-and-item.raku
  agrees with Rakudo 2026.09.
- **`.on-close` wraps a supply without running it, and a CLOSE phaser sees
  its body's lexicals from the first `whenever`** (2adfaa34): on-close over
  a channel-fed supply hung, which hung every request Cro::HTTP::Test made.
  Cro::HTTP::Test's seven test files pass.
  t/regression/supply-on-close-and-close-phaser-scope.raku agrees with Rakudo
  2026.09.
- **A `whenever $promise` that settles later runs on a worker after `keep`
  returns, and in turn with its supply's other whenevers** (1676fc8a), as
  Rakudo's `.then` does: run inline, Cro::RPC::JSON's actor ended its
  supply from `whenever $close` before its input's end arrived.
  t/regression/promise-whenever-fires-later-and-in-turn.raku agrees with
  Rakudo 2026.09.
- **A react's `whenever $promise` body waits while another of the react's
  bodies runs** (116a638e), as Rakudo runs them one at a time. Fired later
  on a worker of its own, it ran at once beside the body that kept the
  promise, so `$v.keep(2); log 'after keep'` could log second and the
  promise's `done` could end the react before the keeper finished;
  promise-whenever-fires-later-and-in-turn.raku lost that race now and then,
  and its supply case, which raced the keeping thread's next line on a
  loaded box, holds its lock across `keep` (3c68ff57). A promise already
  kept when its whenever was registered ran its body inline, in the middle
  of the react's own body; it now runs after it.
  t/regression/react-promise-body-in-turn.raku agrees with Rakudo 2026.09,
  interpreted, under RAKUPP_GIL=1 and compiled.
- **A supply block's `whenever $promise` bodies run in the order their
  promises are kept** (7a419af4), as Rakudo's pool queue cues their
  `.then`s. Each fired on a pooled worker of its own, and the workers raced
  to the supply: ten kept in a row came out in another order in 19 of 20
  runs, where Rakudo 2026.09 keeps the order in 20 of 20, and
  supply-tapper-death-is-not-a-quit.raku's two, a TLS listener's shape, in
  6 of 200 runs with eight copies at once. The keep hands each delivery its
  turn, and a body's worker waits only until the one before it is queued or
  running. t/regression/supply-promise-whenevers-in-keep-order.raku agrees
  with Rakudo 2026.09, interpreted, under RAKUPP_GIL=1 and compiled.
- **`done` in a react whenever's LAST ends the react** (5b70d2e1) when the
  source finishes on another thread; Cro's WebSocket client waited out its
  timeout after the server closed.
  t/regression/react-last-done-from-another-thread.raku agrees with Rakudo
  2026.09.
- **A react's whenever over a Supplier runs its body as the react's**
  (9cac10e4), not as the supply block that emitted into the Supplier on that
  thread: a `whenever` in the body joined that supply block, so the react
  ended without waiting for it, and a `done` there ended the supply block.
  Cro::RPC::JSON's WebSocket test registers its close that way.
  t/regression/react-body-fed-from-inside-a-supply-block.raku agrees with
  Rakudo 2026.09.
- **An emit into a supply block busy on another thread waits for it**
  (f3ffb5c3, 1979aacc), as Rakudo's emit waits on the supply's lock, and
  the value is handled before emit returns: Cro::WebSocket's handler test
  counted its replies before the last one had been made. The wait lasts as
  long as the holder's body, up to a second; f3ffb5c3's gave up after
  25 ms, which GitHub's macOS runner, loaded, overran on a 3 ms body. Two
  supply blocks on two threads emitting into each other, which deadlocks
  Rakudo, are seen as a circle and queue at once (1979aacc).
  t/regression/emit-waits-for-busy-supply-on-another-thread.raku agrees with
  Rakudo 2026.09; t/regression/supplies-delivering-into-each-other.raku has
  the circle.
- **IO::Socket::Async's `write` and `print` queue their bytes and return
  at once** (c067446c), with a Promise kept once the bytes are out, as
  Rakudo's event loop does. Sent on the caller's thread, a write blocked
  until the peer read, so a client that wrote more than the socket buffers
  hold before it tapped the echo hung for ever. A `close` goes out after
  the writes made before it. t/regression/async-socket-write-queued.raku
  agrees with Rakudo 2026.09.
- **A grammar's actions fire as each subrule completes** (594d4aac), not once
  the parse is over, so the rest of the parse sees what they did: a
  `<?{ $<tag>.made … }>` right after the call reads the action's `.made`,
  and a dynamic variable an action sets is what the next token matches.
  Template::Mustache needs both, to keep the whitespace around a tag that
  shares its line and to switch delimiters on `{{=<% %>=}}`. Each node is
  still built and fired once: the parent's action, a code block's `$/` and
  the finished tree get the Match built when it completed. A parse that
  fails keeps what fired before it failed, and an action that dies ends the
  parse. No action fires inside an LTM probe, as in Rakudo. The JSON grammar
  in tools/bench/grammar-json parses as fast as before (five runs, best: api
  94 → 94 ms, deep 136 → 135, numbers 55 → 55, strings 61 → 59).
  t/regression/grammar-actions-fire-during-parse.raku agrees with Rakudo
  2026.09.
- **A `token` commits to a `regex` it calls** (594d4aac), and to a proto of
  them: when what follows the call fails, the token fails, where it used to
  pull a longer match out of the regex. Template::Mustache's linetag
  stretched a section tag over `{{#a}}{{line}}` and named the section
  "a}}{{line". A `regex` calling a `regex` still backtracks into it.
  t/regression/token-commits-to-regex-subrule.raku agrees with Rakudo
  2026.09.
- **`q+…+`, `qq*…*`, `Q=…=` and `qw^…^` are quotes** (594d4aac): the q family
  takes the punctuation delimiters a bare `m` takes, tight against the
  keyword and closing on the same line, except `; , .` (Left open).
  Template::Mustache's spec tests write their lambdas as `q+{{planet}}+`.
  A `|q` capture parameter is a term, so `q;` after it ends the statement.
  t/regression/q-bare-punctuation-delimiters.raku agrees with Rakudo 2026.09.

  With these five, Template::Mustache 1.2.7's suite passes, all thirteen
  files: `rakupp install` refused it, and with it Pod::To::HTML,
  Raku::Pod::Render, Pod::To::Markdown and App::Assixt, which need it (not
  re-run yet).
- **A Pod block gists as Rakudo's tree of block classes** (5d4de331): its
  class with its config, name, level, caption, type and term, then each of
  its contents two spaces deeper, as in `Pod::FormattingCode{:type("B")}`
  over `bold`, and nested in a list too (`$=pod.gist`). It was the text of
  its contents run together. A declarator block still gists as its text, as
  Rakudo's does. A table with a header row carries `:header-row(0)` in its
  config, as Rakudo's does. Pod::Load 0.7.2's suite looks for
  `Pod::FormattingCode{:type("K")}` in the gist and failed; it passes now,
  and Pod::To::HTML, which needs it, comes next (not re-run yet).
  t/regression/pod-block-gist-is-rakudos.raku agrees with Rakudo 2026.09
  byte for byte.
- **`.DEPARSE` ends an `enum` or `subset` declaration with `;`** (21cd03cd), so
  `.AST.EVAL` of a program with a statement after one runs. Both rendered as
  if they were block statements, with no `;`, and the next statement was a
  second term: `subset Pos of Int where * > 0` then `my Pos $p = 5;` died
  with "Two terms in a row across lines". L10N::BG, L10N::LV, L10N::RU and
  L10N::UK 0.0.2 compile each fragment of their suites with
  `.AST("RU").EVAL`, failed at the subset case, and `rakupp install` refused
  all four; BG and RU were reported, and all four install now. A
  `my subset` and a `my enum` keep their `my`, and `enum C (a => 1)` no
  longer comes back as `enum C ((a => 1))`.
  t/regression/rakuast-declaration-terminator.raku agrees with Rakudo
  2026.08 and 2026.09.
- **`rakupp install Text::CSV` installs, and JSON::Unmarshal with it**
  (42618157). Text::CSV 0.022's suite stopped on seven things, one test
  file after another, and none of them about CSV. `die` of `class D does
  Iterable is Exception` threw an X::AdHoc carrying D: with the role written
  first, Exception was a second parent, which `die` never looked at.
  `open $f, :enc(Str)` died "Unknown string encoding ''"; an undefined
  encoding is the default one. `@p.VAR.name` on a parameter answered "@p"
  (since 1e36359f) where Rakudo names what was bound: the caller's "@x", or
  "element" when nothing, an anonymous array, a default, a copy or a slurpy
  was; Text::CSV chooses arrays or hashes by it. An `is copy` parameter with
  a default stayed read-only when its argument came from a slurpy.
  `@a[1, 4..6, 8..Inf]` padded the endless range with ten thousand (Any)s;
  it is a sub-slice that stops at the array's end. `Supplier::Preserving.new`
  is a Supplier::Preserving to `.^name` and `~~`, not only a Supplier. `use
  Text::CSV; use Slang::Tuxic;` read the file without the slang, because
  Text::CSV's own `use` of it was scanned first. And `.new(a => f())`, `f`
  returning a `.map`, left `has @.a` empty: the constructor copied only what
  the Seq had made so far, which was nothing. That one stopped
  JSON::Unmarshal 0.18's `is unmarshalled-by(&code)` on an array attribute,
  a test dependency the installer had been skipping. An install into an
  empty store now runs and passes all fifteen suites, Text::CSV's 33 files
  and JSON::Unmarshal's 11 among them. Eight files in t/regression hold the
  fixes; seven agree with Rakudo 2026.09, and the slang one uses a fixture
  that does not load there.
- **`class A::B` and `use A::B` declare the package A as well** (3072c3a5).
  Each package a qualified name passes through is a stub made by
  PackageHOW that holds the next part, as in Rakudo: `::('A')` is A,
  `A.WHO<B>` reaches A::B, and a later `class A`, `my class A` or `module
  A` replaces the stub. A bare `A` was "Undeclared name 'A'" and `::('A')`
  a Failure, and naming A before a later `package A {}` was refused as an
  illegal post-declaration. The core namespaces (`X`, `IO`, `Metamodel`, …)
  are left as they were. t/regression/implied-package-of-qualified-name.raku
  agrees with Rakudo 2026.09 in 16 checks, under `--exe`, `--exe -O` and
  the parse cache too.

### Left open

- From issue #77's fixes (9695e120 … aa309270): a role candidate's
  `callsame` still reaches the inner role's candidate it overrides; a
  class's own candidate overrides a role's that differs only by a required
  named; `.^find_method` on Promise, Channel, Supply, Lock, Semaphore,
  Thread and the code types still answers yes for any name, and `.can` on a
  role no; an infix on a Whatever value still curries; a subset's unknown
  trait is ignored, and a runtime subset on a taken name answers it with a
  suffix; a cell bound in a method and returned `is raw` is not the
  attribute's; and a sub the program imports is still visible to a module
  that never imported it (8a6c9d9a hid only operators). TODO-FOLLOW-UPS.md
  has each.
- `=for para` and `=begin para` make a Pod::Block::Para, where Rakudo makes a
  Pod::Block::Named named "para" around one, so their gist differs; and a
  Pod block's `.Str` and `.raku` are still its text, where Rakudo's are its
  class with an address (`Pod::Heading<…>`) and a `.new(…)` (5d4de331). TODO-FOLLOW-UPS.md has
  both.

- `.AST` still drops `is export`, `is default`, `handles` and a `use`'s
  import list (`<foo>`, `:tag`), each into valid Raku meaning something else
  (acf27e4b), and a `start` block renders the `$!` and `$/` its parse
  declares, one more pair each time the text goes round (586c5160; both on
  23e143f2 too). `1 or 0 xor 1` runs, where Rakudo refuses it as
  non-associative (3431c375; on 23e143f2 too). TODO-FOLLOW-UPS.md has each.

- A `token` the packrat memo answers fires its action once, where Rakudo,
  which has no memo, fires it on every call: `<a> 'x' || <a> 'y'` on "12y"
  fires `a` once (594d4aac). `q;…;`, `q,…,` and `q.….` are still not
  quotes, and `~X::AdHoc.new(:payload<boom>)` is the empty string with a
  warning. TODO-FOLLOW-UPS.md has all three.
- A tapper dying on a value from `Supply.interval` or a Channel still quits
  the supply, where Rakudo's scheduler prints it and ends the process: code
  cued on rakupp's scheduler that dies is silent (e9455bfa). A supply that
  quits also tells its tapper before running CLOSE, the other way round
  from Rakudo. TODO-FOLLOW-UPS.md has both.
- A binary still computes at start a constant in an embedded module, in a
  routine or in a class body, and `constant T = now`, since rakupp's
  `Instant.raku` is not exact (946d29e4). TODO-FOLLOW-UPS.md has both.
- A constant's initializer still calls a routine declared below it where
  Rakudo calls an outer one or the builtin, or finds nothing yet inside a
  `try` (f303f0c0). TODO-FOLLOW-UPS.md has it.
- EVAL seeds the caller's operators at the default precedence, so their
  traits are lost inside it, and at equal precedence the left operator's
  associativity decides where Rakudo asks the incoming one; with three
  smaller faults found beside them, TODO.md has each (25781bde, f417ab7e).
- A `for` loop's, `given`'s or `.map`'s alias of a typed array element
  refuses at its write-back, after the rest of the body; `.hyper.map`, `for
  @a.kv -> $k, $v is rw` and `.first` still store anything; and `my Int:D
  @d; @d[0] = Nil` is still taken (17e33a45). A typed scalar's container
  handed out by an expression still takes anything — `($a, my $z) = 'la',
  2`, `($a, 2)[0] = 'l'`, a Pair's value, an `is rw` routine's tail — and a
  `where` clause is not checked through an alias (5f87f445).
  TODO-FOLLOW-UPS.md has each.
- Issue #211's other two reports are open: DBIish's in-memory SQLite
  failing in the app's `init-db`, and Cro's "Parameter type
  SessionStore::Session not allowed on a request unpack parameter", neither
  reproduced without the reporter's code. A module still sees what the
  program imported before it (Cro's traits inside NativeLibs), and a
  signature smartmatch ignores the return type (`:(Int --> Nil) ~~ :(Int)`
  is True, Rakudo False). TODO-FOLLOW-UPS.md has each (0e44c5a6).
- In a metaclass `compose` before its `callsame`, `.^can` and
  `.^find_method` still find a public attribute's accessor, where Rakudo
  finds none yet (8c871a25). TODO-FOLLOW-UPS.md has it.
- `$in.VAR.^name` of a typed `$` parameter says Scalar where Rakudo names
  the type, and `loop(…)` calling a `&loop` parameter is refused as a
  malformed loop (c50eb3b8). TODO-FOLLOW-UPS.md has both.
- A `let` in a routine whose LEAVE dies while it unwinds is not undone,
  where Rakudo restores it (099a2055). TODO-FOLLOW-UPS.md has it.
- A write past a Buf's end grows a buffer of its own, which a second holder
  and a compiled caller do not see, and `$b[1]++` on a Buf element dies with
  X::OutOfRange (18ef8f73). TODO-FOLLOW-UPS.md has both.
- A phaser written last (LEAVE, KEEP, ENTER, FIRST…) still leaves the
  statement before it as the block's or routine's value: `sub f { 42; LEAVE
  { } }` answers 42, Rakudo Nil (642a320a). TODO-FOLLOW-UPS.md has it.
- A Complex still has no `.Version`, `.uniparse` or `.parse-names`, which
  Rakudo's Cool gives it (62a3d9a5).

- `--exe` checks no parameter's sigil, `%` included: a compiled `sub
  p(%h)` given `(a => 1, b => 2)` holds the List, as it did before
  3ddcd58b, and an `@` or `&` parameter takes an Int. `-> @a` in a `for` or a
  `given`, a named `:&c`, `Int %h` and `%h is copy` over a Map still bind
  what Rakudo refuses or copies, and a `for` bound through bindParams slows
  the loop after it. TODO-FOLLOW-UPS.md has each (3ddcd58b).
- Two terms in a row are still refused only in an EVAL (`say 1 1` in a file
  prints 1); a package declaration that starts a statement takes no infix
  after it (`class A {} === A` is refused, Rakudo says True); and a parse
  error in `-e` code or under `-c` shows no excerpt, so no `^`.
  TODO-FOLLOW-UPS.md has the last two, TODO.md's decisions the first
  (2b9494ae).

- `CATCH { when X::Y {} }` with X::Y undeclared is refused only in an EVAL
  (as on daf9c03c), and an enum's type object counts its pairs: `.say for
  Col` says each one, and `Col.elems` and a member's `.elems` are 2 where
  Rakudo says 1. TODO-FOLLOW-UPS.md has both (4af53b07).
- Two types of one name are still one here (50aebf54): a top-level class of
  a core class's own name that inherits it is refused as X::NYI (Rakudo
  accepts it; in a package it works), a top-level class of a core name that
  does not inherit replaces the core type, and two `my class A` in two
  blocks are one class. Types are known by their names throughout.
- `%h.values.head` hands back a value, where Rakudo's is the hash entry's
  container (an Array's `.first`/`.head`/`.tail` do now); a Block's `.gist`
  is `sub { ... }` where Rakudo writes `-> { #`(Block|…) ... }`.

- A store into an array element can still land in a buffer a sibling worker's
  growth has just moved, in a program that races the two (90bc6e23): an
  in-bounds store racing a push crashes about a quarter of runs, and
  ub-indexed-grow's parallel leg is on t/stress's `%known-flaky`. Two fixes
  were prototyped and measured in docs/dev/experiments/STALE-ELEMENT-POINTER.md.
- Issues 2, 4 and 14 still bundle the mainline; 10 (a `use`d module's sub
  costs ~6× compiled) and 21 (no array-element loop lane) are unchanged.
- Found and open, the same on v5.5.0: `sub f(int $x) { $x * 2**62 }`
  answers a BigInt where Rakudo wraps; a `--> num` routine returning a Str
  hands it back where Rakudo dies; a `fail` in a block written at the
  mainline returns from the routine that runs it (Rakudo dies); and
  t/jit/run.raku's tier-up cases calls, elements, inline, methods and
  natives enter no kernel.
- t/exe/fuzz.raku's 20 `*-shadow` programs, which failed at parse time on
  v5.5.0, were not valid Raku (Rakudo refuses them too); the generator now
  writes valid ones, and all 232 programs agree.
- A Failure that builds a Range (`my $r = $f .. 2; @a[$r]`) is still 2
  before any subscript sees it, and one that has thrown is not marked
  handled, so using it again rethrows its exception where Rakudo dies with
  another (85d56001).
- A native element reached through `map` (`@n.map({ $_ = 1.5 })`) or a
  `.pairs` value takes the value as it comes, and so does a native `str`
  variable (`my str $s; $s = 5`). `for @n[0 .. 1]` aliases the elements
  where Rakudo's Range slice of a native array is a copy. `$_ += 1` at
  int64's max through an alias wraps, as a native variable does in Rakudo,
  where Rakudo's element refuses it as too wide. A native element reads as
  a boxed Int: `@n[0] + @n[0]` at 2**62 does not wrap, and `f(@n[0])` picks
  an `Int` candidate over an `int` one (273863ac). Rakudo's literal-index
  `(@u[0] = 2**64 - 1)` answers -1; Raku++ answers 2**64 - 1, as Rakudo does
  under a computed key (960e8aed).
- A `--> int` call's result is a boxed Int to the native arithmetic around it,
  as a native element is: `$s = $s + f($x)` into a `my int $s` at int64's max,
  and `my int $t = @n[0] + @n[1]`, die "Cannot unbox 64 bit wide bigint" where
  Rakudo wraps, interpreted and compiled alike. `@n[0, 1]` on a native array
  is a native array where Rakudo's is a List.
- Reading a top-level loop's header variable where its C++ declaration is
  not in scope fails the `--exe` build with a C++ error (`v_si` undeclared):
  a routine (`sub show { say $i }` beside `loop (my int $i = 0; …)`), or a
  top-level CATCH. The same before these changes (8c570a98).
- Found with issue #202, the same on b85a84ec: a class or subset a module
  declares is reachable from its importer by its short name, exported or
  not and whatever tags were asked for (`use NC; say Hid.^name` answers
  NC::Hid where Rakudo refuses the name). `Mod::EXPORT.^name` is
  `Mod::EXPORT` where Rakudo's is `EXPORT`, and `UNIT::EXPORT` is empty. A
  module that fills `EXPORT::DEFAULT::{…}` in a BEGIN without declaring the
  package writes a global EXPORT::DEFAULT, where Rakudo resolves the name
  inside the module's package. Two packages of one file exporting the same
  name are not X::Export::NameClash.
- Found with issue #216, the same before 5e611fa3: `|MyEnum` still slips
  an enum's four pairs where Rakudo slips the one type object, and `.Hash`,
  `.Map`, `.min`, `.max`, `.rotor` and the Cool string methods (`.chars`,
  `.uc`) on it answer from the pairs or the empty string where Rakudo
  refuses or answers `{}`. `(Int, 1).Str` and a user type before `~`
  (`Foo ~ "x"`) give no uninitialized warning, for any type object.
- Found with issue #215, the same before 67c35490: a kept head over an
  array that `.shift` or `.pop` shortens before it is first read keeps its
  elements, where Rakudo's lazy head reads the shorter array; `.skip`,
  `.reverse`, `.map` and a copy of a kept head still copy the values; and
  `my $x := @a[0]` and `my \x = @a.head` still read their position after
  `@a = …`. TODO-FOLLOW-UPS.md has each.
- A read on another thread while `@a = …` refills the array can still read
  Nil (11 runs in 200 of eight threads reading and refilling) or die: the
  read takes the element's stripe, not the storage's (c9560e0d).
  TODO-FOLLOW-UPS.md has it.
- Found with 42618157, the same before it: inside a nested slice a typed
  array's hole reads Any where Rakudo reads its type (`my Str @t = <a b>;
  @t[0, 1..3]` is `("a", ("b", Str, Str))` there), finite ranges included.
- Found with 89d80faa, the same before it: an anonymous `rule { a b }`
  matches "ab" and not "a   b", the other way round from Rakudo; a named
  `my rule` keeps its whitespace significant.
- Found with 6617859d, the same before it: the interpreter's `$u -= 5` on a
  `my UInt` gives -2, its `op=` check running only when the program declares
  a subset. `loop (my int $k …)` inside a top-level `try { }` fails to
  compile under `-O`: the header's `my` is never declared. (The `where`
  cases found beside them are fixed in d23c2ed8.)
- Found with 0d9ea1ca, the same before it: a list assignment checks none of its
  targets' declarations, interpreted. `my Int $a = 1; ($a, my $b) = $str,
  2` stores the Str, and a `where`, a `:D` and a `:U` are skipped the same
  way, as in `my (Int:D $a, $b) = $int, 2`; Rakudo dies on each. (The parse
  cache's `:D` and `:U`, found with d23c2ed8, are fixed in 0d9ea1ca.)
- Found with 762ce0e2, the same before it, in the interpreter and so in a
  routine that still runs there: a variable's `where` is asked before its
  type, so `my Int $x where * < 10 = 5; $x = "a"` dies X::Str::Numeric where
  Rakudo says X::TypeCheck::Assignment; a Nil resets a `where` variable to
  Any, where Rakudo's is the `<anon>` type; `=` into a variable of
  `subset Pos of Int:D where * > 0` takes the Int type object, which Rakudo
  and compiled code refuse; and `.=` checks neither a variable's type nor
  its `where` (`my Int $x = 5; $x .= Str` holds "5"), where compiled code
  checks both. And under `--exe`, `temp $x = 6` dies
  "Undefined routine 'temp'".
- Found with 116a638e, the same before it: a react's other bodies still run
  beside one another, where Rakudo runs one at a time. Two timers' bodies
  overlap (`whenever Promise.in(0.1) { sleep 0.4; say "c end" }` beside a
  `whenever Promise.in(0.2) { done }` ends the react before "c end"), and so
  do a Supplier's emits from other threads. Waiting for a turn there is not
  safe yet: a Supplier runs a tap's body on the emitting thread holding the
  supplier's mutex, which a body of the same react emitting into it would
  wait for. (A `whenever $promise` body takes its turn since 116a638e.)
- Found with 3072c3a5, the same before it: `GLOBAL::.keys` lists none of
  the program's packages, where Rakudo lists them; a second `module A {}`
  is no redeclaration; `.new` on a package says "No such method 'new'",
  where Rakudo says "You cannot create an instance of this type"; and in
  the Python binding, `dir()` of a package reached as an Object
  (`dir(raku.main.Outer)`) lists Python's own attributes, not the
  package's. TODO-FOLLOW-UPS.md has each.
- Found with 9326ca7e, the same before it, in the interpreter and so in
  compiled code: a placeholder is writable, where Rakudo's is read-only.
  `{ say $^c; $c = 5; say $c }(42)` and the same with `my $c = 5` print
  42 and 5; Rakudo prints 42 and dies "Cannot assign to a readonly variable
  or a value".
- Roast's `S17-promise/nonblocking-await.t` still crashes now and then, after
  its sixth test, where a hundred workers' awaits break at once: one of the
  three Roast runs at the tag. Run alone, one copy at a time beside twelve
  busy cores, it crashed 1 time in 25 on the tag, 2 in 25 on 3a9c1b6f and 5
  in 40 on v5.5.0 (SIGSEGV, SIGABRT or SIGTRAP), so it is not this release's.
  TODO.md has the likely cause: the dying workers each mix into their
  exception and write the interpreter's class table with no lock
  ([ROAST.md](docs/status/ROAST.md#the-one-file-that-flaps)).

## v5.5.0 (2026-10-22) — reference cycles freed, `rakupp --auto`, Alpine and i386, and decimal literals on the fast tiers

Roast: **all 1,425 files** of `spectest.data` and **all 219,207** of its tests
with skip and todo left out (220,845 of 220,845 counting them as passes), in
three runs of three, on Roast `da425eb92` — the same Roast and the same file
list as v5.4.1, archived as v5.5.0.list. The other gates: the compiler agrees
with the interpreter on every `-O` kernel; slim binaries behave identically
on all 1,144 corpus programs that finish (two need a network or a server and
were not judged); the installed-binary gate and t/aot pass, t/aot once its
expectations followed 48223469 (below); the adopters' suites are where v5.4.1 leaves them on this machine (iz4's
t/07-install fails 5 of 32 under both, an install check this machine fails). Not run: the GCC and
MinGW toolchain checks (not on this machine), Raku Koans, the module battery
and the conformance sweep. The local suite passes all 1,744 checks. The module battery, the
documentation examples, the `-O` harness and the ecosystem sweep were not
re-run; their figures in the README and `docs/status/` are v5.4.x's or older,
as labelled.

**Measured on a different machine.** The machine of record, an Apple M3, is
out of reach for now, so this release's benchmarks and gates ran on an Apple
M4. The M4 takes 0.75–1.03× of the M3's time depending on the kernel, so its
milliseconds are not comparable with earlier releases'; ratios are. The same
sitting re-timed two builds the M3 had timed, to tie the two machines
together ([BENCHMARKS.md](docs/status/BENCHMARKS.md#two-machines)), and the
dashboard draws the M4's readings as lines of their own.

### Faster

Against a local v5.4.0 build in the same sitting
([BENCHMARKS.md](docs/status/BENCHMARKS.md#v540-to-v550)): `arrayops` −29%
interpreted and −30% compiled (30.1 → 21.5 ms), `rats` −16% compiled, and
`textsplit` −10%, `sortby` −9%, `sortnums` −9% and `objects` −8% interpreted.
The other rows moved by 3% or less, but for `regex`, which is slower (below).
Figures in the items are instructions retired, base → after, unless they say
otherwise.

- **Float code written with decimal literals runs on the fast tiers**
  (a508cc93). A decimal literal is a Rat, and a Rat beside a Num kept the loop
  kernel, the typed subtree and the fast shape off, so code written the way
  most people write it ran ~60× slower than the same line with `e0` literals.
  `$x = $x * 1.0000001 + 0.000000001`: 3,418 → 57 an iteration (`e0`
  literals: 58); under `--cnp` 6,410 → 57, under `--jit` 3,451 → 58.
  `$x = $x * 1.5` 2,209 → 42.
- **Standard input is read a block at a time** (dc76aa01). Every byte of
  `$*IN` was a virtual `getc` call. 32 MB, 400k ASCII lines: `$*IN.lines` and
  `lines()` 40.0G → 2.90G, `-n` 44.1G → 7.0G, a `$*IN.get` loop 45.5G →
  8.5G, `$*IN.slurp` 57.4G → 0.19G. 27 MB of Latin, Greek, Cyrillic and CJK:
  `$*IN.lines` 43.4G → 11.9G.
- **`try`, `do` and `quietly` run their block in place** (6279175b, 205f5e97)
  instead of building a closure and calling it: `try { $t += $_ }` 6,482 →
  4,915 an iteration, a `try` that catches a `die` −42.7%, `do { so $t }`
  4,837 → 3,266, `quietly { so $t }` 4,706 → 3,136. A body that needs the call
  (`state`, a phaser, CATCH, `when`, `temp`, `@_`, a placeholder) keeps it.
- **A closure is 88 bytes, and closures of one block share their code**
  (f7d4dc67, 6d67f0cd). A Callable was 704 bytes; everything about the code now
  lives in a block every closure of it shares. 100k closures kept: peak 125.6 →
  61.6 MB; a closure made per iteration −3.3%, then −5.0%.
- **Scopes come from the slab, and a body with no `state` gets no state frame**
  (dca29704): `.map({ $_ * 2 })` 3,485 → 3,174 an element, `.grep({ … })`
  −7.3%, `try { }` 7,411 → 6,482, each from one malloc a call to none.
- **A block's placeholders live in its pad** (584f140a): a sort by
  `{ $^a.abs <=> $^b.abs || $^a <=> $^b }` over 100k −12%,
  `.map({ $^x + $^y })` −24% in wall time.
- **`cmp`, `Less` and `== Less` take the short way** (b35718ba): `$o = Less`
  −48.8%, `$o = $x cmp $y` −41.9%, two 100k sorts with `cmp` comparators
  −54.7%; `(@a[3] cmp @a[5]) == More` 200k times ~77 → ~35 ms (Rakudo 2026.09
  ~32).
- **An `our` costs about what a `my` does** (432a3398, 62b8949f):
  `for ^400_000 { our $n += 1 }` 3.35G → 0.93G.
- **Int `div`, `mod`, `%%`, `**`, `gcd`, `lcm`, `min` and `max` on the hot
  path** (a508cc93, 4c78cce6): with the kernels off `div` 2,745 → 1,144 and
  `**` 3,949 → 1,131 an iteration; the loop and sub kernels take `gcd`
  (2,382 → 81) and `lcm` (2,403 → 89). **`1/3` is a small Rat built once**
  (a508cc93): `$r += 1/3` 7,836 → 3,562 with the kernels off.
- **Big-Int gcd is Lehmer's algorithm** (f33a78be), and every Rat and FatRat
  reduces by one: `(3**30_000 + 1) gcd 2**47_500` 0.91 s → 0.8 ms (Rakudo 7
  ms); `FatRat.new(3**300_000 + 1, 2**475_000)` ran for minutes and takes 49 ms.
- **Binding to an array element costs a third to a half less** (e46e839b,
  bb3cc0af, cce315ef): `my $n := @a[3]` 200k times 137 → 89 ms (Rakudo 11),
  and BIND-POS binds the variable's container: a heap in BinaryHeap 2.0's
  shape, 2^16 pushes and pops, 47.7G → 36.5G, peak RSS 200 → 100 MB.
- **Native arrays stay machine words** (6021c2fa, 44ed66bc, ff3fcc5b): a
  2000×2000 `my int @m` filled and summed by `@m[$i; $j]` takes 317 → 34 MB
  and 1.83 → 0.68 s; a 1M-element `my int @a` no longer unpacks for `.elems`,
  `for`, `.sum`, `+=` or `++` (`@a[$i] += 1` 0.16 → 0.04 s, 86 → 9.5 MB).
- **`.sum`, `.min` and `.max` read a plain Int array in place, and
  `STMT for ^N` walks its range** (02fb7c6a): `.max` over 1M Ints, 20 calls,
  0.43 → 0.05 s; `f($_) for ^5_000_000` peaked at 410 MB and now at the block
  form's 9 MB. **`my @d = <fresh list>` takes the list's buffer over**
  (4a1edb88): `my @d = @a »*« @b` over 2M Nums 46 → 13 ms.
- **Small hashes and Int-keyed Pairs allocate less** (c37ce984, 9b3ed082): a
  hash of up to four entries builds no probe index (objects.raku 428,683 →
  228,677 mallocs), and `(^100_000).pairs` −44.7%, 62.9 → 30.6 MB.
- **A bound `&infix:<op>` no longer slows the built-in operators it does not
  spell** (e9841fec): a plain integer loop ran 23.8 ms alone and 93–96 ms
  beside `role R[&infix:<tops>] { }`, BinaryHeap 2.0.3's role parameter.
- **Reaching the per-thread context costs one TLV lookup per function on
  macOS** (f9f0cac1): BinaryHeap's benchmarks −3.9% instructions / −5.1%
  cycles, tools/bench with the kernels off −4.3% / −8.2%; the binary is
  327 KB smaller.
- **Quadratics made linear** (69d1df4d, 9550aecc, cce315ef): a `<?after …>`
  calling a `my token` tried every start position (80 s at 12,000 characters;
  Rakudo 0.11 s) and is bounded by the token's width; `rindex` 200 calls on
  800,000 characters 0.23 → 0.0002 s; `substr-eq` 4.8 → 0.035 s; `m:c($pos)`
  and `:pos` over ASCII text, a 5,000-token tokenizer 29.9G → 0.48G (over
  non-ASCII text still quadratic).
- **`.contains`, `.comb` and `.split` with a regex use the pattern cache**
  (cce315ef): `.split(/\s+/)` 100k times 4.4G → 2.3G.
- **Num and bitwise operators on the fast path, and labelled loops without
  exceptions** (48223469): interpreted, `+&`/`+>` 311 → 3.5 ns an op, three
  labelled `next` 209,490 → 1,962 ns. **Entering a `--cnp` kernel builds no
  frame and hashes no names** (783bc53a): 4,382 → 1,794 instructions an entry.
- **A loop kernel's variable may hold a Bool** (a8c61b84): the flag loop
  `$found = True if $i == 500_000` 1,010 → 47 an iteration.
- **A large program checks and loads in less time and memory** (777f23cf,
  b7ce11f0, 28989c10, 8a027add): `-c` on a generated 150k-line program 826 →
  632 ms and 1,100 → 854 MB; a VarExpr is 400 → 136 bytes; `$*DISTRO` on macOS
  reads the kernel instead of spawning `sw_vers` (`-e '$*DISTRO.is-win'` 40 →
  under 10 ms).

### Slower

Against the same v5.4.0 build, three interleaved rounds of perf-guard on the
M4 put the call path 4–9% behind, with no overlap between the two builds'
rounds: `junctionwide` +8.6%, `subcall` +7.3%, `strpass` +7.2%, `regexloop`
+5.7%, `privmeth` +4.5%, `method` +4.0%. Four of them are over the gate's 5%
tolerance, and they are **accepted for this release, not fixed**. The costs
the commits admitted when they landed do not add up to it — `subcall` +1.7%
for every routine's own `$_` (cce315ef), `method` +0.5% (f7d4dc67), the method
kernels +0.7–0.9% (dca29704), the cycle collector's `objects` +1.3–1.5%
(7f40dd87), `$x andthen $_ = $_ + 0` +17.5% now that it writes through
(4af50b85) — so the rest is not found yet
([TODO.md](docs/dev/plans/TODO.md)). `strscan` is 10.8% faster, and
`loadtime`, `objnew`, `substrloop` and `sharedappend` 5–7%.

`regex` is 6% slower interpreted and 7% compiled. With the loop raised
tenfold, so that startup no longer counts, both modes lose the same 4.0% a
match, so the cost is in the regex runtime they share; it arrived in steps of
about 1% along `main`, not in one commit, and the rest is about 0.1 ms more
startup ([TODO.md](docs/dev/plans/TODO.md)).

The perf-guard baseline is still the one recorded on the M3 for v5.2.0.
Absolute times do not carry between machines, and the M4 refused a record at
load 2.7 (three kernels' runs spread more than the tolerance), so it was not
re-recorded; the comparison above is an A/B on one machine instead.

### New

- **Objects that refer to each other are freed** (#151; 7f40dd87, 16c15bf0).
  Reference counting stays; a backup cycle collector beside it finds groups
  whose counts only explain each other and breaks them, at scope exits and
  compiled loop iterations, on the main thread while no worker is live. The
  #151 loop freed 0 of 320,000 objects and grew 238 → 1,882 MB; it now frees
  319,078 and grows 10 → 11 MB (Rakudo 2026.09 frees 319,252). Every call of a
  routine that declares a `my sub` or keeps a block in a variable leaked its
  frame, and no longer does; a group's DESTROYs run newest first, as Rakudo's
  do. `RAKUPP_CYCLE=0|dry` and `RAKUPP_CYCLE_STATS=1` control and report it.
- **`rakupp --auto` installs the modules a program is missing** (876229cb,
  900db83d, 0cd055ad, 8f4e6386). Without it nothing is fetched, but the error
  now names every module the program lacks and the two commands that get them
  (`rakupp install app.raku`, `rakupp --auto app.raku`). With it, each missing
  distribution is fetched from the zef index into the ordinary store and the
  program carries on; stdout stays the program's. A name one typo away from a
  far more depended-on one is refused, a script's fetches are pinned, and
  `--exe`/`--bundle`/`--aot` fetch at compile time. It never fetches for
  `require`, under `--sandbox`, in a compiled binary, an embedding host or
  Raku.js; `RAKUPP_DEPS=0` turns it off.
- **Documentation:** Raku++ inside an iOS or Android app (54fce929); "Unknown
  VM" and `RAKUPP_VM_NAME=moar` for LibraryMake (#181, ea9138bc); what Raku++
  depends on (b513d9a9); an engine comparison table,
  [ENGINES.md](docs/status/ENGINES.md) (17eb041f).

### Fixed: silent wrong answers

- **`×` `÷` `−` `≤` `≥` `≠` are operators of their own** (a968d622). The lexer
  turned them into `*` `/` `-` `<=` `>=` `!=`, so a `multi infix:<×>(V, V)` was
  never consulted (`V.new × V.new` answered the built-in product, `$v ×= …`
  0), a `my &infix:<×>` captured every `*` in its scope, and `×=` ignored it.
  A node now carries the spelling it was written with.
- **Compiled code calls the program's own operators** (65713c7f, 6fd22b55).
  `--exe` reaches a plain `sub infix:<->`, a `my &infix:<*>`, an
  `&infix:<+>` parameter, a lexical sub and a module's export, and
  `--target=js` calls user operators at all. A comparison chain asks the
  user's operator for every link (`1 <= 2 <= 3` over a user `infix:«<=»`).
- **`/hello/i` is a compile error, as in Rakudo** (#168; 0820ef24). It parsed
  as the regex with a postfix `i`, so the match ran silently case-sensitive.
- **Text decoded from a file, `$*IN`, a pipe or a socket is NFC** (1918e400,
  5e474d7d), as Rakudo's decoders make it: `e\x[301]` read from a file was 3
  codes, not `eq` to `"\x[e9]"`, and missed as a hash key.
- **Characters, not codepoints or bytes** (8edfb4c7, 1918e400, 5e474d7d,
  cce315ef): `:continue(N)` and `:pos(N)` (a `:c($m.to)` scan after non-ASCII
  text looped forever); `.split('')`; `<space>` and `<cntrl>` take a CR LF
  whole; sprintf's `%s` width and precision; `Match.raku`'s offsets;
  `.indices` and `.contains(/rx/)` positions; `.getc` and `.readchars`;
  `.trans` with a Regex key; a bare `m:c` after non-ASCII text.
- **A `~~` with a regex that holds a code block sets the caller's `$/`**
  (#180; 166d51b9, 39a80444): since #147 the match went into the regex's home
  scope, so TIRak's email, credit-card and docker-auth patterns found nothing.
- **A Unicode property's value matches by any alias, and an unknown value
  matches nothing** (32d904e3): `<:sc<Latn>>`, `<:gc<Uppercase_Letter>>` and
  `<:Block<Arrows>>` matched every character. **The Unicode tables agree with
  Unicode's own files** (32c91929): `unicmp`/`coll` ties, Bidi_Class,
  Joining_Type, Indic_Conjunct_Break, Simple_Case_Folding, and NFC mapping
  strings.
- **Every routine has a `$_` of its own** (ef35899d, cce315ef). A sub with a
  signature, and every method, wrote the caller's `$_`, so an `s///` in such a
  sub rewrote the caller's topic; compiled, a pointy block's `$_` leaked too.
- **`our` is one container, its package's** (e0fd3dbe, 432a3398, 8174a3c3,
  cff43a59, 77741ce6, 9288492c). A module's exported `our` was a copy (#170);
  an `our` in a loop body or a sub lost its value on re-entry; a method's
  `our $k` read GLOBAL's; a module's `my`s became the importing program's
  variables.
- **A `constant` is bound before the BEGIN, CHECK and INIT that read it**
  (#171; 8fe8d493).
- **An Array's elements, and a `$` parameter, are items** (43e63076, fca60078,
  a9ab7ad8, 29ae99db): `@rows.map({ my @y = $_; @y.elems })` over
  `[1, 2], [3, 4]` was (2 2), Rakudo says (1 1); a named `$` parameter spread
  its Array, in the interpreter and in `--exe`.
- **`$_` on the right of `andthen`, `orelse` and `notandthen` is the left
  side's container** (#185; 4af50b85, afc0de8d): `@a[0] andthen $_ = 2`
  changed nothing, and `with @a[$i++] { $_ = 5 }` stepped `$i` twice.
- **A native parameter holds a native** (b7c47a57): `sub f(int $x) { $x * 2 };
  f(2**62)` printed 2**63 instead of wrapping. **A sigilless parameter counts
  as one positional** (5549bf83). **An `is rw` parameter writes through an
  argument flattened in with `|`** (202c2bcb).
- **Integer and Rat answers, checked against Python** (a35d3284, b1a65e86,
  e06890bc, d017123e, 477bf8d0, cce315ef): `gcd` and `lcm` with -2**63 came out
  negative; a Rat or FatRat `.Num` past 2**53 could be an ulp off;
  `.base-repeating` stopped at 10,000 digits; `expmod` with a modulus of zero
  or less answered; `div`, `mod`, `gcd` and `+&` over a Num of 2**63 or more
  were wrong (`1e20 div 7` was 1317624576693539401). **A FatRat prints at its
  own precision, and `Rat.new` takes only Ints** (#173; 38e236da).
- **Compressed data that zlib and our own inflate could not read** (#159;
  671e51bd, d9709294, c4448e32): deflate could write an over-subscribed Huffman
  code; inflate read trailers from the end of the buffer, and refused
  concatenated gzip members.
- **Objects meet their own operators and order the same way every run**
  (6b080a07, a0fd6a69, d0a85b2b): `Z+`, `X+`, `R+`, `[+]`, `.sum` and a
  junction's eigenstates consult a user `multi infix:<+>`; `cmp`, `sort`,
  `min` and `max` order objects as Rakudo does, where they went by address.
- **A test file ends with Rakudo's exit status** (07456d29): `plan 3; ok 0;
  ok 0` exited 255 (Rakudo: 2), and a test compiled with `--exe` exited 0.
- **And:** a subclass's attribute of another sigil keeps its accessor
  (16329a82); a name in another script keeps its meaning (edf09560); an
  operator nobody declared is an undeclared routine (145cddbf);
  `Internals::JSON.to-json` honours `:pretty` (0fcc2b49); a native call fills a
  CArray or Buf passed through `|@args` (#174; 8e82287e); `$?FILE` in an
  EVALFILE'd file (5760e1b6); a core enum member or type name before an infix
  is a term (c92b7789); `--target=js` binds a sigilless parameter as one
  argument (ab34f1e6); a binary handle refuses text reads (f01c2ef2);
  `@a.BIND-POS($i, $v)` keeps `$v`'s container (cce315ef); and the smaller
  ones in 9550aecc (`.minmax` over Rats is a Range, a Set is no Map, `for` over
  a slice aliases its elements).

### Fixed: crashes, hangs and leaks

- **Element assignments on two threads corrupted the heap** (1002666b), and
  two more races in a threaded server (8f88fa1c): a Webraku blog server with
  eight workers died within seconds; 2,880 requests at 32 concurrent now run
  without an error. Printing to one handle from many threads (d278bc5f).
- **`our` declarations on worker threads** (6ba94541) died in 50–100% of runs.
- **A `run` child is reaped when it exits** (ce0aae38): after about 900
  unasked children the next fork was refused.
- **`1 +< $n` with `$n` = -2**63** recursed until SIGBUS, and `-2**63 div -1`
  was undefined behaviour in the code `--exe` and `--jit` share (cce315ef).
- **Leaks:** a cell bound into an attribute in a cycle (bb3cc0af); a deleted
  hash value, 308 → 3 MB, and a closed handle in the exit-flush registry,
  40,000 open/close pairs 91 → 2 MB (9550aecc).

### Behaves like Rakudo

- **raku.org's Air/Cro/Cromponent site loads and serves `/`** (0fbf7c29):
  `[ … ]` is a statement list, a role may do a stub role, a module without
  `unit` owns its EXPORT packages, and three more.
- **Classes and roles:** a role's BUILD fills its required attribute before the
  check (c832a1a7), so Cro::HTTP::Client sends requests; a BUILD that writes a
  required attribute satisfies `is required` (e24ce9be); `.CREATE` (#182;
  97f48de2); a stub's completion sees the types declared between, so
  `use PDF::Lite` loads (#172; 87367bca).
- **Modules:** `.first` or `.head` over a map or grep runs the blocks only until
  it has its answer, so `rakupp install fez` installs (b6ac7079); DBIish
  0.6.9's own suite is green (10528bb4, 68e623b6); `C::create()` reaches an
  imported class's `our sub` (#169; 3c6cf2d5).
- **Grammars:** a role's tokens see the role's imports, and `grammar G does R`
  is still a Grammar (1f03ed24), so DSL::Shared passes its suite;
  `rx/ <[{"]> /` no longer runs on to the end of the file (c2ee3947).

### Compiled code

- **`--exe -O` arithmetic** (48223469), ns an op: Num `$a * $b + $a` 41 → 17,
  `+&`/`+>` 84 → 9, `.key`/`.value` 386 → 27, three labelled `next` 21,282 →
  177. A program `--exe` has to bundle keeps native bodies for its own
  routines.
- **`--exe`** compiles a loop whose parameters have a trait, a type or a
  default (2f46a996); its classes check `is required` and take attributive
  parameters (87624125); its binaries answer `.WHY` and take `Rcmp` (a8cede75);
  `$n⚛++` and `cas` compile natively (9550aecc).
- **A routine whose native body declares a `my $*X` stays interpreted**
  (48223469): the interpreter could not see a dynamic declared natively. The
  bundling note names its source lines and says the routines are compiled
  natively where they can be. t/aot followed both at this release: its
  dynamic-vars case expected those routines native, and its bundling check
  read the note's old wording.
- **`--slim` cuts more, and what it cuts holds** (449ab6c4, 32d904e3,
  b335755b, d37e7800): `use Data::Native` no longer stops the cut (#166),
  unused Unicode properties are cut, and binaries that built and then
  misbehaved are fixed.
- **`--target=js`** (d017123e, 36098d73, 9550aecc): `expmod`,
  `.base-repeating` and Rat `.Num` agree with the interpreter; an undeclared
  dynamic is a Failure; `comb` takes whole graphemes.

### Platforms and packaging

- **Alpine and the other musl Linuxes get release archives** (5a8ce3c5):
  `rakupp-linux-{x86_64,aarch64}-musl.tar.gz`, dynamically linked, so
  NativeCall, extensions and `--jit` work. install.sh picks them when `ldd
  --version` names musl.
- **NativeCall works on 32-bit x86** (59f7e3c1, 9aa70005): every NativeCall
  regression file passes on i386, with and without libffi. There is no i386
  archive.
- **The Linux release runs on glibc 2.18 and up, not 2.28** (6157dd5e): v5.4.1
  did not start on Ubuntu 18.04.
- **Only the highest vX.Y.Z tag becomes GitHub's latest release and ghcr.io's
  `:latest`** (9550aecc).

### Tools

- **Oracle gates** (cbf84ca6, c4448e32, 34584271, 32c91929): our DEFLATE
  against libz, Int and Rat arithmetic against Python (~580,000 cases), and
  every line of Unicode's NormalizationTest, GraphemeBreakTest and
  CollationTest. Most of the wrong-answer fixes above came from their first
  runs.
- **tools/run-fatroast.raku** (f1f80aaf and five more) runs FatRoast's
  rewritten Roast trees beside plain Roast and compares every file's outcome.
- **`--highlight` reads names in every script** (e96dc75b).

### Left open

Text against Perl is still far behind (`.trans` 94×, output 19×, regex
captures 14×; [TEXT-PLAN.md](docs/dev/plans/TEXT-PLAN.md)). Rakudo is still
5–10× faster at binding an array element (83 against 12 ms). `m:c` over
non-ASCII text is still quadratic, and a compiled program's `~` joins do not
renormalize. map and grep are still eager outside `.first`/`.head`. A fetch
that fails partway leaves its already-installed dependencies behind, and
`--auto` cannot run in Raku.js. CentOS 7 (glibc 2.17) is not supported. The
ledger is in
[findings/REVIEW-PARALLEL-2026-10.md](docs/dev/findings/REVIEW-PARALLEL-2026-10.md).

## v5.4.1 (2026-10-13) — `use Data::Native` inside a routine

A patch release on v5.4.0. Roast is where v5.4.0 left it: **all 1,425 files**
and **all 219,207 tests** without skip and todo (220,845 of 220,845 counting
them), one run on Roast `da425eb92`, with the same file list as v5.4.0. The
local suite passes all 1,600 checks. The benchmarks were not re-run; the
figures in [BENCHMARKS.md](docs/status/BENCHMARKS.md) are v5.4.0's.

- **A `use` of a module the engine answers works inside a routine again**
  (22c9ec09). In v5.4.0, `sub f { use Data::Native <json>; … }` died "Could
  not find Data::Native" before the program ran, unless the distribution was
  installed. The same held for JSON::Native, CSV::Native, Digest::Native and
  Compress::Zlib::Native. v5.4.0 loads the `use`s inside a routine body when
  the routine is declared, importing nothing, and the engine answers those
  modules only for an importing `use`. They are now left to the `use` itself.
  The tag's wasm job found it: the spreadsheet formulas run such a `use`, so
  v5.4.0 has no Raku.js archives and no Sheets add-on, and this release
  carries both.

## v5.4.0 (2026-10-13) — `.hyper` on every core, JSON in the engine, and linear loading again

Roast: **all 1,425 files** of `spectest.data` and **all 219,207** of its tests
with skip and todo left out (220,845 of 220,845 counting them as passes), in
three runs of three, on Roast `da425eb92` — the same Roast and the same file
list as v5.3.0. The local suite passes all 1,599 checks, 171 of them the new
scaling shapes. The module battery, the documentation examples, the `-O`
harness and the ecosystem sweep were not re-run; their figures in the README
and `docs/status/` are v5.3.0's or older, as labelled.

### Faster

Against a local v5.3.0 build in the same sitting
([BENCHMARKS.md](docs/status/BENCHMARKS.md)): `textsplit` −13% interpreted
and −24% compiled, `arraypush` −66% compiled (56.7 → 19.4 ms), `arrayops` −6%
compiled. The other rows moved by 5% or less, but for three
interpreted ones, which are slower: `startup` reads +16% in the harness but is within 2%
in thirty interleaved runs, with the same instruction count; `mainwhen` +11%
and `sortby` +8% are work added (retired instructions +13% and +8%). The
`mainwhen` extra is a fixed ~0.5 ms that does not grow with the loop; the
`sortby` one grows with the input. Neither is found yet.

- **`.hyper` and `.race` run on worker threads** (0f15e190). They were serial
  stand-ins; now `.map` and `.grep` run the block in batches across the cores
  and answer a HyperSeq or RaceSeq in source order, and a death in the block is
  `X::HyperRace::Died`. Hyper operators over plain Ints and Nums (`+ - * /`, the
  comparisons, `».sqrt`) run as a native loop, split over the cores from 32,768
  elements. Over 1M Nums: `.hyper.map` 0.32 → 0.16 s, `(4 «*» @a) «*» @b`
  92 → 25 ms, `hyper for @a` 0.53 → 0.09 s.
- **Loading is linear in the source again** (#141, ee41d8d2). v5.3.0 asked the
  whole file a question for every word after a term, so each statement with a
  postfix `if` re-read the source: 3,000 one-line subs loaded in 176 ms against
  v5.2.1's 22, and 30,000 took 16 s. Back to 22 ms; the lex stage of 300k subs
  is 405 ms, against 730 at v5.3.0 and 515 at v5.2.1.
- **Run-time quadratics made linear**, most found by the new scaling gate:
  `~=` of non-ASCII text renormalizes only where the two texts meet (20k
  appends took 5.25 s, 80k now take 2 ms; 0467e49a); Match `.from`/`.to` no longer
  count graphemes from the front (a 2,705-line grammar with accents 50.66 →
  0.06 s; #140); `(elem)` on a Set, `.index` from a position, `[~]` and Buf
  `.push` (fc6abf32); `.index`/`.rindex` on non-ASCII text (#154, 1.2 ms →
  0.7 µs a call at 1M chars).
- **A `$*x` read costs the same at any call depth** (#156, 84af1cd0): 2 µs a
  read at depth 400 before, 0.15 µs at any depth now.
- **An rw argument that is an assignment is not re-run on write-back**
  (2b12abd9): `f($pos = $pos + 1)` with `$pos is rw` wrote through every
  caller frame. JSON::Fast parses 4,000 levels of nesting in 1 s, not 30.
- **Method dispatch answers common calls at its entry** (db4bfdee, 2cad14a1,
  b8babfc1): CStruct field reads, `Array.push`, `.Num`, `.Int`, `.Str`,
  `.defined`, `.elems`, `.WHICH`, `.join`, `.kv` and `Hash.values` skip the
  method chain. Math::NIntegrate's affine benchmark: `dot` 6.30 → 4.13 ms.
- **Typed subtrees read natives and Rats** (6ac55398): `my int`/`my num`
  arithmetic no longer runs twice as slow as untyped (a native-num
  Mandelbrot 1.34 → 0.84 s), and a small Rat expression stays in machine
  words.
- **The JSON codec** (7e42ac3e) builds numbers directly instead of through
  `Str.Numeric`: 316 KB of mixed records 13.5 → 2.6 ms.

**perf-guard** stays on v5.2.0's baseline. Against a local v5.3.0 build in two
interleaved rounds, every kernel is within 3% but `strscan` and `substrloop`,
6% slower in wall time with 1% more retired instructions. Against the v5.2.0
baseline, the call-path cost v5.3.0 shipped is still there (`strscan` +9.5%,
`strpass` +7.4%, `method` +5.9%, `subcall` +5.4%, `privmeth` +5.2%); one of its
three named causes, the thread-local loop counter, is gone (6ac55398).


### New

- **`use JSON::Native` needs nothing installed** (d6cc23fe, 09c7aa48): the
  engine answers it, with JSON::Fast's answers and import options
  (`<immutable !pretty sorted-keys enums-as-value>`). What the built-in codec
  does not cover goes to a pure-Raku fallback bundled in the binary, loaded on
  first need; an installed or `-I` copy still wins.
- **`rakupp install` takes module folders, module files and programs**
  (42a30613): a directory without a META6.json installs the modules in it, `-r`
  takes every directory below, and `rakupp install app.raku` installs what the
  program's `use` lines need. A run that leaves something out says so last
  (212ab7f6). `rakupp test -v` and `rakupp install -v` show each test file as
  it runs (56b55eb8); `rakupp uninstall --dry-run` removes nothing (5f4dabe7).
- **`rakupp install cro`** installs all 38 distributions with their suites
  green, and `cro serve` serves files (29f5aa55); the rak chain (String::Utils,
  rak, App::Rak) installs again (e1663c0c).
- **`--target=js` compiles the modules a program uses** into its output
  (33d25fb9). All of Math::Wavelet compiles, and its four examples pass
  `--verify`.
- **A scaling gate** (41c0ffc1): `t/scaling/run.raku` times 171 shapes at n and
  8n — n statements of one kind for loading, a program doing n of one thing
  for running — and fails one that grows more than 24× for 8× the size. It is
  part of `t/run.raku`.
- `install.sh` prints the line that fixes `PATH` in the current terminal
  (d1996ccd), and the Windows one-liner is served from raku.online (13f0ef78).

### Behaves like Rakudo

Each was checked against Rakudo 2026.09.

- **Grammars**: a code block sees a capture's own captures, `$<al><s>` and
  `$0<s>` included (#139); a rule's arguments keep their types (#150);
  `G.Grammar::parse` runs the built-in parse (#152); a parse result is an
  object of the grammar (#153); an `rx//` with a code block closes over the
  scope it was written in (#147) (43370447, c87cceb7).
- **Dynamic variables** (61e75287): a `my $*X` further down a caller's frame
  exists from the frame's entry, a called block finds a dynamic through its
  callers, and `$*X := $y` aliases the container.
- **Modules**: `import` in a BEGIN or CHECK sees a module declared above it
  (#158), and `import M` no longer runs M's body again (5c4c71bc); a `use`
  inside a routine loads at its declaration, under a loader lock, so
  concurrent first calls no longer report a circular load (1099187e); a
  `sub EXPORT` after `unit module` is the package's (d948832f).
- **Processes**: `%*ENV<X>:delete` takes X out of what a child inherits
  (#157); a child starts with SIGPIPE at its default, so `shell 'yes | head
  -n 1'` prints no "Broken pipe" (a27de4ac); `run(:in, :out($fh))` writes into
  the handle (f2933ed3); `Channel.list` is lazy (#145); `.read(N)` on a live
  pipe answers the bytes there are (#148); on Windows a child inherits only
  its own standard handles (#143, compile-checked, not yet run there).
- **Quoting**: Unicode bracket delimiters nest in quote words and the regex
  family; `qqw` interpolates, then splits; a `qq` closure owns its strings
  (`qq[a {"]"} b]` is `a ] b`); a `class Q` inside `｢…｣` is text (130d8a4b,
  3fe584d3, ed499880, f27fa12f, ff182274).
- **Containers and types**: a coercion-typed container coerces every element
  store (`my Hash() %h`, b21ea7a6); `.Array` of an Array is a new Array;
  `Array.List` strips item containers; an Instant holds a Rat; coercion into a
  class deriving Str, Int, Num or Rat works on every route; a CArray of a
  CStruct holds pointers (#136); an `@` parameter's `where` sees a Seq as a
  List.
- Smaller divergences from `docs/dev/plans/TODO.md` (fadb97aa,
  6acb4326, 79f0bc7c, 0c3540cf, d948832f, fc6abf32), each with a regression
  case that Rakudo 2026.09 passes too, and the eleven Rakuglaze failures from
  batches 04 to 12 (8902cac9).

### Threads

Races caught by CI and ThreadSanitizer, fixed: an async socket's hash and a
Promise's status (24bb8041), Supplier tap records and `is rw` copy-back
(0f1418f6), each now written under its lock.

### Gates

A light release: Roast (three runs, the same 1,425-file list as v5.3.0), the
local suite with its scaling shapes, perf-guard (above) and the benchmark
sitting. Not run: `run-optbench`, `t/aot`, the MinGW syntax check, the module
battery, the koans and adopters gates, the documentation examples and the
conformance sweep.

## v5.3.0 (2026-10-09) — Unicode 18, linear string building, `--sandbox`, and spreadsheets

Roast: **all 1,425 files** of `spectest.data` and **all 219,207** of its tests
with skip and todo left out (220,845 of 220,845 counting them as passes), in
three runs of three, on Roast `da425eb92`. Roast moved since v5.2.1: it carries
Unicode 18.0's generated tests (roast#923) and one new file,
`S15-nfg/GraphemeBreakTest-4.t`. The v5.2.1 release binary passes 1,405 files
of that Roast (218,715 tests); the 20 it fails are the Unicode 18.0 tables.

### Faster

Against the v5.2.1 release binary in the same sitting
([BENCHMARKS.md](docs/status/BENCHMARKS.md)), interpreted: `arraypush` −86%,
`rats` −85%, `hashfill` −52%, `hash` −48%, `objects` −40%, `multiwhere`
−36%, `regex` −12%. Compiled: `multiwhere` −35%, `regex` −19%, `objects`
−13%. `intcat`, 2M Int appends into a string, takes 50 ms interpreted; v5.2.1
did not finish it in a minute. The other kernels moved by less than an
artifact and a local build differ by. `arraypush`, `rats` and `intcat` now run
faster interpreted than compiled.

**Method calls are slower**, and this release ships it measured rather than
fixed. Against a local build of v5.2.1 in two interleaved perf-guard rounds:
`privmeth` +9.5%, `strpass` +9.0%, `method` +8.6%, `attrread` +5.8%,
`subcall`, `multimeth` and `junctionwide` about +4.5%. Retired instructions
grew 6-7% on the first three, so it is work added, not layout. A bisect found
no single commit: it built up over about 120 commits, a percent or two at a
time. The profile names three per-call costs — a thread-local loop counter
touched twice an iteration, the rw-link setup running on calls with no rw
parameter, and the variable-stripe check on single-threaded access — and
removing them is the next piece of work.

- **Kernels take Nums, Rats, `**` and pure methods** (46601ec4). A double
  travels in the integer frame as its bits; a Rat is a numerator and a
  denominator slot with 128-bit arithmetic. `rats` 176 → 25 ms.
- **Loop kernels use arrays and hashes in place** (a9c99fa3): `@a[i]`,
  `%h{k}`, `op=`, `++`, `.push` and `.elems` on plain containers, with an undo
  log that takes the writes back if the loop bails. `arraypush` −87%,
  `hashfill` −56%, `hash` −48% in that commit.
- **`multiwhere` −38%, `objects` −41%** (944fda3b): the multi-dispatch cache
  covers `where`-constrained candidates, and `.new` on a plain class goes
  straight to the attribute defaults and the build chain.
- **Regex search skips start positions that cannot match** (f05192c6): the
  bytes a match can begin with, and literals every match contains, are worked
  out when the pattern compiles. A comparator `sort` runs without calls, and
  `mod` is in the integer kernel.
- **Building a string is linear** (#130): `~=` appends in place for every
  value type, in the interpreter, `--exe` and `--cnp`; `$s = $s ~ X` does too;
  and a long string may be a view of a shared buffer, so prepending,
  `$k = $s; $s ~= x` and `.substr` loops no longer copy the whole string
  (895a370f).
- **Big Ints** (2c7d3dbd, d84a0914): products are Karatsuba past 96 limbs,
  and `+&`, `+|`, `+^`, `+<` and `+>` convert through binary in
  subquadratic time. `2 ** 1_000_000` 1.46 → 0.04 s; `+&` on a million bits
  83 → 0.1 s.
- **Threads** (458886c2): a variable no other thread can reach skips the
  lexical stripe lock, and loops over such variables stay compiled inside
  `start`. A CPU-bound fan-out on 8 workers went from 3.16× to 5.32×, on 4
  from 3.26× to 3.65× ([PARALLEL-SCALING-PLAN.md](docs/dev/plans/PARALLEL-SCALING-PLAN.md)).
  [PARALLEL-SPEEDUP.md](docs/guide/PARALLEL-SPEEDUP.md) was measured on 5.2.1, before it.
- **`--exe` keeps a precompiled runtime header** (6d957605), which takes about
  a third off each compile: `say 42` 1.10 → 0.77 s with clang.
- `===` on two Ints compares the numbers (1a559d1f); `Graph.diameter` on a
  20×20 grid 28.8 → 17.4 s (#47).

### New

- **`rakupp --sandbox`** (f2af612d): the program may compute, print and read
  its standard input, and nothing else. Files, processes, sockets and native
  calls throw `X::SecurityPolicy::Sandbox`, `%*ENV` starts empty, and the
  kernel confines the process as well (Seatbelt on macOS, Landlock and seccomp
  on Linux). Where it cannot, `--sandbox` refuses to run; `--sandbox=language`
  runs on the interpreter's checks alone. `--mcp --sandbox` serves an agent
  that should only compute. [SANDBOX.md](docs/guide/SANDBOX.md).
- **Unicode 18.0** (d0698d82): every UCD and UCA table regenerated, the new
  scripts named, and UAX #29's new GB9c rule.
- **Spreadsheet formulas in Raku** (67a49c76, 2e3af2fc): `=RAKU(code,
  values…)` in Google Sheets and `=RAKU.EVAL(code, values…)` in Excel, on
  Raku.js, with nothing to install. The tag's wasm job builds both
  ([bindings/spreadsheets](bindings/spreadsheets/README.md)).
- **The language server** answers hover, completion and go-to-definition
  (8e9fa588), and works on a file that does not parse. The VS Code extension
  is on the Marketplace (publisher DeepSoft); Emacs has init files and a guide.
- **Python**: `raku.use("Module")`, `raku.main`, and Raku objects as
  `rakulang.Object` with attributes and methods (96190147); `raku.lib()` adds
  module folders.
- **zef works** after `rakupp install zef`: install, list, uninstall, and its
  own test suite passes (#35).
- **Downloads**: a `.deb` for each Linux architecture, and a Linux riscv64
  archive cross-compiled in CI (7c1c8d9d, aa7b2ab9). A WordPress plugin makes
  Raku blocks in posts runnable.
- `run-roast.raku --suite=rakudo|mutsu` and `run-bench.raku --suite=mutsu` run
  Rakudo's and mutsu's own tests and benchmarks; their pass lists are in
  [docs/status/suite-lists](docs/status/suite-lists/README.md).

### Behaves like Rakudo

Each was checked against Rakudo 2026.09. The first three refuse code that
v5.2.1 ran, as Rakudo does, and so does `my Any $x = Mu` in the fourth.

- **A call that can never bind is a compile-time error** (d78d1cb0):
  `sub f(Str $x) { }; try f(42)` stops with "Calling f(Int) will never work
  with declared signature (Str $x)" before anything runs.
- **A label cannot shadow a pseudo-package** (3f57ed3c): under
  `OUTER: for …`, `next OUTER` names the `OUTER` package.
- `next(42)` and `last(99)` before 6.e, and `redo(1)` anywhere, are refused
  while compiling (b70bc60d).
- **Nominal type checks follow Rakudo's type graph** (b2678f14):
  `A.new ~~ Cool` is False, a List does not bind `Array`, and
  `my Any $x = Mu` dies. A plain class has none of Cool's methods (#135).
  Two multi candidates that tie go to the narrower type (fdaf3dc4).
- **A List holds the containers of what it was made from** (5db9e33a,
  425d70df): `my $m = ($c, 2); $m[0] = 5` writes `$c`, and `(@a[0], 3)`
  writes the element.
- **Rakuglaze**, the module-snippet suite: 2,132 → 2,176 of 2,176. A `try`
  block runs under `use fatal`.
- Language gaps found by an audit and by running Rakudo's own `t/`, fixed in
  eleven batches: signature binding, method-call shapes, core types' roles and
  ancestry, labels, quoting, lazy tails, role variants and more.
- Issues: `.trans` named arguments, `$*IN.read`, `@$h[$i]` assignment and rw
  `.kv` loops (#120-#124); a trait after an initializer (#127);
  `"item-$_-x"` (#131); `"\r\n"` is one character for every string method
  (#132); `say !! "Hi"` (#134); a coercion type by its imported short name
  (#90); `{ }` blocks in double-quoted regex atoms and in qq strings, escaped
  quotes and parse errors inside them (#137, #138).

### Fixed

- Outer variables read by `start` workers no longer come back `""` or `Any`,
  and no longer crash (1a4d250e).
- Spawned pipes are close-on-exec before the fork, so a child started on one
  thread no longer holds another child's output open (fb7a9b13).
- `Proc::Async.close-stdin` right after `.start` no longer races its worker
  (72adfc52); `.slurp` leaves a handle at its end (5e758f19); `'-'` is the
  standard stream in every spelling (452e775a); `$*IN` is one handle however
  it is reached (a59a0283).
- An error leaving a `react` is `X::React::Died` and names the react
  (f8119890).
- `--exe -O` no longer compiles a sub with a `where` or `:D`/`:U` parameter
  with the constraint dropped (6b5758a8); natively compiled code handles a
  Pair as the interpreter does (e9e11f91).
- Math::SparseMatrix::Native, Compress::Zlib, Graph and CBOR::Simple load and
  pass again (7b3bb3cf, 7fff03ca, 59a5f3e1, fcbc61d4).
- `gather` is lazy on riscv64 (d62b1a7a).
- **Raku.js: a program that ran a `start` block no longer crashes the next
  program on the same engine** with "memory access out of bounds" (19ed905f). A
  single-threaded build runs the block inline, and the block's dynamic frame
  stayed on the thread's registers after the interpreter was freed, so the
  next program's `$*` lookup read through it. Every later run on that engine
  failed. A new interpreter now starts from empty registers. v5.2.1 had it too;
  the Raku Koans gate on the new bundle found it, because the playground and
  the spreadsheet add-ins run many programs on one engine.
- `do return False unless $x if $y;` parses again (1305af21): a statement
  prefix gives the second modifier to the statement around it, as Rakudo
  does. f3b1fe01 had made it "Missing semicolon"; this release's battery scan
  found it in Pakku.

### Gates

Roast as above: three runs, each 1,425 / 1,425 files and 219,207 / 219,207
assertions, every file on v5.2.1's list still passing, and a fourth run after
1305af21 alike. The local suite is 1,365 of 1,365 (two cases skip for modules
not installed here), after its CLI section was made to start from an empty
directory: a PID that came round again had found an older run's JIT cache
(c35128d3). `run-optbench` finds the interpreter, `--exe`, `--exe -O` and
Rakudo in agreement on all nine programs; `t/aot` passes 16 of 16; the 59 C++
files changed since v5.2.1 pass the MinGW syntax check; the adopters gate is
green (iz4 21 / 21 from source and compiled; 321's known failures unchanged).

**perf-guard fails** against the v5.2.0 baseline on the call kernels, as
described under Faster: the minima of three runs are `strpass` +7.7%,
`junctionwide` +7.2%, `strscan` +6.9%, `method` +6.2%, `multimeth` +5.9%,
`attrread` and `privmeth` +5.5%. The same runs have `rats` −86%, `hash`
−65%, `objnew` −45%, `multiwhere` −34% and `fib`, `asg`, `loopsum`,
`mainnext`, `mainwhen` −2% to −4%. **The baseline stays at v5.2.0's.**
`perf-guard --record --for=v5.3.0` refused three times on noise, each time on
other kernels (`loopsum` 26.5%, then `method` 6.2%, then `asg` 9.6%), and was
not forced.

**The module battery is 44 / 59**, 48 at v5.0.1. Color, Encode and Trap each
fail one test file, and a v5.2.1 build fails them the same way, so they broke
between v5.0.1 and v5.2.1 and are not fixed in this release. YAMLish counts
as ENV now because Rakudo 2026.09 fails its suite; Raku++ passes all five
files. The battery's compile scan against v5.2.1 found the `do` regression
above; after the fix it is green: 2,741 of 2,775 module files compile, and
the other 34 fail under both binaries. Every one of the 2,769 battery modules
loads or refuses with an error, and none crashes or hangs on `use`. The
installed-binary gate passes its 13 offline checks; its DBIish run was not
made.

**The Raku Koans gate is red on three koans**, and Rakudo 2026.09 refuses the
same three solutions: `next OUTER` under an `OUTER:` label, and two
`dies-ok { f(…) }` calls that can never bind (control-flow/loop-control,
subroutines/signature, subroutines/slurpy-and-named-parameters). The course
pins v5.0.1 and moves only after its own check passes, so it stays there
until those koans change. On the Raku.js bundle the course's own check
crashed partway until 19ed905f (under Fixed); with it, only the `next OUTER`
koan fails there. The other two pass in the browser because `rk_run`, which
Raku.js and every embedder use, does not run the CLI's compile-time checks:
neither the undeclared-variable check (#32) nor the new can-never-bind check.

Not re-run for this release: the documentation-example comparison (1,006 at
v5.0.0), the ecosystem sweep (1,019 of 2,547 at v5.0.0), the slim
differential, `cpp-build-check`, the second-toolchain build and the
module-suite `--exe` battery. Rakuglaze is 2,176 of 2,176 at 97399de2.

## v5.2.1 (2026-10-03) — Cro at full scale, native module bodies in `--exe`, and `pip install rakulang`

A patch release on v5.2.0. Roast is where v5.2.0 left it: **all 1,424 files**
and **all 218,420 tests** without skip and todo (220,055 of 220,055 counting
them), one run on Roast `1f749e338`, with the same file list as v5.2.0. The local
regression suite passes all 1,240 checks. The benchmarks, the module battery
and the documentation examples were not re-run; their figures in the README
and `docs/status/` are v5.2.0's or older, as labelled.

### Python on PyPI

- **`pip install rakulang`** works: the package is on
  [PyPI](https://pypi.org/project/rakulang/), with wheels for macOS
  (universal), Linux (x86_64 and aarch64) and Windows (x64), each carrying the
  engine inside it. 5.2.0 was the first upload; this release's wheels follow
  through the same workflow.
- **The Python guide starts from `pip install`**
  ([bindings/python/README.md](bindings/python/README.md)), which is also the
  PyPI page: complete programs with their output (`eval`, `say`, state between
  calls, a `postfix:<!>` factorial, calling subs, a grammar inline and from its
  own `.raku` file, errors), and building the engine, library lookup and
  troubleshooting in a closing section for experienced users.

### Cro

Issue #119 was two bugs, and four Cro programs that check themselves
(`examples/modules/cro/use-cases/`: a JSON REST API, forms and a file upload,
middleware through server-sent events, a WebSocket chat room) found seven more
(3fa9dcaf, ed407cf3). All four pass; v5.1.0-80 passed none.

- A destructuring sub-signature binds its argument's own `.Capture`, so
  `request-body -> (:$tags, :$description)` sees the form's fields.
- `for … { when … { return } }` no longer leaves the `when` flag set to cut the
  caller's next block short.
- `Supply.map`/`.grep`/`.do` on a `supply {}` are on-demand supply blocks, not
  an eager drain.
- An enum type by its package-qualified name accepts its values in attribute
  and parameter checks.
- A `.then` callback on a pending promise runs on a worker of its own, not on
  the settler's thread.
- Two requests in flight no longer hang the client: a worker waiting in
  `await` lets other threads run.
- An async socket forgets its descriptor before EOF closes it, so writes to a
  departed client cannot reach the next connection.
- A live channel's `.Supply` reads through the channel on another thread.
- Signature smart-matching and multi scoring look inside a sub-signature, so a
  form without a required field is a 400 again, not a 500.

### `--exe`: native bodies for module routines

A compiled program used to interpret its modules, so a module-heavy program
ran no faster under `--exe` (5acb85df). Now each module routine gets a native
body when the backend can compile it; the interpreter still loads the module,
dispatches every call and binds every signature. Math::NIntegrate: 225 of 255
routines native, 1.50–1.63× faster, the same results. `RAKUPP_NO_AOT=1` keeps
modules interpreted, and `RAKUPP_AOT_VERBOSE=1` says why a routine stays
interpreted.

Comparing native bodies with interpreted ones over 49 distributions' own test
suites found about 25 places where the C++ backend gave a wrong answer in any
compiled program; each is fixed, or refused so that the program falls back to
the interpreter. Seven more script divergences are fixed or refused
(1e535cb8): `&?ROUTINE`, `callframe`, `$Pkg::var`, `-> &f` loop parameters,
writes to read-only parameters, typed and trait-carrying declarations, and
nested `enum`/`class`. `t/aot/run.raku` checks the native path itself, case by
case, and `tools/aot-battery.raku` runs module suites with and without native
bodies (97d0c260).

### Fixes

- **`make @$<seg>.join(…)`** parsed as a bare `make` followed by a stray term,
  in every mode (1e535cb8).
- **Pointer arithmetic gives an Int**: `0 + $p` and `$p + 1` on a NativeCall
  Pointer were Num, which made a compiled NativeHelpers::CStruct program write
  through address 0x4 (7afa7e62). `abs $p` and `$p.Real` give the Int address
  too (4e56e5e5).
- **Precompilation**: a write sweeps its cache bucket for orphans only when it
  adds an entry, so the first Cro start after a rebuild takes 0.31 s, not
  2.44 s (8ff2461d).
- A regression test for issue #117, `repeat … until` in a method beside a sub
  (6359946c).

### Tooling and docs

- perf-guard's six fastest kernels are sized past process startup, and its
  baseline is v5.2.0 (3bccfccb).
- The README lists Docker as an install route of its own, and INSTALL.md's
  examples build on the published image (262486a6).
- [docs/dev/plans/TODO.md](docs/dev/plans/TODO.md) is the one list of open
  work (89a268ad).

Left open: lazy `Match` access from Python is a quarter to a half slower per
field with the 5.2.0 library than with 4.0.1
([findings](docs/dev/findings/PYTHON-BINDING-PERF-2026-10-03.md)).

## v5.2.0 (2026-10-02) — integer and loop kernels, and a leaner tree-walker

Roast stands where v5.1.0 left it: **all 1,424 files** of `spectest.data` and
**all 218,420** of its tests with skip and todo left out (220,055 of 220,055
counting them as passes), on the same Roast, `1f749e338`, in three runs of three
with v5.1.0's file list.

The release is speed and memory, plus the fixes found by Rakuglaze and the
module battery.

### Faster

- **Integer kernels.** A sub whose body is closed integer arithmetic —
  parameters, integer literals, `+ - * div % %%`, comparisons, `&& || !`,
  `?? !!`, `if`/`elsif`/`else`/`unless`, `return`, calls to subs that qualify
  themselves — is compiled on its first call into int64 nodes and runs there
  (2d2f49a3). Anything it cannot answer exactly (an argument that is not a plain
  Int, int64 overflow, a zero divisor, the recursion limit) re-runs the call the
  ordinary way from the start, so results and errors are unchanged.
  `--exe` gives such subs an int64 twin in the emitted C++ (b2a63b6c).
  `RAKUPP_NO_KERNELS=1` turns both off; `RAKUPP_KERNEL_TRACE=1` names each
  decision.
- **Loop kernels.** A `for` over an integer Range, a `while`/`until` or a
  C-style `loop` whose body touches only plain Int and Str variables runs on
  int64 and string slots and writes them back at the end (68b2e991, d3c06426):
  assignment and `op=`, `++`/`--`, the integer operators, string compares and
  `~`, `if`/`unless`, nested loops, `last`/`next`, `given`/`when`, `my` locals,
  calls to sub kernels, `.chars`. A bail re-runs the whole loop generically
  before anything was written. `--exe` runs its loop lanes without `-O` too,
  with a string slot type.
- **The tree-walker's hot path** (INTERP-SPEED-PLAN rounds 1-4): a lean path for
  plain blocks and plain subs, routine bodies that decide their entry work
  once, per-node handlers for a binary operator's fast shape, Int assignment and
  `++` written into the slot in place (scalars, elements, attributes), numeric
  subtrees evaluated as machine numbers, pads for methods and for an inline
  block's `my`s (a loop with its variables inside a `given` ran 4-5× slower than
  in a sub), no scope allocated per loop iteration or branch, and multi dispatch
  that allocates nothing and caches its winner (`multimeth` −52%, `multiwhere`
  −46% in that commit).
- **Less memory.** A Value is 80 bytes, not 128 (22605246); arrays past four
  elements grow by `realloc` (59a6daf6); a hash's first entries no longer take a
  4 KB block (8aa4be66); a BigInt keeps four limbs inline (b81c74fd); rarely used
  fields moved out of objects and of the cold block (56fd5291, 69babe9f); a
  `my int @a` holds machine words, 9 bytes an element where an array of Ints
  takes 83 (1071b9e3, 6c24db2c).
- **`--cnp`** tiers up `for @array`, and its kernels take interpolated strings,
  chained comparisons, nested `for`, `my @x` and `-> @row`. On x86-64 a GOT slot
  held the value minus four, so a kernel there read every operand it loads
  through the GOT wrong. Fixed; `--cnp` runs again on macOS x86-64 and stays
  opt-in on Linux x86-64 (`RAKUPP_CNP_X86=1`) until CI runs the gate there.

Against the v5.1.0 release binary in the same sitting
([BENCHMARKS.md](docs/status/BENCHMARKS.md)), the interpreter is faster on
every kernel: `fib` −97% (392 → 14 ms), `loopsum` and `streq` −93%, `mainwhen`
−92%, `strcat` −51%, `multiwhere` −49%, `sortnums` and `hash` −33%, `rats`
−23%, the rest −9% to −22%. It now beats Rakudo 2026.09 on fifteen of
seventeen kernels (`objects` and `multiwhere` remain), and mutsu on sixteen.
Compiled, `fib` −88%, `mainwhen` −86%, `loopsum` −73%, `streq` −64%,
`multiwhere` −50%. **One kernel is slower: `objects` under `--exe`, +9%**
(185.3 → 202.7 ms, confirmed by an interleaved re-run); not yet bisected.

Peak memory, v5.1.0 → v5.2.0: a million-element array of Ints 258 → 85 MB,
200k objects with two attributes 946 → 133 MB, a 200k-key hash 101 → 74 MB.

### Behaves like Rakudo

- **A CATCH runs before the LEAVE phasers** of the blocks the error passes
  through, so it sees `temp` values and dynamics as they were when the error
  was thrown, and `.resume` gets back into the block that died (55b4f18a).
- **Rakuglaze**, the module-snippet suite: 2,049 of 2,178 passing →
  2,132 of 2,176. EVAL'd `token` bodies, top-level CATCH and
  `repeat … until`; a user class named after a built-in; role arguments and
  `::?ROLE`; redispatch from multi methods and a user `multi method new`; regex
  arrays and regexes that outlive their scope; Version construction and
  ordering; `.uniprop` with a property value; Duration arithmetic; and more.
- **Issues #102, #104-#109, #111 and #114** (99f09017): `\r\n` match offsets,
  `self!rec($k)<n>++`, `>>` inside `<?before>`, `next` in FIRST, `mkdir` on
  Windows, an aliased capture runs its action once, `$*IN.eof`, `[**]`, and an
  adverb goes to the operator on its left. **#113**: `3 ... -Inf` counts down.
  **#112**: a MAIN imported from a module runs from `--exe`.
- `-$i` on the int64 minimum promotes to a big Int; `nextcallee` in a method
  passes the invocant; a user `multi infix` over core types meets the built-in
  in dispatch instead of being skipped by the fast paths (e9ab76da).
- **Modules keep their types in their package** (#116): an unexported type no
  longer takes over a short name in GLOBAL, so Sparky's web UI renders; a
  module's hand-filled `EXPORT::DEFAULT` is imported (Sparrow6::DSL).
- A `$_` parameter is not a pad slot, so a loop inside such a routine sees its
  own topic (Cro's HTTP/2 serializer wrote the same byte for a whole length
  field); a Range binds a `Positional` or `Cool` parameter; `@c».(args)` keeps
  its shape; attribute stores and method arity errors read as Rakudo's.

### New

- **`cro run` works** (#115): `IO::Path.watch` on a directory (inotify,
  FSEvents, or a poller), live `Supply.stable`/`.delayed`/`.unique`/`.squish`,
  `Proc::Async` inside a `supply` block. examples/modules/ starts with Cro.
- **DBIish runs from an installed rakupp** (#118): the NativeHelpers shims ship
  inside the binary instead of beside a checkout, and a new gate,
  `t/installed/run.raku`, runs the binary as users get it.
- **A Docker image**, `ghcr.io/ash/rakupp`: the release archive unpacked onto
  `debian:bookworm-slim`, published for amd64 and arm64 from this tag on.
- **riscv64** builds and is tested on RISE runners, on demand.

### Fixed

- The linux-aarch64 crashes (v5.1.0 shipped no aarch64 archive): a react's
  closer raced the emit fan-out, and `ReactCtx::closed` was read unlocked. The
  test runner now reports a child killed by a signal instead of reading it as
  exit 0.
- A Channel wait in parallel mode sleeps instead of spinning on the stripe that
  its senders need (`S17-channel/stress.t` hung 1 run in 13).
- Generated `--exe` code is compiled with `-ffp-contract=off`: a fused
  multiply-add made `0.1e0 * 10e0 + -1e0` print 5.55e-17.

### Gates

Roast as above: three runs, each 1,424 / 1,424 files and 218,420 / 218,420
assertions, the union identical to v5.1.0's. The local suite is 1,212 of
1,212. perf-guard finds no kernel slower than the v5.0.0 baseline, and most far
faster: `fib` −97%, `asg` −96%, `loopsum` −95%, `mainwhen` −94%, `mainnext`
−85%, `multimeth` −61%, `multiwhere` −52%; `junctionwide` is +2%, inside the
tolerance.

**The perf baseline stays at v5.0.0's.** `perf-guard --record` refused, and
this time the box was not the reason: `fib`, `asg`, `loopsum`, `hash` and
`mainnext` now run in 5-13 ms, about 4 ms of which is process startup, so
their runs span 5-17% where the gate enforces 5%. Those kernels need more
iterations before a baseline can be recorded from them; until then the gate
has the slack shown above on them.

Not re-run for this release: the module battery (48 / 59 at v5.0.1), the
ecosystem sweep (1,019 of 2,547 at v5.0.0), the documentation-example
comparison, the slim differential, the second-toolchain build and Rakuglaze
(2,132 of 2,176 at 3cb714f6, the last commit to change it).

## v5.1.0 (2026-09-30) — every file of Roast, and a faster tree-walker

**All 1,424 files of Roast's `spectest.data` pass**, and all 218,420 of its
tests with skip and todo left out (220,055 of 220,055 counting them as passes),
on Roast `1f749e338`. That last file is Roast's doing, not the engine's: v5.0.0's
one failing test, the TTY case in `S16-io/eof.t`, was todo on macOS 14–26 by
release name, and `1f749e338` ("Fudge tests for MacOS generally") makes it todo
on every macOS. On v5.0.0's Roast, `1f521d798`, v5.1.0 gives v5.0.0's figures
exactly — 1,423 / 1,424 files, 218,421 / 218,422 — with the same file list in
three runs of three.

The rest is the first speed work toward v6, a few correctness fixes, and tools.

### Faster

- **The tree-walker does less per node.** A block does its entry and exit work
  — the CATCH search, phaser runners, sub hoisting — only when it has some
  (c23ec4a8), and a unary or binary operator decides once per node where its
  code is, instead of comparing its spelling against every other operator on
  each evaluation (60ee962b, 622b301f). Against v5.0.0, both local builds, the
  interpreter is faster on sixteen of eighteen kernels: `arrayops` −29%,
  `loopsum` −23%, `streq` −19%, `hash` −18%, `sortby` and `mainwhen` −16%,
  `strcat` −14%, `hashfill` and `rats` −11%; `fib` −2%, `objects` +1%,
  `multiwhere` +2%. The call path, where v5.0.0's cost against v4.0.1 lies, is
  not yet touched. [BENCHMARKS.md](docs/status/BENCHMARKS.md) has the table.
- **`--cnp` kernels reach real loops.** A copy-and-patch kernel may now call
  routines and methods (`@a.elems`, `.push`, user methods), index plain arrays
  and hashes (reads, stores, `op=`, `++`), compile a one-expression sub in
  place, and keep small Rats exact in registers. A loop calling a small sub
  went 0.49 s → 0.02 s; a million exact additions of 0.01, 1.18 s → 0.03 s.
  `unless` had been compiled as `if` in every kernel (da54f34f).
- **Declared natives are fast.** A `my int` / `my num` loop gets a `--cnp`
  kernel and an `--exe -O` lane, where it used to be refused and ran 15-80×
  slower than the same loop over plain variables.
- **The build takes 23 s at `-j8`, not 61.** `Interpreter.cpp` (59,375 lines)
  and `Builtins.cpp` are split into seven and eight files, with the hot
  functions kept together, and a size budget in `t/run.raku` fails when a file,
  function or core header grows past its ceiling.

### Behaves like Rakudo

- **Native `int` and `num`.** Integer arithmetic on a native int wraps at 64
  bits; a store of the other numeric kind converts, and a Rat, Complex or boxed
  number of the wrong kind is refused before the store — in the interpreter,
  `--cnp` and `--exe` alike.
- **A compound assignment is type-checked**, as `=` is: `my Int $e = 5;
  $e /= 1` dies with X::TypeCheck::Assignment and keeps 5.
- **A named placeholder (`$:x`) is a required named parameter**, not a
  positional, and placeholder arity is enforced both ways.
- **`.match(:g)` and `.comb(:match)` no longer run the subject as code.** A
  subject shaped `{ … }` was evaluated once per match, in the caller's scope.
- **Math::NIntegrate loads and its suite matches Rakudo**: a quote inside a
  character class inside a regex code block, `:0dimension`, placeholders inside
  a chained comparison, and `<Inf>` as a NumStr. A listop's angle words keep
  their Unicode spelling (`c <a−b>`).
- **`--exe` keeps a routine's signature** — parameter names, arity, return
  type — and compiles a named sub that takes its arguments as placeholders.

### New

- **`--hints`** (`RAKUPP_HINTS=1`) prints performance hints on stderr, off by
  default. The first: an exact Rat power that will build huge integers and
  come back as a Num, with `1e0` as the fix; `--lint` gains the matching
  `exact-power` rule. [HINTS.md](docs/guide/HINTS.md).
- **Release instruments**: `tools/battery-scan.raku` (every battery module
  compiled under the candidate and the last release), `tools/battery-use-smoke.raku`,
  `tools/cpp-build-check.raku`, and the opt-in race repro `t/race/evalcall.raku`.

### Gates

Roast as above, three runs on each Roast revision. The local suite is 1,167 of
1,167; its one failure on the first run was the suite itself: the interface
table check read `src/Interpreter.cpp`, which the build split had emptied of
that table, and it now reads every `Interpreter*.cpp`. perf-guard finds no
kernel slower than the v5.0.0 baseline and eight 10-27% faster (asg, loopsum,
mainnext, hash, junction, rats, mainwhen, regexloop). BENCHMARKS.md is
re-measured against **Rakudo 2026.09**, which is faster than 2026.08 on most
kernels, so several ratios against Rakudo fell while Raku++ got faster.

**The perf baseline stays at v5.0.0's.** `perf-guard --record` refused twice,
each time on one kernel whose runs spanned past the 5% tolerance (`strpass`
79.6%, one preempted run; then `junction` 6.4%), and was not forced. The
minima across the `--check` and both attempts, which is what a record would
have written, all read faster than the v5.0.0 baseline: `asg` −28%, `loopsum`
−25%, `mainnext` −21%, `hash` −20%, `junction` −17%, `rats` −15%, `mainwhen`
−14%, `regexloop` −13%, `strpass` −8%, `strscan` and `method` −7%, `attrread`
and `subcall` −7%, `junctionwide` −5%, `privmeth` −4%, `multimeth` and `fib`
−3% to −4%, `objnew` −2%, `multiwhere` −1%. Until a record lands, the gate has
that much slack on the fastest-moving kernels.

Not re-run for this release: the module battery (48 / 59 at v5.0.1), the
ecosystem sweep (1,019 of 2,547 at v5.0.0), the documentation-example
comparison, the slim differential and the second-toolchain build.

One of the three Roast runs on `1f749e338` lost `S17-promise/nonblocking-await.t`
to a SIGSEGV at test 6. It is not new: run alone 150 times each, interleaved,
v5.1.0 crashed 3 times and the v5.0.1 release binary twice. Every run that
finishes passes all 28 tests. The cause is not yet found
([ROAST.md](docs/status/ROAST.md#the-one-file-that-flaps)).

## v5.0.1 (2026-09-29) — YAMLish loads, and parses in linear time

A fix-only release, the same day as v5.0.0. Three engine faults, all reached
through YAMLish 0.1.3 and the Raku course's 2,653-line table of contents: on
v5.0.0 the first `use YAMLish` from a fresh precompilation store died, and
parsing that file did not finish in 60 s. It now takes 0.46 s a process, where
Rakudo takes 0.86 s ([BENCHMARKS.md](docs/status/BENCHMARKS.md)), and the two
produce the same data.

- **`::T:U` where no type T exists.** YAMLish declares
  `load-yaml(Str $input, ::GrammarType:U :$schema = ::Schema::Core, :%tags)`,
  and nothing declares a `GrammarType`. The smiley form is a constraint that
  captures nothing, and Rakudo accepts it with T undeclared; v4.0.1 did too.
  v5.0.0's check for parameters typed with an undeclared name refused it with
  `X::Parameter::InvalidType`, and because that check runs when a module is
  compiled, a warm precompilation store hid it and a fresh install hit it. The
  parameter is exempt now, and only that parameter: T as a later parameter's
  type is still an invalid typename, and T in the body is still undeclared, as
  in Rakudo.
- **An aliased capture is one Match.** `<alias=rule>` answers to both
  `$<alias>` and `$<rule>`, and the Match builder built it once per key: the
  rule's action fired twice, `$<alias> === $<rule>` was False, and nested
  aliases rebuilt every subtree 2^depth times. YAMLish nests them at every
  level, so a list four deep took 70 s. Both keys now hold the same Match and
  the action fires once, as in Rakudo.
- **A lookbehind over one character looks back one character.** A lookbehind
  tries the start positions within its pattern's width, and a one-character
  rule such as `<.alnum>` is one to several bytes, so `<!after <.alnum>>`
  scanned back to the start of the input every time it did not match, and a
  parse grew with the square of the input. The window is now bounded in
  characters as well as bytes. Plain regexes had the same fault:
  `m:g/<!after <.alpha>> a/` over 40,000 words took 70 s and takes 0.02 s.

Roast is unchanged: **218,421 of 218,422** tests without skip/todo and
**1,423 of 1,424** files, the same file list. Three runs gave 1,422 / 1,423 /
1,423, the short one dropping `S17-supply/supplier-preserving.t`, a known race
under load; the union equals v5.0.0's, 0 regressed and 0 gained. Local suite
1,147 → **1,150**, the new cases being `grammar-alias-built-once`,
`lookbehind-one-char-window` and `type-capture-smiley-undeclared-name`. Module
battery **48 / 59**, no verdict changed. perf-guard finds no kernel over
tolerance, the four optbench modes agree with Rakudo, the slim differential
shows no difference v5.0.0 does not also show, all 105 Raku Koans pass, and GCC
16 and the MinGW syntax check are clean. The documentation-example and
operator-divergence figures are v5.0.0's; that sweep was not re-run.

Left open, as in v4.0.1: Raku++ enforces the smiley, so `sub f(::G:U $x)`
refuses `f(42)` where Rakudo binds it without complaint.

## v5.0.0 (2026-09-29) — 100.00% of Roast

**218,421 of Roast's 218,422 tests pass** — every test in the 1,424 files of
Roast's `spectest.data` except the ones Roast itself marks skip or todo. At two
decimal places that is 100.00%. With skip and todo counted as passes, as TAP
counts them, it is 220,054 of 220,055. **1,423 of the 1,424 files pass
completely.**

| | v4.0.1 | v5.0.0 |
|---|---:|---:|
| Roast assertions without skip/todo | — | **218,421 / 218,422 (100.00%)** |
| Roast assertions, all declared | 200,843 / 219,610 (91.45%)\* | **220,054 / 220,055 (100.00%)** |
| Roast files fully passing | 656 / 1,424\* | **1,423 / 1,424** |
| Local regression suite (`t/run.raku`) | 1,021 | **1,147** |
| Module battery (vs each dist's own run under Rakudo) | 49 / 59\*\* | **48 / 59** |
| Documentation examples byte-identical on both engines | 957 | **1,006** |
| Operator divergences | 21 | **14** |
| Ecosystem distributions passing their own suites | 1,006 of 2,529\*\*\* | **1,019 of 2,547** |

\*v4.0.1 published its figures on the whole checkout of Roast commit
`b2cbe8a42`, 1,464 files: 676 of them fully passing and 200,843 of 219,610
assertions. 656 is how many of the 1,424 files listed today were in its passing
list.

\*\*v4.0.1 re-measured against Rakudo; it published 50 / 59 against Raku++
itself (see "The battery had been comparing Raku++ with itself" below). The one
distribution between the two columns is JSON::Tiny, whose failing test v4.0.1
passed without checking it.

\*\*\*v4.0.0's warm-store board; v5.0.0's is a fresh sweep of the whole index.

**The one failing test** is test 3 of `S16-io/eof.t`, which reads `.eof` on a
terminal made by `script(1)`. Roast marks it todo on macOS, listing the releases
by name (`'Sonoma' | 'Sequoia' | 'Tahoe 26'`); the machine of record runs macOS
27, so the todo does not apply there.

**Roast moved.** v5.0.0 is measured against Roast commit `1f521d798`
(2026-09-20); v4.0.1 was measured against Roast commit `b2cbe8a42`, 22 Roast
commits earlier. In between, Roast removed its `:P5` tests, taking the eleven
`S05-modifier/Perl_*.t` files out of `spectest.data`, and added
`S32-str/sprintf-a.t`: 1,434 listed files became 1,424. The file-list gate ran
against v4.0.1's list restricted to the files still listed: **0 regressed, 767
gained**. Three runs on a quiet machine gave identical lists. On a loaded one,
`S17-channel/stress.t` (marked `stress slow` in `spectest.data`, 7–12 s alone
against a 10-second ceiling) can time out with its tests passing.

For scale: Rakudo 2026.08, run through the same harness on the same machine with
Roast's own fudge applied, passes 1,414 of the same 1,424 files and 218,933 of
219,096 tests without skip/todo (99.93%).

### How it got there

249 commits since v4.0.1, most of them the Roast campaign:

- **Synopsis by synopsis.** Bursts that each took one area to its ceiling —
  S02 literals and types, S03 operators (mostly list associativity), S13, S15
  and 6.d, S19, S29, S32 — and then the long tail file by file from the
  harness's `--failed` list.
- **Three tracks on the runtime model.** Scalar containers (a variable bound to
  a second name shares one cell; containers inside lists, views that alias,
  holes); a `gather` that suspends instead of running ahead; and one role per
  parameterization, whose generic statements run once each.
- **Concurrency.** `hyper for` fans out over threads and `Promise.allof(…).then`
  waits, which completes S07; a supply block's queue is locked across threads;
  a worker waiting on a file lock no longer holds its program's exit.
- **Errors.** A `CATCH` takes its exception without a C++ throw (`catch.t` 37 s
  → 0.4 s); compile-time refusals, exception attributes and messages from
  S32-exceptions; the default constructor type-checks every declared attribute
  type (#110).
- **Semantics sheets.** Eighteen sheets of behaviour extracted from Rakudo 2026.08
  (`docs/dev/findings/semantics/`), each item with a probe and Rakudo's output;
  eight are implemented (Supply, Nil/Any, Str in part, List/Array,
  Hash/Map/Pair, IO in part, Range, Int/Num/Rat).

### Also in this release

- **Hot loops compiled while the program runs** — `--jit` (through the C++
  code generator) and `--cnp` (copy-and-patch from machine code built into the
  binary, no compiler needed). Both are off by default and marked work in
  progress; see [JIT.md](docs/guide/JIT.md).
- **The Roast harness** runs what `spectest.data` lists by default (`--all` for
  the whole checkout), reports the skip/todo-free figure and a by-synopsis
  table, lists failing files and their failing lines with `--failed`, takes
  `-j=N`, and fudges the files itself for a foreign engine such as Rakudo. The
  full list runs in about 40 seconds.
- **Windows.** The DLL exports its API, the Python wheel ships for Windows, and
  `.github/workflows/pypi.yml` publishes a release's wheels to PyPI by hand.
- **YAMLish** parses again (#100); **Raku.js** builds again and runs the
  showcases in Safari.
- **`Range.pick` and `.roll`** on an integer range of 1,024 or more elements
  could return the excluded endpoint — `(^1024).pick` answered 1024 about once
  in a thousand draws. Found by this release's gate on `S32-list/pick.t`.
  Regression test: `t/regression/range-pick-excluded-endpoint.raku`.
- **`--slim` kept the parser out of a program that calls `.AST`**, which parses
  its invocant at run time; the binary refused with `X::Feature::NotBuilt`
  where the full build ran. The scan now counts `.AST` as a use of `eval`.
  Found by this release's slim differential on `t/regression/rakuast-visit.raku`.
- **A user `infix:<×>` whose body uses `*`** recursed until the stack ran out:
  the lexer spells `×` as `*`, and the `*` in the operator's own body found the
  operator again. Found by raku.online's spec verifier.

### The battery had been comparing Raku++ with itself

Gate 6 runs each battery distribution's own test suite under Raku++ and under
Rakudo, and a distribution passes when Raku++ passes every file Rakudo does. The
runner started its reference engine as `raku` — and on the machine of record that
name has meant Raku++ since 12 September. So v4.0.0's published 50 / 59 and this
release's first run both compared Raku++ with an older Raku++, and a regression
could only show up as a difference between two Raku++ builds. The runner (in the
battery repository) now asks for `rakudo` by name.

Measured against Rakudo, the release candidate had broken eleven distributions
that v4.0.1 passes. Every one traced to this cycle's Roast work. Ten pass again,
and the eleventh, JSON::Tiny, is fixed but for one test that v4.0.1 only
appeared to pass (below). Each fault is pinned in
`t/regression/battery-regressions-v5.raku`:

- **URI** — an attribute typed by an `our subset` declared in a `unit class`
  (`has Scheme $.scheme = ''`) was refused at declaration. The check is nominal
  now, as Rakudo's is: a subset is judged by its base type, and its `where` is
  not run. HTTP::UserAgent and LWP::Simple came back with it.
- **IO::Glob, Config** — `$*SPEC ~~ IO::Spec` was False, which the new
  constructor type check (#110) turned into a refusal. The IO::Spec family now
  has its ancestry.
- **XML** — a coercion parameter refused its own target type (`Int(Str)` would
  not take `5`), and in multi dispatch took an argument that was neither target
  nor source, so `IO::Path(Str) $src` stole an IO::Handle from the candidate
  written for it.
- **Hash::Merge** — `self = …` in a Hash method was refused. On a Hash or an
  Array it is a store, as in Rakudo; on anything else it is still refused.
- **Color** — the same subset default as URI.
- **Cro::Core, Cro::HTTP** — two faults. A named subrule inside a quantified
  capture group, `( <pchars> | '/' )*`, came back as a List in each occurrence
  instead of one Match: the quantifier around the capture was counted against
  the names inside it. And a tag a module builds by hand —
  `package EXPORT::decode-percents { our &decode-percents = … }`, how Cro::Uri
  re-exports a dependency's routine — imported nothing: it had only ever worked
  because every module routine leaked into GLOBAL, which this cycle stopped.
- **JSON::Tiny** — a module loaded inside a block could no longer see the
  classes it had loaded itself (`from-json` could not find
  `JSON::Tiny::Actions`), because "what a block loads stays in it" also hid
  them from the module's own code. A class declared under `X::` stays visible
  after the block, as Rakudo installs it into CORE's shared `X` package.

The conformance gate found one more in the same family, in raku.online's own
report tool: `for %h.kv -> $k, @rows` bound `@rows` to the item container the
value came in, so a nested `for @rows` ran once, over the whole array, and the
divergence report came out empty. An `@` or `%` loop parameter binds the array
or hash itself now, as a sub's parameter does.

One JSON::Tiny test still fails, and it was never a pass: `t/01-parse.t`'s last
test is `throws-like { use JSON::Tiny; from-json '' }, X::JSON::Tiny::Invalid`.
Raku++ runs a `use` inside a closure when the closure first runs rather than at
compile time, so the type name is not yet known where the argument is evaluated.
v4.0.1 passed the file only because its `throws-like` never checked the type.

### The v5 plan

[V5-PLAN.md](docs/dev/plans/V5-PLAN.md) set five numbers for this major. The
first, Roast, is met. The error batches behind the other four — the battery
compile scan, crashes, silent wrong answers, the ecosystem clusters and the
compiled backends — did not land before this tag, and continue in v5.x.

### Performance: slower than v4.0.1 on calls and construction

The perf gate failed, and it was right. Measured against v4.0.1 built from its
tag on the same machine and run back to back with this release (`perf-guard`
kernels, best of three, ms):

| kernel | v4.0.1 | v5.0.0 | |
|---|---:|---:|---:|
| `fib` | 301.5 | 377.2 | +25% |
| `objnew` | 221.6 | 274.4 | +24% |
| `rats` | 204.4 | 244.0 | +19% |
| `regexloop` | 103.7 | 123.3 | +19% |
| `strpass` | 70.5 | 82.6 | +17% |
| `asg`, `loopsum`, `hash`, `strscan`, `multimeth`, `multiwhere` | | | +13% to +16% |
| `method`, `attrread`, `privmeth`, `mainnext` | | | +5% to +9% |
| `subcall` | 153.5 | 146.0 | −5% |
| `mainwhen` | 193.8 | 91.8 | −53% |
| `junction` | 342.9 | 123.4 | −64% |
| `junctionwide` | 676.7 | 18.5 | −97% |

Bisecting it found no single cause. The cost arrived between 22 and 27
September, inside the Roast campaign, in steps of 3 to 5 percent: a check on
every named sub call for a declared type of the same name (2a0dd09a), the
`min`/`max` and multi-aliasing work (2a92d916), and the largest Roast burst
(a151f859), among others. Two were fixed before the tag:

- **`.new` asked every class whether it does `Rational`**, walking the type's
  ancestry by name on every construction. The answer is fixed once the class is
  composed, so it is now asked once per class (`objnew` +56% → +24%).
- **Every named sub call asked three hash maps** whether a type the program
  declared shares its name. The registries only grow, so each call site now
  keeps the answer until one of them does.

The rest is recorded here rather than fixed, and v6 — the speed release —
starts from it. `tools/perf-baseline.raku` is re-recorded for v5.0.0 (every
kernel's runs within 4.1% of each other), so the next release is gated against
these numbers; its `best` column keeps the faster v4.x figures, and every
`--check` prints the gap as standing debt.

### The ecosystem, swept fresh

Every distribution in the index (2,548, of which Test::Selector stays
quarantined) was installed and tested from a store seeded only with the 478
most-depended-on modules, on the release binary: **1,019 of 2,547 pass their
own test suites.** The last fresh sweep, on 2026-09-12, gave 860 of 2,529;
v4.0.0's 1,006 was a warm-store board, a different instrument. Every verdict is
at [raku.online/modules/ecosystem](https://raku.online/modules/ecosystem/), and
the sweep is written up in
[ECOSWEEP-2026-08.md](docs/dev/findings/ECOSWEEP-2026-08.md).

## v4.0.1 (2026-09-17) — `::T:U` constrains, it does not capture

A fix-only release, hours after v4.0.0. A smiley decides which of two things a
`::` parameter is, and the difference shows up in the body rather than in the
binding:

| form | what it is | `Foo` in the body |
|---|---|---|
| `::Foo $x` | a type **capture** | the argument's type |
| `::Foo:U $x` | a type **constraint** | the outer `Foo` |

v4.0.0 took the first reading for both, so a signature that merely constrained a
parameter quietly rebound that type's name for the rest of the routine. It got
the bare capture right — that was one of the five faults the v4.0.0 gates found
and fixed — and applied it one form too wide.

The cost is not theoretical. YAMLish declares

```raku
our sub load-yaml(Str $input, ::Grammar:U :$schema = ::Schema::Core) {
    my $match = Grammar.parse($input);
```

where `Grammar` means the grammar the module itself declares — the one whose
`method parse` override attaches the actions. Captured, that call reached
`$schema`'s type instead, whose `parse` is the plain built-in: the match still
succeeded, no action method ever ran, and `.ast` came back as the document's own
source text. Every `load-yaml` died with `No such method 'concretize' for
invocant of type 'Str'` — a message naming neither the signature nor the grammar.

Found by raku.online's `sites/spec/verify.sh`, on a documentation example that
passed at v3.25.0. The shape appears in 329 files of the module battery; in 43 of
them the captured name is also used in the body, which is where it bites. Only
YAMLish is confirmed broken — the rest are candidates, not measured failures.

Roast is unchanged: **676 / 1,464** files, and the same file list byte for byte —
three runs here, 675/676/676, the one short run dropping `S15-nfg/concat-stable.t`
and nothing else, with the union identical to v4.0.0's: 0 regressed, 0 gained.
Local suite 1,020 → **1,021**, the new test being the difference.

One divergence is left standing on purpose. rakupp enforces the smiley, so
`sub f(::Foo:U $x)` refuses `f(42)` where Rakudo binds it without complaint.
v3.25.0 refused the same five cases, so it predates the type-capture work and is
not this release's business; the regression test records it rather than asserting
it.

Regression test: `t/regression/type-capture-smiley-is-constraint.raku`. It runs
unchanged on both engines, and fails on the released v4.0.0 binary.

### Also

`tools/run-roast.raku` gains `-j=N` (and `-jN`), which sets the CPU budget and
sizes the worker pool to match, the way `make -j` reads. It defaults to every
core the machine has rather than one fewer; `--cpu` and `--workers` still set the
two halves separately.

## v4.0.0 (2026-09-17) — Raku that travels

| | v3.28.0 | v4.0.0 |
|---|---:|---:|
| Roast assertions (all declared) | 200,504 / 219,555 | **200,843 / 219,610** |
| Roast files fully passing | 670 / 1,464 | **676 / 1,464** |
| Local regression suite (`t/run.raku`) | 868 | **1,020** |
| Module battery (vs each dist's own reference run) | 48 / 59 | **50 / 59** |
| Documentation examples byte-identical on both engines | 957 | **957** |
| Operator divergences | 21 | **21** |
| Ecosystem distributions passing their own suites | 989\* | **1,006** |

\*the 2026-09-15 board. Both columns are the same instrument — a **warm** store,
asking "does this pass once its dependencies are present" — but neither is a fresh
whole-ecosystem sweep, and none ran this cycle. See "What did not run" below.

The version number was reserved for this release on 2026-08-08, before any of the
code was written: `docs/dev/plans/VERSIONS.md` names v4.0.0 "Raku that travels" and
sets out three pillars. This is the tag that collects them.

### The three pillars

Each had its plan written before its code, and each is a capability rather than a
parity number — the thing the earlier majors never targeted is **Raku++ working
somewhere other than a developer's own shell**.

**1. Modules that travel.** `rakupp install` resolves the fez index, verifies
checksums, runs each distribution's own tests and writes the shared CURI store —
so getting a module no longer requires installing Rakudo and zef, and a graph
installed by rakupp loads under Rakudo. The other half is that a compiled binary
carries its modules with a *guarantee* rather than by luck: every compile mode now
reports what it embedded and, individually, what it could not and why; and
`--standalone` turns any such skip into a build refusal. That is the whole point —
before it, a module that could not be embedded was skipped **silently**, so a
binary that needed the disk at run time built without complaint.

`%?RESOURCES` was the last piece and it landed in this cycle (B3). The measurement
was worse than the plan's description of the gap: resources were not merely
unembedded, the hash was **empty in every compiled binary**, so `%?RESOURCES<x>`
answered `Any` and the program died on `No such method 'slurp' for invocant of
type 'Any'` — a message that never mentions resources — and it failed with the
distribution still sitting on disk, so this was never only a travel problem.
`--standalone` reported "embedded 1 module" and exited 0 over the top of it.
`$?DISTRIBUTION` was empty the same way and for the same reason.

The plan said to serve the payloads from memory. That was wrong, and the design
changed: `is native(%?RESOURCES<libraries/x>)` hands its value to `dlopen`, which
needs a path on a real filesystem, and `.open`, `.lines` and passing a path to a C
library all want the same. A distribution now writes its resources into one temp
directory on first use and the hash points there; the directory is removed at exit,
and a binary that never reads a resource never makes one. `say "Hello"` compiles
byte-identically.

**2. rakupp as a library.** One C API — `include/rakupp/rakupp.h` — with lifecycle,
eval, output capture and rooted handles, and thin bindings over it for **C++, Go,
JavaScript, Python, Rust and Wolfram**. The substrate turned out to be its own plan:
the native extension ABI is the harder half of an embedding API, so the two share
one value vocabulary instead of growing two.

**3. Raku grammars as a service.** The reason anyone outside this project cares
about the two pillars above. "Embed Raku in Python" is abstract; "use Raku grammars
from Python" is a capability the host language has no equivalent of — a regex
library gives you one pattern, not a composable grammar with named rules,
inheritance and longest-token dispatch. The grammar stays a `.raku` file and each
host-language class is a *generator* over that text, never a parallel path, which
is the one decision that keeps the API from owing a maintenance debt that grows
with Raku itself. `tools/grammar-smoke.raku` runs the same corpus from every host
in CI and compares bytes.

### What this cycle added — 103 commits

**The ecosystem, and an honest denominator for it.** Most of the cycle is the
module campaign: batches of real distributions run against the engine, each fault
reduced to a one-liner and fixed. The more useful result is a measurement rather
than a count. Every distribution rakupp did not pass was re-run **under Rakudo on
this machine, through our own harness**, with the engine as the only variable.
Rakudo passes 794 of them, so the ceiling here is 1,791 of 2,529 — and **738
cannot pass under any engine on this box**, for want of libgsl, fontconfig,
`/sbin/ldconfig` or a network. A pass rate quoted against the whole catalogue
charges this engine for libraries the machine does not have; the ceiling is what
it should be read against. The baseline is committed, with the work queue it
produced, classified by how we fail: 365 of them are a plain wrong value with
nothing raised, and they do not cluster.

**The JavaScript backend grew up.** `--target=js` joins `parse`, `ast`, `rakuast`
and `cpp` under one spelling, bun is the host, `use js` is a pragma rather than a
module, and there is a tutorial with the four questions it actually gets asked.
`--fallback=wasm` resolves the engine path before requiring it. Nineteen commits
touch the code generator and its runtime.

**Slangs run for real.** Eight of them: the module runs, and its tokens become the
lexer's seams rather than a table consulted afterwards.

**Three more `--lint` rules** — a string that cannot convert, a typo'd `==`, and a
branch that cannot be reached — and Pod gained verbatim margins, tables,
constructors and `pod2text`.

**Portability.** The `--bundle` stub declared `rakuppRegisterModule` with
`unsigned long`, which is `size_t` on POSIX and is not on 64-bit Windows: MSVC
could not link it and a MinGW binary found none of its modules. No POSIX gate can
see that, so the release workflow now compiles and runs a `--bundle` on both
Windows legs. The Linux floor is measured rather than assumed — a CI step reads
the glibc and libstdc++ versions the packaged binaries actually need and fails the
build when they exceed what COMPILERS.md promises.

**Async sockets.** `IO::Socket::Async::SSL` is the ecosystem's biggest dependency
blocker, and seven of its eight test files pass now:
`Rakudo::Internals.NORMALIZE_ENCODING` did not exist at all — it is the first call
in that module's character supply, so `.Supply(:enc(…))` on a TLS connection
yielded nothing while `:bin` worked; the streaming decoder drained its buffer
regardless of what was in it, turning a character split across two writes into two
replacement characters; `whenever $socket` with no `.Supply` ran its body once
with the socket as the topic; and `done` inside such a handler did nothing,
because the react stack is thread-local and the read worker never carried the
enclosing react across.

### Two regressions this release's own gate caught

Both were found by gate 1 against v3.28.0's file list, both deterministic, and both
are fixed in this release with regression cases that pass on **both** engines.

**An infinite Rat compared equal to its opposite.** A zero-denominator Rat is not
an error in Raku — `<1/0>` numifies to `Inf` — and ordering two Rats is a
cross-multiplication, `n1*d2` against `n2*d1`. When *both* denominators are zero
both sides of that are zero, so every `<`, `>`, `<=`, `>=` and `<=>` between two
such values answered Same/False: `<1/0> <=> <-1/0>` said `Same` where Rakudo says
`More`. Rakudo orders that pair by the sign of the numerator. Only the pair is
special, and the fix is deliberately that narrow: one zero denominator against an
ordinary Rat already cross-multiplies correctly, and that path must not move,
because `<0/0> <= 1` being True is the `Algorithm::KDimensionalTree` case the
equality half of this code was written for. Cost: `S03-operators/arith.t` and
`S03-operators/spaceship.t`.

**A `::T` type capture named a type and constrained nothing.** `sub f(::T, T $a)`
captures whatever arrives at the first parameter and uses that type as the
constraint on `$a`. The name bound correctly — `T.^name` answered `Int` inside the
body, which is why this went unnoticed — but the constraint never fired, because
`T` is not a declared type and the binder returns early for a type name it cannot
resolve. Roast reaches this through `.assuming`, and the priming is a red herring
worth recording: `.assuming` computes its primed parameters for **introspection
only** — `.signature` prints `:(Int $a)`, fully resolved — while the call binds the
*original* parameters with the primed values prepended. So the parameter arrives
spelled `T` on both paths, the plain direct call was equally broken, and one fix
covers both. Cost: `S06-currying/misc.t`.

### What did not run, and why this entry says so

**The whole-ecosystem sweep was not re-run this cycle.** A major is normally the
release where all of it runs, and the runbook's own instruction is to say so in
these notes rather than republish a page with a fresh timestamp over old numbers —
so: `raku.online/modules/ecosystem` continues to show the **2026-08-30** listing,
measured on v3.23.0, and a fresh sweep is scheduled after this release.

The distribution figure quoted above therefore comes from the **board** — the
merge of the last full sweep with the per-batch re-measurements since — re-measured
on the release binary. It answers "does this distribution pass once its
dependencies are present", which is a warm store, and it is not the same question
as "can a reader starting from nothing install and test this". Both numbers are
real; this is the first.

### What the denominator join found, and what each one was

The file-list gate is blind to a file that loses assertions without leaving the
list, so the join runs against the previous release's per-file numbers. Five files
were worse in all four runs — six assertions, none of them in a file that was
fully passing. Each was chased to a cause rather than recorded as a number:

- **`S16-io/eof.t` is the machine, not the engine.** Its TTY assertion is
  `todo`-shielded by a hardcoded list of macOS release *names*
  (`$*DISTRO.desc eq 'Sonoma' | 'Sequoia' | 'Tahoe 26'`), and this box changed OS
  mid-cycle. A **v3.25.0** engine reproduces the same loss on the new OS, which is
  what settles it.
- **`S14-roles/mixin-6e.t`** — fixed; see the type-object `Bool` entry above.
- **`S12-class/inheritance.t`** — fixed; a subclass of the built-in `Parameter`
  never got its own attributes bound.
- **`S14-roles/generic-subtyping.t`** loses `R2[Int] ~~ R2[Cool]`. A parameterized
  role is punned into a distinct class (`R2pun1`, `R2pun2`), so the two sides never
  compare as the same base type and the parameter conformance rule is never
  reached. Recorded rather than patched: making it work means the punned class
  carrying its role and parameter, which is a change to the type comparison rather
  than a guard on it. Rakudo is no help as an oracle here — it cannot run the file
  at all, dying at its first test on "No appropriate parametric role variant
  available for 'R1'".
- **`6.c/MISC/bug-coverage-stress.t` was passing for the wrong reason.** Before
  this cycle, `whenever $socket` with no `.Supply` ran its body **once** with the
  socket as the topic instead of tapping it, so on connect the body fired
  immediately and printed what the test wanted. Making that correct — the change
  that took `IO::Socket::Async::SSL` from nothing to seven of its eight test files
  — removed the accident and exposed the real gap underneath: a
  `supply { whenever … }` block does not deliver its taps here, which is true in
  v3.25.0 too and has nothing to do with sockets. The engine got more correct and
  the number went down, exactly as the subtest fix did at v2.0.0.

### Known, and not fixed here

**A data race in `evalCall` segfaults the process.** Call one subroutine from
several promise threads at once and rakupp dies about half the time, in a hash
lookup resolving the call target, on a pointer that fails authentication — the
signature of a read concurrent with a rehash. A nine-line repro and the full
analysis are in
[findings/EVALCALL-RACE-2026-09-17.md](docs/dev/findings/EVALCALL-RACE-2026-09-17.md).

It is not from this cycle's work and it is not new to this release: the
unmodified tree crashes 7 times in 16 on the repro, this one 4 in 8, and v3.25.0
not once in 8 — so it entered somewhere in v3.26.0…v3.28.0 or the commits since,
which is the range worth bisecting. It is recorded rather than fixed because a
data-race fix is a project and this release is about modules and embedding; it is
named here because a segfault is worse than a wrong answer and should not be
found by surprise.

It also has a practical consequence for anyone re-measuring: the crash kills a
different Roast file on each run, and a file that dies mid-run reports as a
partial with a truncated count — indistinguishable at a glance from one that
genuinely lost assertions. During these gates it landed on `S17-promise/start.t`
and read exactly like a regression from 41/44 to 0/1. That file scores 41 on
every run that does not crash. Read the union of several runs, and check the exit
status before believing a collapsed denominator.

Ten issues are open at the tag, four of them labelled `v4 (modules)` —
[#77](https://github.com/ash/rakupp/issues/77) (Red install),
[#69](https://github.com/ash/rakupp/issues/69) (Crane),
[#60](https://github.com/ash/rakupp/issues/60) (FunctionalParsers) and
[#35](https://github.com/ash/rakupp/issues/35) (zef after install). None blocks
the campaign's own criteria; each is a distribution that does not install or test
cleanly, which is the work the ecosystem batches keep eating into.

### The gates

| gate | result |
|---|---|
| 1 roast | **676 / 1,464** files, **200,843 / 219,610** declared assertions; four runs, all four identical (676 fully / 671 partial / 106 no-TAP / 11 timeout); union diff vs v3.28.0 **0 regressed, 6 gained**, and every gain checked to be the engine rather than the repaired harness |
| 1b denominator join | 5 files worse against v3.27.0 (v3.28.0 archived no `roast.txt`), all accounted for below |
| 2 local suite | 1,020 / 1,020 |
| 3 perf | baseline re-recorded (four releases stale); `multimeth` +17.2% is a documented trade |
| 4 optbench | interpreter, `--exe`, `--exe -O` and Rakudo agree on every kernel |
| 4b slim-diff | 653 identical of 689; the two reported differences are a correct slim refusal and a program that compresses its own binary |
| 5 GCC 16 | clean; 24 of 24 changed files pass the MinGW Windows syntax check, and the `--bundle` stub's mangled names are 64-bit (#80 does not reproduce) |
| 6 battery | 50 / 59 |
| 7 conformance | documentation examples 957 → 957; operator divergences 21 |

## v3.28.0 (2026-09-12) — RakuAST, a formatter, and Raku in your own language

Thirty-three commits. The headline is that **RakuAST is in, end to end** — and
that it cost the ordinary path nothing, which was the whole design argument.

| | v3.27.0 | v3.28.0 |
|---|---:|---:|
| Roast assertions (all declared) | 200,432 | **200,504** |
| Roast files fully passing | 669 / 1,464 | **670 / 1,464** |
| Local regression suite (`t/run.raku`) | 855 | **868** |
| Module battery (vs each dist's own reference run) | 48 / 59 | **48 / 59** |
| Documentation examples byte-identical on both engines | 955 | **957** |
| Operator divergences | 21 | **21** |

**RakuAST.** The 489-class hierarchy, plus all four operations over it and one
more: `.AST` builds the tree, `.DEPARSE` renders it back to Raku, `.EVAL` runs
it, `visit-children` walks it, `.rakudoc` answers a unit's documentation blocks,
and `rakupp --rakuast` prints the whole thing (with the Raku each node renders
back to in a second column).

It is a **view on demand** over rakupp's own parse rather than a second front
end. Part I of the plan measured why: RakuAST as the internal tree is ~2.3× the
nodes and ~2.1× the visits in the `fib` inner loop, and this engine walks its
tree forever. Building nothing until `.AST` is called is what keeps that cost at
zero, and the gate confirms it — **worst +2.7%, mean −1.3%** over sixteen
kernels against v3.27.0 built from source and interleaved A/B/A/B.

Against Rakudo's own trees, over the raku-corpus programs both engines can tree,
the view carries **72.9%** of the nodes. `rakupp --rakuast` prints ours,
`tools/rakuast-oracle-dump.raku` prints Rakudo's, and the comparison is a
`diff` — the largest gap left is the `Regex::*` subtree.

Four things measurement said **not** to build are recorded in the plan rather
than left as open work: `@*LINEAGE` is maintained by the walker and not by the
engine (Rakudo does not set it inside `visit-children` either); `.parent` is
public API upstream that answers `Nil` for every tree a program can actually
obtain, and a stored parent link on refcounted nodes would be a cycle and a
leak; a RakuAST node is a **graph**, not a tree, so walking node-valued
attributes drags the whole graph in; and the plan's own two-position test does
not separate syntax from compiler state.

**`use L10N::XX;` — the program itself, written in the language.** Eleven
installed languages run: German, Japanese, Afrikaans, Welsh, Esperanto, French,
Hungarian, Italian, Dutch, Portuguese, Chinese. Upstream this is a *slang*,
mixed into `$*LANG` from `sub EXPORT` while the importing file is still being
parsed; this engine has no grammar object to mix into. But an L10N slang is not
a grammar change — it is a table of keyword spellings, and our lexer hands every
keyword to the parser as a plain identifier, so the whole thing is a rewrite of
the token stream between the Lexer and the Parser, off the same table `.AST($lang)`
already read. Rakudo 2026.08 needs `RAKUDO_RAKUAST=1` for these modules and this
engine needs no flag. Two differences are documented rather than hidden: the
rewrite is whole-unit where upstream is lexical, and a declarator that changes
how the LEXER SCANS what follows it (`token`, `rule`) cannot be reached by a
rewrite of the tokens. There is a FAQ article, with every snippet run on both
engines.

**`rakupp --fmt`.** A source formatter with gofmt's promise: zero configuration,
run it on every save without reading its output. Whitespace only — Raku's
whitespace is semantically significant, so it rewrites the space *between*
classified spans and never the bytes inside one — and three gates run before a
byte is written: the input must parse, the result must be the same program, and
formatting it again must change nothing. `-i` / `-i.bak` rewrite in place,
`--check` names files that would change, `--diff` shows what.

The wide sweep is what shaped the rules: **1 gate refusal in 757 repo files, 0
in 954 raku-corpus programs, 10 in 723 installed ecosystem modules** — all one
recorded family (a multi-line `/.../` is not one span, so indentation reaches
inside it and the gate refuses, correctly). Live fire: 703 files formatted in
place, 158 rewritten, the suite still 868/868, tree restored.

**`rakupp upgrade` was broken for everyone who did not happen to have
`Digest::SHA256::Native` installed**, and this release fixes it. The tool's own
comment says the checksum is "the ENGINE's own SHA-256, so nothing beyond curl
and tar has to exist on the box" — and then `use`d an **ecosystem
distribution** by that name rather than `Digest::Native`, which is one of the
names the engine answers itself. On a machine that has the distribution it
works; everywhere else `rakupp upgrade` died with `Could not find
Digest::SHA256::Native` before doing anything, `--check` included. A
self-contained updater that requires a module to be installed first is not
self-contained. CI had been red on this since the installer batch landed, on all
three platforms, and it never reproduced locally because this machine has the
distribution.

### The two regressions this release inherits, both re-measured and both unmoved

Neither is fixed, and both are named here rather than discovered later:

* **`OO::Monitors` no longer excludes** ([#78](https://github.com/ash/rakupp/issues/78)).
  The battery reproduces v3.27.0 exactly — 3/5 where Rakudo gives 5/5.
* **The call path is still v3.27.0's** ([#79](https://github.com/ash/rakupp/issues/79)).
  Head to head against v3.27.0: `fib` −0.4%, `subcall` −0.7%, `strpass` −1.4%.
  This release neither fixed the ~10% v3.27.0 lost against v3.26.0 nor added to it.

### Gates

Roast revision `b2cbe8a42` — the same one v3.27.0 was measured at, so the list
diff is a pure engine comparison. The three runs were made at
`v3.27.0-33-g8f86880`, before the version bump.

| gate | |
|---|---|
| 1 Roast ×3 | 670 / 670 / 669 fully passing; union **identical** to v3.27.0's — 0 regressed, 0 gained |
| 1b denominator join | nothing worse in all three runs, against v3.27.0 built from the tag |
| 2 local suite | 868 / 868 |
| 3 perf | worst +2.7%, mean −1.3% vs v3.27.0, interleaved |
| 4 optbench | interpreter, `--exe`, `--exe -O` and Rakudo agree |
| 4b slim-diff | 532 identical of 563 |
| 5 GCC 16 | clean |
| 6 battery | **48 / 59**, the same four DIFFs already recorded |
| 7 conformance | documentation examples 955 → **957** byte-identical on both engines; operator divergences **21**, unchanged |

**The denominator join needed a control built from the tag**, because v3.27.0
kept no per-file `roast.txt` — and that join is the only check that sees a file
quietly losing assertions without leaving the pass list. Two files lost a single
assertion, each in one run of three: `S32-list/pick.t` (the kernel is `pick`)
and `S17-supply/syntax.t` (concurrency), both with the denominator intact.

**The perf baseline refused re-recording for a fourth release**, and this time
the control proves the red is not ours: `--check` came back INCONCLUSIVE on
*both* binaries, with a worst spread of 24.2% on HEAD and **28.2% on v3.27.0**
against a gate that fires at 5%, going over on different kernels for each. A red
that names different kernels on each binary is ambient interference. Even with
the desktop quiet the cleanest sweep spread 3.8%, against the ~1.7% a record
needs.

## v3.27.0 (2026-09-11) — Windows becomes a platform, and the code other people wrote

Seventy-four commits over two days, and they divide cleanly. Thirteen are
Windows, which until now was a build target rather than a platform anyone could
use. Most of the rest came from running code nobody here had run before —
lizmat's App::Rak chain, Red's ORM, Sparrow6, fez, Terminal::Table — and fixing
what it stopped on.

**This release ships two known regressions, both found by the gates, both named
below.** They are documented rather than fixed because the release was cut
deliberately with them in it:
[#78](https://github.com/ash/rakupp/issues/78) (`OO::Monitors` no longer
excludes) and [#79](https://github.com/ash/rakupp/issues/79) (the call path, and
the stale baseline that hid it).

| | v3.26.0 | v3.27.0 |
|---|---:|---:|
| Roast assertions (all declared) | 200,220 | **200,432** |
| Roast files fully passing | 661 / 1,464 | **669 / 1,464** |
| Local regression suite (`t/run.raku`) | 798 | **855** |
| Module battery (vs each dist's own reference run) | 49 / 59 | **48 / 59** |
| Documentation examples byte-identical on both engines | 956 | **955** |
| Operator divergences | 21 | **21** |
| Of the ecosystem's 2,530 distributions, passing their own suites | 824 | 824 (carried forward) |
| `say "Hello"` compiled with `--exe` | 10,143,928 B | **10,294,936 B** |
| …compiled with `--exe --slim` | 6,845,704 B | **6,963,352 B** |

Roast is the repeating profile of four runs (669 / 669 / 668 / 670) on
`v3.26.0-74-ga7a3721` against Roast `b2cbe8a42` — the same revision v3.26.0
measured, so the file-list diff is an engine comparison and nothing else. Runs 1
and 2 produced byte-identical file lists. The union of the four gains **nine**
files against v3.26.0's union (663 → 670) and loses two; both losses are
explained below and neither is an engine regression.

### The two regressions this release ships

**`OO::Monitors` no longer excludes** ([#78](https://github.com/ash/rakupp/issues/78)). The battery fell 49 → 48 on one dist, and
it is the one whose entire purpose is mutual exclusion: four threads incrementing
a monitor's attribute 1,000 times each yield **3,931 instead of 4,000**. It fails
6 runs of 6 here and passes 6 of 6 on v3.26.0, so it is not a flaky race — it is
deterministic lost updates, which is the worst shape a concurrency bug can take
because nothing throws and the number is merely wrong.

Bisected to **`7f09744`** — "A module can supply its own package declarator, and
the metaobject behind it" — with a deterministic test and a rebuild at every
step. The irony is exact: that commit added `EXPORTHOW::DECLARE` support so Red's
`model` would work, and it broke the other module built on the same mechanism,
`monitor`. `MetamodelX::MonitorHOW` wraps every method it adds to take a lock;
through the new declarator path that wrapping does not take effect.

**The call path is ~10% slower than v3.26.0, and the gate could not see it**
([#79](https://github.com/ash/rakupp/issues/79)).
Measured four times against v3.26.0's source built locally with identical cmake
configuration and the same Clang 17:

| kernel | v3.26.0 | v3.27.0 | delta |
|---|---:|---:|---:|
| `objnew` | 386.5 | 246.8 | **−36.1%** |
| `fib` | 302.3 | 332.8 | **+10.1%** (+11.6% on a second run) |
| `subcall` | 155.1 | 163.7 | **+5.5%** (+7.6%) |
| `strpass` | 67.8 | 71.8 | **+5.9%** (+4.7%) |

`objnew`'s −36% is `720a311` landing as designed. The call-path cluster is real
and reproducible, and **the cause is not located**: a first bisect named a commit
that an interleaved re-measurement then refuted — single-shot timings on this box
drift more than the per-commit effect — and code layout is ruled out, because
displacing 107 lines of never-called code at the same point in the same
translation unit moves `fib` by 0.4%, not 6.5%.

The part worth keeping is why gate 3 stayed green through all of it. Against the
standing baseline `fib` reads **−1.6%**, comfortably inside tolerance, while
against the release it actually replaces it is +10%. The baseline is v3.24.0's,
recorded 2026-09-01, and it had drifted far enough to absorb the whole
regression. This is the blind spot RELEASING.md has warned about since v3.0.1 —
*"the 'no regression since last release' claim quietly stops meaning that"* —
observed doing exactly that for the first time.

**The baseline was not re-recorded, for the third release running.**
`--record --for=v3.27.0` was attempted three times on an idle box and refused its
own noise check every time, naming a different kernel each run: `rats` 19.7% and
`multimeth` 5.8%, then `strpass` 35.9% and `method` 21.8%, then `mainwhen` 10.2%.
It was **not forced** — a forced baseline has been measured to red-line against
the very build it was recorded from, which is worse than an old one honestly
labelled. The A/B table above is what a record would have written.

### The two files the list gate lost, and why they are not regressions

Both were files that had been **dying early while every assertion they emitted
passed**, which the harness scores as a full pass on a tiny denominator. This is
the inverse of the case COUNTING.md works through, and the gate reads green
either way.

- **`S32-str/indices.t`** was `[PASS] 3/3` and is `[part] 14/18`. It died at line
  11 on `Undefined routine 'indices'` — there was no `indices` *sub*, only the
  method. The sub exists now, so the file runs fifteen more tests and fails four.
  Verified against the released v3.26.0 artifact rather than inferred: the
  `indices` implementation is byte-identical between the two tags.
- **`S11-modules/rakulib.t`** was `[PASS] 1/1` and is `[part] 0/1`. Its single
  assertion runs a one-liner through `is_run` expecting empty output and a
  non-zero exit; v3.26.0 could not *parse* that one-liner — nested braces inside
  `q{…}` — so `===SORRY!===` satisfied both conditions and it passed for the
  wrong reason.

Two real divergences sit behind those, both pre-existing and both left open:
`indices` ignores an empty needle and will not coerce Cool (`"foo".indices("")`
answers `()` where Rakudo answers `(0,1,2,3)`; `422.indices(2)` throws), and an
empty `RAKULIB` still finds a module in the current directory where Rakudo
refuses.

### Windows

`$*DISTRO.is-win` was a hard-coded **False**, on every host. Rakudo defines it as
the distro name being one of mswin32/mingw/msys/cygwin, and this engine answered
"windows", a name of its own invention, so the rule could never fire. The reach
went well past user modules: `tools/install.raku`, `t/run.raku`,
`tools/perf-guard.raku` and `tools/lib/Gate.rakumod` all believed they were on
POSIX. `path-sep` said `:` there and `$*VM.config<osname>` said `win32` where
MoarVM says `MSWin32`.

The blind FFI path — the one Windows always takes, since it ships no libffi —
held **eight** integer arguments where `CreateWindowExW` takes twelve and
`CreateFontW` fourteen; it is sixteen now. It also passed every value as C
`long`, 32 bits under LLP64, so a real `HMODULE` (`0x00007ff888990000`) reached
its caller as `-2003238912` and `GetProcAddress` then found nothing in it.
Argument slots, `is rw` slots, the return register and the callback trampolines
are all machine words now, and `nativecast(Pointer, &some-sub)` — which answered
a Pointer to address 0 — says where a callback does become a C function pointer.

Around that: eight places read `HOME`, which Windows does not set; `$*TMPDIR` was
`/tmp`; `.absolute` prepended the current directory to paths that already were
absolute, so nothing installed; Windows has `curl` and `tar` but no `shasum`,
`sha1sum` or `openssl`; four POSIX-isms kept `t/run.raku` off the platform; the
REPL printed its own colour codes to the console; and `Interpreter.cpp` had grown
past MSVC's section limit with `/bigobj` never set.

**Windows gets an installer** — a one-liner and an Inno Setup wizard, both
CI-gated, both asking whether to install the `raku` alias. PATH is read and
written through `HKCU\Environment` directly, keeping the value's `REG_EXPAND_SZ`
kind, because `[Environment]::GetEnvironmentVariable(…,'User')` expands
`%USERPROFILE%`-style entries and writing that back bakes today's expansion into
the machine for good.

### The code other people wrote

**`rakupp install App::Rak` reaches Needle::Compile.** Sixteen of its eighteen
dists install and `rak` runs. Every dist's own suite ran under rakupp first, in
dependency order, and this is what those suites found.

**Red asks for a language, not a library.** Red does not write `class`; it writes
`model`, through `my package EXPORTHOW { package DECLARE { constant model = … } }`.
That declarator works now, metaobject and all — at the cost named above. Getting
far enough to find it meant fixing ten separate spellings the engine refused or
misread.

**Object construction was wrong twice, the second time because of the first.**
`fez login` reported failure on a login that had succeeded (#72): only the
most-derived `BUILD` ran, so a parent never initialised its own state. The fix
made `BUILDALL` walk the MRO — and rakupp keeps a composed role in the composing
class's *parent slots*, so every role then took a turn of its own and a class ran
the `TWEAK` it had overridden (#75, ten of Sparrow6's 160 CI tests). Composition
flattens; the walk knows the difference now.

**Every `X::` exception was its own root.** Of the 383 ancestry and role relations
Rakudo declares across its `X::` tree, this engine answered none — `.^mro` on any
of them gave `Any, Mu`, without even itself or `Exception` in it — so
`when X::TypeCheck` never fired and a handler written for a family caught nothing.
`src/exception_ancestry_gen.cpp` is that hierarchy, generated from a live walk of
Rakudo's own tree.

**A private attribute is per-class.** `class C is P { method m { @!l.push: 'x' } }`
compiled here and resolved to the parent's storage; Rakudo refuses it. The
direction is what bites: source written against rakupp failed to compile on
Rakudo, and a mistyped `$!x` in a subclass bound quietly to an ancestor's
attribute of that name instead of being reported.

**`MAIN`'s own value was never sunk**, so a program ending in `run @cmd` exited 0
on a failed command (#73, sparrowdo). It regressed *because* it was fixed: up to
v3.25.0 the last statement of any sub was sunk.

### Deliberately not done

**Slangs are planned, not emulated.** Text::CSV is written in one and eight dists
wait behind it. Native emulation was considered and rejected; the plan names nine
seams and 28 distributions, and RakuAST is not the blocker.

**A UUID distribution is specified, not written** — every RFC 9562 version from
one pure-Raku module, with the native question settled by measurement.

### The gates

Every gate ran one at a time, which is the rule.

- **Roast** — 669 fully passing, four runs, union 663 → 670.
- **Local suite 855 of 855**, up from 798.
- **optbench**: the interpreter, `--exe`, `--exe -O` and Rakudo produce identical
  output on all nine kernels.
- **Slim**: the negative suite passes and the differential is **519 identical of
  550** programs (23 do not compile, 7 nondeterministic, 1 timed out). `--slim`
  hello is 6,963,352 B against the 7.25 MB budget; both binaries grew ~1.6%, and
  the cut-list refresh owed since v3.26.0 is still owed.
- **GCC 16** builds clean.
- **Windows syntax check**: all seventeen changed `src/*.cpp` files pass
  `x86_64-w64-mingw32-g++ -fsyntax-only -D_WIN32`. RELEASING.md's documented form
  of that command was missing `-DRAKUPP_VERSION`, which manufactures a compiler
  error in `src/Repl.cpp` having nothing to do with Windows; fixed in the runbook.
- **Battery 48 of 59** — one regression, `OO::Monitors`, above. `Cro::HTTP`
  (2/29), `AttrX::Mooish` (1/35) and `NativeHelpers::Blob` (3/4) remain DIFF and
  are not new.
- **Conformance** — 955 documentation examples byte-identical (−1, inside the
  documented ±5 flap band) and 21 operator divergences in 4 clusters, unchanged.
- **Performance** — the open question above.

The ecosystem figure is **carried forward, not measured**: the 824 comes from the
2026-09-05 sweep. No whole-ecosystem sweep ran this cycle.

## v3.26.0 (2026-09-08) — the Grand Review, and what the gates found after it

Three phases of review — the whole of `src/`, then every user-facing document,
then the Internals book — and 118 commits, most of them naming a rule the engine
had stopped keeping. The source phase alone moved Roast 649 → 660 fully passing
across 21 gated batches; the docs phase closed 204 findings over ~16,000 lines
and spun off three engine bugs it would have been easier to write down as
limitations; the book phase found that `docs/book` and `docs/internals` were
frequently the *same document*, and eight internals pages are now stubs pointing
at the chapters that absorbed them.

Between the review and this release the release gates found four more faults,
three of them fixed here. That is the part worth reading: the review improved the
engine, and the gates then caught what the review's own runs did not.

| | v3.25.0 | v3.26.0 |
|---|---:|---:|
| Roast assertions (all declared) | 199,980 | **200,220** |
| Roast files fully passing | 651 / 1,464 | **661 / 1,464** |
| Local regression suite (`t/run.raku`) | 637 | **798** |
| Module battery (vs each dist's own reference run) | 50 / 59 | **49 / 59** |
| Documentation examples byte-identical on both engines | 953 | **956** |
| Operator divergences | 23 | **21** |
| Of the ecosystem's 2,530 distributions, passing their own suites | 746 | 824 (carried forward) |
| `say "Hello"` compiled with `--exe` | 9,753,480 B | **10,143,928 B** |
| …compiled with `--exe --slim` | 6,455,800 B | **6,845,704 B** |

Roast is the conservative reading of four runs (661 / 661 / 662 / 662) on
`v3.25.0-118-gf05584b` against Roast `b2cbe8a42` — the same revision v3.25.0
measured, so the file-list diff is an engine comparison and nothing else. The
union of the four gains **13 files** against v3.25.0's union and loses one,
`S17-scheduler/basic.t`, which is a timeout artifact rather than a change: it
passes 34/34 in 0.02 s standalone, and under an S17-only run at the same worker
count the current binary and the pre-review binary give identical results (46 of
99 fully passing, the same six timeouts). It sits close enough to the 10-second
cap that the full 1,464-file suite tips it over; it passed one run in three
before these fixes and none in four after, with no measurable difference between
the binaries.

These runs used `--workers=2` where v3.25.0 used `--workers=4`. Less contention
strengthens the *regression* direction — a file that fails with more headroom is
really failing — and weakens the *gains* direction, since some of the 13 may be
files that only ever wanted a quieter box. The worker count is recorded in the
`.meta` sidecar beside the archived list for exactly this reason.

### What the gates found that the review did not

Gate 1 formally passed on the file list and was wrong to. The per-file
**denominator** join — comparing what each file emitted, not just which files
fully passed — found four faults behind a green gate, because a file that dies
early leaves both lists and a file that merely loses assertions never enters
them.

- **`qw:v[…]` had stopped allomorphing.** Issue #69 correctly stopped the
  q-family from allomorphing (`qw<8 9 10>` was handing Crane's `in` Ints where
  Rakudo hands it Strs, so a step read as a positional index and built a
  10-element Array instead of nesting three hash keys). That is right for every
  *implicit* spelling and wrong for the one explicit one: Rakudo honours
  `:v`/`:val`. The form travelled lexer → parser as `"qw"`/`"qww"`/`"qqw"`/`"qqww"`,
  naming the split and the interpolation with nowhere to record an adverb, so
  `:v` was dropped in transit. `S02-literals/allomorphic.t` went 87 → **108** of
  119 — better than the 98 it had *before* the review, because the broken adverb
  had been masking work that had already landed.
- **The IO path methods answered for invocants that are not paths.** `contents`,
  `dir`, `is-absolute`, `is-relative`, `basename` and `extension` read the
  invocant as a path string, and an undefined one satisfied that as `""`: so
  `Any.basename` was `"/"`, `Any.is-absolute` was `False`, and `Any.contents`
  **listed the current directory**. Rakudo has none of the six on `Any`. This was
  invisible until #62 made an unlistable path an honest `X::IO::Dir`; the empty
  path then started throwing, and four Roast files that had been walking past a
  hole died mid-run. They still die, on `X::Method::NotFound` now — their root
  cause is that rakupp merges consecutive indented Pod blocks into one
  `Pod::Block::Code` where Rakudo makes three, which is **not** fixed here and is
  the honest reason those ~40 assertions are gone. `Nil` still absorbs, as `.IO`
  does; a *defined* `Str` is left alone, which is a separate divergence.

Gate 6, the distribution battery, went 50 → 47 and is the reason this release is
49 rather than 50. All three dists broke in the 55 commits between the v3.25.0
tag and the review — none came from the review itself; each fails identically on
the commit before it. Two are fixed:

- **Test::Output** (2/2 → 0/2) builds its export list from
  `UNIT::{"&$_"}:exists`. Only `MY::` and `LEXICAL::` ever reached the
  pseudo-package adverb branch, and only for `:exists`, so `UNIT::` fell out of
  it and the adverb was read as a routine call — *"Undefined routine 'exists'"* —
  while the same thing in an `if` condition or inside parens was an outright
  parse error. `UNIT::` now answers, and so does `:p`.
- **File::Temp** (3/3 → 1/3) does `given self.path { $_.unlink }` in
  `AutoUnlink::DESTROY`. An `IO::Handle`'s `.path` is an **IO::Path** — the `Str`
  is what `IO::Path`'s own `.path` answers, one level down — and we returned the
  stored string, so every `IO::Path` method on it was a missing method. There
  were two copies of that arm and the earlier shadowed the later, so patching the
  one that reads like the implementation changed nothing.

**Cro::HTTP** (4/29 → 2/29) is not fixed, and the release ships with it. All four
failing rows are DATA frames — the only frame type that consumes the HTTP/2
flow-control window — and all four end at the suite's five-second `flunk` rather
than at a wrong value. Instrumenting a copy of Cro's own library puts it on one
statement: in `send-message`, the `await` on the promise handed to
`remote-window-change` never resolves when the serializer's supply was set up off
the main thread. Everything up to that point behaves identically in the working
and failing cases. Six attempts to reduce it to a synthetic supply/whenever/await
case all pass, so it needs Cro's real pipeline to reproduce; the diagnosis and
the dead ends are recorded rather than guessed at.

### The gates themselves

Every gate ran one at a time, which is now the rule rather than a preference:
Roast, the slim differential and the battery all spawn per-file children under
wall-clock caps, and at v3.25.0 running them together produced a Digest verdict
that could not be reproduced afterwards.

- **Local suite 798 of 798**, up from 637 — the review's own regression files
  plus three added here.
- **optbench**: the interpreter, `--exe`, `--exe -O` and Rakudo produce identical
  output on all nine kernels.
- **Slim**: the negative suite passes and the differential is **465 identical of
  492** programs. `--slim`'s cut list has not been revisited across a release that
  added a JavaScript back end and Data::Native, and both binaries grew ~390 KB;
  a refresh round is owed.
- **GCC 16** builds clean.
- **Performance: no regression, and the gate's red was interference.** `--check`
  reported `hash` +8.1%, and the reading could not support it: the worst kernel's
  own runs spanned 15.7% against a ~1.7% quiet-machine floor, with a browser
  process holding 136% of a core. Run against a binary built *before* the review,
  same box, same session, the gate failed too — on a *different* kernel
  (`loopsum` +6.7%). A red that names a different kernel on each binary is
  ambient interference, not a code change.

  Settled by measurement rather than argument. Four further full runs on a quiet
  box (daemon noise 0%, load ~1.8–2.1) put the per-kernel minima within 5% of
  each other on 12 of 16 kernels, and against the standing baseline **12 of the
  14 gated kernels are faster**: `multimeth` **−20.1%**, `strscan` **−19.9%**,
  `fib` **−15.2%**, `privmeth` **−14.2%**, `subcall` −11.1%, `method` and
  `attrread` −9.8%, `objnew` −9.3%. Only `asg` (+2.5%) and `loopsum` (+2.7%) are
  slower, both well inside tolerance. **`hash` — the kernel that failed the gate —
  is −0.6%.**

  **The baseline is still v3.24.0's, un-re-recorded for a third release, and this
  time the refusal is documented rather than inferred.** `--record --for=v3.26.0`
  was attempted five times: once refused because the binary was `-modified` (a
  baseline naming no commit could never be re-measured), then four times on its
  own noise check — `attrread` 34.6%, then `loopsum` 5.4%, then `mainnext` 5.6%,
  then `hash` 5.1%, a different kernel every run with the daemons idle. Three of
  those four missed by half a point: with sixteen kernels each needing to land
  inside 5%, and a per-kernel floor of ~1.7% plus occasional preemption, this box
  does not offer a window where all sixteen do so at once while the desktop app
  it is being driven from is running. It was **not forced** — forcing here has
  been measured to produce a baseline that then red-lines against the very build
  it was recorded from, which is worse than an old baseline honestly labelled.
  The numbers above are what a record would have written.

The ecosystem figure is **carried forward, not measured** — the 824 comes from
the 2026-09-05 sweep, after v3.25.0 shipped. No whole-ecosystem sweep ran this
cycle.

## v3.25.0 (2026-09-03) — the roots under the top hundred

v3.24.0 followed what other people's code asked for. This release keeps the
same source of work and changes how it is read: not one distribution at a time
but the hundred most depended-on dists **and the 69 underneath them**, measured
as one battery and worked by *cause* — because a top-100 dist does not go green
until everything it installs does, and because one engine fault usually sits
under several rows. Two days, 51 commits, and almost every one of them names the
dist that found it and the general rule it restores.

| | v3.24.0 | v3.25.0 |
|---|---:|---:|
| Roast assertions (all declared) | 199,846 | **199,980** |
| Roast files fully passing | 646 / 1,464 | **651 / 1,464** |
| Local regression suite (`t/run.raku`) | 609 | **637** |
| Module battery (vs each dist's own reference run) | 50 / 59 | 50 / 59 |
| Top-100 battery, own suite / end to end / whole closure | 62 / 58 / 95 | **67 / 60 / 103** |
| Documentation examples byte-identical on both engines | 953 | 953 |
| Of the ecosystem's 2,526 distributions, passing their own suites | 746 | 746 (carried forward) |
| `say "Hello"` compiled with `--exe` | 9,567,336 B | **9,753,480 B** |
| …compiled with `--exe --slim` | 6,286,248 B | **6,455,800 B** |

Roast is the repeating profile of three runs (651 / 651 / 650) on
`v3.24.0-51-g4d873a8` against Roast `b2cbe8a42` — the same revision v3.24.0
measured, so the file-list diff is an engine comparison and nothing else. **No
file regressed**: the union of the three, diffed against v3.24.0's union, is
empty in that direction and gains four — `S04-statements/loop.t`,
`S09-typed-arrays/native-decl.t`, `integration/advent2012-day03.t`, and
`S15-nfg/concat-stable.t`, which [COUNTING.md](docs/status/COUNTING.md) lists
among the files that only came back under a 30-second budget; it now finishes
inside the 10-second one in all three runs. The one file that moved between
runs (`S03-operators/scalar-assign.t`) was `[TIME]` in the run that lost it and
passes in the other two.

The ecosystem figure is **carried forward, not measured**: no whole-ecosystem
sweep ran this cycle. The top-100 battery is what ran instead, and the next
section says what it found.

Every gate ran on that commit: the local suite 637 of 637, optbench with all
nine kernels agreeing across the interpreter, `--exe`, `--exe -O` and Rakudo,
the slim differential 407 identical of 437 programs with none timed out, the
slim negative suite, a GCC 16 build, the battery (below), and the conformance
sweep — 953 documentation examples byte-identical and 23 operator divergences,
both unchanged from v3.24.0.

### The top-100 and its closure: 62 → 67 own suite, 58 → 60 end to end, 95 → 103 of 169

[ECOSYSTEM-TOP100.md](docs/dev/ecosystem/ECOSYSTEM-TOP100.md) extends the
top-50 ranking to 100 and adds the part the top-50 never had — the transitive
dependency closure, 169 dists — with a battery that installs from an empty store
and runs every dependency's own suite on the way. Nine dependency-layer dists
each block two or more of the hundred and were invisible from the ranking
alone.

The 2026-09-01 re-check named 24 engine-side roots under the non-passing rows.
They were worked one at a time, each reproduced against Rakudo 2026.08 before it
was touched, and the whole 169 were re-run on 2026-09-03 at `v3.24.0-43`
([the refresh](docs/dev/ecosystem/ECOSYSTEM-TOP100.md#the-2026-09-03-refresh-at-v3240-43-g8a3ca15),
raw verdicts in
[top100-battery-2026-09-03.tsv](docs/dev/ecosystem/top100-battery-2026-09-03.tsv)).
Eight rows moved to pass and none moved off it: Log::Async, Pod::Load,
Text::MiscUtils, Compress::Zlib, Color::Names, Font::AFM, Text::SubParsers,
User::Language. Four more went green after that measurement and are not in its
table — Text::Markdown and LLM::DWIM (two parser tolerances), HTTP::Parser (a
non-captured rule's children keep their `.made`) and Prompt (selective export
tags) — plus Method::Also, Text::CodeProcessing, Mathematica::Serializer and
JSON::Native from the issue and installer work below.

**A refresh is for the rows that broke, not the ones that passed.** Two dists
that pass in the pinned table failed under HEAD, and a third failed one run in
three:

- **URI** (#8, nine dists behind it) — `.port = Nil` on `has Port $.port is rw`
  over `subset Port of UInt` type-checked the Nil. Assigning `Nil` *resets* a
  container to its default, which rakupp did for `$x = Nil`, `@a[0] = Nil` and
  `$!attr = Nil` but not through an accessor; a reset is not an assignment, so
  neither the declared type nor a `where` clause is asked about it.
- **Config** (#50) — `use Log` died "Could not find Logger::NDC" because the
  installer had installed the dist Logger 0.4.0 to satisfy `Log`: that
  version's META misnames its modules `Log`, `Log::NDC`, and candidates were
  ordered by version alone. A dist *named* for what was asked now outranks one
  that merely lists the module in `provides`.
- **Log::Async** (#31) — `t/14-frame` failed 7 runs in 20. The line of the
  statement now executing was one process-wide slot (a `thread_local` costs a
  TLV lookup per statement, measured +6% on `loopsum`), so once a worker existed
  two threads wrote it and `callframe(1)` on the mainline could read the logging
  worker's line. Creating a worker latches the line per-thread for the rest of
  the run, so only programs that spawn threads pay. 0 in 30 after.

Log::Async had also been the battery's one `timeout` that was really a hang: its
END phaser starts a worker to close a Supply and waits on it, and rakupp drained
its workers *before* running END phasers. END now runs with the pool alive, as
Rakudo's does.

**The fixes, by the law each restores.** Grouped by kind rather than by dist,
since that is how they were found:

- *Grammars and regexes.* An interpolated assertion `<name=$pattern>` is a
  **call**, not a spliced group — the callee matches in its own capture frame
  and its captures do not renumber the host's ([#54], and Sparrow6's whole
  check engine is written on that spelling). `$<a>=( … )` is a capture scope and
  `$<a>=[ … ]` is not. A `my regex R {…}` handed to `.subst`/`.split`/`.comb`
  arrives as the Callable `&R` and is now found. A rule reached through a
  non-capturing `<.rule>` call keeps its children's `.made` on the success
  replay, keyed by name as well as span so a same-span sibling cannot inherit
  it. A proto used as the parse entry point (`.parse(:rule<x>)`) fires its
  action once. An escaped punctuation character that *starts* a range in a
  `<[…]>` class (`\]..\~`) is a range. `\n` and a class member match CRLF as one
  grapheme; a `#` comment inside `<?{…}>`; an escaped bracket in `< word list >`.
- *Parsing.* A zen slice `$x<>` / `$x[]` / `$x{}` **decontainerises** — `for
  $aoa<>` walks the elements, not the one item the Scalar is ([#55]; the gap
  dated to v0.1.0). `.<>` and `.{}` did not parse at all. `subset X of Str:D`
  keeps the smiley on the base type instead of dropping it as a statement of its
  own — which then read the following `is export(:TAG)` as a call to a routine
  named `export`. A `}` at end of line ends a statement only when it closes a
  *block*, never a subscript. A heredoc whose terminator line ends in CRLF
  terminates. `&&(EXPR)` glued to a paren in term position is the expression,
  as Rakudo reads it. `require Mod:ver(v0.3.3+)` inside a block no longer
  swallows the block's closing brace. `my :($a, $b = EXPR) := …` binds a
  signature literal, defaults included. The dot-hyper subscript `@a.»<key>`
  parses. A bare `my @` is no longer *nameable* by a later bare `@` term, and
  the anonymous slot is named with the `\x01` sentinel rather than `!anon`,
  which read as a private-attribute twigil and made `{ my % }` die.
- *Dispatch and values.* Whatever-currying is **syntactic**: a `*` that arrives
  as a value does not curry, so `given * { when Pair {…} }` no longer takes the
  Pair arm and `sub f($x where Int)` no longer accepts `*`. `Nil ~~ UInt` is
  False. `nextcallee` exists. `callsame`/`nextsame` from a user method that
  overrides a *built-in* find a dispatcher. `~$obj` runs a user `method Str`
  through the method chain, so a `Str` that defers with `nextsame` has somewhere
  to defer to. A Junction used as a hash key autothreads into every key. A Hash
  in `.splice`'s replacement is one element, not its flattened pairs. `zip` of a
  single iterable zips that list's elements. `Hash(%a, %b)` merges. An
  `is export(:tag)` sub is published only when the importer asks for the tag
  (or `:ALL`) — deliberately narrower than Rakudo in that a plain `use` still
  gets the defaults, because withholding a default that works was the larger
  risk in the battery. A role's `is also<alias>` lands on the composing class.
  `.^add_parent` on a runtime-built type works.
- *`.clone`*, diffed over ~130 cases against Rakudo: a Pair cloned to itself
  (every copy shared the one cell), `@`/`%` twiddles bound the raw value instead
  of assigning into the container, twiddles reached private attributes, a
  positional argument was silently ignored, and a Routine cloned to itself so
  the clone shared the origin's `state` variables. `=:=` answered by contents
  whenever an operand was not a plain variable.
- *Processes and I/O.* `run`/`shell` `:in($handle)` hand the child the handle's
  own descriptor rather than rakupp's stdin — Roast's run-with-tty lost its
  input or died in `tcgetattr` on a socket. `$*DISTRO` on macOS reads `sw_vers`
  as Rakudo does (`.desc` "Tahoe 26", `.version` v26.5.1), so the `todo` guards
  keyed on it fire. A Buf grown by index is shared storage, so a later
  `nativecast(CArray[uint8], $buf)` sees those bytes.
- *Test.* A failure names the line of the `is`, not the last line its arguments
  ran — JSON::Native's suite reported line 420 of a 115-line file. The
  call-frame guards restore the caller's line on return and on throw alike,
  which also made two million sub+method calls faster (0.84 s against 1.05 s on
  the previous release), since it replaced per-site patching with one relaxed
  store. `cmp-ok $x, '~~', {block}` calls the block; it answered False for every
  Code, Regex or Junction matcher.
- *NativeCall.* `void` was the one exported type name the engine did not carry
  ([#57]), and the sweep behind it found seven more: the qualified
  `NativeCall::Types::*` spellings resolved nowhere; `refresh`,
  `explicitly-manage`, `guess_library_name` and `check_routine_sanity` were
  advertised and undefined; `nativecast(Pointer, $carray)` answered NULL for a
  byte-backed CArray and the next call dereferenced it; a `--> void-ptr`
  constant alias resolved as an argument type but not as a return one, so a
  pointer came back as a bare Int and nothing raised. Nil for a `Str` parameter
  is NULL, not `""` — OpenSSL's `ERR_error_string($e, Nil)` was handed a
  one-byte buffer for a 256-byte message, and its `10-client-ca-file` test
  crashed two runs in three. A native callback is typed from the routine's
  declared signature.
- *nqp.* `istype(Mu, Any)` is 0; `create()` on a user class; `getattr` over a
  Pair; `eqaddr`, `hllbool`, `strtocodes`, the `getuniprop_*` trio; `getcomp`.
  A Buf is a Blob not a Str, an Instant is Real not a Num, a native array is an
  `array` that names its element, an enum member past int64 keeps its value.
- *The extension ABI.* A kinded value is `RK_OTHER`, not its carrier: a Date is
  a Hash inside the engine, so JSON::Native's C writer was told `RK_HASH` and
  wrote `{"year":2026,"month":8,"day":10}` where JSON::Fast writes
  `"2026-08-10"`; an enum came out as the bare word, a Buf as a string of its
  bytes. Engine-side only, so every already-built extension is fixed by the
  binary. For the bindings and the MCP server this means a Date crosses as its
  Str and an enum value as its key.
- *Text::CodeProcessing* asked for `nqp::getcomp('Raku')` and a `REPL` object
  with a persistent evaluation scope — Jupyter::Kernel's sandbox, copied into
  the weaving dists. rakupp keeps the session on the REPL object rather than
  plumbing contexts; its suite goes 1 of 8 files to 8 of 8.

One conversion was **taken back**. `7af7584` made an `is rw` write walk the
whole chain of `is rw` frames eagerly, which converted IO::Capture::Simple and
made JSON::Fast's threaded `int $pos is rw` cursor O(n²) — a 50,000-character
nested document turned a linear parse into minutes and timed the #1 dist's suite
out. The write-through goes one hop again; deep-nest parse is back to linear
(2,000 levels 11.8 s → 0.5 s), and IO::Capture::Simple reverts to open, since
what it needs is the container/binding model rather than a chain walk on the hot
path.

**What blocks the most rows now** is the async and serialization constellation
the ecosystem sweep already named: IO::Socket::Async::SSL (8), CSS::Grammar (8),
CBOR::Simple (7), Log::Timeline (6), IO::Path::ChildSecure (6). Five rows are
environment, not engine — `xclip`, `$TERM`, and the Math::Libgsl trio wanting
GSL's headers on the compiler's search path — and stay recorded that way.

### Issues

Seven closed since v3.24.0, six of them with a fix in this cycle.

- **[#49] Fail to build OpenSSL** — the resolver discovered dists breadth-first
  and *reversed* the list, which is not a dependency order: naming both
  File::Directory::Tree and OpenSSL ran OpenSSL's `Build.rakumod` (which imports
  the tree module) against a store that did not hold it yet. The plan now ends
  with a depth-first pass over `depends`, `build-depends` and `test-depends`;
  the same reversal had mis-planned 14 single-name installs in the current index.
- **[#50] `rakupp install` should be quiet when nothing needs doing** — `-q` is
  one option every mode takes, not a `--lint` special case: it drops the lines a
  mode prints *about itself* and never its product, its warnings or its errors.
- **[#54] Regex captures with `<mymatch=$pattern>`** — see above; four faults
  sat between the reported spelling and the wrong answer, and the program needs
  all of them.
- **[#55] Parsing JSON into arrays of arrays** — the zen slice, above. Not
  JSON::Fast's bug; the module is only what walked someone into it.
- **[#57] `type void not recognized`** — one word, and the seven NativeCall gaps
  the sweep behind it found.
- **[#59] Cannot install Mathematica::Serializer** — two engine bugs behind one
  "subtle" diff: `Nil ~~ UInt` was True, and `DateTime.raku` printed a named
  form of rakupp's own (and truncated a fractional second) where Rakudo's is
  positional. Plus Whatever-currying on a value, which sent a bare `*` down the
  encoder's `when Pair` arm.
- **[#21] Using modules from rakubrew+zef** — closed as answered; the
  `install --list` change below is the tooling side of it.

**[#47]** stays open. The dispatch cost it names is still the cost; what moved
this cycle is below.

### Performance: the list container, and the 2% a shipped binary hides

**`ValueList` stops being a `std::vector`.** `src/ValueVec.h` is `RVec<T>`, the
`std::vector` subset the tree uses with the same semantics, and two things that
`std::vector` cannot do for a `Value`:

- **Growth is one pass.** `std::vector` fills a second buffer and walks the old
  one again to destroy it; `RVec` constructs and destroys per element in a single
  walk, and where the standard library tolerates a bitwise move it is a
  `memcpy`. A `Value` is trivially relocatable — nothing in it points at itself —
  except the `std::string` inside `CowStr` on libstdc++, so `bitwiseRelocOk()`
  asks the library at run time rather than trusting a macro. That probe was
  wrong for most of the sitting and nothing caught it: it asked whether a short
  string's `data()` lay inside the string object, which is true on every
  implementation, so the memcpy path never ran and every number measured that
  day came from the fallback. Which turns out to be most of the win: the
  one-pass walk is worth more here than the bitwise move.
- **Small blocks come off a thread-local free list**, kept per *exact* capacity
  for 1–4. The tree's most frequent `ValueList` by far is the one- or
  two-element argument list built on every interpreted call, and its heap block
  is the whole of its cost (priced at 51 ns in IR-EXPERIMENT, 32 ns here, 9.5 ns
  off the list). Per exact capacity rather than per size class is the design
  decision: a `ValueList` is also every Array's payload, and one four-element
  block per small request made a million one-element arrays hold 560–663 MB
  against 292–296.

`CowStr::kPromote` moved 64 → 23, libc++'s small-string boundary. This is the
weakest of the three and is recorded with its counter-case: a mid-band string
used as a hash key pays promotion's two allocations and never reaches the copy
at which they start paying (-5.6% there, +3–20% elsewhere).

[VALUE32-PLAN.md](docs/dev/plans/VALUE32-PLAN.md) prices the rest of the
representation work and is the probe that predicted this at 1.5× on the array
build. Its finding that reorders the remaining plan: 56% of the array build was
`std::vector` *growth*, which is not a `sizeof` problem at all; the hash path is
no longer the argument (31 ns/entry after `ValueHash`, against the 302 that
opened the campaign); and the 32-byte layout stands or falls on whether a short
Str's bytes stay inline — 7× apart between the two answers.

**Measured against what a user downloads**, not against a local baseline: the
v3.24.0 `rakupp-macos-universal.tar.gz` from the GitHub release, beside a local
build of the same commit, HEAD, and HEAD with the list work, counting
instructions retired so the comparison does not depend on the box being quiet
([SITTING-2026-09-02.md](docs/dev/experiments/SITTING-2026-09-02.md)). The CI
universal build is fair — within 1% of a local build on 25 of 26 kernels; the
exception is `bigint`, where the release retires 5.2% *more* instructions than
a local build of the same source. Against that release this tree retires 2–29%
fewer instructions on 20 of 26 kernels: `arrayops` 1.29×, `sortnums` 1.19×,
`sortby` 1.14×, `strcat` 1.14×, `multimeth` 1.14×, `fib` 1.08×, `method` and
`strscan` 1.08×. Wall clock on longer programs, both builds alternating every
repetition: a 1M-element map/grep/reverse pipeline 906 → 725 ms, a 2M
push-and-sum 1,907 → 1,685 ms.

**Two kernels read below the release and the cause is named and not fixed.**
`asg` 0.986, `loopsum` 0.983. Bisected on `asg`, whose instruction count repeats
to ±0.02%: one line, `tctx_.curStmtExpr = e;` in the ExprStmt arm of `exec`,
costs 34 instructions per statement executed — `tctx_` is `thread_local`, macOS
resolves that with a real `_tlv_get_addr` call, and putting it at the top of the
arm forces a resolution the rest of the arm would otherwise fold into one.
Deleting it is not the fix: cooperative `next`/`last`/`redo` read it to tell a
bare loop control from one nested in an expression. The fix is to set it only
for statements whose expression can hold one, a parse-time property, or to
hoist the resolution; neither is done here. The 9–12% on grammar parsing between
v3.24.0 and HEAD is un-bisected and is the open item.

### The perf gate: seven kernels faster, and the baseline this release leaves un-recorded

`perf-guard --check` against v3.24.0's recorded baseline, on the machine of
record, best of three per kernel:

| kernel | v3.24.0 baseline | v3.25.0 | |
|---|---:|---:|---|
| multimeth | 430.4 | 353.1 | **-18.0%** |
| strscan | 131.1 | 113.0 | **-13.8%** |
| fib | 344.8 | 300.2 | **-12.9%** |
| privmeth | 357.7 | 313.8 | **-12.3%** |
| method | 201.0 | 179.5 | **-10.7%** |
| subcall | 164.9 | 148.7 | **-9.8%** |
| attrread | 221.3 | 201.2 | **-9.1%** |
| objnew | 386.6 | 372.4 | -3.7% |
| rats | 248.7 | 243.4 | -2.1% |
| strpass | 68.9 | 67.7 | -1.7% |
| asg | 150.6 | 151.3 | +0.5% |
| hash | 17.3 | 17.4 | +0.6% |
| regexloop | 125.0 | 126.3 | +1.0% |
| loopsum | 83.7 | 86.0 | +2.7% |

No kernel is over the 5% tolerance. The seven that moved are the call-shaped
ones, which is where a free list under the argument list would show; `strscan`,
recorded at +6.5% last release rather than fixed, is 13.8% under that
recording and 4.4% over the best ever measured. `loopsum` +2.7% and `asg` +0.5%
are the `curStmtExpr` line above, measured by instruction count at 1–2% and not
fixed.

**The baseline was not re-recorded, and it is the one checklist item this
release leaves open.** `perf-guard --record --for=v3.25.0` refused twice: its
own noise check found kernels whose three runs spread past the 5% it enforces
(hash 8.5%, attrread 8.4%, regexloop 5.8% on the first attempt; loopsum 6.2%,
hash 5.6% on the second) while `WindowServer` and `ecosystemanalyticsd` each
held a third of a core. The minima it measured agree with the check's to within
1–2% on every kernel, so the table above is the release's — but a baseline is
what every later release is gated against, and the tool's refusal was not
overridden with `--force`. Until a quiet sitting records it, the gate compares
against v3.24.0's numbers and carries the slack in the table above. `rats`
(+38% against the best ever measured) and `regexloop` (+26.7%) remain the
standing debt from [findings/GATES-3.22.md](docs/dev/findings/GATES-3.22.md).

### The battery: 50 of 59, and a regression that was the gates racing each other

`tier2/run-dist-tests.raku` on the release commit, run alone on a quiet box:
**50 PASS · 2 DIFF · 6 ENV · 1 without tests, no verdict changed** against the
committed record. Within its DIFF, NativeHelpers::Blob passes 3 of its 4 files
where it passed 1 (the `nativecast(Pointer, $carray)` work above); AttrX::Mooish
is unchanged at 1 of 35.

The first run of the day said otherwise — **Digest PASS → DIFF on `t/ripemd.t`**,
the same RIPEMD test that caught v3.21.0's silent wrong answer — and a
Digest-only re-run twenty minutes later said it again. Both runs shared one
condition: the slim differential (437 programs compiled twice), the conformance
sweep and the battery were running *at the same time*, load 5–6 on 8 cores. The
test itself never failed again: ten standalone runs, the harness's own
environment replayed variable by variable (fresh `HOME`, `TZ=UTC`, the staged
copy, the perl alarm wrapper, the four files in sequence), three runs through a
logging wrapper, three more under a clean `-j8` rebuild at load 9–11 (slowest
18 s against the 60 s cap), and eight CPU burners (16.6 s) — 9 of 9 with the
right hashes every time. The runner discards its children's output, so whether
those two failures were the cap or a wrong answer cannot be told after the
fact; what can be said is that they reproduce in no condition that can be
recreated alone, and that the verdict the release records is the quiet run's.
The rule that comes out of it is for RELEASING.md: **the battery runs alone**,
and the runner should keep a failing file's output.

### Also in this release

**`rakupp install --list`** says who installed each dist (rakupp or zef), where
its module files are, and which `bin/` wrappers it wrote; `-q` keeps the
identity lines only.

**`run-bench --rusage`** adds CPU time and peak RSS per lane, measured in its
own pass after the timing rounds so no wall-clock figure moves. What it shows
on the machine of record: Raku++ holds 28–53× less peak RSS than Rakudo
(4.3–5.6 MB interpreted, 2.8–4.2 MB under `--exe`, against 140–227 MB), and
Rakudo is the only engine whose CPU exceeds its wall time.

**BENCHMARKS.md is corrected for v3.24.0.** That release's tables were taken
before the eight-carry-chain multiply, so its `bigint` series read ~31 ms for an
engine that does it in 5.8. Only `main` moves — the dashboard mines the file as
committed at each tag — which is why [RELEASING.md](docs/dev/RELEASING.md) now
says to re-measure *before* the tag, and to pass `RAKUPP=` to every measuring
tool: `pick-rakupp` prefers `build/` over `build-arm64/` and fed five tools a
28-commit-old engine in one release. This release did both: its tables are
three harness passes on `v3.24.0-51-g4d873a8`, the reference lanes re-measured
in the same sitting and found within ±2.3% (Rakudo) and ±3.3% (mutsu) of the
committed columns, so those are carried and only the Raku++ lanes move —
`arrayops` interpreted 61.3 → 47.8 ms, `sortnums` 31.2 → 25.7, `fib` compiled
85.2 → 51.3, `objects` 509.5 → 479.5; `streq` +2.6% and `rats` +0.6% the
other way, inside the sitting's own spread.

**RakuAST**: Rakudo 2026.09 makes RakuAST the default frontend, and
[RAKUAST-PLAN.md](docs/dev/plans/RAKUAST-PLAN.md) turns the deferred design
note into a phased implementation plan (P0 pragma and class registry, P1 `.AST`
view, P2 DEPARSE and the round-trip gate, P3 `.EVAL`, P4 traversal). The 20
eco-sweep dists failing only for want of that surface wait for the phases; none
is in the top 100 or its closure, which is what makes waiting free.

**The book** gains chapter 42, *The Carry Chain* (the bigint episode end to
end), a 145-entry glossary as appendix D, a Value chapter that shows the struct
as it stands beside the one it was written against and the lineage between
them, and diagrams whose box glyphs finally join up — a scale mismatch and a
`\lineskip`, both invisible until measured. 386 pages.

## v3.24.0 (2026-09-01) — what other people's code asked for

The consolidation arc ended at v3.23.0 with a known state and no campaign
running. This release is what turned up next, and almost none of it was chosen
here: eight GitHub issues, six third-party distributions that would not install,
and one outside report that two dists were ~40% slower than Rakudo. The work
followed them.

| | v3.23.0 | v3.24.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,939 | **199,846** |
| Roast files fully passing | 643 / 1,464 | **646 / 1,464** |
| Local regression suite (`t/run.raku`) | 580 | **609** |
| Module battery (vs each dist's own reference run) | 50 / 59 | **50 / 59** |
| Documentation examples byte-identical on both engines | 950 | **953** |
| Of the ecosystem's 2,526 distributions, passing their own suites | 637 | **746** |
| `say "Hello"` compiled with `--exe` | 9,446,328 B | **9,567,336 B** |
| …compiled with `--exe --slim` | 6,165,624 B | **6,286,248 B** |

Roast is the repeating profile of three runs (645 / 646 / 646) on
`v3.23.0-64-g8ba790a` against Roast `b2cbe8a42` — the same revision v3.23.0
measured, so the file-list diff is an engine comparison and nothing else. **No
file regressed**: the union of the three, diffed against v3.23.0's union, is
empty in that direction and gains three.

### The ecosystem measured again: 637 -> 746 of 2,526

v3.23.0 carried its 637 forward rather than measuring it, and said so. This
release measures it: the whole REA population, end to end, on
`v3.23.0-8-g5e23726` — **746 of 2,526** passing their own test suites
([findings/ECOSWEEP-2026-08.md](docs/dev/findings/ECOSWEEP-2026-08.md)). The
index was refreshed the same day (15,029 archived releases, two more dists than
August), which is why the denominator moves.

The engine measured is eight commits into this cycle, not the release binary.
That is the honest provenance: a full sweep is an afternoon on four shards, and
re-running it per tag is not what the number is for.

**637 -> 746 decomposes as 125 conversions, 18 regressions and 2 new dists.**
The 18 are real — each was re-measured alone, single-threaded, on an idle
machine, and each reproduced. Eleven fail their own suites, four now time out at
120 s (two of those call remote APIs, so upstream rate limiting is not excluded),
three fail their native build. Date::Calendar::Julian and Log::Async have now
moved twice, having been among the thirteen August's re-run converted TO pass.

`timeout` is a new verdict bucket rather than a new failure: August's harness
could not tell a suite that ran out of time from one that exited strangely, and
both landed in `other`. The comparable pair is `other` + `timeout` = 116 against
August's 95.

The standing lever is unchanged and is not the suites: **383 dists never run
their own tests at all** because a dependency fails first, waiting on 486
distinct distributions. The blockers the most dists wait on are now the async and
serialization constellation — IO::Socket::Async::SSL (63), Log::Timeline (62),
CBOR::Simple (62). Getopt::Long, which blocked a 55-dist cohort at the last
sitting, passes and blocks nothing.

Six distributions were made to install along the way, each one opening a cluster
of engine defects rather than a single fix: **Path::Finder** (five bugs, one per
test file), **Getopt::Long** (a parameter's own traits were parsed and thrown
away, and five more), **Math::SparseMatrix** (LibraryMake was never the blocker;
six engine defects were), **BSON::Simple** (its own brackets did not parse, and
eleven more sat behind them), **ML::TriesWithFrequencies** ([#53], six gaps, of
which the reported one was the first), and **BinaryHeap** ([#47], which leans on
five undocumented Rakudo features).

### Dispatch: method calls and attributes stop allocating

DISPATCH-PERF-PLAN.md, run to its end and then corrected where the plan was
wrong. The gate could not see any of it beforehand: `perf-guard` covered SUB
calls well and nothing in it called a method, read an attribute, or dispatched
a multi. Sub calls ran at ~2x Rakudo and were guarded; method calls ran at 5.8x
and were not. Five kernels — `method`, `attrread`, `privmeth`, `multimeth`,
`objnew` — close that hole, and they came first because without them none of the
rest was measurable.

What the profile said, against what the plan assumed:

- **`invokeMethod` allocated a frame that sub calls got from a pool.**
  `callCallableRaw` has had a per-thread `FramePool` since the Data::Generators
  work; `invokeMethod` called `make_shared<Env>` per method call. That single
  difference is most of the gap between a sub call at ~2x and a method call at
  5.8x.
- **Phase 4 was proposed as a storage change and the storage was not the
  problem.** The plan wanted a slot vector on `ObjectData`; 101 sites touch
  `attrs` directly, so that would have been the most invasive change in the plan.
  Caller attribution found the real cost: `VarExpr`'s fast path for plain
  lexicals is gated on the second character being a letter, which excludes every
  twigil, so `@!array` walked ~100 `ve->name == "$*SOMETHING"` compares on every
  read before reaching the attribute arm. The arm moved above them.
- **Phase 3 is not viable as written, and phase 5 measured neutral and was
  reverted.** Both are recorded in the plan as such rather than quietly dropped.

Measured same-moment against the pre-plan binary, best of six: attribute read
0.64x, method call 0.81x, fib 0.94x, asg 0.91x.

One regression the plan caused and this release fixes: `g_lexShadowsInfix` was a
bool, so the moment ANY scope bound an `&infix:<op>`, every operator in that
program built a lookup key in a thread_local string and walked the scope chain.
A plain arithmetic loop went 0.32s to 0.77s for having such a binding somewhere.
It is a 64-bit Bloom filter over the operator spelling now, and the armed and
unarmed loops time the same.

### Three regressions this release introduced, and the gate that caught each

None of the three was visible in a headline figure, and each was caught by a
different gate. That is the argument for keeping all of them.

**Gate 1 is a diff of the fully-passing file LIST, not a count.** Three files
regressed while the count moved 643 -> 640 — inside the band the suite flaps by,
so the number said nothing. All three fail when run ALONE, single-threaded, and
v3.23.0 rebuilt from its tag passes all three.

*`my %` and `my &` died inside any block.* The parser spells a bare-sigil
declaration `%!anon`, so its second character is `!` and it reads exactly like a
private attribute. The dispatch work hoisted the attribute arm above the ~100
`ve->name == "$*LITERAL"` compares in eval's VarExpr case, reasoning that no
special name could collide — "their second characters are `=`, `?` and `*`" —
which is true of the literals it moved past and not of the parser's own
synthetic name. So `{ my % }` asked for a `self` a plain block has not got.
`my $` and `my @` never showed it: they lex as `Var` rather than `Op` and reach
no read, which is why one sigil pair broke and the other did not.

*Every DateTime handed to a timer was ten seconds in the past.* An Instant
carries `kInstantEpochOffset` — it is what `now` returned — and a DateTime's
numeric value is raw POSIX, with only `.Instant` adding it. The BSON::Simple
work put that offset on `now` and `DateTime.Instant` so `.Instant.to-posix`
would round-trip, and left the comparisons reading `.toNum()`:

- `sleep-until(DateTime)` returned False without waiting.
- `Promise.at(DateTime)` fired immediately — 0 s where Rakudo waits 2.01 s.
- `Scheduler.cue(:at)` had the same shape.
- `$*INIT-INSTANT` came from the raw system clock, so it sat exactly ten seconds
  behind `INIT now` — twice the tolerance of the Roast file that measures it.

The Instant spelling of the same moment worked throughout, so the two disagreed
by ten seconds with nothing to say which was wrong. `instantSecsOf()` is the one
conversion now. **Roast saw only two of the four**: `Promise.at(DateTime)` and
`Scheduler.cue(:at)` have no test in Roast or in `t/`, and would have shipped
silently — they were found by following the first two to their cause rather than
fixing them where they showed.

**The module battery caught the third, and it is the one worth remembering.**
JSON::Fast went PASS -> DIFF, its `t/07-datetime.t` dying with "Don't know how to
jsonify DateTime". The bug it exposed is older than the release:

    $dt ~~ Dateish              True     (both engines)
    nqp::istype($dt, Dateish)   False    (Rakudo: True)

`rtTypeMatch` — the path `nqp::istype` and native multi-dispatch take — matched a
tagged built-in against its OWN NAME and never the role it does, while `~~` reads
a table that has carried `Date`/`DateTime -> Dateish` all along. The same
question down two paths, answering differently.

What changed this cycle is only the cover. A hash-BACKED DateTime used to count
as Associative, which is wrong, and JSON::Fast's `jsonify` tests Associative
BEFORE Dateish — so every DateTime had been leaving through a branch that was
wrong for a reason that happened to produce the right bytes. Making Associative
correct removed the branch, and the real gap showed. **A correct fix did not
break this; it stopped hiding it** — and nothing about the Associative change
could have predicted that, which is why the battery is a release gate and not a
nice-to-have.

All three are fixed, each with a regression test asserting both halves of what
went wrong.

### Performance: the baseline is re-recorded, and one kernel moved up

The baseline was re-recorded for this release (`perf-guard --record
--for=v3.24.0`). Two reasons, and the first is the larger one: **five of the
fourteen kernels had no recorded baseline at all.** `method`, `attrread`,
`privmeth`, `multimeth` and `objnew` were added by the dispatch work in this
cycle, and until they are recorded the gate reads them as "not gated" — the five
kernels covering the exact code path this release changed most were the five the
gate could not fail on.

The second is `strscan`, which is **+6.5% against v3.23.0's recorded number** and
over the 5% tolerance. It is recorded rather than fixed, and this is what is
known about it.

Measured on the machine of record, each figure `perf-guard`'s min-of-three, and
each source built and measured in one sitting:

| kernel | v3.23.0, rebuilt today | v3.24.0 | |
|---|---:|---:|---|
| loopsum | 95.6 | 84.1 | **-11.9%** |
| fib | 384.8 | 339.7 | **-11.5%** |
| strpass | 74.8 | 67.8 | **-9.4%** |
| subcall | 177.4 | 161.1 | **-9.1%** |
| asg | 164.6 | 152.2 | **-7.5%** |
| hash | 18.2 | 18.0 | -1.1% |
| rats | 249.2 | 246.5 | -1.1% |
| regexloop | 122.6 | 125.2 | +2.1% |
| **strscan** | **127.6** | **132.4** | **+3.9%** |

**The v3.23.0 baseline reproduces on this machine today.** That matters, because
the last two releases could not say it: the drift written up in
[findings/GATES-3.22.md](docs/dev/findings/GATES-3.22.md) moved five kernels
8-26% for reasons still unknown, and both v3.22.0 and v3.23.0 absorbed a
re-record without being able to attribute it. Rebuilt from the v3.23.0 tag in a
fresh worktree and measured beside this release's binary, every kernel lands
within 1-3% of its recorded number. So the table above is a comparison of code,
not of two machine moods, and the wins in it are real.

What `strscan` is not:

- **Not layout.** Two independent builds of identical HEAD source, in different
  paths, give 132.6 and 131.9; two builds of pre-regression source give 127.6 and
  128.1. The runbook puts binary layout at up to 3.5%, which is the same size as
  this effect — so it was tested rather than assumed, and both sides reproduce.
- **Not the dispatch work.** `strscan` still measured 128.1 at `a4f9266`, after
  the whole DISPATCH-PERF-PLAN batch had landed.
- **Not the machine.** See above.
- **Not algorithmic.** `.chars` and `.substr`/`.ord` are all built-in method
  calls in the same loop shape. `.chars` is unchanged to within 0.5% across the
  window (55.6 -> 55.8 ms); `.substr`+`.ord` moves 126.1 -> 130.4. The two
  resolve in different places: `chars` is matched in `Builtins.cpp`, `substr` at
  `MethodCallPart3.cpp:2606` and `ord` at `:3276`.

Bisected, the step falls after `49bdf34` — so in `f3ec99b` (`.succ`/`.pred`
through the numeric tower) or `911d904` (prefix `+`/`-` de-duplicated). Neither
touches strings, `Value`'s layout, or `substr`; `f3ec99b` adds lines to
`MethodCallPart3` above both hot arms.

Which is the honest reading: **this is the cost of dispatching built-in methods
by walking a chain of `m == "..."` compares, and `strscan` is the kernel that
walks the deepest part of it 400,000 times.** Two commits that add a few lines
ahead of `substr` move it a few percent; the same structure is why a method call
is 4.5x Rakudo while rakupp's own loop is 4x faster. `ece4e87`'s notes name the
fix — give method and attribute names slot indices, the way PADS-PLAN.md did for
lexicals — and name it as a project rather than a patch. It is not this
release's, and the number is recorded here rather than absorbed silently.

`regexloop` at +2.1% is inside tolerance and is not separately explained.

### Issues

Eight closed since v3.23.0, six of them with a fix in this cycle.

- **[#31] Custom heredoc delimiters** — a heredoc terminator takes any quote
  delimiter, the empty one included.
- **[#43] Private methods called through a string reference** — a quoted private
  method name was taken as its own source text.
- **[#45] `."$name"()` not natively compiled** — it compiles now, and a private
  method keeps its own key.
- **[#51] Disabling output buffering** — three separate things held output back,
  and the reporter met all three in turn relaying a build through rakupp.
  `.out-buffer` did not exist at all, so `$*OUT.out-buffer = 0` was silently a
  no-op: reading `$*OUT` synthesizes a fresh handle, so the write landed in a
  temporary. `$*OUT` also kept an 8 KiB block whenever stdout was a pipe, so a
  rakupp program in a pipeline said nothing until it ended — it is 0 now, as
  Rakudo, at a cost of one `write(2)` per `say` (a 200k-line filter goes 0.24s to
  0.37s, against Rakudo's 0.36-0.49s, and `out-buffer = 65536` buys the block
  back). `run`/`shell` captured what nobody asked them to capture, and
  `Proc::Async` handed every tap its whole stream at once, after the child was
  already gone. Roast's `S32-io/out-buffering.t` goes 0/4 to 3/4.
- **[#52] `Undefined routine 'fff^'`** — `/a/ ^fff^ /b/` failed because a regex
  literal did not count as a term.
- **[#53] Cannot install ML::TriesWithFrequencies** — six gaps, of which the
  reported one was the first.

**[#47]** (Graph and Math::NumberTheory ~40% slower) is the one that stayed open,
and it is the reason the dispatch work exists. Both dists reproduce, but only
`factor-integer` was a performance problem: the Graph benchmark answered 399
where the diameter is 38, and looked faster only because it was not doing the
work. Four silent wrong answers, all of which BinaryHeap walks through in one
`push`. Bigint division and multiplication grew 128-bit fast paths — `%` was 4.1x
Rakudo and `div` 6.0x, now 1.4x and 2.1x — and the 20x20 diameter goes 20.1s to
17.8s. It stays open because what is left is not arithmetic: it is the dispatch
cost the performance section describes.

Also fixed, from outside the tracker: every language binding turned an `Int`
wider than 64 bits into 9223372036854775807 — not an error, not a truncation
anyone would notice, just a different number — in the value path and inside lists
and hashes, in all six bindings. Seven guides documented the opposite, and the
`30!` example named as the demonstration stringified on the Raku side before the
boundary, so the one case that would have caught it never reached the conversion.
The fix needs no ABI change.

### Also in this release

**A grammar of Raku, written in Raku, run by rakupp — and it parses itself.**

**Bigint multiplication, twice.** The one-limb multiply took `bigint` level with
mutsu and stopped there; two things were still on the table and they multiply
out. The carry chain was the whole cost — every limb's carry feeds the next, so a
single-chain loop retires one limb per round trip through that dependency, about
five cycles a limb where the instruction count says one and a half. Eight
independent chains, interleaved in one loop body, with the seven carry-outs paid
back afterwards by a rippling add. Once no chain's latency is on the critical
path the shape of the step inverts: the split-first form exists only to keep the
division off the carry chain, and with eight chains there is nothing to keep off.
Then three copies of the magnitude per step went to zero for `$f *= $_`, via a
reference, a move overload, and `applyArithInto` naming the destination once
rather than twice. Counted with a malloc shim: 32,163 allocations and 34.0 MB
copied before, 2,297 and 0.13 MB after. 13.0 -> 7.4 ms interpreted, 11.1 -> 6.2
compiled, against mutsu's 11.2. **The limb base did not change, and that was
measured rather than assumed** — base 2^64 is ~3.4x on this multiply but takes
decimal output from O(n) to O(n²).

**mutsu joins the benchmark tables.** A second from-scratch Raku implementation,
measured on the same machine under the same harness — and an arm64 trap that
nearly faked the result. One claim was retired on the strength of it.

**A Cookbook** ([docs/cookbook/](docs/cookbook/)) — whole tasks worked end to
end, starting with DBIish against SQLite, MySQL and PostgreSQL, including the
three shapes of "driver cannot find its library".

**A `.mcp.json` at the repository root**, so a built checkout serves its own
interpreter to the agent working on it — `./build/rakupp` relative, not the
absolute path a client outside the tree has to spell.

**`$*OUT` is unbuffered, as Rakudo's is.** See [#51] above; the cost is one
`write(2)` per `say`, and `$*OUT.out-buffer = 65536` buys the block back — which
Rakudo cannot do, since it ignores the setting on its own standard handles.

## v3.23.0 (2026-08-29) — the re-baseline

The last of three consolidation releases
([dev/plans/VERSIONS.md](docs/dev/plans/VERSIONS.md)), planned in
[REBASELINE-PLAN.md](docs/dev/plans/REBASELINE-PLAN.md) and written up in
[findings/TOOLS-3.23.md](docs/dev/findings/TOOLS-3.23.md).

v3.22.0 fixed seven gates and proved they go red. This release was meant to
re-measure everything through them — and began by reviewing the instruments
themselves, which found **twenty-five more defects**. Three would have corrupted
this release's own numbers, so the review had to come first.

| | v3.22.0 | v3.23.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,956 | **198,939** |
| Roast files fully passing | 642 / 1,464 | **643 / 1,464** |
| Local regression suite (`t/run.raku`) | 579 | **580** |
| Module battery (vs each dist's own reference run) | 50 / 59 | **50 / 59** |
| Documentation examples byte-identical on both engines | 950 | **950** |
| `say "Hello"` compiled with `--exe` | 9,446,328 B | **9,446,328 B** |
| …compiled with `--exe --slim` | 6,165,624 B | **6,165,624 B** |

Roast is the repeating profile of three runs (640 / 643 / 643), all on
`v3.22.0-6-g17b17a8` against Roast `b2cbe8a42`. **No file regressed**: the union
of the three runs diffed against v3.22.0's union is empty in both directions.

### Nothing recorded what was being measured

Every gate here is written `rakupp tools/…`, which is a PATH lookup — and on the
machine of record three rakupp binaries answer to that name (v3.22.0, v1.0.0,
v0.5.1), the right one first by ordering alone. Measured on a single Roast file,
v1.0.0 reports `0 / 2` fully passing where v3.22.0 reports `1 / 2`, with nothing
in the output to say which ran. The Roast checkout was unrecorded too, and gate 1
is a *diff against the previous release's list* — so a moved Roast gets charged
to the engine.

Both are now named in `run-roast.raku`'s banner and in a `.meta` sidecar beside
the archived list, and RELEASING.md gains a **gate 0**: say what is being
measured before measuring it.

### The build command produced a translated binary, because cmake is x86_64

`build/` held an x86_64 build beside a native `build-arm64/`, and rebuilding it
with the command README documents produced x86_64 **again**. The only cmake on
that machine is an Intel-Homebrew binary ahead of `/opt/homebrew` on PATH, and
CMake infers the target from its own process. One fact upstream of three gate
defects: perf-guard and run-optbench both measured that binary, and the docs
sweep ran on it. `CMakeLists.txt` now asks the kernel instead — and only acts on
a positive answer, since guessing would force a translated build on exactly the
machines it protects.

### The irreversible half of the perf gate had no guard

`--check`, which only reports, refuses to judge a noisy machine three ways.
`--record`, which rewrites the baseline every later release is gated against,
had none. It now refuses on a noisy machine (`--force` overrides) and on a
`-modified` build (which does not override — a baseline that names no commit
could never be re-measured).

### The baseline was re-recorded, and it absorbs a debt

Stated plainly, because re-recording without an explanation is how debt gets
lost. Seven kernels moved up and two down:

| | fib | asg | loopsum | hash | strscan | strpass | subcall | rats | regexloop |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| was | 377.7 | 160.4 | 96.6 | 18.3 | 121.4 | 73.5 | 171.5 | 237.0 | 123.8 |
| now | 385.9 | 165.9 | 96.0 | 18.4 | 124.3 | 74.8 | 174.8 | 246.6 | 123.6 |

**This is the second consecutive release to absorb drift with no identified
cause.** v3.22.0 eliminated build nondeterminism, binary layout, the allocator
and the metric; this sitting added an A/B against a binary built without the
release's own change, which reads the same numbers — so it is not the code
either. `best` is retained, so `vs best` keeps the whole debt in the open:
`rats +39.3%`, `regexloop +21.7%`, `strscan +17.6%`, `subcall +17.4%`,
`fib +9.3%`. Quote that column, not `delta`.

The gate's summary line could not previously say so: it carried a third
hardcoded copy of the kernel list — the four that existed before 2026-08-09 — so
it named `fib` alone and stayed silent about `rats`. It now reports every kernel,
worst first, on both success paths.

### Gate 7 cannot fail, and it produces a headline figure

v3.22.0's number was "every gate detects a planted defect — 8 of 8". The count
was right; the claim was not. Gate 4b contributes two plants, and **conformance
has no red path at all** — `matrix.raku`, `conformance.raku` and
`divergences.raku` contain no `exit`, and `typerun.raku` exits only on a timeout
or a missing command. It is a report a human reads.

Which matters more than it first appears: README's *"documentation examples
byte-identical on both engines"* row is `typerun.raku`'s output, so that headline
is produced by the one release check that cannot go red. `prove-gates --list` now
names it under "Release checks with NO plant, and why", and a plant was added for
the figure checker, which *can* fail.

### Also in this release

- **A `:g` match carries its subject.** `.orig`, `.prematch` and `.postmatch`
  answered the matched text rather than the subject, and `.from`/`.to` were
  **byte** offsets — right by accident on ASCII, wrong on anything else.
  `"— a — b — c".match(/<[abc]>/, :g)».from` gave 4, 10, 16 where Rakudo gives
  2, 6, 10. Found by a tool, not a test.
- **`tools/lib/Gate.rakumod`** — binary selection, architecture detection and the
  provenance line in one place instead of six copies in four forms.
- **`eco-sweep`'s documented command did not run** (Raku's `MAIN` stops parsing
  options after a positional), and it reported the size of its input rather than
  what it measured.
- **`check-figures` passed on a tree stating nothing**; a flag it cannot verify
  is now a failure, and it checks that the file buckets sum to the denominator.
- **`prove-gates` gained a third outcome.** Improving gate 3 made it report a
  gate that *declined to judge* as MISSED — a false accusation against a correct
  gate. `CAUGHT` / `MISSED` / `UNPROVED`.

### Deliberately not in this release

- **The ecosystem was not re-swept.** The plan called for all 2,524
  distributions from a fresh verdict file; it was stopped after 55. The
  **637 of 2,524** figure is therefore *carried forward from August*, not
  re-measured, and should not be read as a v3.23.0 measurement.
- **Conformance has no pass/fail criterion yet.** The tooling lives in the
  raku.online repo; until it exists, "every gate" is written "every gate that
  can fail".
- **The source review is still 3 files of 83.** Its two named leads — `--exe`
  failing to compile a sub-signature destructure, and a `Range` bound to `@c` —
  are both places a gate is known not to look.

## v3.22.0 (2026-08-29) — the instruments, fixed and then proved

The second of three consolidation releases
([dev/plans/VERSIONS.md](docs/dev/plans/VERSIONS.md)), planned in
[GATES-PLAN.md](docs/dev/plans/GATES-PLAN.md) and written up in
[findings/GATES-3.22.md](docs/dev/findings/GATES-3.22.md).

v3.21.0 passed all seven release gates and shipped a silent wrong answer:
`Digest`'s RIPEMD returned incorrect hashes for every input. One gate of seven
saw it, and the first reading of that gate was wrong too. This release fixes the
instruments, and then does the thing no release here has done before — **asks
each gate to prove it can fail.**

| | v3.21.0 | v3.22.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,943 | **198,956** |
| Roast files fully passing | 643 / 1,464 | **642 / 1,464** |
| Local regression suite (`t/run.raku`) | 578 | **579** |
| Module battery (vs each dist's own reference run) | 49 / 59 | **50 / 59** |
| Documentation examples byte-identical on both engines | 954 | **950** |
| Gates that detect a planted defect | — | **8 / 8** |
| `say "Hello"` compiled with `--exe` | 9,446,216 B | **9,446,328 B** |
| …compiled with `--exe --slim` | 6,165,528 B | **6,165,624 B** |

Roast is the repeating profile of three runs (642 / 642 / 644). **No file
regressed**: the union of the three is 644, and every file in the previous full
run's list appears in it. The files that vary are all `S17-*` concurrency and
scheduler tests near the 10-second per-file timeout — each `[TIME]` in the run
that lost it, and passing when run alone. The file counts fall by one against
v3.21.0 while assertions rise; both sit inside the band the previous release
also reported. The documentation-example figure moves four, inside the ±5 flap
band that Rakudo's per-process hash-order randomisation produces. Binary sizes
are arm64.

### The wrong answer, and where it actually lived

`Digest::RIPEMD` builds its 80-entry constant table by destructuring
`[&a, $b, @c, $d]` and then `flat @c »xx» 16`. It got 5 entries, so every round
after the fourth read off the end.

The plan blamed `.flat`'s spread gate. **Measured against Rakudo, that diagnosis
was wrong**, and the fix it proposed would have introduced a fresh divergence in
the other direction. `.flat` is right. Binding is what was broken: Rakudo keeps a
List argument a **List** (`sub f(@c)` over `(1,2,3)` answers `List`, not
`Array`), because binding never itemises — and a List's slots are bare, which is
exactly what spreads.

Fixed in `bindParams`, and then, because a defect is a shape and not an incident,
the other twelve `coerceArray` call sites were read: **two more instances** of
the same bug were in the named-parameter arm (`sub f(:@c)`) and the
named-destructuring arm (`sub f(@a [$x, *@y])`). The remaining sites are
assignment or attribute storage, where coercing is correct and Rakudo agrees. An
86-form differential corpus against Rakudo as oracle now agrees on 85; the one
holdout (`@c` bound to a Range answering `Array` where Rakudo says `Range`)
predates this work and is written down rather than quietly fixed.

### The gates

Six of the seven had a defect. All are fixed, each with a before-and-after
number:

- **Roast's harness corrupted its own status lines.** `Proc::Async` INHERITS an
  untapped stderr, so at `--workers=4` the children's TAP diagnostics wrote into
  the parent's stream — 14,026 lines of them in the v3.21.0-era run, splicing
  through exactly four `[PASS]` lines. Since RELEASING.md calls the file LIST the
  gate, and that list was `awk '{print $NF}'` over those lines, four files a run
  silently lost their path. Now 0, across three full runs. The fully-passing list
  is also written as **data** (`--list=`) and archived per release in
  [docs/status/roast-lists/](docs/status/roast-lists/), so the gate no longer
  depends on parsing decorated output at all.
- **A compiled binary re-ran itself without bound.** `run $*EXECUTABLE, …` reaches
  the interpreter when interpreted and the binary itself when compiled, so the
  spawn re-runs the program that did the spawning. Gate 4b left **1,253 processes
  at load average 450** in the v3.21.0 sitting and reported
  `ALL SLIM-DIFF CHECKS PASSED`. Refusing `-e` was not enough — 49 of the 388
  corpus programs spawn `$*EXECUTABLE`, and one of them reached **2,633 processes
  and load 95** during this sitting with that guard already in place. A compiled
  binary now refuses to re-enter itself (with `RAKUPP_ALLOW_SELF_EXEC=1` to opt
  out): 2,633 processes → a peak of 1.
- **slim-diff killed a process GROUP, which could never have worked**, because
  every child rakupp spawns calls `setpgid(0,0)` and so leads its own group. It
  now walks the tree deepest-first, before `wait`, while the links still exist —
  6 stray processes → 0 — and a run that leaks cannot report PASSED.
- **`perf-guard` and `run-optbench` both measured the wrong binary.** Each
  defaulted to `build/rakupp`, which on the machine of record is an **x86_64**
  build beside a native `build-arm64/`. Gate 3 reported INCONCLUSIVE rather than
  measuring; gate 4 compiled x86_64 binaries that SIGSEGV here and reported
  `--exe did not run` for all eight kernels, which reads as a total
  code-generator failure and is nothing of the kind. Both now search by host
  architecture, and both documented commands work with no environment variable.
- **The battery compared a run against itself.** `run-dist-tests.raku` rewrites
  `scans/dist-tests.tsv` in place, so reading it afterwards compares the run to
  what it just wrote — which is how gate 6 first concluded "no regression" while
  `Digest` had gone `PASS 4/4 → DIFF 3/4`. It now reads `git show HEAD:` first and
  reports gained / regressed / unchanged directly, exiting non-zero on a
  regression.
- **The figure-refresh proof was blind to bare table cells.** Two standing tables
  write the count without a denominator, so the grep never reached them, and both
  went stale through v3.21.0 — including the exact row the dashboard parses, which
  is why it published 638 while the tag read 643. They cannot simply be given
  denominators (the dashboard strips every non-digit from that cell and would
  read `6431464`), so there is now a checker, `tools/check-figures.raku`, which
  reads the headline figures structurally.

### Every gate that can fail detects a planted defect — 8 plants, 7 gates

The release's number. For each gate a defect it is supposed to catch was
injected, the gate's own documented command run unmodified, and the result
required to be red. It is repeatable — `rakupp tools/prove-gates.raku --all` —
and every plant records how to undo itself before it acts.

> **Corrected in v3.23.0.** This section originally read "every gate detects a
> planted defect — 8 of 8". The count was right — 8 plants — but the claim was
> not: gate 4b contributes two of them, and **gate 7 (conformance) has no red
> path**, so it was never planted and could not be. None of its four tools exits
> non-zero on a divergence (`matrix.raku`, `conformance.raku` and
> `divergences.raku` contain no `exit`; `typerun.raku` exits only on a timeout or
> a missing command). It is a report a human reads, not a gate that can fail.
> See [findings/TOOLS-3.23.md](docs/dev/findings/TOOLS-3.23.md).

Two of the plants are only meaningful because the obvious version does not work:
`--slim` removes only what it has *proven* unused, so no corpus program can make
full and slim disagree — the faithful plant is a bug in the cutting machinery
itself. And gate 3's plant doctors the recorded baseline rather than building a
slower engine: identical arithmetic, but it proves the gate's comparison and red
path, **not** that a real slowdown clears the noise floor.

Three plants were wrong before they were right, each producing a false `MISSED`
against a gate that was working correctly. That is written up too, because a
harness that cries wolf is how a gate gets ignored.

### The performance baseline, still unexplained

Four more hypotheses are dead, including the plan's leading one. Two builds of
one commit are **byte-identical**, so build nondeterminism is out. Deliberate
layout perturbation — inert code inserted into a translation unit — moves the
kernels by at most **3.5%** against the 8–26% to explain, so binary layout is
out. `MallocNanoZone=0` changes nothing, so the allocator is out. And twenty
consecutive runs of `rats` span 5% with a minimum of 250.5 ms, so the min-of-3
metric is out: 185.9 is not a lucky draw from this machine, it is a regime this
machine is not in.

**The cause is still not known.** What is now known is that it is neither a
measurement artifact nor a build artifact. Gate 3's meaning is stated honestly in
RELEASING.md, including that **it is blind in one direction**: if the box returns
to its old form, `rats` will read ~25% *faster* than baseline and the gate will
say nothing. Read the `vs best` column, which still shows `rats +36.2%`.

The same work produced the gate's first measured noise floor: ~1.7% run-to-run on
an identical binary, plus up to ~3.5% from layout alone, under a 5% tolerance.

### Also

`--exe` cannot compile sub-signature destructuring (`sub f([$b, @c])` emits C++
referencing an undeclared variable) — found while checking the compiled path, and
invisible to every gate, because slim-diff files such programs under "does not
compile at all: not this gate's business" and optbench only compiles its own nine
kernels. slim-diff now **names** the programs it could not compile instead of
reporting a bare count of 23.

The 360° source review that v3.22.0 was originally scoped to carry is **not
done** — three files of eighty-three. What was reviewed is the `coerceArray`
neighbourhood, and it produced the two extra binding fixes above.

## v3.21.0 (2026-08-29) — the state after the changes

The first of three consolidation releases (the arc is written up in
[dev/plans/VERSIONS.md](docs/dev/plans/VERSIONS.md)). It adds no campaign. Its
job is to get what accumulated on main since v3.20.1 into a tag, measured
together on one machine in one sitting, so the review that follows starts from
a state a stranger can reproduce.

| | v3.20.1 | v3.21.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,791 | **198,943** |
| Roast files fully passing | 638 / 1,464 | **643 / 1,464** |
| Local regression suite (`t/run.raku`) | 567 | **578** |
| Module battery (vs each dist's own reference run) | 49 / 59 | **49 / 59** |
| Documentation examples byte-identical on both engines | 955 | **954** |
| `say "Hello"` compiled with `--exe` | 9,823,512 B | **9,446,216 B** |
| …compiled with `--exe --slim` | 6,510,864 B | **6,165,528 B** |

Roast is the repeating profile of four runs (643 / 642 / 639 / 643); the 639
came from a run during which the OS resumed Photos analysis and Spotlight
indexing, and its timeout count rose from 15 to 20 to match. The gate is the
file LIST, and it is clean: every file passing in the most recent full baseline
passes in at least one of the four runs, and the six that vary between runs are
all timeout-prone concurrency and exit tests. The documentation-example figure
moves one, inside the ±5 flap band that Rakudo's per-process hash-order
randomisation produces. Binary sizes are arm64.

**What it carries.** Issue [#38](https://github.com/ash/rakupp/issues/38)
(twelve engine bugs behind one number-theory module),
[#39](https://github.com/ash/rakupp/issues/39) (`take-rw` takes the container),
[#40](https://github.com/ash/rakupp/issues/40) (the resolver stopped answering
a `ver<X+>` floor with an older release),
[#41](https://github.com/ash/rakupp/issues/41) (`sleep 333` sleeps 333
seconds), and [#42](https://github.com/ash/rakupp/issues/42) — HTTP::Tiny,
broken in v3.20.1, where a predicate block's Regex answer was read as plain
truth so `$/` was never set. Plus TAP::Harness going green, exact Bag/Mix
counts past `long long`, bound Lists refusing the resizing mutators, `--lsp`,
long division by Knuth algorithm D, a `.flat` that asks what slot an element
sits in, and an uninstall that removes every version behind a name the way
`zef uninstall` does.

**The performance gate, and why its baseline moved.** `perf-guard --check`
failed on five of nine kernels — fib +7.8%, strscan +10.0%, subcall +11.0%,
rats +26.0%, regexloop +18.5% — and the baseline was re-recorded rather than
the release being held. The reason it is not a code regression: every commit
between the previous record and this tag was built arm64 and measured one at a
time on a settled machine, eight points across the window, and no kernel moves
outside noise at any of them. The control is the finding — the commit that
RECORDED the old baseline, rebuilt today, measures fib 377.7 / rats 237.0 /
regexloop 134.8, which are today's numbers and not the ones it wrote. The one
real movement in the window runs the other way: `ea81a5f` makes regexloop ~10%
faster. Ruled out by measurement rather than argument: machine load (identical
at load 2.5 and 4.0, before and after a reboot), OS and toolchain (unchanged
since February), power and thermal state, and the kernels themselves
(`perf-guard.raku` byte-identical since the last record). A different machine
does not explain it either — four of the nine kernels still match the old
numbers, and a slower box would move all nine.

So the previous baseline is not reproducible on this machine and the cause is
not known. `best` keeps every earlier figure, so `vs best` still reads fib
+12.2%, strscan +11.8%, subcall +13.5%, rats +31.7%, regexloop +19.2% — the
debt is carried in the open rather than reset — and the full account sits in
`tools/perf-baseline.raku` beside the numbers. **Do not read those five as a
target that was met.** Finding the cause belongs to v3.22.0.

**Left open, for the review.** Four things this release's gates exposed about
the gates themselves. The Roast harness interleaves child diagnostics into its
own status lines under `--workers=4` (four corrupted lines per run — the
tallies are computed from data and are sound, but the file list is parsed from
those lines). No `roast.txt` was archived from v3.20.1, so the documented
file-list diff had no baseline and fell back to a development run. A compiled
binary accepts and silently ignores `-e`, so a program that shells out to
`$*EXECUTABLE -e …` re-runs itself — `t/regression/anton-batch-round2.raku`
does exactly that and fork-bombed the machine to 1,253 processes during
`slim-diff`, which reported the timeout, passed, and left the chain running
rather than reaping it. And `perf-guard` picks the first of `build/`,
`build-arm64/`, `./rakupp`, which on the machine of record is the x86_64 build
— so the gate command exactly as RELEASING.md writes it reports inconclusive
instead of measuring.

## v3.20.1 (2026-08-27) — v3.20.0, correctly named

Identical content to v3.20.0 plus the version identity: the v3.20.0 tag was
cut one commit before the `project(VERSION …)` bump, so its binaries
self-report 3.7.0 (the v3.0.0 mistake, reprised and caught while completing
the post-tag procedure). Per the release rules a published tag is never
moved — v3.20.1 is the same release, built from a commit whose binaries,
docs and dashboard data all agree on the name. Install this one; the
v3.20.0 release is marked superseded. All measurements in the v3.20.0
entry below apply unchanged.

## v3.20.0 (2026-08-27) — the cooldown: one implementation of everything, and fez installs

| | v3.7.0 | v3.20.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,679 | **198,791** |
| Roast files fully passing | 633 / 1,464 | **638 / 1,464** |
| Local regression suite (`t/run.raku`) | 512 | **567** |
| Module battery (vs each dist's own reference run) | 50 / 59 | **48 / 59** |
| `say "Hello"` compiled with `--exe` | 9,091,256 B | **9,823,512 B** |
| …compiled with `--exe --slim` | 5,827,368 B | **6,510,864 B** |

(The version jumps 3.7 → 3.20 to clear the historical v3.14.0 still known to
Homebrew; versions are monotonic, not semantic. The battery row is a
**regression**, and these notes originally hid it: the release-day tally
double-counted an interleaved log and wrote a fictitious 97/105 here; the
measured figure is 48/59, two dists down from v3.7.0. Both drops trace to
engine bugs — Data::Dump to a latent `temp`-under-statement-modifier bug
newly exposed by the module loader finding Terminal::ANSIColor, HTTP::Tiny
(and intermittently Log::Async) to a real v3.20.0 regression where a regex
answered by a predicate block no longer matched the element or set the
caller's `$/`. Both are fixed on main immediately after the release, which
restores the battery to 50/59. The Roast release run took
three passes on an idle box and the file count repeats at 638 — the band was
638 / 638 / 637 — with the assertion figure quoted from a repeating-profile
pass, not the best seen. The per-file diff against v3.7.0's published map:
eleven files newly full in every pass (among them `S29-context/evalfile.t`,
`S06-multi/positional-vs-named.t`, `S17-supply/lines.t`/`words.t`), five of
the seven drops are the documented harness-timeout family (each passes
standalone, `nfc-concat.t` at 2943/2943), one is a log-parsing artifact
verified full standalone, and one — `integration/advent2012-day14.t` — is a
real, understood change: the engine no longer invents a step for an
underivable sequence, and that file's prime sieve was passing on a guessed
step that put 9 into a list of primes; it needs lazy seed streaming, noted
as a follow-up.)

### A 360° review, then three gated batches

The release is [REVIEW-3.7.md](docs/dev/findings/REVIEW-3.7.md) worked to
completion: a fresh-eyes review of the tree — fifteen duplication clusters,
six with proven behavioural drift, verified silent bugs, and the per-op
costs the perf gate could not see — then three batches, each gated.

**Silent wrong answers.** `[<] 3,1,2` answered `True` compiled and `False`
interpreted; `"/nope".IO.open` handed back a live handle; `slurp($p, :bin)`
returned a CRLF-squeezed `Str`; `Rakudo::Internals::JSON.to-json` emitted
invalid JSON for a quote in a hash key; `let` in a method never restored on
unwind; `sleep-till` was a stub of a routine Raku doesn't have (deleted —
`sleep-until` was already real); underivable sequences invented a step where
Rakudo throws `X::Sequence::Deduction` — deduction reads the last three
seeds, and it fires when generation actually needs the step, not eagerly;
every bare `Failure` type-object return became an armed Failure; a negative
subscript read answers an armed `X::OutOfRange` Failure uniformly across
the subscript arms and `.AT-POS` (the release gate itself corrected the
first cut of this, which threw eagerly — Roast stores these Failures in
arrays and asserts the type). A missing CORE enum surfaced en route:
`ProtocolType` (`PROTO_TCP`/`PROTO_UDP`) is in at Rakudo's values.

**One implementation of everything.** The reduce metaop (compiled binaries
now fold through the interpreter's own `applyReduce`), Z/X (one-level
element model everywhere, the endless-`Z` lazy view on every path), hyper
compound assignment (parenthesised-list write-back included, and the
markers' pointing enforced: `»op=«` with unequal lengths throws
`X::HyperOp::NonDWIM`, measured against Rakudo across the whole matrix),
the `.can`/`.^lookup` probe, the EVAL/EVALFILE predicate (both gaps
closed), the JSON string escaper, IO::Spec's tmpdir, and the default
constructor's attribute walk — each existed as two or three diverging
copies; each is one now. `class D is DateTime { has $.a = 1; has $.b =
$!a * 2 }` used to die "no self available"; it constructs byte-identically
to Rakudo. The strictness gate also flushed out a real use-after-free in
the multi-method no-match deferral (a raw pointer into `redispatchStack_`
across a reallocating push; ASan-verified fixed, by index).

**Measured micro-opts.** Every landing carries its own interleaved A/B
against a snapshotted pre-batch binary: a regex-literal closed-pattern
cache plus a move into `$/` (a new regex-in-a-loop guard kernel measures
−3.4/−4.4/−4.2% over three rounds), `Callable` slimmed ~72 bytes mid-struct
(fib −2.2/−1.8%), and a protoDepth counter replacing a per-block-statement
TLS probe (−1.9%). Two review claims were withdrawn with evidence rather
than "optimized"; three designed-but-unmeasured candidates wait for kernels
of their own.

### The perf gate: a false red, and a re-recorded baseline

Mid-review the gate went red — hash +11%, strscan/rats +7%. Pivot-build
forensics (seven fresh arm64 builds spanning baseline→HEAD, strict-idle,
guard-arbitrated) showed no commit moved anything: a fresh build of the
baseline commit itself reproduced the "regression" against its own recorded
numbers, with compiler and flags provably unchanged — the 08-24 recording
captured an unusually quiet machine. The baseline is re-recorded on this
release's build, and the guard gained its ninth kernel, `regexloop`,
because no previous kernel contained a regex at all.

### fez installs, zef works ([#37](https://github.com/ash/rakupp/issues/37))

Behind one "fail to install fez" sat seven general bugs, each hiding the
next: the lexer-fused `<->`/`<=>`/`<+>` tokens as colonpair angle values;
`:ver("*")` rejecting every candidate; a non-literal `use` adverb matched
as source text; `$?DISTRIBUTION.meta` dying in `-I`-loaded modules;
`my Bool @a = Nil` answering empty; "Cannot invoke non-Callable value of
type Any" where Rakudo coerces; and `my Hash() %options` losing its
variable to the empty coercion parens. Plus: junction eigenstates that are
interpolating regexes match in their captured env (fez's glob patterns used
to match everything). End to end, in a clean HOME: `rakupp install fez`
runs fez's suite and installs, `fez version` answers; `zef install
Text::Table::Simple` fetches, tests, installs, and the module runs. zef's
own suite: 1/10 files → 8/10. And `rakupp uninstall fez` no longer spends
forty seconds spawning `shasum` per index key — the engine's own SHA-1 is
exposed to the installer (40.07 s → 0.17 s).

### Portability and the slim contract

CI is green on all five legs: Windows (MSVC and MinGW) gained the missing
`S_IS*` macros and a `pollfd` cast, OpenBSD its own spelling of birthtime
(`__st_birthtime`), and the darwin slim budgets were re-derived over real
growth. The slim-diff release gate caught a compiled grammar program whose
slim build died on a `»` in a comment — the lexer's exotic-numeral probe
now answers "no" without consulting the cut table, while value-producing
askers (`.unival`) still throw: cuts throw, they just don't throw for
questions the cut cannot change.

## v3.7.0 (2026-08-24) — the whole ecosystem, and a new oracle

| | v3.6.0 | v3.7.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,642 | **198,679** |
| Roast files fully passing | 633 / 1,464 | **633 / 1,464** |
| Local regression suite (`t/run.raku`) | 499 | **512** |
| Module battery (own install-time suites) | 49 / 59 | **50 / 59** |
| Documentation examples reproduced exactly | 949 | **950** |
| `say "Hello"` compiled with `--exe` | 8,511,112 B | **9,091,256 B** |
| …compiled with `--exe --slim` | 5,247,200 B | **5,827,368 B** |

Measured against **Rakudo 2026.08**, which landed during this cycle and is now
the oracle era the engine reports and the gates verify against.

The Roast release run took five passes and the file count repeats at 633; the
band was 633 / 631 / 633 / 633 / 633. Each pass drops exactly one file to the
harness's 10-second timeout and it is a *different* file every time — the
union of the five is **634**, and `comm -23` against the last published
per-file map (v3.6.0) is **empty**: nothing regressed in any run. Every file
that some pass dropped scores 100% when run alone, `S03-operators/scalar-assign.t`
(4 assertions) three times over. The one genuine gain is
`S32-list/map_function_return_values.t`, which every pass agrees on.

Two roast files had been left renamed `.SKIP` in the checkout since before
v3.6.0 — `S04-statements/try.t` and `S12-construction/destruction.t`, both of
which [ROAST.md](docs/status/ROAST.md) already describes as measured in-run.
They are restored, which is why the denominator is 1,464 rather than the 1,462
a run would otherwise report.

### The ecosystem sweep: 2,524 distributions, and what they taught the engine

The headline work of this release is not in the tables above. Every
distribution in the REA index — **2,524 dists, the latest release of each** —
was put through `rakupp test`: its build hook, its dependency install, its own
test suite. Then a fix campaign over the failure clusters, then a re-run of
every non-passing dist on the fixed engine. **637 of 2,524 pass their own
suites**, with 421 more blocked by a failing dependency before their own tests
could run. The method, the per-dist results and the green list are in
[ECOSWEEP-2026-08.md](docs/dev/findings/ECOSWEEP-2026-08.md).

The conversion count is modest on purpose, and the findings say why: each fix
tends to move its cluster **one rung**. A dist that failed to parse now runs
its suite and fails a real assertion instead. "Pass" is the top rung, not the
next one.

What the sweep found, in batches: four lexer mis-scans (three of them
swallows); `given`/`with` binding `$_` without a fresh container; a sigilless
binder on a statement condition (`if EXPR -> \x { }`); `<alias=$var>` matching
anything at all; `comb(:match)` answering strings; `.hyper`/`.race` running
serially; `IO::Handle.spurt(:close)` writing nothing whatsoever.

The DBIish ladder took `01-basic` green on all five shipped drivers, and cost
six separate fixes — among them that `is native(LIB)` resolves LIB in the
**declaring** module rather than the caller (two drivers with same-named
constants had SQLite's natives dlopening Pg's `pq`), and that every method
carries the implicit `*%_` whether its signature mentions it or not.

The Digest pair went from **55 s to 0.16 s** on 1 KB of sha512 (Rakudo: 0.09)
on two changes: a u64/u128 machine-word lane, because SHA-512's whole working
set sits in [0, 2^64) and could not fit a signed int64, so every top-bit word
had been falling into a base-1e9 BigInt where a bit op is a radix conversion;
and expression `BEGIN` evaluating **once per node** instead of with
do-semantics — Digest::SHA2 indexes a `BEGIN`-built 80-root table inside its
round loop, which had meant 6,400 square roots per block, none needed twice.

### `$*VM.config` was the string "moar"

Found by the release's own module battery, and by nothing else. The
`Distro`/`Kernel`/`VM` dispatch arm ends in a lenient accessor that answers the
object's *name* for anything it does not recognise, so `$*VM.config` was the
`Str` `"moar"` and `$*VM.config<obj>` was an associative subscript on it.

That was invisible for as long as such a subscript gave a quiet `Any`:
LibraryMake — the build helper a long tail of NativeCall dists shells out to —
filled a Makefile template with undefined values and its suite still scored
1/1, because its build subtest skipped itself. Once associative indexing on a
defined scalar started dying as Rakudo's does (this cycle, see below), the same
line took the whole suite down: **0/1 against Rakudo's 1/1**.

`config` now has an arm of its own, returning a Hash that describes *this*
engine's toolchain rather than copying MoarVM's — the compiler `--exe` would
drive (with `CC`/`LD`/`CFLAGS`/`LDFLAGS`/`LDLIBS`/`MAKE` honoured from the
environment), the platform's object, shared-library and executable spellings,
and the `%s` templates the readers substitute into. LibraryMake now processes
the Makefile, compiles the object, links the binary and runs it — further than
it gets under Rakudo on this machine, where `build-tools-installed()` declines
and the subtest skips. Nothing in Roast or `t/` reads `$*VM.config`; gate 6
exists for exactly this shape of defect.

### Also in this release

- **Associative indexing on a defined scalar dies**, as it does under Rakudo:
  `$str<key>` used to answer an empty `Any`. Silence is the wrong failure here,
  because `<…>` after a variable is not always something the author typed — in
  a `qq` template `"<div>$a$b</div>"` the parser reads `$b</div>` as
  `$b<'/div'>`, so the quiet answer swallowed the closing tag and a generated
  page went out with its markup truncated.
- **`run`/`shell` inherit a child's stderr again.** There were only ever two
  modes — a pipe when the caller asked to capture, `/dev/null` otherwise — so
  `:!err` (discard) and no adverb at all (Rakudo *inherits*) collapsed into the
  same silence, and every diagnostic a child wrote was lost.
- **A sixth binding host: Wolfram Language.** `bindings/wolfram/RakuLang.wl` is
  pure WL over `ForeignFunctionLoad`, no compiled glue; `calc` prints
  byte-identical with the other five hosts.
- **`rakupp install`** — the same index and the same store as zef, no Rakudo
  needed; it asks the store before fetching, building and testing a dist again,
  understands the phase-hash `depends` a fifth of the ecosystem writes, and
  gives `bin/` scripts named wrappers that run under both engines.
- **JSON::Fast's `to-json`/`from-json` run native when the call is covered**,
  and the wrap writes non-ASCII natively — BMP text raw, astral codepoints as
  upper-case surrogate pairs (327 ms → 6.1 ms on a 278 KB corpus).
- **`live/`** — a home for software that already existed, opening with a
  Sparrow6 scenario, and the startup axis it makes measurable.

### Performance

`perf-guard --check` is green with the worst kernel at **+2.8%** against a 5%
tolerance, and four of the eight faster than the last release
(`subcall` −2.7%, `strpass` −2.3%, `strscan` −1.6%, `asg` −1.4%). The baseline
is re-recorded at this tag.

The benchmark tables were re-measured in full on 2026-08-24, because the
reference engine changed underneath them: **Rakudo v2026.07 → v2026.08**. Its
column moved a few percent in both directions (`strcat` 179.9 → 166.3 ms
against `loopsum` 261.7 → 276.4) and none of it is a trend. Raku++'s own lanes
are flat, as they should be — the only engine change since the previous sitting
is an accessor no kernel touches. The `-O` table was re-measured this round
rather than carried forward.

One caveat is now written down in [BENCHMARKS.md](docs/status/BENCHMARKS.md)
that never had been: **the reference engine runs under Rosetta 2.** The only
Rakudo on the benchmark machine is the Intel Homebrew build, an x86_64 binary
translated on an arm64 host, so it pays the same 1.7–2× penalty that file
already warns about for a mis-built Raku++ binary — and the harness's
architecture guard inspects `$RAKUPP` only, so it cannot see it. Every earlier
revision measured Rakudo the same way, so the series is self-consistent and the
trends hold; the absolute multiples against Rakudo are an **upper bound**, not
a like-for-like result. Correcting it means re-measuring the whole series
against an arm64 Rakudo, and is deliberately left open rather than done
silently mid-series.

### Deliberately left open

- `NativeHelpers::Blob` (1/4) and `AttrX::Mooish` (1/35) remain the battery's
  two standing DIFFs.
- `Log::Async` crossed to PASS this run, but t/14-frame is a real race in async
  delivery and a coin toss either way — ours to fix, not fixed here.
- `objects` is still the one benchmark kernel Rakudo leads (1.8×), and the only
  one that measures `class`/`has`/method dispatch. Nothing is profiled yet.

## v3.6.0 (2026-08-21) — the Perl 5 lessons

| | v3.5.0 | v3.6.0 |
|---|---:|---:|
| Roast assertions (all declared) | 198,628 | **198,642** |
| Roast files fully passing | 630 / 1,462 | **633 / 1,464** |
| Local regression suite (`t/run.raku`) | 491 | **499** |
| `say "Hello"` compiled with `--exe` | 8,493,752 B | **8,511,112 B** |
| …compiled with `--exe --slim` | 5,246,376 B | **5,247,200 B** |

The release trio (`--workers=4`) gave 631 / 629 / 633 files with 16-19
timeouts; the quoted run's fully-passing list contains every file the others
passed. Against the last **published** per-file map (v3.14.0 — the v3.5.0
release skipped the site republish, which this release makes up), the
file-list diff is **clean**: the one file below the baseline in all three
runs (`S32-list/map_function_return_values.t`) is timing-marginal and scores
2/2 re-run alone — the documented timeout flutter, not a regression.

### An outside remark became a kernel, and the kernel reached perl

perlancar described native-compiled Raku++ as "only twice slower than
Perl 5" — without saying what he ran. A hash-fill workload built here to
probe the claim was indeed about twice perl's speed, and profiling it found
the factor of two was three removable constants — `%h.values` materializing the whole hash as a Pair
snapshot it then discarded (56% of the kernel), a second element-wise copy in
array assignment, and a `Value` built and destroyed per literal interpolation
part — and none of them the hashing itself. The workload now ships as
`tools/bench/hashfill.{raku,pl}`, the same program line for line in both
languages, and `run-bench.raku` grew a `perl` column behind the same
byte-identical-output gate as the other engines.

After the fixes and the `ValueHash` payload below, the full mode ladder
measured in one sitting reads: perl 81.8 ms, `--exe -O3` 82.1 ms (a
statistical tie), `--exe -O` 84.0 ms, `--exe` 92.9 ms, interp 250.1 ms —
[BENCHMARKS.md](docs/status/BENCHMARKS.md) "vs Perl 5" has the tables.

### The Perl 5 study, and its first applied item

[PERL5-TECHNIQUES.md](docs/dev/findings/engines/PERL5-TECHNIQUES.md) reads the Perl 5
sources against this interpreter's hot paths: eight techniques, each grounded
in the file that implements it, ranked by expected payoff. The first landed in
this release: **ValueHash** replaces the hash payload's
`std::map<std::string, Value>` (a red-black tree — O(log n) with a full
string comparison per level) with a compact insertion-ordered hash storing
each key's hash beside it, compare-hash-before-bytes, over dense entries with
a power-of-two probe index. Reference stability across autovivifying inserts
is kept by construction (deque-backed, append-only, erase marks); the sorted
rendering `std::map` gave for free (`Hash.gist`, quanthash gist, `.Str`) sorts
explicitly now, which is what Rakudo does. The `hash` kernel: native
20.5 → 13.1 ms, interp 49.4 → 42.1 ms; non-hash kernels unchanged.

The insertion-order audit came to three files and one real bug: `Mix.total`
summed fractional weights in a `double`, so its rounding depended on
iteration order — it now sums exactly through the numeric tower (Rat stays
Rat, Rakudo's answer). Two `objecthash.t` assertions that only ever passed by
the accident of sorted iteration (their typed-object-hash feature is
unimplemented and the hash content already wrong) are honestly failing now.

### DESTROY exists

Roast's `destruction.t` spun forever waiting for DESTROY submethods that had
never been implemented — the file used to "finish" only because its
`await start { loop }` was not really spinning before the async layer landed.
The protocol, in the Raku spirit that timely destruction is not guaranteed:
construction parks instances of DESTROY-declaring classes in a registry
(anything else pays two map lookups); a sweep runs the chain — each class's
own submethod, child first, the reverse of BUILD — for entries the registry
alone still owns, triggered by `$*VM.request-garbage-collection` (a real hook
now), by allocation pressure, and at program end before the END phasers.
`destruction.t`: timeout → 6/6. The 300k-construction kernel measures no cost.

### Also in this release

- `.fc` folds ASCII down again — the v3.5.x ASCII fast path sent fold-case
  through `toupper`; `S32-str/fc.t` is back at 12/12.
- A missed method call no longer re-executes the class body — hoistSubs'
  forward-reference record was never retired after the declaration ran, so
  the method-not-found fallback exec()'d the whole body again, statements and
  all. `S12-methods/class-and-instance.t`, which had regressed in the v3.5.x
  cycle (13 tests against a plan of 12), is back at [PASS] 12/12.
- `--exe -o` naming a directory is refused up front rather than left to the
  linker.
- The values-path fixes above also serve the interpreter: `%h.values` /
  `.keys` / `.kv` / `.pairs` / `.antipairs` skip the discarded snapshot
  everywhere.

### Performance accounting

**The perf-guard baseline was re-recorded this release, and here is why.** The
old baseline (2026-08-11, v3.14.0) was measured on the previous machine
(Darwin 24.6); this release's gates ran on a different one (Darwin 25.5),
where every kernel reads 10-48% over that stale baseline — including the
v3.5.1 release binary itself, rebuilt from its tag and measured the same
hour (fib 773.5 ms against the baseline's 656.4). Same-machine, same-hour
A/B against that v3.5.1 binary shows **zero regressions**: fib 773.5 → 727.5,
hash 50.0 → 43.5, strpass 200.4 → 190.2, subcall 339.6 → 330.2, the rest
within noise. The baseline file now records this machine; the old `best`
figures stand as the standing debt the guard reports.

Left open, named: `roles-6e.t`'s
role-ordered DESTROY/BUILD sequence. Two comparison rows are **omitted
rather than stale-quoted**: the distribution battery (49/59 at v3.5.0) and
the documentation-examples corpus (949 at v3.5.0) both live on the previous
machine and were not re-run here. The in-repo docs differential
(`tools/doc-examples-diff.raku`) did run: 208 MATCH, 9 DIFFER (version
strings and Proc addresses — the documented expected set), 13 RAKUDO-FAILS,
45 BOTH-FAIL.

## v3.5.1 (2026-08-20) — the Raku.js build finds its headers

A build-script fix and nothing else: `v3.5.0..v3.5.1` is one file, and no
engine source is in it. The interpreter is byte-for-byte the v3.5.0 engine
plus its version string, so that release's measured figures stand unchanged.

`rakujs/build.sh` compiled with `-Iinclude` but not `-Iinclude/rakupp`, and
`src/ExtCtx.h` includes `"rakupp_ext.h"` — the flat spelling, which resolves
after an install and which CMake has carried a path for since the extension
ABI landed. So `EmbedApi.cpp` compiled everywhere except the WebAssembly
pipeline, and nothing noticed until the v3.5.0 release run exercised that job
and shipped without the Raku.js bundle.

v3.5.0's tag is left where it is: it names the commit its binaries were built
from, and moving a published tag is how a release ends up serving assets from
two different commits.

## v3.5.0 (2026-08-20) — the 6.e language revision

| | v3.14.0 | v3.5.0 |
|---|---:|---:|
| Roast assertions (all declared) | 195,992 | **198,628** |
| Roast files fully passing | 594 | **630** |
| Documentation examples byte-identical | 948 | **949** |
| Distributions passing their own suite | 48 / 59 | **49 / 59** |
| Local regression suite (`t/run.raku`) | 433 | **491** |
| `say "Hello"` compiled with `--exe` | 8,087,112 B | **8,493,752 B** |
| …compiled with `--exe --slim` | 4,856,936 B | **5,246,376 B** |

On the version number: this follows v3.14.0 and is not a revert. The release is
named for the language revision it carries; **4.0.0 is reserved** for the
modules and embedding milestone. Note that package managers order 3.5.0 *below*
3.14.0, so an upgrade will not be offered by version comparison alone.

Six Roast runs on one machine gave 629 / 629 / 629 / 629 / 628 / 630 files with
13-15 timeouts; the quoted figures are the last run, whose file list contains
every file the others passed plus one. Two files dropped in the 628 run
(`S17-channel/stress.t`, `integration/99problems-51-to-60.t`) and both score
5/5 and 37/37 re-run alone — the documented timeout flutter, not a regression.
**The gate is the file list, and against the release's reference run it is
clean: zero regressed, one gained.**

### `use v6.e.PREVIEW;` turns on the whole of 6.e, and nothing else turns it on

The whole of [6E-PLAN](docs/dev/plans/6E-PLAN.md). The support matrix at
[raku.online/spec/6e](https://raku.online/spec/6e/) runs 51 tracked changes four
ways — Rakudo 6.d, Rakudo 6.e, Raku++ 6.d, Raku++ 6.e — and now reads **50 full,
0 divergent, 0 partial, 1 not implemented**, against 23 / 1 / 19 / 8 when the
plan was written. The one is RakuAST, which is [its own
campaign](docs/dev/plans/RAKUAST-PLAN.md) and deliberately postponed.

Three decisions shaped it:

- **The revision is a property of the code, not of the process.** Each
  compilation unit records the revision it was compiled under, each code object
  inherits it from its unit, and the runtime reads the revision of the code that
  is *executing*. A sub compiled under 6.e keeps 6.e semantics when a 6.d
  mainline calls it, and a module written for either revision works inside a
  program written for the other.
- **Under 6.d, do the 6.d thing — always.** Thirteen 6.e behaviours had been on
  by default, which made them 6.d divergences rather than 6.e features. A 6.d
  program must not be able to tell which engine it is running on.
- **The additions are gated too** — `snip`, `snitch`, `nano`, `trans`, sub-form
  `rotor`, `.nomark`, `IO::Path.stem`, `Format`/`Formatter` and the rest are
  invisible under 6.d, exactly as they are in Rakudo. Hiding a routine that
  works can only break code; the deciding argument is that a program's meaning
  must not depend on the engine, and that the per-unit revision makes it safe.

Three items are deliberately **not** gated, each for its own reason, and are
named in the plan: multi-character `.succ` string ranges (blocked on the
deferred Str-range work), nested same-name packages (6.d's silent stash
replacement, which Rakudo's own warning calls legacy), and blocks accepting
extra positionals (an engine-wide arity gap, not a 6.e matter).

### Real-world sweeps

- **The Weekly Challenge, round two.** Challenges 371-387 — 351 files by 21
  authors, written after the engine was already passing 196k assertions. Thirteen
  fix batches took byte-identical output from 184 of 246 counted files to 229 of
  252 (**74.8% → 90.9%**), each batch gated on a full Roast run.
- **The 100 newest distributions in the ecosystem** ([the first freshness
  sweep](docs/dev/findings/FRESH100-2026-08-20.md)): 16 pass their own suite, 32
  fail on their own account, 49 never reach their tests. Its parse cluster was
  proven ours by a `rakudo -c` control and fixed — a named slurpy in a declaration
  list, a sigilless capture as invocant, a typed pointy parameter on a statement
  condition, chained statement modifiers, and `with` after a parenless call.
- **`require ::($name)` had stopped loading anything**, found by this release's
  battery gate. `require` evaluated its operand, so the symbolic ref resolved as
  a *symbol* — and the module it names is by definition not yet loaded. Bisected
  to the v4 arc; broken for a week and through the whole 6.e campaign. Every
  distribution that loads a driver, font or plugin by computed name was affected.

### Notes

- **Slim size budgets raised** to 5.5 MB (`--slim=-all`) and 6.0 MB (bare
  `--slim`) on darwin. A language revision's worth of engine put the smallest
  possible `hello` at 5,246,376 bytes locally and 5,263,960 on CI's universal
  build, over a 5.0 MB line pinned from one machine at v3.14.0. The budgets are
  tripwires against a cut silently stopping; the growth is recorded here rather
  than absorbed silently.
- **`perf-guard --check` is green** against the v3.14.0 baseline: no kernel more
  than 5% slower, `strscan` 9.4% faster. A same-load A/B against a rebuilt
  v3.14.0 binary agrees.
- **`tools/slim-diff.raku` now runs every child with stdin closed.** A corpus
  `-ne` one-liner parked forever on input nobody sends, and the 30-second cap
  did not reap them: one release run left ~2,200 processes alive on the machine.
- **Known and open**: Log::Async's `t/14-frame` scores 5, 0 and 1 of 6 across
  three runs of the same binary — a real race in async delivery, present in
  v3.14.0 too, and the reason the battery figure moved by one in both directions
  during this release's gates.

## v3.14.0 (2026-08-11) — only what the program needs

| | v3.1.0 | v3.14.0 |
|---|---:|---:|
| Roast assertions (all declared) | 197,111 | **195,992** |
| Roast files fully passing | 595 | **594** |
| Documentation examples byte-identical | 951 | **948** |
| Distributions passing their own suite | 48 / 59 | **48 / 59** |
| Local regression suite (`t/run.raku`) | 406 | **433** |
| `say "Hello"` compiled with `--exe` | 9,830,680 B | **8,087,112 B** |
| …compiled with `--exe --slim` | — | **4,856,936 B** |

Four Roast runs on one machine gave 594 / 595 / 591 / 594 files at
195,992 / 196,811 / 195,979 / 195,817 assertions with 13 / 12 / 18 / 16
timeouts — no repeating count in the first three, so a fourth broke the tie
(the same thing happened at v3.0.1), and the quoted figures are the repeating
594-file profile's. The headline reads lower than v3.1.0's published 197,111,
and the honest comparison says that is the machine, not the code: a v3.1.0
binary rebuilt from its tag and run the same day on the same machine scored
197,089 over 594 files with 14 timeouts — its published 595 / 11 does not
reproduce today either, and the ~1,100-assertion spread is two or three
600-assertion files crossing the timeout line in either direction. The
definitive check: across the 1,314 files that ran to completion in BOTH that
reference run and this release's quoted run, the net assertion delta is
**−4** — four documented timing-flap files (S17 promise/supply, pick.t, one
integration file) each one assertion short. At assertion granularity, on the
same machine on the same day, the two binaries are equal.

**The gate that matters is the file LIST, and it is clean.** Diffed against
that same-day v3.1.0 reference: one file each way, both members of the
documented flap set, both passing solo on the binary that "lost" them
(`set_intersection.t` 579/579, `list-quote-junction.t` 16/16). Zero real
regressions, zero real gains.

### The SLIM campaign: a compiled binary stops carrying what it cannot reach

The whole of [SLIM-PLAN](docs/dev/plans/SLIM-PLAN.md), P0 through P5, in one
release. The number a stranger can re-measure: `say "Hello"` compiled with
`--exe --slim` is **4,856,936 bytes** — down 50.6% from v3.1.0's 9.83 MB —
while every program in `t/regression` and `examples/` produces byte-identical
stdout, stderr and exit status built slim and built full (the differential
gate, `tools/slim-diff.raku`: 241 of 270 corpus
programs byte-identical, 0 different, the rest named as non-compiling,
nondeterministic or timed out; the module-battery leg adds 51 of 60 dist
test files byte-identical, 0 different).

- **Level `safe` is the new no-flag default**: compiled binaries are
  dead-stripped and symbol-stripped (9.83 → 8.09 MB), no feature removed, no
  analysis run. `--slim=none` is the old output; `safe,+symbols` keeps the
  symbol table for readable crash reports.
- **Bare `--slim` means `auto`**: a scan over the program plus every embedded
  module proves features unreachable and cuts exactly those. Four features
  exist — `unicode-names` (uniname/uniparse/unival), `unicode-collation`
  (unicmp/coll/.collate), `unicode-props` (uniprop Script/Block/Bidi_Class),
  `eval` (EVAL/require/regex code blocks) — behind a five-archive split of
  the runtime (`librakupp_{rt,parse,ucd_names,ucd_coll,ucd_props}.a` plus a
  stub archive). Anything the scan cannot decide keeps the feature; any
  dynamic construct (EVAL, `::($name)`, `."$name"()`, `<$re>`, an unembedded
  module) keeps everything and says so on stderr. `--slim=max` cuts on
  static evidence and ignores the dynamic constructs — unsound by design.
- **A wrong cut throws, never lies**: every cut feature's entry points throw
  `X::Feature::NotBuilt` — typed, catchable (`when X::Feature::NotBuilt`),
  naming the feature and the rebuild flag. The negative suite
  (`t/slim/run.raku`, 48 checks) proves it feature by feature.
- **Explicit `±feature`** overrides any level (`-all,+unicode-names`;
  a named feature beats the `unicode` group beats `all`), and every conflict
  is a loud error naming the alternatives.
- **The key documents itself**: `--slim=help` (grammar + feature table with
  the real archive sizes), `--slim=list` (keep/cut per feature with the
  reason and bytes, no compile), `--slim=why:FEAT` (every site forcing the
  keep, with module and line), `--slim=verify` (build slim AND full, run
  both, emit only on byte-agreement — refuses wrong cuts and
  nondeterministic programs alike, measured).
- **Every binary carries a manifest**: `rakupp --exe-info BIN` prints the
  version, compile mode, slim level and cut list, read by byte-scan so it
  survives stripping.

### Correctness fixes the campaign surfaced

The differential gate and the stub discipline found real bugs, all fixed
here:

- **Native codegen silently mis-ran regexes that touch program variables** —
  `/a $x c/` failed to match and `/ a { $n = 42 } b /` skipped its block in
  every `--exe` binary, because C++ locals live outside the regex engine's
  interpreter-side environment. Such patterns now fall back to bundling
  (correct output, a `note:` explains); grammar rules and named-regex
  declarations stay native — their blocks run in match context, which works.
- **Ordinary numification reached the cuttable numeric-value table**:
  `"٤٢".Int` transliterates Nd digits through their numeric values. Decimal
  digits moved to a never-cut decade-starts table (`uniDigitValue`), and the
  cross-check against the full table found the old private copy had been
  **missing twelve newer-script decades** (Garay, Tulu-Tigalari, Sunuwar,
  Kawi, Tangsa, Kirat Rai, Nag Mundari, Ol Onal, …) — multi-digit numbers in
  those scripts lexed wrongly in every prior binary. Ol Onal's zero sits at
  U+1E5F1, a decade not aligned to `…0`, which is why it is a table and not
  a formula. After the fix every Nd digit in Unicode agrees: `.Int` equals
  `unival`.
- **`<:Lu>` under `-unicode-props` threw**: the property dispatcher built its
  script-name set — touching the cuttable SCRIPTS table — before the
  category checks. Categories, POSIX-ish names and binary properties now
  resolve from never-cut tables first.
- **`X::Feature::NotBuilt` could be swallowed into a silent no-match/no-op**
  by eight lenient catch sites in the regex machinery. It is now its own C++
  type, rethrown exactly where leniency must not apply; ordinary errors stay
  lenient.

### Also in this release

- `t/run.raku` grew 406 → 433 (every slim level, feature and directive has a
  golden) and `t/slim/run.raku` (48 checks) plus `tools/slim-diff.raku`
  joined the release gates (RELEASING.md gate 4b).
- `perf-guard --check` against the v3.1.0 baseline: every kernel is 1.9-3.0%
  FASTER (fib -2.5%, asg -1.9%, loopsum -3.0%, hash -3.0%, strscan -2.3%,
  strpass -2.5%, subcall -2.5%). The baseline was re-recorded at this release,
  per the discipline RELEASING.md documents.
- The battery leg of the differential found `use-ok` (the builtin Test
  module's runtime `require`) invisible to the scan — three dist load-tests
  threw under `--slim` where full builds passed. The scan now treats
  `use-ok`, `eval-dies-ok`/`eval-lives-ok` and string-form `throws-like` as
  the dynamic constructs they wrap.

The documentation-examples row moved 951 → 948 inside its documented ±5
band (Rakudo randomizes hash iteration order per process; the moved rows are
`Set`/`Bag`/`Mix` examples whose *oracle* output drifts between runs).

Deliberately left open: flipping `auto` to the default (SLIM-PLAN P6, gated
on several consecutive green releases plus a field-built binary); the scan
for `--aot` (P7); a codegen env-bridge so variable-touching regexes compile
natively instead of bundling.

## v3.1.0 (2026-08-11) — Raku++ becomes something you can link against

| | v3.0.1 | v3.1.0 |
|---|---:|---:|
| Roast assertions (all declared) | 197,080 | **197,111** |
| Roast files fully passing | 594 | **595** |
| Documentation examples byte-identical | 952 | **951** |
| Distributions passing their own suite | 48 / 59 | **48 / 59** |
| Local regression suite (`t/run.raku`) | 398 | **406** |

Three Roast runs on one machine gave 197,110 / 197,112 / 197,111 assertions
across 595 / 595 / 595 files with 11 timeouts each — an unusually tight band,
so the quoted figure is the middle of three identical profiles rather than a
repeating count picked out of a spread.

**The gate that matters is the file LIST, and it is clean.** Diffed against a
v3.0.1 build in a worktree: zero regressions, and zero real gains. Three files
looked like gains and were not — `S17-procasync/{stress,no-runaway-file-limit,
many-processes-no-close-stdin}.t` timed out in a loaded reference run and pass
on the v3.0.1 binary when run alone. They are reported here as noise because
that is what they are.

### rakupp is now a library, in both directions

The headline is an ABI, and it has two halves that share one value vocabulary
rather than growing two.

- **`librakupp` exists.** Built with `-DRAKUPP_BUILD_SHARED=ON` and now shipped
  in every release archive beside `librakupp_rt.a` — PIC, hidden visibility,
  soname, and an export table that is exactly the 43 `rk_*` entry points the
  headers declare, with no interpreter internals leaked. That last part is
  checked by `tools/embed-smoke.raku` on every CI run rather than assumed.
- **Extension ABI 2** ([EXTENSIONS.md](docs/guide/EXTENSIONS.md)) — `rk_call`,
  `rk_call_value` and `rk_can` let native code call back INTO Raku, which was
  missing in both directions; `rk_error`/`rk_clear_error` carry a Raku exception
  across a C frame without unwinding through it, and re-raise it with its
  ORIGINAL type if the extension declines to handle it; `rk_root`/`rk_unroot`
  give a value that outlives its call. Additive, with a downgrade handshake, so
  an extension built against ABI 1 keeps loading unchanged — proven against a
  binary compiled from the previous header.
- **An embedding API** ([EMBEDDING.md](docs/guide/EMBEDDING.md), `rakupp.h`) —
  `rk_new`/`rk_free` with the three host-hostile behaviours (the 1 GiB stack
  thread, the process-wide `SIGPIPE`, the owned stdout) all opt-in; `rk_eval`
  over the REPL's own mechanism, so an interpreter is a session; `rk_run` for
  whole-program semantics; output capture and stdin feeding. `rk_ctx` hands a
  host the same context an extension gets, so a host reaches every accessor —
  and `rk_call` — through one vocabulary.
- **Raku.js runs on the public API.** `rakujs/rakupp_web.cpp` includes
  `rakupp.h` and nothing from the interpreter; the hand-rolled `std::cin` rdbuf
  swap it carried for two years is now `rk_set_input`. Porting it is what added
  `rk_run`: a playground wants a program, not an expression.

**Extensions had never worked on Linux or the BSDs.** A plain ELF executable
keeps its symbols out of `.dynsym`, so the first `rk_*` call died with an
undefined-symbol error — and because a well-written module falls back quietly,
the only symptom was the fallback's timings. Fixed with a `--dynamic-list` that
exports the `rk_*` glob and nothing else. Windows was broken too, in the plain
sense that neither MSVC nor MinGW would compile the loader.

### Two crashes, and a silent data loss

All three are reachable from ordinary code, because v3.0.0 made parallel the
default — no `start` block or thread of your own is required to hit them.

- **Concurrent regex matching segfaulted**, roughly one run in four. Two
  independent data races found with ThreadSanitizer: a string literal
  NFC-normalized itself *in place* on first evaluation, mutating a `std::string`
  inside an AST node every thread shares; and `$/` scoped outward to a frame
  that every worker shares, so N threads assigned into one `std::map` at once.
- **Concurrent writes to an open handle lost data** — twelve threads writing a
  line each to a rebound `$*OUT` produced eleven lines, because appending to the
  handle's buffer was a read-modify-write on shared state.
- **The per-node eval caches published a pointer without its payload.** Relaxed
  atomics let a reader see the pointer without the bytes it addressed — benign
  on x86, not on arm64, which is what this project ships.

### Behaviour changes that may affect your code

- **`eqv` is now type-aware about containers.** A `List`, an `Array`, a `Seq`
  and a `Slip` are different types, so `(1,2) eqv [1,2]` is now `False`, as it
  is on Rakudo. Itemization still does not count: `[1,2] eqv $[1,2]` stays
  `True`. If a test compares a `.map`/`.grep` result against a `(…)` literal it
  will start failing — correctly; add `.List` to the left side. This flushed out
  seven such comparisons in this repo's own suite.
- **An untyped routine parameter is `Any`-constrained**, so `sub f($x) { }; f(Mu)`
  is now a type-check failure. A *block*'s untyped parameter stays
  `Mu`-constrained, so `(-> $x {…})(Mu)`, `for (Mu) -> $x` and `.map(-> $x {…})`
  are unaffected.
- **`|c` no longer flattens a single `Array` argument**, so
  `sub wrapper(|c) { inner(|c) }` forwards what it was given. This had been
  silently breaking real code: `JSON::Native`'s (then `Rakupp::JSON`) `to-json([1,2,3])` returned `1`.
- **`printf` honours a rebound `$*OUT`** instead of writing to the terminal.
- **`my $x; $x === Any` is `True`**, matching Rakudo.

### Performance

No regression, and the baseline was **re-recorded at this release** — it had
been reading `2026-07-29 (v1.5.1)`, three releases stale, which
[RELEASING.md](docs/dev/RELEASING.md) lists as a known blind spot. Every kernel
had drifted faster than that reference (`fib` −14.6%, `hash` −10.2%, `strscan`
−9.6%), so it could no longer have caught anything short of a tenth. `loopsum`
keeps its 1.0.0 `best` so the old debt stays visible rather than being reset.

### Deliberately left open

- A real `rakujs/build.sh` run: emscripten is not installed on the machine this
  was cut from, so the Raku.js port was verified by compiling and linking it
  natively against the real headers, with only `EMSCRIPTEN_KEEPALIVE` stubbed.
- `my Any $x = Mu` is still accepted in *assignment* — a different mechanism
  from binding, with a conservative allow-list that needs subtyping before `Any`
  can join it.
- A `my` inside the parenthesised `((my $y = 5) for ^1)` form does not leak to
  the enclosing scope as Rakudo's does. The plain statement-modifier spelling is
  correct on both engines.

## v3.0.1 (2026-08-09) — the procedure, run

v3.0.0 was tagged without running [the release procedure](docs/dev/RELEASING.md).
This release runs it. Every figure below was measured on the 3.0.1 binary, on
one machine, in one pass — which is the whole point of the procedure, and is
why the numbers here disagree with the ones v3.0.0 published.

| | v3.0.0 published | v3.0.1 measured |
|---|---:|---:|
| Roast assertions (all declared) | 197,191 | **197,080** |
| Roast files fully passing | 594 | **594** |
| Documentation examples byte-identical | 945 | **952** |
| Distributions passing their own suite | 47 / 59 | **48 / 59** |
| Local regression suite (`t/run.raku`) | 398 | **398** |

The Roast figures are lower because they are real: three runs on this machine
give 197,060 / 197,036 / 197,060 for the v3.0.0 code, and four runs of this one
give 197,082 / 197,056 / 197,098 / 197,080 across 595 / 593 / 594 / 594 files,
with 12–16 files timing out per run rather than the 5 the v3.0.0 notes claim.
The quoted figure is the repeating profile, not the best of them; the fourth
run exists because the first three produced no repeating file count. The
recurring timeouts are the scheduler and IO timing files, which are
load-sensitive; the count is reported here rather than tuned away.

### What v3.0.0 shipped wrong

- **The version was never bumped.** `project(RakuPP VERSION …)`, the Guix
  package and `flake.nix` all still said `2.0.0`, so every v3.0.0 binary
  answered `rakupp --version` with `2.0.0`.
- **The MSVC build did not link.** `rakuppJsonFastShimSource` was declared as
  a block-scope `extern` inside a function in `namespace rakupp`. That names
  `rakupp::…` under Clang and GCC but `::…` under MSVC, so the Windows job
  failed with `LNK2019` while the MinGW job (GCC) stayed green — which is
  exactly the shape a single-toolchain check misses.
- **Three of the five platform binaries on the release are from the wrong
  commit.** The tag was moved after the release was published: the
  `linux-x86_64`, `macos-universal` and `windows-x64` assets are dated
  2026-08-08 22:59 and were built before the JSON::Fast batch. Only the
  OpenBSD and MinGW assets came from the tagged commit, because those were the
  only jobs that passed on it.
- **A regression case passed only on machines that had two zef modules.**
  `t/regression/module-compat-cluster.raku` imports `JSON::Name` and
  `JSON::Unmarshal`, and `is json-name` is a trait, so the import has to be
  compile-time and cannot be probed from inside the file. It now declares
  `#?requires` for both, which the runner already understood.
- **The documentation figures disagreed with each other.** `docs/status/ROAST.md`
  and the README carried 197,191 / 218,772 while COUNTING, FEATURES, GUIDE,
  HIGHLIGHTS, OVERVIEW and ROADMAP still carried 197,090 / 218,675, and the
  timeout count read 5 in one file and 10 in another.

### JSON::Fast is no longer vendored

v3.0.0 compiled JSON::Fast's own source into the binary as a C++ string
literal and served it ahead of any copy on disk. It is not our module to
carry: the arrangement pinned users to 0.19 whatever they had installed,
silently, and put a third-party source tree inside the compiler with nothing
but a comment recording it — in a project whose first line advertises no
third-party dependencies. `NativeJsonFast.cpp`, the `loadModule` intercept
and the internal `rakupp-json-from-parts` builtin are all gone, along with the
`RAKUPP_JSON_FAST` escape hatch that existed only to switch between them.
`use JSON::Fast` now loads the module from disk and runs it as ordinary Raku.

The dist bar does not drop with the shim removed — it goes UP, 47/59 to 48/59,
for a reason unrelated to JSON (see Supply.wait below); JSON::Fast's own suite
matches Rakudo file for file, 13/14 against Rakudo's 13/14.

### Strings are shared, not copied

Removing the shim was only affordable because the reason for it turned out to
be a defect rather than a fact about interpretation. `Value` held its Str as a
`std::string` **by value**, and `Value` is copied on every argument pass, every
operand evaluation and every list element — so a long string was memcpy'd once
per operation. On top of that the "ASCII fast path" in the `nqp` scanning ops
re-scanned the string prefix on each call to decide whether a byte index was a
codepoint index. Both costs are O(length) per *character examined*, which makes
any tokenizer written in Raku O(n²) no matter how it is written.

`CowStr` (see [Value.h](src/Value.h)) keeps short strings inline, where
`std::string`'s own small-buffer optimisation already makes a copy free, and
promotes anything from 64 bytes up into a shared immutable body — so copying
becomes a refcount bump. Promotion is eager rather than lazy-on-first-copy
because rakupp runs work in parallel: a lazy promotion would have to mutate the
source from a const copy constructor. Because the promoted body is immutable it
is also a sound place to cache the two properties the scanning ops kept
recomputing, so `nqp::ordat`/`eqat`/`substr`/`chars` and `.chars` now answer
from it.

JSON::Fast parsing the same generated documents. Both rakupp columns run the
module as ordinary Raku; the v3.0.0 shim column is what v3.0.0 actually did
instead, and is a C++ parser rather than the module:

| input | v3.0.0 code, shim off | v3.0.1 | Rakudo | v3.0.0 as shipped (shim) |
|---|---:|---:|---:|---:|
| 51 KB | 255 ms | 102 ms | — | — |
| 103 KB | 777 ms | 190 ms | — | — |
| 208 KB | 3,245 ms | 381 ms | — | — |
| 421 KB | 13,969 ms | **764 ms** | 51 ms | 5 ms |

The scaling matters more than any single row: doubling the input used to
quadruple the time, and now doubles it — the rows above step by 1.86×, 2.00×,
2.00×. rakupp remains ~15× slower than compiled Rakudo on this workload, and
that residue is not an algorithmic defect: measured directly, a loop iteration
costs ~0.46 µs here against Rakudo's ~0.02 µs, so ~23× is what tree-walking an
AST costs against JIT-compiled bytecode. JSON::Fast is a per-character `nqp::`
loop, the worst possible shape for a tree-walker. Closing that gap is a
bytecode VM, not an optimisation.

Four sites were fixed, each the same mistake in a different place: an "ASCII
fast path" that re-derived whether the text was ASCII on every call, by
scanning it. `nqp::ordat`, `eqat`, `substr` and `chars` were the first three;
`nqp::index`, `findnotcclass` and `iscclass` were found afterwards by asking
why Rakudo was still faster than the remaining gap explained, and
`findnotcclass` alone — called once per string token, scanning the whole
document each time — was still quadratic on its own. `nqp::strtocodes` also
ran a full Unicode normalization pass over ASCII, which every normalization
form leaves unchanged.

**Read that table against the shim, not only against the column next to it.**
The middle column is the same interpreter with the shim switched off, so the
11× is the honest measure of what changed in the engine — but it is not what
v3.0.0 users had. v3.0.0 as shipped parsed that file in **5 ms**, because a
C++ parser was doing the work. Against that, 764 ms is **153× slower**, and
anyone who came to depend on v3.0.0's JSON::Fast speed will feel it. That
regression is the deliberate price of not shipping someone else's module
inside the compiler; the engine improvement is what keeps the price at 153×
rather than 2,800×. If the gap matters for your workload, the parse is still
available as ordinary Raku — it is simply no longer secretly replaced.

### `Supply.wait` never blocked

Found by re-measuring the module battery after the speedup, which is the
point of re-measuring: a performance change is also a concurrency change,
because it reorders every race in the system. `Log::Async` dropped two test
files, and the failing one reported `expected: ["one", "three"]` against
`got: ["one", "three"]` — not an equality bug but a list still being filled.

`Supply.wait` returned `True` immediately for every Supply; the `wait` case
sat in the same trivially-true line as `done`/`close`/`quit`. Measured, 0 ms
against Rakudo's 317 ms on a supplier completed after 300 ms. Anything using
it as a barrier was never synchronised, and whether it worked came down to
interpreter speed — the pre-3.0.1 binary won that race in Log::Async's suite
and a faster one lost it. A live Supply now waits on its Supplier's recorded
completion, polling under the supplier's own stripe with `sleepYield` between
checks so the emitter can run; `quit` records its state too, so a quit supply
releases `wait` instead of hanging it.

It blocks 304 ms where Rakudo blocks 317. Log::Async goes to 17/17 — better
than the 15/17 it managed before any of this release's work — which is what
takes the distribution bar from 47/59 to 48/59. Roast gained a fully-passing
file too, S17 among them. Left open: Rakudo also rethrows the
quit exception out of `wait` and we return `True`; and `Log::Async`'s
`t/14-frame` is flaky in parallel mode on the previous binary too, which looks
like `callframe` under worker threads.

Gate results on the 3.0.1 binary: `t/run.raku` 398/398; `perf-guard --check`
OK, no kernel more than 5% slower (fib −5.3%, asg −7.0%, hash −4.3%, loopsum
+4.5% and still behind its best — standing debt, not new); `run-optbench` OK,
interpreter, `--exe`, `--exe -O` and Rakudo agreeing on every kernel; the
conformance sweep at 952 documentation examples and 24 operator divergences in
4 clusters over 121 operators and 833 expressions.

Left open deliberately: the `perf-guard` baseline is still the one recorded at
v1.5.1 — it was not re-recorded for v2.0.0 or v3.0.0, so the gate has been
comparing against an old reference. It passes against it, so re-recording is a
separate decision rather than something to slip into this release. The guard
also has no string kernel, which is why a change of this size in the string
representation could pass it without being measured; the JSON table above is
standing in for one.

## v3.0.0 (2026-08-09) — faster by default

| | v2.0.0 | v3.0.0 |
|---|---:|---:|
| Roast assertions (all declared) | 197,090 | **197,191** |
| Roast files fully passing | 594 | **594** |
| Documentation examples byte-identical | 952 | **945**† |
| Distributions passing their own suite | 50 / 59 | **47 / 59**\* |
| Local regression suite (`t/run.raku`) | 312 | **398** |

The v3.0.0 Roast figure is measured **with both new defaults on** — the
configuration users actually get — and sits at the top of a four-run band
(197,186–197,191) with an identical 5-file timeout list per run, against the
GIL's 11 timeouts. †±5 documented band (Rakudo randomizes hash order per
process; the moved rows are Rakudo-vs-doc drift, not ours). \*A bar-raise in
the reference environment, not a regression: at v2.0.0 Rakudo could not load
the `Test::META` dependency chain, so `t/*meta*` files sat outside every
comparison; they now count — and 47/59 clears that stricter bar.

### JSON::Fast ships native

The ecosystem's most-depended-on module is the one module an interpreter
cannot serve: its parser walks text one grapheme at a time, and the 332 KB
SPDX license list `License::SPDX` loads cost 52.7 s (compiled Rakudo: ~1 s).
`use JSON::Fast` now loads an embedded shim — the module's own source with
only the parse machinery swapped for a C++ parser at full fidelity
(`Str.Numeric` number typing with arbitrary-precision `Int` and exact `Rat`,
surrogate pairs, strict escapes, `:immutable` `Map`/`List`, `:allow-jsonc`,
grapheme-accurate `X::JSON::AdditionalContent` positions). `to-json`, the
exception class and the `EXPORT` protocol stay the module's own code, and its
own 14-file suite is the acceptance gate: 14/14. The SPDX parse is 6.6 ms —
faster than compiled Rakudo's 32 ms. `RAKUPP_JSON_FAST=0` falls back to the
disk module for one release.

The speed uncovered six general faults, each fixed and Rakudo-verified: a
`*%named` slurpy's `where` clause was invisible to multi dispatch (an
empty-only `.new` candidate swallowed every call and recursed); attribute
user traits (`is json-name`, `is unmarshalled-by`, `is specification`) now
reach the Attribute meta-object, with the JSON::Name / JSON::Unmarshal /
META6 role checks and accessors answered from them; the precomp cache
dropped `use Foo:ver<…>` constraints entirely (works-fresh, breaks-cached);
the paren spelling `:ver(v0.0.20+)` wasn't parsed; an unbound dynamic read
as a defined empty container so `@*META-CANDIDATES // <defaults>` never fell
back (and a `my @*dyn` is now visible to its own initializer); and
`".".IO.parent` answered `"."` instead of `".."`. `License::SPDX.new`: 727
licenses in 0.3 s, previously never completed. `Test::META` passes 3/3.

### The three pillars

Planned 2026-08-07 ([VERSIONS.md](docs/dev/plans/VERSIONS.md)), landed in two
days of gated batches:

- **A grown-up CLI** ([CLI-PLAN.md](docs/dev/plans/CLI-PLAN.md)): one
  two-phase option parser; the perl one-liner surface (`-n -p -a -F -l -0`,
  in-place `-i[.bak]`, `-M`/`-m`, clusters like `-lane`) with live `perl`
  differentials in the suite; `--profile` with a routine-level wall profiler
  (fib(15) golden: exactly 1,973 calls); MAIN usage and Unix argument
  conventions oracle-verified against Rakudo, 34-case matrix.
- **Parallel by default** ([PARALLEL-PLAN.md](docs/dev/plans/PARALLEL-PLAN.md)):
  `start`/worker threads run on all cores; `RAKUPP_GIL=1` is the escape hatch
  (one release). The campaign hardened the runtime to the written memory
  model — a race in user data must never corrupt the interpreter: thread-local
  execution registers, decided-once atomic AST caches, striped containers, a
  locked worker registry, per-supplier mutexes, channel workers with parallel
  manners, daemon teardown, and a real compare-and-swap retry loop for `cas`
  (the thread.t livelock was three threads ABBA-deadlocked on the stripe
  pool). Parallel-mode measurement discipline lives in
  [PARALLEL-SPEEDUP.md](docs/guide/PARALLEL-SPEEDUP.md): 3.72× contention-free
  at N=4 on 4P cores.
- **True LTM by default** ([LTM-PLAN.md](docs/dev/plans/LTM-PLAN.md)):
  `|` alternation and protoregex dispatch rank by declarative prefix via a
  Thompson NFA per alternation — never executing user code during ranking —
  with lexical/grammar/`<sym>` expansion routes, `:m` literals and modeled
  `<ws>`; `RAKUPP_LTM=0` is the legacy probe (one release). Gates: the flag
  beat the probe on full Roast in every pair of the campaign with its fail
  set a strict subset; battery verdicts identical; spec-site 368/368 runnable
  examples in both settings. `internals/REGEX-LTM.md` documents the machinery.

Fixed along the way, each with a both-engine regression file: react/whenever
deferred activation with LAST/QUIT phasers (issue #18), geometric sequences
going exact past int64 (`(1, 2, 4 ... *)[110]` is now 2^110, not int64-max),
the 100-element list-gist cap, `Channel.list` draining until close, plain-regex
`<?{…}>` assertions evaluating for real, and the `@arr` interpolation ranking
as the LTM `|` it is in Rakudo.

## v2.0.0 (2026-08-07) — other people's code, honestly counted

| | v1.8.0 | v2.0.0 |
|---|---:|---:|
| Distributions passing their own suite | 32 / 59 | **50 / 59** |
| Roast assertions (all declared) | 197,060\* | **197,090** |
| Roast files fully passing | 633\* | **594** |
| Documentation examples byte-identical | 945 | **952** |
| Local regression suite (`t/run.raku`) | 280 | **312** |

\*inflated — see the next paragraph. The Roast figure is the middle of three
runs (197,090 / 197,087 / 197,092; 594 / 593 / 594 files — the suite's known
±3-assertion flap band) with matching denominators.

### The honest bar

The release-defining change is subtractive. `subtest "description" => { … }` —
the Pair form, which is how most of Roast (and nearly every ecosystem module)
writes subtests — **never ran its body**: the block arrived as a Pair value the
`subtest` builtin didn't extract, so every such subtest auto-passed as empty.
Fixing one line re-measured the world: the top line dropped 197,320 → 194,980
(−2,340 vacuous passes, −39 "fully passing" files) as the hidden bodies started
actually testing, and the rest of the cycle earned the total back honestly —
v2.0.0's 197,090 clears a bar v1.8.0's 197,060 never faced. Do not compare
Roast numbers across this boundary without that correction. Three
distributions' suites also fell when their subtests woke up and were won back
with general fixes before release.

### 32 → 50 of 59 distributions

The bar is unchanged from v1.5.2 — a distribution counts only when its own
`zef` install-time suite passes — and the additions are the deep end of the
top-50: **Cro::HTTP, Cro::Core, DBIish, HTTP::UserAgent, JSON::Fast,
Data::Dump, Config, XML, Text::Utils, Log::Async, HTTP::Tiny, IO::Glob** and
more. As ever, almost none of it was module-specific: the standout general
fixes include per-loop-execution `state` frames (Cro's `++state` counter),
lvalue-mode method calls (`$obj[$i] = v` through `return-rw`), object `.Str`
identity + structural `eqv`, parameterized-role `::T` binding and role puns,
`callwith`/`callsame` through built-in parents, and the reflection contract
(`^methods`, `.params`, `get_value`) that `Data::Dump` reads. The two
remaining DIFFs are known and scoped: `AttrX::Mooish` (deep Rakudo-metamodel
emulation, its own campaign) and `NativeHelpers::Blob` (MoarVM-bound by
design — it pokes MoarVM's C object layout).

### The pre-2.0 review

Before this release the whole hand-written source (~57k lines) got a
fresh-eyes review — nine parallel passes, five gated fix batches, every batch
held to zero Roast/battery/corpus regressions
([docs/dev/findings/REVIEW-2.0.md](docs/dev/findings/REVIEW-2.0.md)). It
removed ~170 lines of provably dead dispatch arms, fixed four oracle-verified
parser divergences (`@a»²`, `∞ < 5`, `$(EXPR with X)`, `:16<…>` radix
literals past 64 bits — the last un-blocked a 2,035-test Roast file), made
named/slurpy `where` constraints smartmatch, and closed six compiler-only
divergences — compiled anonymous subs and methods now have their `return`
boundary (a compiled `sub { fail … }` used to abort the binary), and two AST
fields that never survived the precomp cache now do. **The AST cache format
is now v3**: existing caches are silently re-parsed once after upgrading.

### `Supply.interval` is a real timer; `done` is a real control exception

`Supply.interval($interval, $delay?)` was a finite stand-in that emitted 0..4
instantly; it now ticks on real time, forever, with Rakudo's exact semantics
(first value after `$delay`, immediately by default). Making it real exposed
three long-standing async gaps, all fixed: `done` now *exits* the whenever
block / supply body / react body it is in; `whenever $supplier` taps the
supplier's `.Supply` instead of running the block eagerly; and `whenever
$promise` on an unkept promise registers and fires once with the kept value —
so the standard `react { whenever signal(SIGINT) {…}; whenever $kill { done } }`
server-shutdown shape works end to end.

### Performance

`perf-guard --check` passes against the recorded v1.5.1 baseline: `fib`,
`asg` and `hash` at or under baseline, and the `loopsum` debt the
battery-50 correctness work had introduced is **paid off** rather than
shipped. The per-loop-execution `state` frame (which Cro's `++state`
counter made necessary) put one extra scope hop on every lookup in every
loop — ~5% on `loopsum`. A conservative AST scan now skips the frame for
loops that provably declare no `state` (anything the scanner can't rule
out keeps it), cached per loop node; the state-reset semantics are
unchanged on every sensitive Roast file. The interpreter/compiler
agreement gate (`run-optbench`) passes 4-way on every kernel.

## v1.8.0 (2026-08-03) — other people's code

The whole release is about running code nobody here wrote. v1.5.2 set the
standard — a distribution counts as working only when its own `zef`
install-time test suite passes — and this is the largest move that number has
made. Almost none of it was module-specific work: the modules found general
bugs, and fixing those is what moved everything at once.

| | v1.7.0 | v1.8.0 |
|---|---:|---:|
| Roast assertions (all declared) | 196,590 | **197,060** |
| Roast files fully passing | 631 | **633** |
| Distributions passing their own suite | 18 / 59 | **32 / 59** |
| Operator divergences from Rakudo | 30 | **24** |

The Roast figure is the repeating profile of three runs (197,060 / 197,060 /
197,062, 633 files each time) with identical denominators, so no file stopped
emitting TAP — see [docs/status/COUNTING.md](docs/status/COUNTING.md) for why
that check matters more than the percentage.

### `URI` 0.3.8: 88 of 222 assertions, then 222 of 222

One distribution taken end to end in a day, by **twenty general interpreter
fixes and not one line of `URI`**. The ones with the widest blast radius:

- **Every subscript target takes the whole comma list.** `%h<k> = 1, 2` stores
  `$(1, 2)`, unlike `my $x = 1, 2`, which is item assignment. This was wrong for
  ordinary hashes and arrays, not only for `URI::Query`.
- **A `Proxy` is a container, not a value** — it was being rendered and compared
  as itself rather than through its `FETCH`.
- **A coercion parameter is the LEAST specific match.** `Str() $x` scored equal
  to an exact nominal type, so `multi method authority(Str() $a)` tied with
  `multi method authority(Nil)` and won on declaration order.
- **One answer for type conformance.** `~~` knew the whole story — a "does"
  table, the numeric and string towers, the class and role ancestry walk — while
  parameter dispatch had a second, laxer copy that returned a blanket true for
  any type object. The third bug of that day whose cause was a duplicated lookup
  that had drifted from its original; they are now one function.
- **A typed attribute resets to its TYPE, not to `Any`**, so `$!x = Nil` followed
  by `$!x .= new` works.
- **A `Hash` flattens to its `Pair`s**, so an empty one contributes nothing.

### `zef` installs, and seven more distributions pass

`zef` 1.1.3 runs under Raku++ and its install writes a real `CompUnit`
repository entry, so `install` → `use` works end to end. That needed `$*HOME`,
`$?DISTRIBUTION`, package-name adverbs, and `$*REPO.need`/`.installed`. `XML`
and `YAMLish` reached `zef test` along the way.

**The parser could not see installed modules, only ones on a `lib` path.** A
`use` is resolved to a *file* at parse time so the parser can scan it for the
operators it declares; that resolver was a second copy of the loader's, and it
only knew about search paths. A zef-installed module therefore contributed no
operators, and a program using one died with `Undefined routine 'SPACE'` from
inside a grammar. The two resolvers are now one.

### TLS runs, certificates and all

`IO::Socket::Async::SSL` works under Raku++, verification included. Three
general fixes got it there, none about TLS:

- **A `constant` as a return type.** `sub get_dh2048() returns DH` with
  `my constant DH = Pointer` died "Type 'DH' is not declared" the moment it
  returned: the return check consulted classes, subsets and native names but
  never the routine's own closure, which is where a constant lives.
- **`unless` accepted an `orwith` chain** it should have refused, so a dispatch
  written as `if !$!ssl {} elsif … {} orwith $!connected-promise {}` re-ran its
  handshake branch after every read.
- **`===` compared any kind-tagged hash by its rendering.** Right for
  `Set`/`Bag`/`Mix`, wrong for every reference type that is a hash underneath:
  two distinct `Promise`s both render `Promise`, so they compared identical, and
  a socket retiring a finished write with `.grep({ $_ !=== $p })` discarded every
  write it had. A follow-up pass extended identity to the four reference types
  stored as plain scalars — `Buf`, `Instant`, `Duration` — and gave `Capture` the
  value semantics it actually has. `Buf.new(1,2) === Buf.new(1,2)` was True.

**Left open, deliberately:** under the GIL a `Lock` is a no-op, so a `start`
block taking a lock runs inside the holder's critical section where Rakudo makes
it wait. Giving `Lock` a real recursive mutex fixes the ordering and then
deadlocks, because the module holds one process-wide lock across socket I/O and
the GIL and the mutex are taken in opposite orders. Fixing it properly means
making an `await` inside a lock release the GIL the way Rakudo's thread-pool
await does. The comment at the site now says this instead of claiming the GIL
already serialises.

### A precompiled-parse cache

Modules are parsed once and the AST is cached under `~/.cache/rakupp/precomp`,
which takes a module's cost from 16 ms to 5.7 ms interpreted and 19 ms to 6.6 ms
under `--exe` — 38% off total startup for `use XML` plus a mainline. There is no
bytecode: Raku++ walks the AST, so the AST already *is* its code representation,
and nothing on the hot path moved.

**Both halves are off by default** (`--precomp-modules=on`, `--precomp-files=on`,
or `RAKUPP_PRECOMP_*`): Raku++ does not write to a user's disk unasked.

Validation is by **content hash**, never by timestamp — `touch` changes nothing,
and an edit backdated to 1970 is still picked up, which is the failure mode of
Python's default `.pyc` scheme. One entry per source file, so twenty edits of a
module leave one entry, and the search path is part of the key because `-I`
decides *which file* a `use` resolves to.

Every bug found in this cache has been in invalidation rather than in the
serializer, including the last one: **an entry whose source file was deleted was
never removed.** It is now a third state, reported as `orphan` by
`--precomp-info` and dropped as Raku++ goes — after writing an entry it clears
any orphan sharing that entry's fan-out directory, which is 1/256th of the cache
and costs a few small reads. No timer, no age policy. See
[docs/guide/CACHING.md](docs/guide/CACHING.md).

### Compiled binaries carry their modules

`--exe`, `--aot` and `--bundle` embed the transitive `use` graph as serialized
ASTs, so a compiled binary runs with the module tree deleted.

This also fixed a class of bug rather than an instance: **`--aot` was silently
lossy.** The emitter listed each node type's fields by hand and dropped whatever
nobody remembered, so `my Int(Str) $n = "42"` compiled into a binary that threw a
type error. It now emits the same serialized blob the cache uses and cannot have
that shape of bug again. `--ast-roundtrip FILE` is the verification tool: 824
Roast files and 375 battery modules round-trip byte-identically.

### `showcase/modinfo`

A distribution inspector built on **seventeen ecosystem modules at once** — the
kind of program that only works if the engine does. Writing it produced sixteen
general interpreter fixes and zero module workarounds, nine of them from
`IO::Glob` alone, and its output is byte-identical under both engines.

### Everything else

- **NativeCall now marshals through `libffi`.** The library is `dlopen`ed at
  runtime, never linked and never vendored, so the binary keeps its
  no-dependency property and platforms with no libffi to load fall back to the
  previous fixed-prototype path. `rakupp --ffi-info` reports which backend is
  live; `RAKUPP_FFI=0` forces the fallback, and `RAKUPP_FFI=/path/to/lib` picks
  a specific library. `FFI_DEFAULT_ABI`'s numeric value differs per target *and*
  per libffi release, so it is probed rather than hardcoded: candidates are
  tried until one passes a self-test of real calls (`strlen`, `abs`, `ldexp`,
  `ldexpf`), and if none does the backend disables itself. That probe earned its
  keep immediately — this machine's arm64 libffi wants ABI 1 and its x86-64
  slice wants ABI 2, and neither matches the value a table built from current
  libffi headers would have used. What it fixes:
  - **`num32` arguments and returns were silently wrong.** A C `float` was
    passed and read as a `double`: `ldexpf(3e0, 2)` answered `0` and
    `strtof("2.5")` answered `5.3e-315`. Both are now exact.
  - **Variadic C functions were silently wrong.** A slurpy now marks where C's
    `...` begins — `sub snprintf(Buf, size_t, Str, *@args --> int32)` — and each
    variadic argument is typed from its runtime value under C's default argument
    promotions. `snprintf($b, 64, "%d and %s and %.2f", 42, "hi", 3.5e0)`
    produced `"0"` before and produces `42 and hi and 3.50` now. The spelling
    matches Rakudo's, which reads a trailing slurpy the same way, so this is a
    parity fix rather than an extension.
  - **More than 8 integer or 8 float arguments** was a clean `X::NYI`; there is
    no cap now.
  - **Callbacks are `ffi_closure`s.** Parameters are typed from the `Callable`'s
    own signature instead of arriving as six raw `long`s, the return is typed,
    the arity is unbounded, and so is the number of distinct callbacks (the old
    trampoline pool held 64 and silently handed back a null pointer past that).
    A callback arriving on a thread the interpreter never entered is now
    detected and ignored with a warning instead of being run without a scope to
    run in. A W^X policy that refuses `ffi_closure_alloc` falls back to the pool.
  - **Without libffi, the cases the fallback cannot express now throw** rather
    than computing garbage. That is four cases: `num32`, variadics, more than 8
    integer or 8 float arguments, and more than 64 distinct callbacks. The last
    one used to hand C a **null function pointer** — `qsort` with a null
    comparator hung the process, a long way from the line that caused it.
  - **`RAKUPP_FFI=/path/to/libffi` that cannot be loaded is no longer silently
    ignored.** It fell through to the built-in candidate list and used whatever
    the system shipped, which is the opposite of what naming a library asks
    for. It now reports the failure and runs on the fallback.
  - **`--exe` gave a different answer than the interpreter for a variadic
    call.** The compiled bridge rebuilds a native sub's parameter list as
    generated C++ and did not carry `slurpy`, so the binary prepared a variadic
    call as a fixed one and put the `...` arguments in registers instead of on
    the stack: `snprintf(Str, 0, "%d-%s", 42, "hi")` answered 5 interpreted and
    8 compiled.
  - **`RAKUPP_FFI_TRACE=1` logs every crossing to stderr as it happens** —
    library, resolved C symbol, the marshalled arguments and the raw return.
    It reports what actually crossed rather than re-printing the Raku values, so
    a marshalling bug shows up in the trace instead of being hidden by it. No
    external tracer can do this: lldb/ltrace/dtrace see C symbols, and the
    interpreter's own C++ calls `strlen`/`malloc` constantly, so a breakpoint
    cannot separate a crossing the program asked for from one the runtime made.
  - New guide: [docs/guide/FFI.md](docs/guide/FFI.md) — whether you need to
    install libffi (no), whether it works compiled as well as interpreted (yes),
    the type map, the variadic story, how to *prove* a call reached C (pick the
    test subject with care — `sqrt` and `abs` are Raku builtins and print the
    same either way, while `strlen` is not in the language at all and so is
    evidence by itself), and how to trace calls live.
- **`is repr('CUnion')` works** — every field at offset 0, the type as wide as
  its widest member.
- **`nativesizeof` answered from its own private table** and disagreed with the
  marshaller that had to place the value: it said `int` was 4 bytes where every
  call passed 8, and it answered a flat 8 for a `CStruct` class rather than the
  struct's real size (24 for `int32`/`num64`/`uint8`). It now answers from the
  same width table the marshaller uses, and lays out CStruct/CUnion classes.
- **C's `bool` is one byte**, not a machine word. The width table said 8, which
  made every `CArray[bool]` stride wrong and read a whole register back from a
  one-byte return.

- **The string bitwise operators combine CODEPOINTS, not UTF-8 bytes.**
  `~&`, `~|` and `~^` on a `Str` operated on the encoded bytes, which agrees
  with Rakudo for ASCII and is wrong for everything else: `"A" ~^ chr(0xFF)`
  answered two characters (0x82, 0xBF) where Rakudo answers one (0x00BE), and
  the bytes left behind were not valid UTF-8. A `Buf` still combines bytes,
  which is what a Buf is.
- **`prefix:<~^>` declines, as Rakudo does** ("not yet implemented"). It used to
  complement the UTF-8 bytes and hand back the result as a `Str`, so `~^ "1"`
  produced a string reporting `.ords` of 0x0E while printing the byte 0xCE.
  There is no agreed meaning for the complement of a codepoint, so inventing one
  would only be a new divergence. That stray byte had travelled into a generated
  page on the website and aborted a build, since BSD sed refuses an illegal byte
  sequence under a UTF-8 locale.

- **`say $*RAKU` printed nothing.** The object answers every accessor through
  the method dispatcher, but `say` renders from the Value alone, and a `Raku` /
  `Compiler` value carried no data at all — so it fell through to an empty
  string. It now gists as `Raku (6.d)`, following `use v6.c`/`v6.e`, and the
  compiler as `Raku++ (2026.07)`, which is the shape Rakudo uses (name plus the
  version *that* object reports, not the language revision in both). `.Str` is
  the bare name, as in Rakudo.
- **`dd` renders `.raku` and dispatches it.** It hardcoded `.gist`, so a type
  with a `.raku` of its own printed a generic rendering — a user class showed
  `C<obj>` where Rakudo shows its `.raku`, and `dd Any` printed `(Any)` instead
  of `Any`. `dd $*RAKU` now gives the constructor form.
- **`$*RAKU.compiler.auth` is the person who wrote the compiler** rather than
  "The Raku Community", which stays the *language's* authority.
- **A module's exported sub beats a built-in of the same name under `--exe`.**
  `sub val() is export` in a module, `say val()` in the program: the interpreter
  printed the module's answer and the compiled binary printed the built-in's
  `Nil`. Native codegen resolves a call by name at compile time and emitted a
  cached builtin pointer for anything in the builtin table, so the run-time
  environment lookup that finds the module's `&val` never happened — while the
  interpreter checks that environment *before* the table. Codegen now knows
  which names the `use`d modules export and routes those calls through the
  environment (`-O`'s direct named-builtin calls too). The deliberate carve-out
  is unchanged: a **non**-exported module sub of a built-in's name stays
  module-private, so the importer still gets the built-in. `--aot`/`--bundle`
  interpret and were never affected.

- **`IO::Handle.flush` did not exist.** These handles buffer in memory until
  `.close`, so a program that flushes deliberately — a log, or a trace file
  something else reads *while* it runs — saw nothing until exit, and calling
  `.flush` died rather than doing nothing.
- **`&MAIN`'s usage text now matches Rakudo's**, byte for byte, for a `multi
  MAIN` with docs, defaults and short options. It differed in four ways at once
  and leaked a routine's `#|` onto its own parameters in a one-line signature.
- **`IO::Socket::INET.new` produced a value reporting as `Socket`**, so a sub
  with an `IO::Socket::INET` constraint rejected its own listener. The async
  socket mapped its internal kind to the Rakudo type one line away in the same
  switch; the synchronous one never did.
- **`$( … )` in a regex interpolated nothing.** Only an identifier was spliced
  into a pattern, so `/ 'Content-Length: ' $($body.bytes) /` reached the regex
  parser verbatim — the `$` read as the end anchor. It did not error; it quietly
  matched something else.
- **`next without $x` read `without` as the loop label.** The optional-label
  guard excluded the block keywords, which do not include `with`/`without`
  because everywhere else those start a term. Affects `last`, `next` and `redo`.
- **`Buf.new($blob)` stored the blob's element count** as its single byte. A
  `Blob` is `Positional` and the constructor's flattener knew `Array` and `Range`
  but not a buffer, so it fell through to numifying it.
- **String methods take an ASCII fast path.** Over a leading run of plain ASCII a
  byte index and a grapheme index are the same thing, so the codepoint expansion
  can be skipped entirely; the nqp string ops also stopped copying the haystack.

Documentation corrected in the same pass: the README and `docs/guide/MODULES.md` both
still promised that *"a missing or broken `use` is a warning, not a fatal
error — the rest of your program keeps running"*. That stopped being true; a
`use` that cannot be found or fails to compile is now fatal and exits non-zero,
as in Rakudo. The old leniency mostly hid real failures — a half-loaded module
produced phantom output that read as a working program.

Known and not fixed here: `Buf ~^ Buf` answers a `Str` rather than a `Buf`, and
gets the wrong bytes. Pre-existing and identical before and after this change.

## v1.7.0 (2026-08-01) — the interpreter gets faster, and two more modules pass

Two threads. The interpreter learned to **specialise the shapes hot loops are
made of**, which is the largest single speed-up since the performance campaign;
and the module work continued against the standard set in v1.5.2 — a module
counts as working only when its own `zef` install-time test suite passes.

| | v1.5.2 | v1.7.0 |
|---|---:|---:|
| Roast assertions (all declared) | 196,568 | **196,590** |
| Roast files fully passing | 630 | **631** |
| Distributions passing their own suite | 11 / 59 | **18 / 59** |
| `fib`, interpreted | 478.6 ms | **422.4 ms** |
| `$a OP $b` in a loop | 840.8 ms | **686.5 ms** |
| `@a[$i]` in a loop | 195.3 ms | **178.4 ms** |

### Performance — node specialization

`evalBinary` and `evalIndex` now recognise four syntactic shapes — `$var OP
literal`, `literal OP $var`, `$var OP $var`, `@arr[$var]`/`@arr[literal]` —
record that verdict on the node, and take a path that avoids what the general
one must do for the general case: the variable is read by pointer rather than
copied out as a 376-byte `Value`, the literal is built once instead of on every
visit, and the temporal/hyper/zip probes are skipped, none of which can apply to
two plain scalars.

Measured with a **control kernel** — pure method dispatch, which the change
cannot touch, and which does not move (−0.3%):

| kernel | before | after |
|---|---:|---:|
| `$a OP $b` | 840.8 ms | 686.5 ms (−18.3%) |
| `$a OP 1` | 728.9 | 600.0 (−17.7%) |
| `fib` | 478.6 | 422.4 (−11.7%) |
| `asg` | 395.1 | 349.5 (−11.5%) |
| `@a[$i]` | 195.3 | 178.4 (−8.7%) |

Only the syntactic *shape* is cached, never the variable or its value: both are
looked up and type-checked on every evaluation, so a variable that changes type
mid-loop simply stops taking the fast path. It needs no flag and cannot change
semantics. Written up, with the guards and the three prototypes that failed, in
[docs/internals/NODE-SPECIALIZATION.md](docs/internals/NODE-SPECIALIZATION.md).

The measurement that shaped it is worth repeating: classical constant folding,
the obvious "optimise the AST" move, had **nothing to fold** — 37 sites in
51,353 nodes across 48 real programs, and zero constant conditions.
[tools/ast-opportunity.raku](tools/ast-opportunity.raku) reproduces that count.

`--exe` is unchanged. Codegen already kept variables in C++ locals, and with
`-O` its typed int lane never materialises a `Value` at all.

### Everything else

- **`$*ARGFILES` exists** ([#14](https://github.com/ash/rakupp/issues/14)). It
  was undefined, so the awk-style one-liner
  `$*ARGFILES.lines>>.words.classify(*[1])` produced an empty Bag. The handle
  is built on ACCESS — a program that never mentions it neither reads files nor
  blocks on stdin — and spans every file in `@*ARGS`, falling back to `$*IN`.
  Fixing it also fixed in-memory handles generally: the lines/get/words path
  had no branch for a captured handle, so `run(…, :out).out.lines` had been
  returning nothing. An unopenable file is now fatal, as in Rakudo.
- **Undefined `classify`/`categorize` keys keep their gist** (`Nil`, `(Any)`,
  `(Int)`) instead of collapsing to the empty string.
- **`/<$var>/` and `/<@array>/` compile the interpolated text as a REGEX**
  ([#15](https://github.com/ash/rakupp/issues/15)); the bare `/$var/` and
  `/@array/` forms stay literal, as they always were.
- **ASCII hyper markers accept Unicode operators** — `>>÷>>` died where `»÷»`
  worked, because the ÷→/ ×→* −→- ≥≤≠ aliases were applied only in the
  guillemet branch. All 8 marker spellings × 6 inner operators now agree with
  Rakudo, at equal and unequal operand lengths. A hyper's result also mirrors
  its left operand's shape (Array in → Array out), where rakupp always
  returned a List.
- **`.wrap` works on built-in routines.** `&dir.wrap(…)` had no effect: `&dir`
  minted a fresh `Callable` each time it was evaluated, so the wrapper went onto
  a throwaway — and a bare `dir(…)` call reaches the builtin through a direct
  table lookup that consults no `Callable` at all. `&builtin` now answers one
  cached routine per name, and the three dispatch sites check it for wrappers.
- **The `X::IO` exception family can be constructed.** rakupp already threw
  these types from its own IO builtins, but `X::IO::Dir.new(path => …,
  os-error => …)` said "No such method 'new'". All thirteen now exist, compose
  Rakudo's message text, and match under `when`. `.throw` also reports a plain
  `has $.message` attribute instead of falling back to the type name.
- **`symlink` and `link` exist as subs**, and `symlink` absolutizes its target
  the way Rakudo does — the OS reads a relative target relative to the *link's*
  directory, so `symlink("t/a/d", "t/b/link")` used to dangle. `.readlink` is
  an `IO::Path` method, as in Rakudo (which has no `readlink` sub).
- **`.resolve` resolves.** It only absolutized the path, leaving symlinks in
  place: on macOS `$*TMPDIR.resolve` stayed `/var/folders/…` where the kernel
  reports `/private/var/folders/…`, so any comparison against a real path
  failed. It now realpaths the longest existing prefix and appends the rest
  verbatim, matching Rakudo on every probe including missing tails and `..`.

Together these take File::Find's distribution suite from dying at test 23 to
29/29 on the same branch Rakudo takes.

- **`method FALLBACK`** is implemented: a class may catch every unresolved
  method, receiving the name first and then the original arguments. It is looked
  up last, so it never shadows a real method.
- **`unit monitor Foo;`** parses. Only the block form of OO::Monitors'
  declarator was recognised, so a module written in the file-scoped form read its
  attributes with no package open ("You cannot declare an attribute here").
- **A sigilless `constant` is a term**, not a listop. `CSI ~ $str` was parsed as
  a call `CSI(~$str)` and died "Undefined routine 'CSI'".
- **An exclusive START in a range subscript is honoured**: `@a[1^..3]` begins at
  index 2. The literal-range subscript path read `..^` only.
- **Slice assignment distributes ONE level.** It deep-flattened the right-hand
  side, so `@a[0..2] = ([1,2],[3,4],Nil)` spread `[1,2]` across two keys instead
  of putting an Array in each slot.
- **Nil stored into a container element restores that element's default** —
  `(Any)`, the declared element type, or `is default(…)` — which is the rule
  scalars already followed. It applies to element and slice assignment, list
  initialisation, and push/unshift/append/prepend. A bare List still keeps its
  Nils, since a List's elements are not containers.
- **Slicing an undefined base yields a slice, not a lone value**: `my $x;
  $x[1..3]` is three `(Any)`s.

Terminal::ANSI's suite goes 2/8 → 8/8 on these.

### Windows

- **`symlink`, `link` and `.readlink` work on Windows.** The sub forms were
  added POSIX-only in this cycle, which broke the MSVC build outright; they now
  map onto `CreateSymbolicLinkA` (directory flag detected from the target,
  unprivileged-create attempted first so Developer Mode suffices),
  `CreateHardLinkA`, and `GetFinalPathNameByHandleA`, all in `Platform.h` where
  the rest of the Win32 shims live, and all setting `errno` so the `X::IO`
  messages stay truthful.

## v1.5.2 (2026-07-31) — modules, measured by their own test suites

A behaviour release. The headline is a change of *standard*: a module now counts
as working only when **its own test suite passes** — the files `zef` runs at
install time — instead of a one-line API probe. Everything below was found by
holding real distributions to that bar, and every fix is a general interpreter
fix, not a module accommodation.

| | v1.5.1 | v1.5.2 |
|---|---:|---:|
| Roast assertions (all declared) | 196,395 | **196,568** |
| Roast files fully passing | 625 | **630** |
| Regression tests | 149 | **180** |

Roast: 196,568 / 217,060 declared (90.6%), 630 / 1,462 files, from the repeating
profile of three runs (two identical). Performance is unchanged-to-better on
every guard kernel against the v1.5.1 baseline (fib −1.7%, loopsum −1.1%,
hash −1.3%, asg +2.4% — all inside the 5% gate).

### Unicode

- **Multi-digit non-ASCII numerals parse.** `"٤٢".Int` is 42 (it threw before);
  every category-Nd script works, via each digit's Numeric_Value.
- **`.lc` applies Final_Sigma.** `"ΣΊΣΥΦΟΣ".lc` is `σίσυφος` — a word-final Σ
  lowercases to ς, while `ΣΣ.lc` is `σς` and a lone Σ stays σ.
- **`m:i` does full case folding.** `"Weiß" ~~ m:i/WEISS/` matches, both
  directions, and a match may not end mid-fold. Needed a fold-aware literal
  matcher (CaseFolding's F-entries: ß/ẞ, the ff/fi/fl ligatures, ŉ, İ, ΐ, ΰ,
  ς→σ) and a parser peephole merging adjacent literals — per-character nodes
  could never span a one-to-many fold. Roast's `ignorecase.t` 76 → 96.
- **`.collate`** wired to the existing DUCET machinery.
- A follow-up fix to the folding work: `<?before [ … ]>` reads its bracket as a
  non-capturing **group** again. The `<?[…]>` / `<![…]>` class-assertion
  shorthand applies only to the keyword-less form, and treating the
  keyword form's bracket as a character class broke YAMLish's block-scalar
  rule.

### Modules

Encode, Trap and File::Temp now pass their full suites; Digest::MD5 computes the
RFC 1321 vectors byte-for-byte. The general fixes behind that:

- `&(EXPR)` — the parenthesised Callable contextualiser — parses.
- A class's `CALL-ME` dispatches when the class is called **by name**
  (`Trap(my $*OUT)`), ahead of the `T(x)` coercion protocol.
- **`is raw` parameters write back** — they never did, in subs, methods or
  multis; and an explicit `C:U:` invocant no longer shifts the rw pairing.
- `open` understands **`:rw`, `:exclusive`, `:update`** (all three were silently
  dropped, so File::Temp's claim-a-name call failed).
- **Positional list bind** — `my ($a, $b) := (1, 2)` threw "Target is not
  assignable"; only `=` and the named form worked.
- **A module's `END` phaser runs at process end**, not at load, and before the
  mainline's own — a module loaded later cleans up earlier.
- Typed **`buf16/32/64` address ELEMENTS, not bytes**, in `.push`/`.pop`/
  `.shift` and `.write-uintN`; and `my buf8 $b .= new` no longer dies.
- **`for` over a Blob iterates its elements** unless the value sits in a scalar
  container (plain itemization, pinned against Rakudo).
- `(my $x .= new)[$i] = v` is an lvalue (`.=` is a MethodCall, not an Assign).
- `∘` composition sits at **structural** precedence, not multiplicative;
  `X[R%]` (a bracketed cross-metaop with a reversed base) fuses; `Xxx` is
  **thunky**, re-evaluating its left per replication; `parse-base` exists as a
  sub.
- Postfix `++`/`--` on an undefined numeric returns the type's **zero**.
- `$^b` and a later bare `$b` are **one variable**, not two diverging copies.
- **`$*RAKU.compiler.version` answers the oracle era** (`v2026.07`) — the Rakudo
  release Raku++ is verified byte-identical against — **reversing the v1.0.0
  decision** to report rakupp's own release there. Modules gate with
  `$*RAKU.compiler.version < v2023.12` to ask *do I have modern semantics?*, and
  `v1.5.x` compares as a pre-2000 Rakudo, so every such module refused to load.
  `.name` stays `Raku++` and `.release`/`.id` keep the real rakupp version;
  identify the engine with `.name`. (Landed in this release, recorded late.)

### Fixes

- **`my $x = … if $cond` declares `$x` even when the condition is false** — a
  compile-time declaration, as Raku specifies. Fixed for the mainline, blocks
  and subs, and then ([#13](https://github.com/ash/rakupp/issues/13)) for
  **method bodies**, which had no declaration hoisting at all. The first fix
  looked complete because every probe used `$a`, and `$a`/`$b` are exempt from
  rakupp's undeclared-variable check — a vacuous pass that hid a whole scope.
- **`run()`'s `:env` and `:cwd` reach the child.** Both were parsed and
  silently dropped, so any harness isolating a child's environment inherited
  the parent's instead.
- **NativeCall symbols resolve once per sub**, not per call: a crossing cost a
  flat ~67 µs (dyld rescanned its search path for every failed `dlopen`
  candidate) and now costs 0.2–0.8 µs. A `Pointer is rw` out-parameter arrives
  as a real slot address rather than NULL. `is native(EXPR)` accepts a constant
  or `%?RESOURCES<libraries/…>` expression, and `libraries/*` resources resolve
  to the platform library name.
- **`--exe` compiles NativeCall subs** instead of silently returning `Any`;
  shapes it cannot carry fall back to bundling.
- `when`/`default`/`succeed` match cooperatively instead of throwing a C++
  exception per row, and Array mutators no longer copy the whole array before
  dispatch — together these took a real SQLite import from 197 s to 17 s.

### Packaging

- **Nix flake** ([#5](https://github.com/ash/rakupp/issues/5)): NixOS cannot run
  the generic prebuilt binary, so `nix run github:ash/rakupp` builds from
  source. Path-gated CI builds and smoke-tests it.
- **GNU Guix** ([#6](https://github.com/ash/rakupp/pull/6), by @4zv4l): the
  repository is a Guix channel; CI builds the package and smoke-tests the store
  output.

## v1.5.1 (2026-07-29) — faster, and smaller files

**No behaviour change at all**: Roast is 196,395 / 217,060 and 625 / 1,462 files
both before and after, byte for byte. This release is entirely about how the
interpreter spends its time and how the source is arranged.

| kernel | v1.5.0 | v1.5.1 | |
|---|---:|---:|---:|
| fib | 903.3 ms | 744.1 ms | **−17.6%** |
| strcat | 13.5 ms | 12.3 ms | −8.9% |
| hash | 41.0 ms | 38.0 ms | −7.3% |
| streq | 547.2 ms | 509.6 ms | −6.9% |
| loopsum | 206.0 ms | 197.3 ms | −4.2% |

### Performance

Five candidates were ranked from a profile. Three landed, one was measured and
abandoned, one was measured and never attempted. The full record — including
what did *not* work and why — is in
[docs/dev/experiments/PERF-CAMPAIGN.md](docs/dev/experiments/PERF-CAMPAIGN.md).

- **A call's argument vector is MOVED, not copied** (−9% on call-heavy code, from
  four lines). `evalCall` built a `ValueList`, then passed it to `callCallable` —
  which takes it **by value** — as an lvalue, copying the vector and every
  376-byte `Value` in it on every sub call, for a local about to die. Found by
  asking the profile *who allocates*: `evalCall` was 514 of ~580
  malloc-attributed samples.
- **The method invocant passes by const reference** (−3.4% dispatch-heavy). It
  was by value — 376 bytes and up to eleven atomic refcount bumps per method
  call — to serve four arms out of 352 that rewrite it. Those four take a copy on
  demand. The compiler now enforces the rest: an arm that quietly mutates the
  invocant no longer compiles.
- **`Env`'s rarely-used containers moved behind a lazy pointer** (−2.4%
  call-heavy), 256 → 72 bytes. Eight associative containers for `is rw`,
  `temp`/`let`, `is default` and `is dynamic` were constructed and destroyed for
  every call *and* every block; they are allocated on first write now. Reads stay
  allocation-free, which matters because the `temp`/`let` checks run on every
  scope exit.

Measured and **not** adopted, recorded so they are not retried:

- **Shrinking `Value`** — packing its flags removed 23 bytes of padding (376 →
  360) and ran **2.5% slower** over six alternating rounds, with hot field
  offsets unchanged. Struct size is not the lever here, and the relationship is
  not even monotonic. Reverted; the planned ~600-site change was dropped.
- **Slot-indexed locals** — billed as the biggest architectural win, it measures
  a **~4% ceiling** (hash lookup 2.8% of `fib`, string ops 1.2%) for the riskiest
  change on the list. Not attempted.
- **A hash map or switch for the dispatch chain** — see
  [docs/dev/experiments/METHOD-DISPATCH-EXPERIMENT.md](docs/dev/experiments/METHOD-DISPATCH-EXPERIMENT.md).
  56% of the arms dispatch on the invocant TYPE and cannot be name-indexed, and a
  map lookup costs what ~19 `MName` comparisons cost.

### Maintainability

- **`methodCallInner` was 9,138 lines** — 61% of `Builtins.cpp` in one function.
  Split into four files (`Builtins.cpp` 14,979 → 7,876 lines; the function 9,138
  → 2,095). They are ordered SEGMENTS of one chain, not categories: the chain is
  order-sensitive, so a new arm belongs where its priority is. `std::optional`
  return lets every arm keep its original `return`, so nothing inside was
  rewritten.
- That also fixed CI: the `linux-gcc` job had crept from 12 to 25 minutes because
  GCC's optimiser is superlinear in function size (`-O3` on that one file was 88s
  against clang's 27s). **It now runs in 1m32s.**
- `t/run.raku` reports *which* regression check failed — it discarded the stderr
  line naming it, so a CI failure could only say `exit=0 last-line='FAIL'`.

### Process

- **A release can no longer ship a performance regression**:
  `rakupp tools/perf-guard.raku --check` gates against a recorded baseline and
  exits non-zero. [docs/dev/RELEASING.md](docs/dev/RELEASING.md) documents all
  five gates.

## v1.5.0 (2026-07-29) — narrowing the measured gap with Rakudo

**The goal of this release was to make the differences between Raku++ and Rakudo
smaller, and to stop the ones we fix from coming back.** Everything below is one
of those two things: closing divergences that
<https://raku.online/spec/rules/divergences/> actually measures, or turning a
property we care about into a gate that fails a release rather than a number
someone has to remember to look at.

| | v1.2.6 | v1.5.0 |
|---|---:|---:|
| Documentation examples byte-identical to Rakudo | 936 | **944** |
| …of which Raku++ is the one that is wrong | 144 | **122** |
| Operator-matrix divergences | 72 | **30** |
| Roast assertions (all declared) | 196,381 | **196,395** |
| Roast files fully passing | 622 | **625** |
| Regression tests | 137 | **149** |

Both halves of that page are measured here: the per-type documentation sweep
(1,451 examples) and the operator behaviour matrix (833 expressions over 121
operators). Together the page's "Raku++ differs" count went **202 → 152**.

Two caveats on reading those numbers. The conformance count has a **±5 flap
band** — the `Set`/`Bag`/`Mix`/`Map` examples move in both directions between
runs of identical code, because Rakudo randomizes hash iteration order per
process; two sweeps of the same tree gave 934 and 939. And six of the remaining
operator rows are `prefix:<~^>`, where *Rakudo* answers "not yet implemented" and
Raku++ works — counted as a divergence, but not a defect.

Roast itself flaps by a file: 624↔625 fully passing and 10↔11 timeouts across
runs, which moves the assertion total by about 20 either way. The figures above
are one coherent run, and the conservative of the three taken.

### Fixed

- Reported: [#8](https://github.com/ash/rakupp/issues/8) — two `--exe` codegen
  bugs, both about writing through a subscript. A closure mutating a captured
  container **by key** (`%bag{$k}++`, `@r[$i] += 1`) was not recorded as
  mutating it, so the variable was captured `const` and the generated C++ would
  not compile; and `.push` on a not-yet-existing element (`@ready[2].push(10)`)
  mutated a temporary and vanished, which is why the reporter's program looped
  forever once it did compile. The interpreter was always right; only the
  compiler diverged.

- **`@(…)` did not keep its Array.** `@(%h<k>).raku` gave `(1, 2)` where Rakudo
  gives `[1, 2]` — the contextualiser converted to a List instead of only
  stripping the itemisation. Found while writing the containers FAQ page against
  a live binary.

- Reported: [#9](https://github.com/ash/rakupp/issues/9) — an object hash
  (`my %h{Int}`) lost its key type. `%h{+$k} = 66` came back as the Str `"33"`,
  and `.raku` rendered a plain `{"33" => 66}`. The store is a
  `map<std::string, Value>`, so a key is a lookup *string* and its real value has
  to come from somewhere: a Set/Bag/Mix parks it in the count's `pairKey`, an
  object hash can rebuild it from the declared key type. Both now go through one
  `hashEntryKey`, which is what `.keys`, `.pairs`, `.kv`, `.antipairs`,
  `.invert`, `.sort` and iteration all ask. `.raku` renders the declaration that
  rebuilds it (`(my Any %{Int} = 33 => 66)`) rather than a Str-keyed literal that
  would not round-trip, and `.^name` reports `Hash[Any,Int]` — on the name only,
  since `typeName()` is what dispatch and error messages key on.

  Still open, and the reason this is narrowed rather than general: a key type
  that cannot be rebuilt from a string — a class, or bare `Any`/`Mu`, where
  Rakudo distinguishes `%h{3}` from `%h<3>` and Raku++ cannot — stays a `Str`.
  That is the pre-existing "Hash keys are plain strings" limit, unchanged.

- **A declared type did not survive compilation.** Fixing #9 in the interpreter
  left `--exe` still printing `{"33" => 66}`, and the cause was broader than
  object hashes: codegen emitted a bare `Value::array()`/`makeHash()`/`any()`
  for *every* declaration and dropped the declared type on the floor. So
  `my Int $x` was `(Any)` compiled and `(Int)` interpreted, `my Int @a` was an
  Array of `Mu`, and `my %h{Int}` lost its key type entirely. Both sides now go
  through the interpreter's own `typedDefault` via a small `rtTypedDefault`
  shim, rather than the compiler keeping its own idea of what a declaration
  means. Top-level declarations become C++ globals, so the type had to be
  carried there too.

- **An enum value numified to itself, tag and all.** `b.Numeric` and `+b`
  rendered as `b`, while `.Int` and `.value` — which build a fresh Int —
  correctly gave `1`: one value answering three ways. Both coercion paths now
  return a plain Int.

### Conformance: closing divergences

Measured against the two data sets behind the divergences page. The operator
matrix collapsed hardest, because two of these are parse- and lex-level and so
cascade across every operator they touch.

- **`Nil` is a TERM, not a routine** (~15 operator rows). The parser fell through
  to its general identifier path, so anything that could begin a listop argument
  turned into a call: `Nil ~ 1` parsed as **`Nil(~1)`** and died with "No such
  method 'Nil' for invocant of type 'Str'"; `Nil ff 1` as `Nil(ff 1)`. `max`,
  `min`, `X`, `Z`, `but`, `^`, `minmax`, `notandthen` and `?^` were all the same
  bug. This is also what took Roast from 624 to 625 files.
- **A non-numeric string operand is an error, not a silent 0** (9 rows).
  `"a" +& "b"` answered `0`: the bitwise, repeat and approx-equal operators each
  reached for `toInt()`/`toNum()` directly, while ordinary arithmetic had long
  gone through `numifyStrOrThrow`. One `strictNum` helper now serves `+&` `+|`
  `+^` `+<` `+>` `x` `xx` `≅` and the two prefix forms.
- **The flip-flop family** (8 rows). The state machine was implemented but three
  of its eight spellings were unreachable: `^ff`, `ff^` and `^ff^` lexed as three
  tokens, so the carets read as prefix/postfix on the operands. It also answered
  `Any` while off where Rakudo answers `Nil`. All six variants now match Rakudo
  element for element.
- **`Nil` is a set element** (6 rows). `Nil (|) 1` dropped it — while a `Nil`
  *inside a list* had always been kept, which was the tell that the scalar case
  was simply excluded.
- **An anonymous mixin role is named `<anon|N>`** (5 rows): `1 but 2` is an
  `Int+{<anon|1>}`, not the bare `Int+{}`.
- **`0..^N` renders as `^N`** (3 rows), for `.gist` and `.raku` alike — Int-zero
  only, so `0.0..^5`, `0..^5e0` and `0..^0.5` keep the long form.
- **`+<` after a term is the shift** (2 rows). `1 +< "2"` lexed as `+` followed by
  a word list and swallowed the rest of the line. The term test is deliberately
  narrow: a bare identifier may be a LISTOP, and treating `is-deeply ~<2>, '2'`
  as a shift cost all 119 assertions of `S02-literals/allomorphic.t` before the
  rule was tightened to literals, variables, closers and the five identifiers
  that can never be a listop.
- **Methods the documentation exercises that did not exist**: `Proc::Async.command`,
  `Format.directives`, `Buf.splice`, `Blob.unpack`, and `.files` on a
  `CompUnit::Repository`. `Buf.splice` is the interesting one — it mutates in
  place, and a Buf's bytes are a plain `std::string` rather than a shared_ptr the
  way an Array's elements are, so unlike `Array.splice` it cannot mutate through
  a copy. `methodCall` takes its invocant BY VALUE, so it lives beside `bufBitOp`
  as a `Value&`-taking member.
- **An `IO::Handle` gists as an `IO::Handle`** and Strs as its path — it had no
  rendering of its own and dumped `buffer`/`mode`/`path` as a hash, the same root
  cause as the Proc dump in [#10](https://github.com/ash/rakupp/issues/10).
- **`IO::Path::Parts` subscripts positionally**, in declaration order:
  `$parts[0]` is the volume Pair. (Only the subscript — Rakudo treats it as ONE
  item for `.list`, `.pairs` and `for`, which spreading it broke in the other
  direction, so that was tried and reverted.)
- **`Complex.round($scale)`** honours the scale, per component. Each component
  goes through the scalar path rather than repeating the arithmetic — doing it
  again in doubles gave `-3.9000000000000004` for the imaginary part.

### Semantic-duplication audit — batches B7–B11

One rule implemented in more than one place, so that fixing a bug in one copy
leaves the other wrong. Each batch is gated on the full Roast run.

- **B7 — value identity has one home (`whichOf`).** `.WHICH` identified an
  object by its address; the quanthash key identified it by its rendering, so
  two distinct objects collapsed into one Set element (`set($x, $y).elems` was
  1). `===` and `eqv` also lacked Range and parametric-type arms. Fixing the
  Range case exposed a bug it had been masking: `Rat.Range` carried saturated
  int endpoints where they should be ±Inf.
- **B8 — a type object stringifies empty.** `Int.Str` was already `""` while
  `~Int`, `"{Int}"`, `put Int` and `.join` gave `(Int)`. This was tried once
  before and backed out because quanthash keys were built from `toStr`; B7's
  `baggyKeyStr` was the missing prerequisite. +37 assertions, 622 → 624 files.
- **B9 — an exception's payload is its type object, everywhere.** Seventeen
  throw sites stored a Str naming the class, a Str that was never a class name
  (`"op"`, `"Not callable"`), or nil — so `$!.message` died with "No such
  method". Two of them were in the code generator, meaning a multi with no
  matching candidate could not be caught by class under `--exe` at all.
- **B10 — one class and one sentence for an immutable-container write.**
  `$s<1> = 5` threw `X::Assignment::RO`, `$s<1>:delete` threw `X::Immutable`;
  same rule, so a `CATCH` caught one and missed the other. Only the
  subscript-write sites moved — Rakudo keeps `X::Immutable` for a different rule
  that Roast asserts.
- **B11 — divide-by-zero is one Failure with one wording.** Three verbatim copies
  of the zero check each returned a bare Failure *type object*, which carries no
  exception and never detonates, and the one message built hard-coded `infix:<%%>`
  whatever operator was used. That exposed a second half: `try` cleared `$!`
  unless something was *thrown*, so a block that returns a Failure left `$!`
  unset.

### Performance, and a gate to keep it

- **Fixed an ~11.6% interpreter regression on `fib`** that had accreted across
  the v1.2.x cycle. `hoistExprDecls` pre-declares a `my` buried in a ternary or
  nqp branch so a sibling branch can see it — and it ran on every sub call and
  block entry, walking the body's whole expression tree through a
  `std::function` that allocates. For `fib`, whose body has nothing to hoist,
  that walk ran ~2.7M times for nothing. Whether a body holds such a declaration
  is a **static property of its AST**, so it is decided once and remembered on
  the owning `Block` / `Callable`; the dynamic half — whether the variable needs
  defining on this particular call — is unchanged.

  Found by sampling `fib(32)` under the 1.0.0 binary and under HEAD and diffing
  the top-of-stack tallies: the lambda was ~6% of runtime and absent from 1.0.0
  entirely. `fib` 911.0 → 830.9 ms; `asg` and `hash` are now past their 1.0.0
  bests.

- **A release can no longer ship a performance regression.**
  `rakupp tools/perf-guard.raku --check` compares against
  [`tools/perf-baseline.raku`](tools/perf-baseline.raku) — the last release's
  times, 5% tolerance — and **exits non-zero**. The baseline tracks two numbers
  per kernel: `baseline` (enforced) and `best` (the fastest ever measured, and
  when — reported but not enforced), so a regression that was once accepted
  cannot quietly become the new normal.

  This is the second time a gradual interpreter regression has slipped through:
  an 8–22% one crossed v0.7.1→v0.9.0, which is why `loopsum` and `hash` are in
  the guard at all. Printing four numbers and trusting someone to remember last
  release's has now failed twice, so it is a gate.

- **[docs/dev/RELEASING.md](docs/dev/RELEASING.md)** is new — there was no release
  checklist. It documents all five gates (Roast, local suite, performance,
  compiler agreement, conformance) and, for each, what it has actually caught.

### Documentation

- **[docs/guide/faq/](docs/guide/faq/)** — a new section, six pages: running external
  commands, containers and itemisation, compiling, performance, debugging, and
  where Raku++ and Rakudo differ. Every runnable snippet is executed on both
  engines and must produce identical output; where the two genuinely diverge the
  page says so rather than documenting whichever is convenient.
- Spec and tour links repointed from `ash/raku-spec` / `ash/raku-tour` to
  `ash/raku.online` (`sites/spec`, `sites/tour`), across six files.
- **Benchmarks re-measured**, and a table corrected. `docs/guide/faq/performance.md`
  labelled its first column "interpreter" while holding `run-optbench`'s `--exe`
  numbers, understating compilation by an order of magnitude — 5M integer
  accumulation is 1342 ms interpreted, not the 295 ms printed there. Re-measured
  with a third column, since `--exe` alone turns out to be most of the win. The
  "4×–50× with `-O`" claim in two FAQ pages came from the same mislabelled
  column; the real span against the interpreter is 4× (string building) to 503×
  (the prime sieve), and both pages now name the ends rather than a middle.
- All measured figures refreshed against a single clean run — including several
  that had gone stale independently of the headline: ROAST.md claimed "≈39% of
  files" and "about a sixth produces no TAP" (it is a tenth), the no-TAP
  denominator note said 101 files (88), and the per-synopsis table was a release
  old. README now states that its figures are measured on `main`, since `main`
  is ahead of the v1.2.6 tag.

### Known, not fixed

- `:(…) ~~ :($ where …)` is True here, False in Rakudo — Rakudo fails a
  signature smartmatch whenever the target carries *any* `where` constraint,
  since it cannot statically verify one.
- A `rotor` **sub** is registered that Rakudo has no routine for
  (`rotor(1..6, 2)` gives `((2))` here, "Undeclared routine" there).
- A missing semicolon between statements is accepted where Rakudo rejects it;
  `die` prints no backtrace. Both documented in the FAQ as gaps.
- **152 divergences remain**, and the last stretch is not like the first. Six of
  the operator rows are `prefix:<~^>`, where *Rakudo* answers "not yet
  implemented" and Raku++ works — counted against us but not a defect. Around
  ten more are hash-iteration order (we iterate sorted, Rakudo randomizes) and a
  few are environment-bound (`Kernel|2` wants `x86_64` on an arm64 machine). The
  rest is a long tail of singletons — `substr-rw` write-through proxies, Pair
  container binding, leap-second tables, the Metamodel HOW types — where the
  clustering that made this release cheap has run out. An honest floor is
  somewhere near 125–135 without changing what the number measures.
- `IO::Path::Parts` is Positional only for subscripts; `.list`/`.pairs`/`for`
  still spread it where Rakudo treats it as one item. Closing that needs the
  zen-slice `$x[]` semantics, which touches every subscript in the language.
- The interpreter is still ~2% behind its 1.0.0 best on `fib` and `loopsum` —
  within measurement spread, but the `best` column keeps reporting it.

## v1.2.6 (2026-07-28) — Proc rendering

A point release for one user-visible bug found just after v1.2.5 shipped.

### Fixed

- `say shell("ls")` printed the listing **twice**: once as the child ran, once
  inside the Proc's own gist. A Proc had no gist of its own, so it fell through
  to the generic hash rendering, which prints every slot — including the
  captured `out-str`. It renders in Rakudo's shape now, byte-identical apart
  from the pid:
  `Proc.new(in => IO::Pipe, out => IO::Pipe, err => IO::Pipe, os-error => Str,
  exitcode => 0, signal => 0, pid => 58353, command => ("ls",))`.
  The argv is rendered .raku-style so a Str argument keeps its quotes and a
  one-element command keeps its trailing comma; the child's pid is plumbed out
  of the spawn on both platforms rather than reported as Any.

  The same missing gist explains the tab-separated key/value dump in
  [#10](https://github.com/ash/rakupp/issues/10) — that was never a Windows
  artefact, it is what a Proc looked like everywhere.

Roast and documentation-conformance numbers are unchanged from v1.2.5
(196,381 assertions, 622 files, 936 examples).

## v1.2.5 (2026-07-28) — correctness, and one rule in one place

A maintenance release. Two threads: closing documentation divergences, and a
systematic audit for **semantic duplication** — one rule implemented in more than
one place, so that fixing a bug in one copy leaves the other wrong.

| | v1.2.0 | v1.2.5 |
|---|---|---|
| Documentation examples byte-identical to Rakudo | 835 | **936** |
| Roast assertions (all declared) | 196,052 | **196,381** |
| Roast files fully passing | 611 | **622** |
| Regression tests | 113 | **137** |

### Fixed

Reported: [#7](https://github.com/ash/rakupp/issues/7) `.min`/`.max`/`.minmax`
took `&by` as the first ARGUMENT rather than the first CODE argument, so an
adverb in front of the block silently dropped it and the extremum was taken over
the raw elements. [#10](https://github.com/ash/rakupp/issues/10) `run`/`shell`
failed on Windows with exitcode -1 and no output — four causes: `shell` ran a
hardcoded `/bin/sh`, the spawn passed a possibly-invalid stdin handle to
`STARTF_USESTDHANDLES`, a failed spawn reported nothing at all, and every
argument was quoted unconditionally (which breaks a `cmd.exe` switch).

Silent wrong answers, none of which Roast caught:

- `my $x = 5; say "$x-1"` printed **4**. A `-` continues an identifier only
  before a letter or `_`; the string-interpolation scanners accepted a digit, so
  the arithmetic result was interpolated.
- `fail` under `--exe` **aborted the binary** with an uncaught ReturnEx; fixing
  it exposed a second copy of the same rule, codegen inlining "undefined"
  without the Failure case.
- `.Array` did not decontainerize: `$v.Array.elems` said 3 while
  `my @a = $v.Array` bound 1. Found by running showcase/perl against real perl,
  where three of six examples produced wrong output.
- `.raku` silently **dropped every inherited attribute**, so an object could not
  round-trip through EVAL. `.gist` and `.raku` of a hookless object are one
  renderer now.
- `('fig'..'banana')` built 1,000,000 elements and peaked at 952 MB; the
  emptiness guard compared lengths before values.
- `for 'a'..'c' { .say }` printed `0` under `--exe`.
- `∞/∞` gave Inf — the lexer read the `/` as opening a regex.

Also: exact Mix weights, `Nil` subscripts, `Junction.defined`, allomorph
identity in sets and `===`/`eqv`, `.perl` aliased once rather than in sixteen
places, Uni and ISO-8601 rendering moved into the value model, `@.`/`%.`
attributes coercing to their sigil's container, and the MSVC build (an
`__attribute__` MSVC does not know had left windows-x64 red).

### Not done, deliberately

Rakudo iterates an equal-length multi-char Str range as a per-position cross
product; we still use a succ chain. Quanthash identity keying needs Hash keys to
carry their key object. `42[2]` should throw X::OutOfRange — correct in
isolation, but it turns a soft failure into a file-killing throw until the
`@p[0]` list-assignment bug behind it is fixed. Each reason is recorded at the
site, not only here.

## v1.2.0 (2026-07-26) — documentation conformance

A release measuring one thing: how much of the *official Raku
documentation* Raku++ now reproduces exactly. Every runnable example in the docs
is executed on both engines and classified three ways (see
[CONFORMANCE.md](https://github.com/ash/raku.online/blob/main/sites/spec/CONFORMANCE.md)); the number to
watch is `ok` — documentation, Rakudo and Raku++ all agreeing.

| Verdict | before | now |
|---|---:|---:|
| `ok` — all three agree | 596 | **835** |
| `rakupp-differs` — Raku++ is wrong | 471 | **237** |
| `all-differ` — needs a human | 176 | 164 |
| `doc-drift` — the docs are stale | 104 | 112 |
| `rakudo-differs` — Rakudo is the odd one out | 16 | 15 |

Roast moved with it: **194,904 → 196,052** assertions and **598 → 611** files
fully passing, with no removals from the fully-passing list.

Sixteen batches, each gated on both suites and each with a regression test that
passes under Rakudo too. The larger pieces:

- **The custom Iterator protocol.** A class with its own `.iterator` decides what
  iterating it means, for both `for` forms and for an Iterable held in a `$`. The
  blocker was not the protocol but binding: `my @a := SubclassOfArray.new` coerced
  the object to a plain Array and threw the class away, so a user `.iterator` was
  unreachable however it was written.
- **Itemization.** A `$` container itemizes the list or hash it holds, which
  fixed `list()`, `.item`, `my @b = $t` and the `$(…)` render marker together.
- **Definiteness types as first-class.** `Foo:D` in term position was parsed and
  discarded, so the constraint existed only inside a signature; it now rides on
  the type value, and `.^name`, smartmatch and `.^base_type` all follow.
- **Runtime class creation** via `Metamodel::ClassHOW.new_type`, and the HOW
  spellings of the MOP operations.
- `.match`'s occurrence adverbs (`:continue`, `:pos`, `:x`, `:nth`, `:1st`…),
  `.split`'s separator adverbs, `.lines`/`.words` arguments, a fuller `substr`,
  `:ignoremark` on the Str search routines.
- `DateTime.new(date => …)`, which had been dropping the date entirely, plus an
  exact clock: fractional seconds parse as a Rat, so `.day-fraction` and the
  Julian dates stay rational.
- `.round($scale)` in exact arithmetic; non-numeric string coercions answering a
  Failure; `exit` ending the process from any thread.

Two behaviours were deliberately NOT copied. Rakudo's `first(…, :end, :kv)`
reports an index counted from the end where `:end, :k` reports the true one; the
consistent answer is implemented instead, leaving one documented example
permanently in `rakupp-differs`. And treating every subscript target as a
list-assignment — which is what Rakudo parses — costs 210 emitted Roast tests,
so the computed-key case (`%h{%other.keys} = …`) is parked rather than bought at
that price.

## v1.1.0 (2026-07-24) — 100% Unicode (S15)

Every S15 (Unicode / strings / NFG) assertion now passes: **91,752 / 91,752**,
80 of 82 files fully passing. The one non-passing file, `S15-nfg/concat-stable.t`,
is a *performance* timeout (its O(n²) concat loop meets an O(n) `Array.shift`),
not a correctness gap — every assertion in it passes when it finishes. The full
UCD case tables also lifted string-heavy tests suite-wide: the run went from
576 → 598 files fully passing (194,506 → 194,901 assertions), no regressions.

- **Full Unicode case mapping.** `uc`/`lc`/`tc`/`fc` are driven by complete UCD
  tables — simple mappings from `UnicodeData.txt`, full (1:N) mappings from
  `SpecialCasing.txt`, and case folding from `CaseFolding.txt` (generated by
  `tools/gen_unicode_case.raku`). The old hand-rolled ranges missed whole blocks
  (Latin Extended Additional, …), so `Ḍ.lc` used to be a no-op. Case change is
  now **NFG-aware**: it maps each grapheme's base, keeps the combining marks, and
  places them correctly when the base expands (`"ﬀ̣".uc` → `F̣F`).
- **Grapheme-level (NFG) regex.** `.`, character classes, and `<:Prop>` assertions
  match a whole grapheme cluster; an enumerated class matches a multi-codepoint
  grapheme only when its member is that exact grapheme (`\c[A, COMBINING…]`),
  never a bare base codepoint (`S15-nfg/regex.t`).
- **Complete `uniprop`.** Age, Block (proper names), Line_Break, Word_Break,
  Sentence_Break, Grapheme_Cluster_Break, East_Asian_Width, Hangul_Syllable_Type,
  Joining_Type/Group, Decomposition_Type, Numeric_Type, the case-mapping and
  Bidi_Mirroring_Glyph properties, plus Emoji/Full_Composition_Exclusion/
  Changes_When_NFKC_Casefolded/Bidi_Mirrored as strict binary properties
  (unknown names are now `False`, not a lenient match). `uniprop` on a type
  object throws `X::Multi::NoMatch`.
- **`Buf.decode('utf-16' | 'utf-32')`** decodes fixed-width code units (with
  surrogate pairing and BOM detection) into NFG strings; `Uni.new(…)` gains
  `.raku`/`.gist` and the `Uni(97)` coercion form.

### Ecosystem & concurrency — a live Cro server, byte-for-byte with Rakudo

- **A real Cro HTTP server runs**, verified byte-identical to Rakudo end-to-end
  (route + `Cro::HTTP::Server` over real sockets/threads). This drove a cluster
  of general fixes: on-demand `supply {…}`/`whenever`/`tap` wiring with
  done-propagation and CLOSE/QUIT/LAST phasers; `IO::Socket::Async`
  (listen/read/write on GIL-parked worker threads); method-frame `state` vars;
  EVAL'd anonymous `regex {…}` as first-class closures that run their code
  blocks and assertions; proto-token action dispatch; and coercion-param
  multi-dispatch.
- **`signal(SIGINT, …)`** — OS signals delivered as a Supply, so the standard
  `react { whenever signal(SIGINT) { $server.stop; done } }` shutdown works
  (self-pipe dispatcher; the Signal enum members resolve to their OS numbers).
- **`.lines` strips `\r\n`** (not just `\n`), matching Rakudo — an HTTP
  response's `.lines[0]` no longer keeps a stray `\r` (`S15`-adjacent
  `S32-str/lines.t` 9 → 13).
- **Typed blobs** (`blob16/32/64` little-endian words) — element-wise `.elems`/
  index/list/`for`/`Z`/coerce, `.Int` = element count, plus radix digit-lists
  `:256[…]`, colon-arg list precedence, `( expr; )` grouping, and native
  `uint32 @a.push` wraparound. Together these make **pure-Raku `Digest::SHA1`
  byte-identical** (`sha1("abc")` = `a9993e36…`).
- **Ecosystem module fixes** (batch 11) unblocked HTTP::UserAgent, Text::Utils,
  and others: if/elsif binding traits (`-> $x is copy`), alternative regex
  delimiters, indented POD, enum trait args, `!=:=`, Blob-is-not-Stringy
  dispatch, `Capture.new`/`Signature.ACCEPTS`, `Mu.return`, and a streaming
  `Encoding::Registry` decoder. `$*RAKU.compiler.version` now reports Raku++'s
  own version, not a faked Rakudo date. Tier-2 module battery: **37 / 50**
  genuinely byte-identical (both engines run and agree).

### Packaging

- **OpenBSD is now a packaged release target** (`rakupp-openbsd-x86_64.tar.gz`).
  OpenBSD (amd64, base clang/libc++) had been a build+smoke portability gate
  since PR #3, but its binary was never packaged or attached to a Release; the
  release job now installs, dist-layout `--exe`-smokes, tars, and attaches it
  alongside the macOS/Linux/Windows assets.

### Earlier post-1.0 fixes, all Roast-gated:

- **Hyper compound assignment**: `@a <<+=>> n` applies the base op elementwise
  and mutates in place (all spellings; advent2009-day06.t now fully passes).
- **Undeclared-attribute errors print the `===SORRY!===` compile banner** with
  `file:line` (the exception carries filename/line, X::Comp style).
- **Default `.new` binds declared public attributes only** — stray named args
  no longer enter the attribute store; plain `.name` is no longer universal
  (a user instance without one dies X::Method::NotFound); attributive
  `:$!attr` / `:$.attr` parameters (BUILD/TWEAK style) are actually
  implemented, including `:$!x = default` initialization.
- **New lint rule `new-arg-matches-no-attribute`**: warns when a literal named
  argument to a locally-declared class's `.new` matches no public attribute
  (the default constructor silently ignores it). Zero false positives across
  the 1,900-file corpus; three true catches.
- **Corpus round-2 batch**: glued `-ne'…'`/`-npe'…'` one-liner flags; typed
  scalars reject undefined values (`my Int $i = $undef` dies); big-part
  Rat→Num converts with a single correct rounding; bare `$` is a true
  anonymous state variable (`say ++$` numbers lines); substitution
  replacements decode qq escapes (`s/$/\n/`).
- **Match numification follows the Str ladder** (`+$0` of digits is Int).
- Corpus differential: **1,532 / 1,812 exact matches (84.5%)** on the
  reorganized corpus (rounds 2–4 in
  [docs/dev/findings/CORPUS-DIFF.md](docs/dev/findings/CORPUS-DIFF.md)).

## v1.0.0 — 2026-07-22

Everything since v0.9.1 (2026-07-20), 65 commits — the "90% campaign": many
small, fully-gated legs, each run against the complete Roast suite with zero
fully-passing-file regressions.

### Headline

- **1.0**: the campaign target set for this release — 90% of all declared
  Roast tests — is reached. **194,496 / 216,066 declared assertions pass
  (90.0%)**, up from 189,102 / 214,384 (88.2%); **583 / 1,462 files fully
  pass** (was 558). 97.4% of tests that actually run pass. (The declared
  denominator grew because files that previously died before announcing a
  plan now declare their real, often larger, plans.)
- **A regression-test suite is born**: [t/regression/](t/regression) — one
  self-contained case per bug we introduced and had to fix (21 cases,
  auto-discovered by `t/run.raku`; the suite is at 79 checks).

### Language & runtime

- **Quanthashes grew up** (`Set`/`Bag`/`Mix` + `*Hash` variants): `.of`/`.keyof`
  report the real value/key types; `Bag[Int]`-style parameterization is
  enforced end-to-end (declaration, `Set[Str].new`, assignment — bad keys
  throw `X::TypeCheck::Binding`); the immutable three reject re-initialization,
  autovivification, and element assignment; `^Inf .Bag` throws a typed
  `X::Cannot::Lazy` with `.what`; non-numeric/NaN/Inf/complex weights throw
  typed conversion errors; `%h<a>--` on a `BagHash` removes the key at zero;
  `.new` follows the single-arg rule (a quanthash argument is ONE element, a
  plain Hash iterates, bare named args are swallowed); the coercers flatten one
  level through bare Lists only, keeping `».Bag` nodal.
- **`index`/`rindex`**: splatted multi-needle form (`.index("a", "o", :i)`) and
  needle lists, with `:i`/`:ignorecase`; out-of-range start positions return a
  typed `X::OutOfRange` **Failure** (so `fails-like` semantics hold).
- **`sort`**: `:k` (sorted indices) and `:by(&cmp)` on both sub and method
  forms; `NaN` orders last and is `eqv`-identical to itself; a declared
  0-arity comparator is rejected.
- **`RUN-MAIN` / CLI**: full command-line parsing — repeated options become
  arrays, values are `val()`-allomorphed, `--` ends options, `--/name`
  negates, `%*SUB-MAIN-OPTS<named-anywhere>` honoured.
- **Declarator pod**: leading `#|` and trailing `#=` comments attach to subs,
  classes, and parameters and surface through `.WHY`.
- **Arity enforcement** for direct calls to subs with declared signatures
  (too many positionals now die, with the lenient carve-outs Rakudo has).
- **Typed exceptions throughout**: unknown operator categories
  (`X::Syntax::Extension::Category`), blank `:sym<>` (`…::Null`), pod
  `=begin` without an identifier, `else if`/`elsif` misspellings, malformed
  loop specs, stubbed packages (`X::Package::Stubbed`), method-not-found with
  `.method`/`.typename`, undeclared return types, and more.
- **Str ranges**: `'a'..'z'` is a real Range (codepoint-stepped endpoints,
  containment, `min`/`max`, `.pick`/`.roll`, reversibility).
- **Sequence operator**: generator + literal endpoint is properly lazy
  (`1, 2, * + 1 … 10` stops on exact match; runaway-capped).
- **Unicode quoting**: the curly-quote family (`‘’ “” „ ‚`), CJK corner
  brackets with nesting, and arbitrary paired-punctuation delimiters.
- **Numification follows the Str ladder everywhere it should**: `+"9"`,
  `+$0` (Match captures), and prefix `-` yield `Int`/`Rat`/`Num` like Rakudo,
  and allomorphs answer `.isa` on both faces.
- Also: `once` blocks, `.VAR.dynamic`, `pairup`, `samemark`, `roots`,
  `trusts` declarations, for-loop sub-signatures on the multi-element path,
  regex bodies containing `{ … }` code blocks, and `--highlight` support for
  multi-line embedded comments (`` #`( … ) ``).

### Tooling, benchmarks, ecosystem

- **Benchmarks re-measured at release** (per the runbook): kernels and the
  `-O` suite within noise of v0.9.1's snapshot (sieve 50.5× with lanes;
  `mandel` 0.13 s vs Rakudo 0.47 s). The YAMLish grammar workload drifted
  ~8% slower over the campaign week — bisected to gradual accretion across
  parse/regex hot paths, no single culprit; recorded in
  [docs/status/BENCHMARKS.md](docs/status/BENCHMARKS.md) as a post-1.0 item.
- **Suite infra**: the test-server `stop-server` used `pkill -f` with the
  full script path — a regex in which `raku++` is invalid, so no server ever
  died; 54 zombies had accumulated and one answered a later run's INCR with a
  stale count. Servers are now killed by basename.
- REFERENCE.md appendices regenerated from source (188 subs, 571 methods);
  spec.raku.online's conformance map generator now parses its counting block
  from the results file instead of hard-coded literals.

## v0.9.1 — 2026-07-20

Everything since v0.9.0 (2026-07-19), 80 commits. Every change is gated on the
full Roast suite with no fully-passing file regressions.

### Headline

- **Roast: 558 / 1,462 files fully pass** (was 533). Passing assertions grew from
  187,749 to **189,102** — **88.2%** of the 214,384 declared tests, and 97.4% of
  the tests that actually ran.
- **New `--lint` mode**: a static analyzer that parses a program and reports
  likely mistakes without running it — unused variables, unused lexical
  routines, redeclarations, unreachable code, self-assignment, constant
  `if`/`unless` conditions, and numeric comparison of a string literal (all
  warnings), plus unused parameters and redundant trailing `return` (notes).
  Exits 1 on any warning, so it drops into CI or a pre-commit hook. The rules
  are deliberately conservative — interpolation and regex pattern text count as
  uses, and `EVAL`/symbolic references stand the "unused" rules down — to keep
  false positives near zero on Raku's dynamic constructs. Rule reference in
  [docs/guide/LINT.md](docs/guide/LINT.md); one-rule-per-file demos in
  [examples/lint/](examples/lint).

### Language & runtime

- **Shaped multidimensional arrays**: `my @a[2;3]` / `Array.new(:shape)` —
  declaration, fill, `.shape`, and multi-dim `AT`/`EXISTS`/`ASSIGN-POS`. Iteration
  (`keys`/`values`/`kv`/`pairs`/`flat`) yields leaves with index tuples;
  list ops (`join`/`map`/`sort`/`pick`/…) delegate to the leaves; `.gist`/`.raku`/
  `.clone` are structured; assignment is structurally validated (nested must match
  dims, shape-mismatch and flat-list throw); fixed-dim mutators/`reverse`/`rotate`
  throw. Closes `decl`/`assign`/`methods`/`multi_dimensional_array`.
- **Fractional numeric ranges**: `-1.5..1.5`, `1.1..^3.1` keep their real
  endpoints and step by 1 across `list`/`for`/`min`/`max`/bounds/`gist`.
- **Regex**: conjunction operators `&` / `&&` (all terms match at one position,
  span the last); numbered capture aliases `$N=(…)`; named array `@<name>=(…)`
  and hash `%<name>=(…)` capture aliases; the `:exhaustive`/`:ex` modifier.
- **Version** comparison: Unicode-letter alpha parts, numeric-before-alpha
  ordering, trailing-alpha-before-release, insignificant trailing zeros, and
  underscores preserved in `<>` word-quote spellings — `version.t` fully passes.
- **Negative-index semantics** now match Rakudo: an out-of-range negative
  subscript returns a `Failure` (`X::OutOfRange`), not a Python-style wraparound
  (`@a[*-1]` is how you index from the end); `:exists` on it is `False`; indexing
  an unhandled `Failure` propagates it.
- `classify`/`categorize` gain Hash and Array classifiers and `:into(%h)`
  appending; `round()` the sub delegates to the method (honouring a scale arg and
  NaN/Inf); Set-from-pairs uses value truthiness while Bag/Mix keep numeric
  weight; `.tree` (nested view / depth-limit / per-level closures) and
  `.^parameterize` (`Set.^parameterize(Str)` is `Set[Str]`).
- Numeric-literal underscores must sit between two digits (`1__0`, `100_`,
  `1_000_____000` are now rejected, in mantissa and exponent alike). String→number
  coercion learns `:N<>` radix, the `0d` prefix, and Complex / unicode-minus forms.

### Spec faithfulness

Fixes from building **spec.raku.online** and diffing against Rakudo — each a
behaviour where Raku++ had diverged: NFC/NFG string normalization; a lexical
regex shadowing a same-named built-in subrule; `.isa` as strict class inheritance
(roles excluded); round-half-up, `wordcase`, `comb(Int)`, `split :skip-empty`,
`indent`, `List.invert`; `qq{}` brace-delimited interpolation; `where`
enforcement and Capture/Map/Seq gists.

### Performance

- **`~=` string building is O(n) again in every mode.** The NFC-normalization
  work in v0.9.0 had made in-place append re-normalize the whole accumulator on
  each `~=`, turning `strcat` O(n²) (~360 ms). Appending pure-ASCII now skips the
  re-normalize; non-ASCII appends still normalize across the join. `strcat` is
  back to ~12 ms interpreted (15× Rakudo) and correctness is unchanged.

### Ecosystem & docs

- New [docs/status/ECOSYSTEM.md](docs/status/ECOSYSTEM.md): the projects built on this
  interpreter (Raku.js, raku.online, spec.raku.online, raku-corpus, the Homebrew
  tap), how they connect, and the release runbook for rebuilding the wasm and
  redeploying the sites after a version bump.
- REFERENCE.md inventory refreshed to 183 subroutines / 562 methods; FEATURES and
  the benchmark tables brought current.

## v0.9.0 — 2026-07-19

Everything since v0.7.1 (2026-07-16), 147 commits. Every change is gated on the
full Roast suite with no fully-passing file regressions.

### Headline

- **Roast: 533 / 1,462 files fully pass** (was 501). Passing assertions grew from
  171,817 to **187,749** — **87.5%** of the 214,569 declared tests, and 96.9% of
  the tests that actually ran.
- **`--exe` native binaries now have interpreter-parity recursion depth on every
  platform**: the generated `main()` runs the whole program on the same 1 GiB
  big-stack thread the interpreter uses (macOS/Windows also carry link-time stack
  flags). Deep recursion that the interpreter handles no longer crashes a native
  build.
- **Windows `--exe` works out of the box** (GitHub issue #1 closed): the generated
  `main()` no longer collides with the CRT `__argv` macro, MSVC builds default to
  the static CRT so native links don't fail `LNK2038`, a compiler is found on
  `PATH`, and `vcvars` is bootstrapped when `cl` isn't in the shell.

### Language & runtime

- Reduction metaops thunk their operands: `[&&]`/`[||]`/`[//]`/`[andthen]`/… and
  their `[\op]` scans short-circuit without evaluating later operands.
- 6.e array/hash multislices with star/list adverbs (`@a[*;0;*]:delete`,
  `%h{*;"b";"c"}`), and `@a[*-1, *-2]` list-slices now resolve `*`/`*-1` against
  the length.
- Set/Bag/Mix family: `for`-loops over `.values`/`.kv`/`.pairs` of a
  `SetHash`/`BagHash`/`MixHash` alias the weights (a weight of 0, or negative for
  MixHash, removes the element); `.ACCEPTS`/`.STORE`/`.Capture`, the coercer
  calls, and `class MySet is Set` subclassing.
- `Pair.value` is a writable container; typed-container multi dispatch
  (`multi f(Int @a)`); a slurpy multi candidate is now correctly the least-narrow
  tiebreaker.
- Regex `m:nth(N)`/ordinal/`:nth(*)`/list-and-`:global` counted adverbs; `Buf`
  `subbuf` Callable/`*` forms, `Buf.new(Range)`, `.allocate` fills; compile-time
  "Useless use … in sink context" warnings on the mainline.
- Containers: `@a = …` / `%h = …` refill the existing container in place, so
  bindings, captures, and closures track the reassignment.
- Correctness fixes from the pre-release review: `.Int` on a string/match wider
  than int64 is now exact (was 0); a brace character in a string inside an
  embedded regex code block parses correctly.

### Native compile (`--exe`) & the browser

- Caught builtin errors answer `.message` inside a native `CATCH` (was a bare type
  payload); `exceptionFor` synthesizes real exception objects for `X::`-named
  payloads. Block-final `if`/`given` is a pointy block's value; `Less`/`Same`/
  `More` and `PromiseStatus` resolve to real enum values under native name-term
  lookup.
- New [docs/guide/MEMORY.md](docs/guide/MEMORY.md): reserved-vs-resident memory and the
  measured recursion depths per mode (interpreter / `--exe` / WebAssembly).
- New [docs/guide/COMPILERS.md](docs/guide/COMPILERS.md): which compiler and architecture to
  use — arm64 vs. x86_64/Rosetta on macOS, Clang vs. GCC (with a measured
  ~1.3–2× gap on this codebase), MSVC vs. MinGW on Windows — both for building
  Raku++ and for the compiler `--exe` invokes.
- New showcases on the WebAssembly playground: a JavaScript/TypeScript
  interpreter, a Scheme, and a Forth, each written in Raku.

### Concurrency

- `react`/`whenever` no longer hangs when an eager `start { $s.emit(…); $s.done }`
  runs before the react taps the supply — the Supplier records its done state so a
  late tap closes immediately.
- A `.then` registered on a `start`/Promise before its worker settles now fires
  (was silently dropped).
- `CurrentThreadScheduler.cue` rejects `:every`, as in Rakudo.

### Robustness (pre-release review)

An independent multi-reviewer pass over the sources fixed eight default-build
defects: the regex greedy quantifier no longer overflows the stack on long runs
(`/\d+/` over millions of chars), `substr-eq` with only an adverb no longer reads
out of bounds, plus the correctness and concurrency items listed above.

### Known limitations

- **`RAKUPP_PARALLEL=1` (the opt-in GIL-free mode) is experimental and not
  production-safe.** Under it, `Channel`, the shared Rat-literal cache, and
  worker-side `class`/`EVAL` are not fully synchronized and can race. The default
  cooperative-GIL build (what ships and what every example uses) is unaffected.
- **Native (`--exe`) recursion is uncatchable if it overflows**: a compiled
  program that recurses past its stack dies with a signal rather than a catchable
  `X::Recursion` (the interpreter throws). See docs/guide/MEMORY.md.
- A native `given`/`when`/`CATCH` with a bare `my` declaration *between* clauses
  fails to compile (a `goto` past an initializer) instead of falling back to
  bundling; wrap the declaration in its own block.
- The parse-only entry points (`--cpp`/`--ast`) can overflow the stack on
  pathologically deep bracket nesting; ordinary execution is shielded.

## v0.7.1 — 2026-07-16

Everything since v0.5.1 (2026-07-13), ~100 commits. (A 0.7.0 tag was cut but
never published — its Windows build was broken — and is folded into this
release.)

### Headline

- **Roast: 501 / 1,462 files fully pass** (was 419) — the 500-files milestone.
  Passing assertions grew from 157,293 to **171,817**; the declared-test
  denominator also grew (191,546 → 213,617) because parse fixes keep
  surfacing plans that previously died unannounced, so per-test percentage
  moves less than the absolute counts (~80% declared).
- Ten zero-regression campaign batches (R1–R3, NM1–NM6), each gated on the
  full suite with no pass-list drops and equal-or-faster benchmarks.

### Language & runtime

- **`$*SCHEDULER.cue`** is implemented: `:at`/`:in`/`:every`/`:times`/`:stop`/
  `:catch`, `Cancellation` (`.cancel`/`.cancelled`), `.loads`,
  `.uncaught_handler`, `CurrentThreadScheduler`; NaN/±Inf delay semantics and
  argument-combination errors match the spec. Cued jobs run on worker threads
  with a drift-free deadline clock.
- **`subtest 'desc' => { … }` (the Pair form) now executes its body** — it
  used to pass vacuously. Landed together with seven batches of the
  pre-existing bugs it exposed (Rat 0-denominator cluster, `categorize-list`/
  `classify-list`, `.toggle`, non-flattening `:=`, strict `fails-like`,
  `substr-eq`, Capture semantics, …).
- `return` is `Routine`-only (a bare block's `return` returns from the
  enclosing routine); cooperative `return` works inside a method's loops.
- `&?BLOCK` / `&?ROUTINE` resolve lazily from the frame (`&?ROUTINE` outside
  a routine is a parse error, as in Rakudo).
- `X but VALUE` mixins compose a constant method named by the value's type.
- Weighted `pick`/`roll` on Bag/Mix draw without materializing pools;
  `roll(*)` is an infinite lazy sequence.
- DateTime: exact (non-float) seconds, leap-second table, fixed-offset
  timezones, single-numeric POSIX constructor.
- Junctions: `all`/`none` autothread outside `any`/`one`; whatever-curry wins
  over junction autothreading; the standard matcher-method exemptions
  (`grep`, `first`, `classify`, `comb`, `subst`, …).
- MAIN: Rakudo-compatible dispatch strictness, generated `$*USAGE` (including
  `#=` declarator-pod option descriptions), `sub USAGE` takes over the
  failure path, CLI arguments bind as allomorphs.
- Implicit `$a`/`$b` in paramless blocks removed (post-GLR semantics sweeps:
  element itemization, `Z`-comma, stacked zip/cross metaops, one-level
  operands, min/max flattening, rotor pairs, rw loop params, …).
- New builtins and methods across the campaign — inventories now stand at
  **179 subroutines / 505 methods** ([docs/guide/REFERENCE.md](docs/guide/REFERENCE.md)):
  `Lock::Async`, minimal `IO::CatHandle`, `FileHandle.encoding`,
  `List.lazy`, `cross(:with)`, the hyperbolic-trig family
  (`sech`/`cosech`/`cotanh` + inverses), `%%` by zero throwing
  `X::Numeric::DivideByZero`, Set↔Bag↔Mix coercions, `TYPE ~~ TYPE` role
  smartmatch, and more.
- `SIGPIPE` is ignored process-wide: TCP servers survive client disconnects.
- EVAL-only statement strictness ("two terms in a row") with typed
  `X::Syntax::Confused` parse errors.

### Parser

- A `}` at end of line terminates the statement (Rakudo's rule) — previously
  `x => {…}` followed by an `if`/`else` chain could silently re-parse as a
  statement modifier.
- The tight-paren reduce call `[+](…)` takes only its parens — it used to
  swallow the rest of the enclosing comma list, inflating some test files'
  emitted-test counts for years.
- Variable subscript adverbs (`%h{$k}:exists`-family with variable keys),
  adverbed zen slices, dative method syntax (`name $obj: args`), `INIT` as an
  expression, contextualizer circumfixes, comma-list shapes.

### Native codegen (`--exe`)

- `s///`, `$0` captures, and post-GLR slips compile natively (the pastebin
  showcase no longer needs `--bundle`).

### Raku.js — new subproject

- The unmodified C++ interpreter compiled to WebAssembly, with a browser
  playground: worker-based execution with live streaming output and a Stop
  button, syntax-highlighting editor, theme switcher, 24 bundled examples.
  Live at [raku.online](https://raku.online/).
- First performance measurements (experimental; [rakujs/README.md](rakujs/README.md)):
  1.3–6.8× slower than the native interpreter on a clean host, dominated by
  the `-fexceptions` call trampolines; Node vs Bun comparison included.

### Real-world output parity

- **Perl Weekly Challenge corpus** (10,428 community solutions run under
  both engines): byte-identical stdout+status went **2,663 → 4,056** across
  15 fix batches ([docs/dev/findings/PWC-DIVERGENCES.md](docs/dev/findings/PWC-DIVERGENCES.md)).
- **Raku course**: the generator reproduces the full 1,483-page course
  byte-for-byte identically to Rakudo after two rounds of divergence fixes.

### Showcases & tests

- Seven new showcase programs, each with a README: **lisp** (a Scheme on a
  Raku grammar), **pastebin** (HTTP on raw sockets), **markdown** (grammar →
  HTML), **chat** (concurrent TCP), **forth** (a stack machine), **kvstore**
  (a key-value protocol), **rakus** (a static HTTP file server).
- New `t/` regression suite (47 checks: golden example outputs + showcase
  behaviour), wired into CI on the POSIX platforms.

### Performance

- Cold start is **~2 ms** (best of 200 spawns; previously documented ~12 ms).
- Full benchmark refresh against Rakudo v2026.06
  ([docs/status/BENCHMARKS.md](docs/status/BENCHMARKS.md)): the interpreter is ahead on 8
  of 9 kernels (fib remains Rakudo's, 1.7×), `--exe` ahead on all 9.
- A perf regression found and reversed mid-campaign: eager `&?BLOCK`/
  `&?ROUTINE` frame bindings cost +40% on call-heavy code; the lazy
  resolution above restored the baseline.

### Platforms & CI

- MSVC: `clock_gettime(CLOCK_REALTIME)` replaced with `std::chrono` (this is
  what broke the unpublished 0.7.0 tag's Windows build); srand seeding
  widened to 64-bit (was UB on LLP64 and wasm32).
- Windows suite: portable process cleanup in `t/run.raku`.

## v0.5.1 — 2026-07-13 and earlier

Pre-changelog releases: v0.5.1, v0.5.0, v0.1.0. History is in git and the
docs as they stood at each tag.
