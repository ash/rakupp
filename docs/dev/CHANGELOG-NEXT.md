# The next release's CHANGELOG entry, collected as work lands

*Emptied at the v5.12.0 tag: everything collected here is in
[CHANGELOG.md](../../CHANGELOG.md). This is not a CHANGELOG entry yet:
[RELEASING.md](RELEASING.md) step 2 writes that at the tag, with the tag's
own gate figures. Add each item as it lands, in the CHANGELOG's own shape —
what changed, what it measured and how, with the commit — so the entry starts
from this page. Move each item into CHANGELOG.md at the tag and delete it
here.*

*Covered so far: nothing since v5.12.0.*

---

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

### Behaves like Rakudo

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
  x86-64 in CI; `RAKUPP_CNP_X86=1` uses it. Checked by cross-compiling the
  snippets here (65 snippets, the Mach-O x86-64 count); not built or run on
  Linux.

- **CI checks the tier-up**: the release job fails on macOS and both Linux
  architectures when the binary has no snippet table, and runs the tier-up's
  cases against the interpreter (`t/jit/run.raku --quick`), on macOS for
  both slices. The whole corpus runs too and reports without failing the
  build. On Linux x86-64 the cases run with `RAKUPP_CNP_X86=1` and report
  only; that run is what lifting the refusal waits for. The gate's ten
  known differences, none of them the tier-up's, are named skips, so it
  exits 0 when the tier-up agrees. No CI run has executed these steps yet.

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

### Left open
