# Where the time goes in an ordinary program: a bottleneck review

*2026-12-12, a read-only review at 5.12.0-59-g630ec947, on an Apple M4 (10
cores), macOS 26.6, Release build. No source file was changed. Rakudo is
2026.11 on MoarVM, which has no JIT on arm64 macOS, so every ratio to Rakudo
below is the best case for us. Other sessions were running (load average
3–5): the instruction counts are exact, the wall times are the best of three
and good to a few per cent. The kit is in
[perf-review-2026-12/](perf-review-2026-12/), the plan that follows from this
review is [BOTTLENECK-PLAN.md](../plans/BOTTLENECK-PLAN.md).*

The question put: where can a program lose time in Raku++, from the simple
(one routine does more than it needs) through the systematic (one habit
repeated at many sites) to the serious (a design that costs every program)?

The previous review, [PERF-REVIEW-2026-11-02.md](PERF-REVIEW-2026-11-02.md),
asked why native-typed kernels are not at Fortran's speed. This one looks the
other way: at untyped scripts with objects, strings, hashes, regexes and
closures, which is what most Raku is.

---

## The short answer

- **We beat Rakudo on every whole program but three.** Of 41 benchmark
  kernels and 7 workloads, the losses are a tokenizer that matches at a
  position (3.7× slower, and it grows with the square of the input), a sub
  called with Num arguments (1.9×) and a `where` multi in steady state
  (1.05×). Start-up is 5 ms against 59 ms.
- **The fast tiers do not reach ordinary code.** On all seven workloads the
  default run, the run with the kernels switched off and the run with
  `--cnp` retire the same number of instructions to within 0.1%. The kernels
  carry 50 of the 186 one-line probes and most of `tools/bench`. A program
  with objects, strings and hashes runs on the tree walk, so the tree walk's
  cost per operation is the cost a user pays.
- **60 of 186 common operations are slower than on Rakudo without a JIT, 36
  of them by more than 2×.** With the kernels off, which is how the
  workloads run, it is 89. They cluster: any call
  that is not the plain positional shape (a default, a named argument, a Str
  or class-typed parameter, a multi, a closure: 2–6×), construction through a
  custom `new` (7×), type tests on user objects (2–6×), a thrown exception
  (4.7×), a junction (4.5×), and a handful of Str methods that rebuild the
  string a code point at a time (`.comb` 20×).
- **Thirteen shapes that should be linear are not.** Reading the top of a
  stack (`@a.tail`), asking a stored Range for `.elems`, taking the first key
  of a hash, a hash whose keys come and go, `.chop` in a loop,
  `.match(:pos)`: each costs time in proportion to the whole container on
  every call. None of them is in `t/scaling`.
- **One mechanism explains a third of the simple findings: a string looked up
  in a `std::set` or `std::map` on a hot path.** There are 323 static string
  sets and maps in `src/`. Four of them were found in the top ten of a
  profile (`isSetOpStr`, `builtinTakesListAsIs`, `kChecked`, `kPathOnly`),
  each worth 8–13% of the loop it sits in.
- **The serious items are four.** An exception costs 667,000 instructions for
  every routine frame it crosses (Rakudo: 2,100). `next` and `last` in a
  block that `.map` or `.grep` runs are thrown as C++ exceptions (79× Rakudo
  on a `.map` that skips half its input). A blocking `Channel.receive` polls
  every 2 ms (10× Rakudo on a ping-pong). A call that leaves the lean lane
  pays the whole call protocol, about 4,000–10,000 instructions against
  Rakudo's 1,100–2,100.
- **Two defects turned up while measuring.** A set operator returns `Str`
  keys in place of `Int` keys once an operand has more than 4,096 elements
  (§6.1). Recursion stops at 100,000 frames where Rakudo runs a million
  (§6.2).

---

## 1. How it was measured

Five reading passes covered the tree walk, the regex and grammar engine,
dispatch and objects, the front end with concurrency, and the value
representation with the run-time library. Each pass had to bring a probe and
a number for every claim. The claims were then re-measured with one kit, and
the main line references were opened again by hand.

| instrument | what it gives | entries |
|---|---|---|
| `ops.zsh` | ns and instructions per operation, on four lanes | 186 probes |
| `mallocs.zsh` | mallocs and bytes per operation | the same 186 |
| `scaling.zsh` | growth of the work from n to 8n | 56 shapes |
| `strbytes.zsh` | instructions per byte per call of a Str method | 42 methods, ASCII and non-ASCII |
| `mem.zsh` | bytes per kept element | 16 shapes |
| `stack.zsh`, `frames.zsh` | stack a call level takes, how deep a recursion goes, which C++ frames hold it | 5 shapes |
| `progs.zsh` | ms, instructions, peak RSS of a whole program | 41 kernels, 7 workloads, 31 cliffs |
| `prof.zsh`, `buckets.py` | self time by function, line or kind of work | `sample` on a `-g` build |

The lanes: `interp` is `rakupp FILE`; `walk` is the same with
`RAKUPP_NO_KERNELS=1`; `cnp` is `rakupp --cnp`; `rakudo` is Rakudo.

A probe is `SETUP; my $s = 0; for ^N -> $i { BODY }; say $s`, run at N and at
2N. The difference over N is the cost of one iteration with start-up, parsing
and set-up cancelled. The `base` probe (`$s += $i`) is the loop alone: 31
instructions with the kernel, 1,357 on the walk, 1,764 on Rakudo.

Instructions retired are the unit for comparing builds: the same run repeats
to within 0.1% whatever else the machine does. They do not tell memory
traffic from arithmetic, so each finding also has a wall time.

---

## 2. The measurements

### 2.1 Whole programs

Seven programs written for this review, each the shape of an ordinary script
([work/](perf-review-2026-12/work/)). Milliseconds, and millions of
instructions:

| program | interp | walk | `--cnp` | Rakudo | interp Mi | walk Mi | Rakudo Mi | RSS MB, ours / Rakudo |
|---|--:|--:|--:|--:|--:|--:|--:|--:|
| `records` (CSV-like lines into objects, grouped) | 450 | 451 | 452 | 1,241 | 7,994 | 7,997 | 18,666 | 61 / 241 |
| `wordfreq` (words counted in a hash, sorted) | 351 | 347 | 350 | 659 | 7,028 | 7,022 | 10,251 | 35 / 198 |
| `pipeline` (map, grep, sort, classify, closures) | 369 | 382 | 372 | 864 | 8,572 | 8,587 | 13,671 | 38 / 233 |
| `nbody` (a class with Num attributes) | 591 | 586 | 583 | 832 | 12,814 | 12,810 | 12,722 | 14 / 167 |
| `grammar-ini` (a grammar with actions, 10,000 sections) | 253 | 252 | 251 | 688 | 4,216 | 4,213 | 10,798 | 199 / 229 |
| `testfile` (30,000 `Test` assertions) | 61 | 57 | 59 | 291 | 1,007 | 1,007 | 4,557 | 10 / 167 |
| `tokenizer` (regex at a position, recursive descent) | **1,035** | 1,010 | 1,050 | **283** | 18,361 | 18,363 | 4,401 | 18 / 176 |

Three things to read off:

1. **The three of our lanes agree to the instruction.** Nothing in these
   programs runs in a kernel or in copy-and-patch code. `RAKUPP_KERNEL_TRACE`
   says why where a loop was considered at all: "container @b holds neither a
   plain Int nor a plain Str" (nbody, 9 loops), "a call to peek, which is no
   kernel" (tokenizer), "operator ~~", "prefix ^". In `records`, `pipeline`
   and `grammar-ini` no loop is even a candidate.
2. **`nbody` retires as many instructions as Rakudo does.** We win it by 29%
   in time only because our instructions are cheaper. This is the program
   closest to "objects with number attributes in a loop", and the kernels do
   not take it.
3. **`tokenizer` is the one loss, and it is quadratic** (§3, S1).

The 27 kernels of `tools/bench` and 14 from the previous review
([results/bench.tsv](perf-review-2026-12/results/bench.tsv)): we are faster
on all but two. `subcalln` (a sub called with Num arguments) is 570 ms
against Rakudo's 299, and it retires the same 13.8 Gi with and without
kernels. `multiwhere-steady` is 889 against 847. The kernels show what they
are worth where they do apply: `fib` 198 Mi against 4,863 on the walk,
`objects-steady` 539 against 19,460, `meth` 179 against 12,119.

Start-up, for the record: `-e ''` takes 5.0 ms and 28 Mi (Rakudo 59 ms and
899 Mi; `/usr/bin/true` 3.0 ms). `use Test; plan 1; ok 1` takes 4.8 ms
against 89 ms.

### 2.2 What one operation costs

The full table is `./ops-table.zsh`
([results/ops.tsv](perf-review-2026-12/results/ops.tsv)). Counting the 186
probes:

| | probes |
|---|--:|
| a kernel takes it (interp retires under half the walk's instructions) | 50 |
| slower than Rakudo in the default lane | 60 |
| more than 2× slower than Rakudo in the default lane | 36 |
| slower than Rakudo on the walk (time) | 89 |
| more instructions than Rakudo on the walk | 107 |
| `--cnp` at least 2× faster than the default lane | 6 |

The 36 that lose by more than 2×, and three at 1.97–1.99 that belong with
them, grouped. `ns` is the default lane, `instr` is instructions per
iteration, `mallocs` per iteration on the walk:

| probe | the body | ns | Rakudo ns | instr | Rakudo instr | mallocs | × |
|---|---|--:|--:|--:|--:|--:|--:|
| **calls** | | | | | | | |
| `method-named` | `$p.n(:v)` | 360 | 63 | 8,878 | 1,188 | 2 | 5.8 |
| `multi` | `multi f(Int)` / `f(Str)`, `f($i)` | 292 | 57 | 7,074 | 1,129 | 1 | 5.2 |
| `sub-named` | `f(a => $i)` to `sub f(:$a, :$b = 2)` | 450 | 105 | 10,363 | 2,131 | 3 | 4.3 |
| `multi-method` | a multi method on a class | 211 | 56 | 5,496 | 1,226 | 0 | 3.8 |
| `method-private` | `self!helper` | 261 | 71 | 6,631 | 1,462 | 0 | 3.7 |
| `sub-class-type` | `sub f(P $a)` | 205 | 57 | 5,303 | 1,135 | 0 | 3.6 |
| `sub-default` | `sub f($a, $b = 2)` | 305 | 89 | 7,633 | 2,085 | 0 | 3.4 |
| `class-method` | `C.k($i)` on the type object | 299 | 94 | 7,792 | 2,101 | 0 | 3.2 |
| `sub-str` | `sub f(Str $a)` | 157 | 54 | 4,084 | 1,128 | 0 | 2.9 |
| `sub-array-arg` | `sub f(@a)` | 232 | 90 | 5,974 | 1,613 | 0 | 2.6 |
| `method-ret-type` | `method m(--> Int)` | 142 | 58 | 3,735 | 1,173 | 0 | 2.5 |
| `multi-literal` | `multi f(0)` beside `f(Int $n)` | 396 | 193 | 9,768 | 3,816 | 1 | 2.1 |
| `dynamic-var` | a `$*x` read in a sub | 211 | 103 | 5,259 | 2,252 | 0 | 2.1 |
| `closure`, `closure-capture`, `state-var` | `$f($i)`, a block that reads an outer `$k`, `state $n = 0; $n++` | 190–291 | 96–146 | 5,015–7,690 | 2,187–3,094 | 0 | 2.0 |
| **objects and types** | | | | | | | |
| `new-custom` | `method new($x) { self.bless(:$x) }` | 1,355 | 191 | 27,063 | 3,630 | 0 | 7.1 |
| `obj-WHAT` | `$p.WHAT === P` | 452 | 72 | 9,652 | 1,432 | 0 | 6.3 |
| `obj-defined` | `$p.defined` on a user object | 267 | 67 | 6,094 | 1,414 | 0 | 4.0 |
| `type-name` | `$p.^name` | 228 | 80 | 5,345 | 1,614 | 0 | 2.8 |
| `type-user` | `$p ~~ P` | 226 | 91 | 5,326 | 1,861 | 0 | 2.5 |
| `pair` | `my $p = $i => 2; $p.value` | 297 | 115 | 7,780 | 2,238 | 0 | 2.6 |
| `enum` | `B.value` | 146 | 66 | 3,433 | 1,383 | 0 | 2.2 |
| `obj-isa` | `$p.isa(P)` | 348 | 177 | 7,850 | 3,404 | 0 | 2.0 |
| **operators** | | | | | | | |
| `junction` | `$i == 1\|2\|3` | 330 | 73 | 7,922 | 1,357 | 3 | 4.5 |
| `chain-compare` | `0 <= $i < 10` | 116 | 50 | 3,055 | 1,034 | 1 | 2.3 |
| `int-sqrt` | `$i.sqrt.Int` | 246 | 119 | 5,460 | 2,617 | 0 | 2.1 |
| **containers** | | | | | | | |
| `arr-end-list` | `@a.end` on `my @a = 1, 2, 3` | 201 | 75 | 4,715 | 1,501 | 0 | 2.7 |
| `arr-shift-push` | a queue: `@b.push: @b.shift` | 343 | 155 | 7,920 | 2,890 | 0 | 2.2 |
| **strings** | | | | | | | |
| `str-comb` | `.comb` on 200 characters | 6,130 | 314 | 158,244 | 4,832 | 26 | 19.6 |
| `str-flip` | `.flip` | 513 | 140 | 11,511 | 2,790 | 6 | 3.7 |
| `str-starts` | `.starts-with('hell')` | 235 | 81 | 5,108 | 1,650 | 0 | 2.9 |
| `str-x` | `'ab' x 5` | 166 | 66 | 3,691 | 1,151 | 0 | 2.5 |
| `str-subst-lit` | `.subst('o', '0', :g)` | 1,223 | 519 | 26,472 | 11,062 | 16 | 2.4 |
| `str-substr-uni` | `.substr` on non-ASCII | 379 | 167 | 8,757 | 2,980 | 3.6 | 2.3 |
| `str-ord-chr` | `chr(65 + $i % 26).ord` | 348 | 162 | 6,832 | 3,135 | 1 | 2.2 |
| **control and output** | | | | | | | |
| `map-next-100` | `@a.map({ next if $_ %% 2; $_ })`, 100 elements | 1,599,034 | 20,250 | 34,149,840 | 324,109 | 7 | 79 |
| `try-die` | `try { die 'x' }` | 12,702 | 2,693 | 267,628 | 35,907 | 6 | 4.7 |
| `say-int` | `say $i` to a pipe | 1,397 | 582 | 26,661 | 11,605 | 0 | 2.4 |

Between 1.2× and 2×: `eqv-int` 2.0, `put-interp` 1.9, `set-elem` 1.9, `fail-orelse` 1.8,
`str-contains` 1.5–1.7, `block-topic` 1.7, `new-typed` 1.6, `multi-where`
1.45, `whatever-code` 1.4, `arr-push-pop` 1.4, `fh-say` 1.4, `reduce-op-100`
1.3, `str-index` 1.3, `type-Int` 1.2, `str-trim-lc` 1.2.

Where we are far ahead, so that the picture is whole: every regex probe (3–45×
faster; a code assertion 1.4×), `sprintf` 170×, sorting 4–25×, `.sum` 30×, hyper 17×, `EVAL` of a
string 460×, `obj-gist` 9×, `rat` 6×, slices 9×.

**A caution about the default lane.** Five shapes the reading passes flagged
are fast in a probe because the kernel compiles the loop round them: a store
to a `Str`-typed scalar (180 instructions against 5,934 on the walk), a call
with `Int:D` (91 against 5,435), `is copy` (152 against 5,693), an overriding
method (30 against 4,958), a store through an rw accessor. Since §2.1 shows
that real programs run on the walk, the walk figure is the one that counts
for them, and they are in the findings.

### 2.3 Where the time is, by kind of work

`sample` on the walk, self time, bucketed by `buckets.py`
([results/prof/](perf-review-2026-12/results/prof/)):

| kind of work | records | wordfreq | pipeline | nbody | grammar | testfile |
|---|--:|--:|--:|--:|--:|--:|
| tree walk (`eval`, `evalAssign`, `exec…`) | 20.5 | 21.6 | 24.2 | 53.1 | 32.4 | 11.0 |
| method dispatch (the `methodCall` ladder) | 20.2 | 14.2 | 1.5 | 0.9 | 5.9 | – |
| call protocol (`callCallableRaw`, `bindParams`) | 4.8 | 10.7 | 21.8 | 3.3 | 1.5 | 0.6 |
| strings and bytes (`memcmp`, `memmove`, hashing) | 13.0 | 11.6 | 11.7 | 10.7 | 5.7 | 8.0 |
| allocator | 7.4 | 10.4 | – | 0.9 | 13.9 | 6.7 |
| value traffic (`Value` copy, assign, destroy) | 5.4 | 8.7 | 10.0 | 3.8 | 2.2 | 1.2 |
| hash tables | 6.4 | 2.9 | 5.1 | 4.7 | 1.8 | – |
| numbers | 3.3 | 0.4 | 16.2 | 1.6 | – | 3.1 |
| regex engine | 0.0 | 0.5 | – | – | 18.9 | – |
| other (`write` is 38% of testfile) | 14.0 | 10.0 | 5.3 | 8.4 | 13.5 | 64.4 |
| not symbolized | 5.0 | 8.9 | 4.2 | 12.5 | 4.0 | 4.9 |

No single function is over 17% anywhere. The top entries are
`callCallableRaw` (16.7% of pipeline), `evalAssignInner` (14.0% of nbody),
`fillMatchLevel` (14.6% of grammar), `applyArithGeneral` (9.0% of pipeline),
`_platform_memcmp` (5–7% of four programs: names compared as text). The
profile is flat. That is why the plan has no single big task and many small
ones.

### 2.4 Shapes that do not scale

`scaling.zsh` grows n eightfold and reports how the instructions above an
empty program grew. Eight is linear. 43 of 56 shapes are
([results/scaling.tsv](perf-review-2026-12/results/scaling.tsv)); these are
not:

| shape | the loop | growth for 8× | finding |
|---|---|--:|---|
| `match-pos`, `match-continue` | `$s.match(/\d+/, :pos($p))`, `:c($p)` | 62.7 | S1 |
| `stack-peek`, `queue-head` | `@a.tail`, `@a.head` | 59.7 | S3 |
| `array-first-hit` | `@a.first(* > 0)`, hit at once | 57.5 | S3 |
| `range-elems`, `range-index` | `$r.elems`, `$r[5]` on a stored Range | 52.6, 53.7 | S4 |
| `hash-keys-head` | `%h.keys.head` | 56.0 | X6 |
| `str-chop-loop` | `$s .= chop` until empty | 60.7 | S7 |
| `interp-growing` | `$s = "$s,$_"` | 74.9 | S8 |
| `comb-alt-rare` | `.comb(/ "zzz" \| "a" /)` | 27.4 | S10 |
| `hash-churn` | insert a key, delete an old one | 20.5 | S2 |
| `token-loop-sub` | `$rest = $rest.substr($/.to)` | 16.0 | S8 |

`t/scaling/run.raku` has 171 shapes and none of these. Its `hash-delete`
fills a hash and then empties it, which the hash handles; the churn is
insert and delete interleaved.

### 2.5 Strings: instructions per byte

`strbytes.zsh` calls a method on a long string and divides by its bytes. A
method that only has to look at the bytes should cost a few instructions per
byte, and a method with a known answer (`.chars`) none
([results/strbytes.tsv](perf-review-2026-12/results/strbytes.tsv)):

| method | ASCII | 1 non-ASCII letter in 16 | |
|---|--:|--:|---|
| `.chars`, `.substr`, `.starts-with`, `.contains`, `.index`, `.trim`, `eq`, `.encode` | 0–0.6 | 0–0.6 | memory speed |
| `.subst` literal, `~~ /zz/`, `.subst(/zz/)` | 0.6–1.5 | 0.7–1.3 | fine |
| `.uc`, `.lc`, `.tc` | 4.0, 3.8, 1.3 | **1,410, 1,336, 727** | S9: the cliff is the whole string, for one letter |
| `.codes` | 1.1 | 17 | |
| `.rindex` | 7.1 | 7.1 | |
| `.chomp`, `.lines` | 14 | 14 | |
| `.gist`, `.fmt("%s")` | 1.6 | 22 | |
| `.raku` | 64 | 445 | |
| `.words`, `.split(" ")` | 74, 71 | 85, 104 | |
| `.indent(2)` | 146 | 162 | |
| `.flip` | 158 | 153 | S7 |
| `.Int` (a string of digits) | 171 | – | per digit |
| `.comb(/\w+/)` | 171 | 325 | |
| `.trans` | 214 | 240 | |
| `~~ /^ \w+ $/` | **239** | 226 | S11: an anchored pattern retried at every start |
| `.ords`, `.NFC` | 350 | 339 | |
| `.samecase` | 383 | 386 | |
| `.chop` | **473** | 450 | S7: to drop one character |
| `.comb` | **667** | 632 | S7 |
| `.match(/\w+/, :g)` | 676 | 803 | Y6 |
| building `'abcdefgh ijklmé ' x N` | 0.02 | **255** | S9 |

### 2.6 Memory

Bytes per kept element, from peak RSS at 500,000 and a million
([results/mem.tsv](perf-review-2026-12/results/mem.tsv)):

| shape | ours | Rakudo |
|---|--:|--:|
| `my @a = ^N` | 32 | 155 |
| `my int @a` | 16 | 17 |
| array of Str, of Rat, of Pair | 112, 112, 96 | 233, 198, 188 |
| array of 3-element arrays | 209 | 427 |
| array of 2-key hashes | 401 | 534 |
| hash Str → Int, Set of Str | 81, 81 | 220, 304 |
| closure | 482 | 675 |
| **object with 2 attributes** | **353** | 277 |
| **object with 5 attributes** | **612** | 431 |
| one-character string | 23 | 1 |

We are two to five times smaller everywhere except user objects (X7).
Process peak is 10–60 MB where Rakudo starts at 150.

### 2.7 The cliffs, as whole programs

Thirty-one programs of two to five lines
([cliffs/](perf-review-2026-12/cliffs/)), one per finding a small program can
show. Those where we lose:

| program | what it does | ours ms | Rakudo ms | × | ours Mi | Rakudo Mi |
|---|---|--:|--:|--:|--:|--:|
| `range-elems` | `$r.elems` 16,000 times on `1 .. 16_000` | 1,141 | 85 | 13.4 | 14,079 | 1,344 |
| `chop-loop` | `.chop` a 12 KB string to nothing | 1,258 | 94 | 13.3 | 34,611 | 1,325 |
| `channel-pingpong` | 300 round trips between two threads | 978 | 93 | 10.5 | 50 | 1,456 |
| `stack-peek` | `@a.tail` 16,000 times on 16,000 elements | 734 | 83 | 8.9 | 13,215 | 1,312 |
| `die-depth` | an exception through 1,000 frames, 20 times | 710 | 107 | 6.6 | 13,391 | 1,481 |
| `hash-churn` | 200,000 keys through a hash of ten | 1,001 | 160 | 6.2 | 23,331 | 2,532 |
| `match-pos` | `.match(:pos)` along 30 KB | 960 | 217 | 4.4 | 17,963 | 3,787 |
| `next-in-map` | `next` in a `.map` block, 20,000 elements | 324 | 84 | 3.9 | 6,827 | 1,311 |
| `custom-new` | 300,000 objects through `method new` | 491 | 173 | 2.8 | 8,842 | 2,419 |
| `hash-keys-head` | `%h.keys.head`, 4,000 keys | 234 | 91 | 2.6 | 5,904 | 1,439 |
| `interp-growing` | `$s = "$s,$_"`, 16,000 times | 223 | 85 | 2.6 | 3,806 | 1,332 |
| `named-args` | a million calls with a named argument | 464 | 198 | 2.3 | 10,393 | 3,518 |
| `multi-call` | a million multi calls | 304 | 162 | 1.9 | 7,105 | 2,595 |
| `uc-unicode`, `fh-say`, `eqv-nums` | | 116, 443, 347 | 95, 383, 311 | 1.1–1.2 | | |

`channel-pingpong` is the only one where the instructions are small and the
time is large: the time is sleep.

---

## 3. Level one: simple

A finding is simple when one routine does more than its job needs, the fix
stays inside that routine, and no other code has to learn anything. Costs
are instructions per operation on the walk unless a unit is given. "New"
means no plan or backlog row names it.

### S1. `.match(:pos)` and `.match(:c)` find every later match first — new

`Str.match` with any adverb goes through `substSelect`
([MethodCallPart3.cpp:6688-6745](../../../src/MethodCallPart3.cpp)), whose
loop collects every match to the end of the string before it selects one
([InterpreterRegex.cpp:2055-2066](../../../src/InterpreterRegex.cpp)). A
tokenizer that calls it at each position does the whole string each time:
2.4 million instructions a call at 20,000 characters, 19 million at 160,000.
The `tokenizer` workload spends 30% of its time constructing and destroying
`RxMatch` records. A non-global `.subst(/a/, "c")` pays the same: 1,201
instructions for every occurrence it does not replace.

Fix: stop after the first match unless `:g`, `:nth`, `:x`, `:ov` or `:ex`
asks for more. Gate: `match-pos` and `match-continue` linear; `tokenizer`
under Rakudo's 283 ms. Backlog row 25 (`m:c//` in a loop) is the operator
form of the same walk with a 45× smaller constant, and stays open.

### S2. A hash whose keys come and go — new

`erase` marks an entry dead and leaves a tombstone in the index
([ValueHash.h:540-556](../../../src/ValueHash.h)); `insertNew` appends, and
rehashes when the used slots pass three quarters of an index that was sized
from the live count ([ValueHash.h:338-356](../../../src/ValueHash.h)). With
ten live keys the index is small, so it fills with tombstones every few
inserts, and each rehash walks every entry ever appended. 200,000 keys
through a hash of ten cost 23.3 Gi against Rakudo's 2.5; a million cost
547 Gi. The entry list is never shortened, so memory grows with the keys
ever inserted (76 MB after a million), and `%h.keys` on the ten-entry hash
then takes a millisecond. The entry index is an `int32_t`, a ceiling of 2³¹
appends.

This is every cache with eviction, every "seen recently" window, every work
queue keyed by id.

Fix: compact the entry list when dead entries outnumber live ones and no
iterator aliases it (`entriesAliased()` is already there), or reuse dead
slots from a free list. Gate: `hash-churn` linear, RSS flat.

### S3. `.tail`, `.head`, `.first` copy the array before they look — new

The list-method arm snapshots the invocant, `items = toList(inv)`
([MethodCallTail.cpp:3318-3329](../../../src/MethodCallTail.cpp)), then
itemizes it, before the method is examined. Only `.elems` and `.end` are
hoisted above it (3246-3261). `@a.tail` on 200,000 elements costs 10.2 Mi,
51 instructions an element. Backlog row 36 names `.join` alone.

Fix: answer `.tail`, `.head`, `.first`, `.is-lazy` (and `.join`, `.sum`
shape readers) from the array in place when no element can run user code.
Gate: `stack-peek`, `queue-head`, `array-first-hit` linear.

### S4. A Range is materialized to answer `.elems` and `[i]` — new

`$r.elems` on a stored `1 .. 16_000` costs 53 instructions per element of the
range; `(1 .. 10_000_000).elems` costs 720 Mi and 332 MB
([MethodCallTail.cpp:3297, 3329, 3413](../../../src/MethodCallTail.cpp),
[Value.cpp:1881-1891](../../../src/Value.cpp)). A literal range in a `for`
is already walked without a list; a Range in a variable is not.

Fix: arithmetic answers for `.elems`, `.end`, `.head(k)`, `.tail(k)`, `[i]`,
`.min`, `.max`, `.sum` on an Int range. Gate: `range-elems`, `range-index`
linear.

### S5. Set operators: slow, and wrong past 4,096 elements — new

`(|)`, `(&)`, `(-)`, `(elem)` go through three
`std::map<std::string, double>` and a thread-local table that maps identity
strings back to values
([InterpreterCalls.cpp:4766-4875](../../../src/InterpreterCalls.cpp)): about
5,300 instructions per operand element. The table is cleared when it passes
4,096 entries, in the middle of the operation that is filling it (§6.1).

Fix: operate on the QuantHash representation directly, keyed as the hash is.
The rewrite removes the defect with the cost. Gate: the §6.1 one-liner
answers `Bag(Int(5001))`; `set-elem` under Rakudo.

### S6. String sets on four hot paths — new, and the pattern is Y1

Each of these was in the top ten of a profile:

| site | what is looked up | share of its loop |
|---|---|--:|
| `isSetOpStr`, [InterpreterCore.cpp:17777-17784](../../../src/InterpreterCore.cpp), called twice per general arithmetic op | the operator text in a `std::set<std::string>` | 13.4% of `$o ~~ P`, 2% of `pipeline` |
| `builtinTakesListAsIs`, [Interpreter.h:6259-6266](../../../src/Interpreter.h) | the sub name in a `std::set<string_view>` | 13.4% of `abs($i)`, 3.7% of `testfile` |
| `kChecked.count`, [InterpreterCore.cpp:17257](../../../src/InterpreterCore.cpp), with a `std::string` built beside it | the declared type of a typed scalar, on every store | 11.6% of a typed store |
| `kPathOnly.count(m)`, [MethodCallPart3.cpp:1019, 2694](../../../src/MethodCallPart3.cpp), ahead of the cheap type test | the method name | 7.7% of `@a.end` |

Also `kCore.count(p.type)` in `checkCallArity`
([InterpreterCalls.cpp:6274, 6287](../../../src/InterpreterCalls.cpp), 4% of
a call with a literal argument) and `m.s.rfind("int", 0)` on every invocant
that reaches Part3 ([MethodCallPart3.cpp:1805](../../../src/MethodCallPart3.cpp)).

Fix, per site: test the cheap condition first, and replace the set with a
switch on length and first byte, a flag on the AST node, or a bit on the
interned name.

### S7. `.chop`, `.comb`, `.flip` rebuild the string a code point at a time

`.chop` decodes the whole string to code points, builds the table of
grapheme starts, and re-encodes every kept code point with `r += cpToUtf8(…)`
([MethodCallTail.cpp:1695-1706](../../../src/MethodCallTail.cpp)): 473
instructions per byte to drop one character, so a loop that chops a 96 KB
string to nothing took 80 seconds. `.comb` builds each character as its own string from a decoded copy (667
instructions a byte;
[MethodCallPart3.cpp:7716-7725](../../../src/MethodCallPart3.cpp)), `.flip`
158.

Fix: an ASCII lane first (a string known to be ASCII is chopped with
`substr`), then a byte-offset lane for the rest: find the last grapheme
boundary from the end. Partly known as TEXT-PLAN T2; `.chop` and the cliff
are new.

### S8. A string grown by interpolating itself — new

`$s = "$s,$_"` copies the whole string every step (4.7 instructions a byte),
where `$s ~= ",$_"` appends in place. The interpolation lane does not see
that its first piece is its own target. `$rest = $rest.substr($/.to)` is the
same shape for the tail of a string.

Fix: in the assignment lane, when the right side is an interpolation or a
concatenation whose first piece is the target, append. The append plan's
views already make `substr` of a tail cheap for ASCII; the copy here is the
assignment's.

### S9. One non-ASCII letter makes the whole string slow

`.uc` on ASCII costs 4 instructions a byte, and 1,410 once one letter in
sixteen is `é`: the mapping allocates per code point for the whole string
([Builtins.cpp:3135-3190](../../../src/Builtins.cpp)). Building
`'abcdefgh ijklmé ' x N` costs 255 instructions a byte against 0.02.
`.index` on a non-ASCII string builds the grapheme table before it searches.
Known in outline as TEXT-PLAN T7; the measurements are new.

Fix: map ASCII runs in bulk and only the non-ASCII code points one by one;
`x` repeats bytes and multiplies the known grapheme count.

### S10. The required-literal prefilter rescans on every search — new

A pattern with a literal every match must contain is refused quickly when
the literal is absent (`reqLitAbsent`,
[Regex.cpp:285-291, 5043](../../../src/Regex.cpp)). In a `:g` loop the scan
runs again from each start to the end of the string: `.comb(/ "zzz" | "a" /)`
grows 27× for 8× the input.

Fix: remember that the literal is absent from position p on, for the life of
one global loop.

### S11. A pattern anchored with `^` is tried at every start — new

`$s ~~ /^ a \d/` on a string that fails costs 279 instructions per character
of the subject ([Regex.cpp:5052-5098](../../../src/Regex.cpp)); a pattern
that begins with `^` can only match at 0.

Fix: recognize the leading `^` at compile time and make one attempt. The
same for `^^` (line starts only).

### S12. `.` costs 700 instructions per ASCII character

`K::Any` always calls `uniClusterEndUtf8`
([Regex.cpp:4063-4068](../../../src/Regex.cpp)), and the run fast path at
4563 excludes it: `/^ .+ $/` costs 697 a character where `\N+` costs 57.
Open as TEXT-PLAN T3.1.

Fix: when the byte and the next byte are both ASCII, the cluster is one
byte. Add `Any` to the run fast path.

### S13. A chained comparison allocates

`0 <= $i < 10` costs 3,055 instructions and a malloc; `0 <= $i && $i < 10`
costs 1,868 and none. The chain builds a `std::vector<bool>` and scans each
operand's AST for a `*` on every evaluation
([InterpreterCore.cpp:30647-30747](../../../src/InterpreterCore.cpp)), then
copies both operands of each link.

Fix: compute "has a Whatever" once at parse time and keep it on the node.

### S14. `eqv` compares scalars by turning both into strings — new

The default arm of the structural compare is `a.toStr() == b.toStr()`
([Interpreter.cpp:664](../../../src/Interpreter.cpp)): 915 instructions for
an Int pair, 6,764 for a Num pair. `is-deeply` pays it for every leaf.

Fix: typed arms for Int, Num, Str, Bool ahead of the default.

### S15. `.unique` and `.repeated` key by `.WHICH` strings — new

2,587 instructions an element, through a `std::set<std::string>`
([SeqViews.cpp:189-204](../../../src/SeqViews.cpp)). Fix: a hash set keyed
on the value for Int and Str, the WHICH string only for the rest.

### S16. `.subst` with a literal goes through the regex substitution — known in part

`.subst('a', 'b', :g)` costs 5,058 instructions per replacement and 16
mallocs a call: it builds a Match for each occurrence, twice, and discards
them ([MethodCallPart3.cpp:6953-6968](../../../src/MethodCallPart3.cpp),
[InterpreterRegex.cpp:2402-2405, 2466](../../../src/InterpreterRegex.cpp)).
TEXT-PLAN T3.5 covers the double build.

Fix: when both arguments are strings and no adverb but `:g` is given, a
`find`/append loop.

### S17. `.reduce(&[+])` calls the operator as a routine per element — new

80–103 ns an element where `[+]` takes 19 and `.sum` 0.5
([MethodCallTail.cpp:3783-3830](../../../src/MethodCallTail.cpp)). Fix:
recognize a built-in operator object and run the operator's own loop.

### S18. A built-in sub is found by name on every call — new

`abs($i)` costs 1,200 instructions over the loop, about 770 of them name
work ([InterpreterCore.cpp:26867-26946](../../../src/InterpreterCore.cpp)):
a walk of the whole scope chain for `&abs` that misses, eight name compares,
a lookup in `builtins_` by string, `builtinVisible`, the set of S6, and a
`std::function` call.

Fix: cache the resolved built-in on the call node, invalidated by an epoch
that any `&name` definition bumps.

### S19. An import costs 3 ms per distinct routine name it might supply — new

The call checker asks, for each called name it cannot resolve, whether any
imported module might supply it, and re-resolves and re-reads every imported
module to answer
([DeclCheck.cpp:704-726](../../../src/DeclCheck.cpp)). A script that calls
50, 100, 200 distinct subs of a 0.9 MB module takes 180, 329, 624 ms.

Fix: build the set of names per module once per compilation.

### S20. The parser compares strings to recognize keywords and operators

`isOp`/`isIdent` take a `const std::string&`, so each literal at a call site
is made into a string and compared
([Parser.cpp:237-242](../../../src/Parser.cpp); 284 `isOp("…")`, 292
`isIdent("…")`, 1,035 `== "…"` sites). `memcmp`, `strlen` and
`operator==` are 27% of `-c` on a large file, malloc and free 12% more. The
lexer runs two pre-passes over every source
([Lexer.cpp:2332-2426](../../../src/Lexer.cpp), 12%).

Parsing is linear and fast enough (200,000–400,000 lines a second), so this
is a start-up item for large programs and modules, not a run-time one.

Fix, first step: `std::string_view` parameters. The structural step is
token ids (Y1).

### S21. Smaller, read and measured once

- A private method call builds `"!" + name` per call and is never site-cached
  (`method-private` 6,631 against 4,029 for a public one;
  [SiteCache.cpp:105, 139](../../../src/SiteCache.cpp),
  [InterpreterBinding.cpp:9477-9485](../../../src/InterpreterBinding.cpp)).
- Every `~~` sets and restores `$_` by name, 330–450 instructions, whatever
  the right side is
  ([InterpreterCore.cpp:24409-24441](../../../src/InterpreterCore.cpp)).
- A user operator builds `"&infix:<" + name + ">"` and walks the scopes on
  every evaluation
  ([InterpreterCore.cpp:23551-23552](../../../src/InterpreterCore.cpp)).
- `evalAssign` reads a function-local `static thread_local` first
  ([InterpreterCore.cpp:13446-13447](../../../src/InterpreterCore.cpp), 1.7%).
- An interpolated `$var` in a regex is pasted into the source and compiled
  per distinct value; the cache is emptied whole at 512 entries
  ([InterpreterCore.cpp:20736-20746, 20977](../../../src/InterpreterCore.cpp)):
  9,855 instructions for a constant, 24,563 for a varying one.
- A failing grammar parse is matched twice, once more to build the error
  ([GrammarFast.inc:2055, 2089](../../../src/GrammarFast.inc)): 1.88×.
- Whole files are read with `ss << in.rdbuf()` and a module's source three
  times per load
  ([Interpreter.cpp:8943-8967, 9349-9367](../../../src/Interpreter.cpp)); 22%
  of a warm load of a 4.4 MB module. Known, V6 P1.
- `.hyper`/`.race` start a thread even for a single batch: `(^10).hyper.map`
  costs 190,000 instructions against 41,000 serial.
- Num to Str goes through libc under a per-call `uselocale`
  ([Value.cpp:929-964](../../../src/Value.cpp)), about 3,400 instructions.
  `std::to_chars` does it in a few hundred.

---

## 4. Level two: systematic

A finding is systematic when the same habit is at many sites, so fixing the
sites one by one never ends, and a rule or a shared structure is needed.

### Y1. Text is the key at run time

The engine identifies operators, method names, type names, built-in names
and variable names by their text while the program runs. Every simple finding
in S6, S18, S20 and half of S21 is one instance. The count in `src/`: 323
`static const std::set/map<std::string…>` declarations (Parser 66,
InterpreterCore 54, Builtins 28, InterpreterBinding 27, Codegen 26,
MethodCallPart2 24, Lexer 18). `_platform_memcmp` alone is 5–7% of four of
the six workload profiles.

The parts already on a list: operator names as integers (row 19), a class
name's resolution cached on its node (row 23), a table for built-in methods
(row 6). What is missing is the rule and a way to hold it:

- **Rule:** no lookup keyed by text on a path the tree walk can reach per
  evaluation. A name is resolved when the node is built or first run, and
  the answer lives on the node (a slot, a function pointer, a bit).
- **Gate:** a lint over the hot translation units for `.count(` and
  `.find(` on a static string container inside `eval*`, `methodCall*`,
  `bindParams`, `callCallable*`, with an allow-list that may only shrink.
  The same shape as the line budget.

### Y2. The call has two prices, and most signatures pay the high one

A call in the lean lane costs about 3,700 instructions on the walk (Rakudo:
2,068). Outside it, the price is the full `bindParams`
([InterpreterCore.cpp:4996-5018](../../../src/InterpreterCore.cpp)), which
per call copies the positionals, builds a `std::map<std::string, Value>` of
the named arguments and a `std::set<std::string>` of the declared names, and
defines each parameter by name. The lane's whitelist
([PlainMethod.cpp:26-99](../../../src/PlainMethod.cpp),
[CallLanes.h:77-100](../../../src/CallLanes.h)) admits untyped, `int`, `num`,
`Int`, `Num`, `Str` positionals and nothing else:

| signature | instr, walk | Rakudo |
|---|--:|--:|
| `sub f($a)` | 3,756 | 2,068 |
| `sub f(Str $a)` | 4,150 | 1,128 |
| `sub f(P $a)`, a class | 5,369 | 1,135 |
| `sub f(Int:D $a)` | 5,435 | 1,110 |
| `sub f($a is copy)` | 5,693 | 2,945 |
| `sub f(@a)` | 6,040 | 1,613 |
| `sub f($a, $b = 2)` | 7,699 | 2,085 |
| `sub f(*@a)` | 8,817 | 13,755 |
| `method n(:$v)` | 9,094 | 1,188 |
| `sub f(:$a, :$b = 2)` | 10,428 | 2,131 |
| a closure `$c($i)` | 5,081 | 2,187 |

Everything a signature needs is known when it is declared: which names are
named, which have defaults, which slot each binds, which type test applies.
(A method with a return type, `method m(--> Int)`, costs no more on the walk
than one without, 3,735; it is in the §2.2 table because the kernel refuses
it.)
Today the call re-derives it. The fix is one **bind plan per signature**,
built once, that the slow path executes: slots in place of names, a
precomputed named-argument table, moved arguments in place of copied ones.
The lean lane then becomes the plan with nothing in it, and the whitelist
stops being a cliff. Rows 16 and 20 and the previous review's B.7 are the
known edges of this.

The `profile` of `sub-default`: `bindParams` 14.5%, `callCallableRaw` 10.6%.
Of `multi`: `callCallableRaw` 16.4%.

### Y3. A redispatch frame is built for every call that might need one

A multi call that hits its cache still costs a plain call again (+3,620
instructions, one malloc): it fills a `RedispatchCtx` with a copy of the
arguments and three `std::function`s, one of them too large for the small
buffer, in case the candidate calls `nextsame`
([InterpreterCore.cpp:8894-8921](../../../src/InterpreterCore.cpp)). The
method dispatcher already uses a one-pointer record for the same purpose
(10759-10761). An overriding method pays +1,800 for the same reason
(10347-10470). Whether a body contains `nextsame`, `callsame`, `nextwith`,
`callwith`, `samewith` or `lastcall` is visible when it is parsed.

Fix: mark routines that can redispatch; build the frame only for those, or
lazily on the first `next*`. And widen the multi cache: today it refuses a
candidate with a literal parameter (`multi fib(0)`), with `@`/`%`/`&`
parameters, named, optional or slurpy ones, and any call with a named
argument or an argument that is a Bool, Array, Hash, Pair, Code, type
object, Range or enum value
([InterpreterCalls.cpp:5722-5855](../../../src/InterpreterCalls.cpp)).

### Y4. What a class is gets asked by name

Type tests and introspection on a user object take the long way, by class
name through `classes_` and MRO walks that compare names:

| | instr, walk | Rakudo |
|---|--:|--:|
| `$i ~~ Int` | 3,443 | 2,062 |
| `$p ~~ P` | 5,326 | 1,861 |
| `$p.^name` | 5,345 | 1,614 |
| `$p.defined` (a Str: 598 over the loop) | 6,094 | 1,414 |
| `$p.isa(P)` | 7,850 | 3,404 |
| `$p.WHAT === P` | 9,652 | 1,432 |

([InterpreterBinding.cpp:9656-9680](../../../src/InterpreterBinding.cpp),
[InterpreterCore.cpp:6208-6246](../../../src/InterpreterCore.cpp).) The same
indirection makes construction through a custom `new` cost 27,063
instructions against 7,082 for the default: 47% of it is getting to the
user's `new`, 31% getting from `self.bless` to the constructor.

Fix: the type object and the instance carry the `ClassInfo*`; a type test
against a class is a pointer compare plus a memoized MRO bit. For
construction, one plan per class (DISPATCH-PERF-PLAN phase 4's remainder).

### Y5. Built-in methods beyond the entry shortcuts walk the ladder

`$s.chars` costs 598 instructions over the loop and `@a.elems` 636, because
`methodCallEntry` short-cuts them. `@a.end` on an ordinary array costs 3,360
(Rakudo's whole iteration: 1,501; a packed Int array, as `my @a = ^1000`
makes, answers in 356), `$s.contains` 3,628, `$s.substr(1, 2)` 4,140, `%h.keys`
9,464. In the `records` workload the ladder (`methodCall`,
`methodCallInner`, `methodCallPart2`, `methodCallPart3`) is 20% of the time,
in `wordfreq` 14%. This is backlog row 6, the largest known item, and it
stays the largest. What this review adds is the ranking: the string methods
with arguments (`contains`, `starts-with`, `substr`, `index`, `split`) and
the hash readers (`keys`, `values`, `kv`, `pairs`) are where real programs
pay.

### Y6. Every regex evaluation starts from the pattern text and ends in a full Match

A literal match `$s ~~ /wor/` costs 8,079 instructions, of which the engine
is 6%. The rest: the pattern is copied, nine adverbs are scanned for, a
cache key is concatenated and hashed, the subject is copied, a 20-member
hooks record is constructed, the Match is built whole, and `$/` is set,
which destroys the previous Match (21% on its own)
([InterpreterCore.cpp:20748-21467](../../../src/InterpreterCore.cpp)). Three
mallocs per match, 232 for a `.grep(/…/)` over 100 strings.

We still win every regex probe against Rakudo by 3–50×, so this is headroom,
not a loss. It matters where a regex is the inner loop: `.grep`, `.comb`,
`.split`, `.match(:g)` (676 instructions a byte), tokenizers.

Fix: a prepared record on the `RegexLit` node (adverbs decoded, cache key
computed, hook needs known) and a Match that is filled in when something
reads it. A boolean `~~` in an `if` needs a yes or no. Overlaps TEXT-PLAN
T3.4.

### Y7. Code inside a regex is parsed again each time it runs — new

`evalString` has no parse cache
([InterpreterModules.cpp:2759-2880](../../../src/InterpreterModules.cpp)). A
code assertion `<?{ $0 > 5 }>` or a block `{ … }` in a regex is lexed and
parsed at every evaluation: 61,700 instructions for a match with one
assertion against 10,900 without. More than twenty callers, including the
Raku-source Supply combinators. `EVAL "1 + 2"` costs 41,000.

Fix: a cache from (source text, declaring scope shape) to the parsed block,
or better, parse the block once when the regex is compiled and keep the AST
on the regex node.

### Y8. Readers take a snapshot of the container

S3, S4 and the key lists of X6 are the same habit: a method that only reads
first makes a list of everything. The arm in `MethodCallTail.cpp` has
exceptions for `elems`, `end`, and five hash walkers, added one at a time as
each was reported. Fix the default: the arm starts with a borrowed view, and
a method asks for a copy when it has to keep one.

---

## 5. Level three: serious

Each of these is a design that costs every program that touches it, and none
has a local fix.

### X1. An exception costs 667,000 instructions per routine frame it crosses

`die` through d frames of a recursive sub, 20 times: depth 0 costs 44.7 Mi,
1,000 frames 13,388 Mi, 2,000 frames 26,733 Mi. That is 667,000 instructions,
about 35 µs, for each frame. Rakudo pays 2,100. A `try { die }` with no
frames between costs 267,628 (Rakudo 35,907); `fail` handled with `orelse`
349,872.

Backlog row 55 has the cause: libc++abi's personality routine scans a frame's
call-site table linearly, in both unwind phases, and our frames are the
large `eval`/`exec` functions. What is new here is the size at depth, and how
much ordinary code depends on it:

- **`next` and `last` in a block that `.map`, `.grep` or `.first` runs are
  C++ throws.** `NextStmt` is cooperative only when the innermost frame is
  the loop's own
  ([InterpreterCore.cpp:2258-2272](../../../src/InterpreterCore.cpp)); the
  comment there prices a throw at 60 µs. `@a.map({ next if $_ %% 2; $_ })`
  costs 341,000 instructions an element, 79× Rakudo.
- `return` from inside a `.map` block, `last` in `gather`, `fail`, `warn`
  with `CONTROL`, `take` across routine frames.
- Recursive-descent code that signals "no match" with an exception.

Two directions, and they are not alternatives:

1. **Fewer throws.** The drivers of `.map`/`.grep`/`.first`/`for` over a
   Seq set a one-shot flag that says "I accept loop control", as
   `loopPhaserCtl` does for phasers, and `next`/`last` return through the
   normal path. Routine `return` already does this inside `for`.
2. **Cheaper frames.** Row 55's work: keep the landing pads out of the big
   functions (outline the `try` regions into small functions), so the
   personality routine has short tables to scan.

### X2. A blocking `Channel.receive` polls

A receiver in another thread sleeps 2 ms between looks at the queue (20 ms
when the GIL is cooperative)
([MethodCallPart1c.cpp:684-698](../../../src/MethodCallPart1c.cpp)). 300
round trips between two threads take 978 ms against Rakudo's 93, and retire
50 Mi: the time is sleep. `.list` and `.Seq` on a channel do the same
(787-804). The wake primitive exists (`chanWake`/`chanWaitFor`,
[BuiltinsSupply.cpp:26-41](../../../src/BuiltinsSupply.cpp)); `.send` already
calls it, and only `whenever` readers wait on it.

The comment at the site records that a finer poll was tried and was worse
(`S17-channel/stress.t` ran 29–42 s), and that a spin starved the senders.
So the fix is a condition-variable wait that releases the GIL, not a shorter
sleep, and `S17-channel/stress.t` repeated 30 times is its gate.

Beside it: one OS thread per `start` and per `.hyper` call (134,000
instructions and 15 µs a task; the pool exists and only continuations use
it), and one thread per pending timer with 50 ms slices. PARALLEL-PLAN P4
has the pool, deferred.

### X3. The evaluator has a fast lane and a full path, and little between

§2.1 and §2.2 together: the kernels turn a loop of machine integers into 31
instructions an iteration, and everything else pays 1,357 for the same loop
on the walk. A method call is 49 or 4,029. There is no middle tier that a
loop falls to when one construct in it is outside the kernel's vocabulary;
the whole loop goes to the walk. Seven workloads out of seven fell.

This is the previous review's fifth point ("cliffs between seven
evaluators") seen from ordinary programs, and INTERP-SPEED-PLAN (row 1) is
the answer to it: make the walk itself cheap by quickening nodes in place.
What this review adds is a measure of what "the walk itself" must get to:
`base` at 1,357 instructions against Rakudo's 1,764 is fine; a call at 3,756
against 2,068 and a method at 4,029 against 1,471 are not. The targets in
the plan are stated against those numbers.

Known pieces, for reference: `$_` read by name (8–10% of a trivial `for`
iteration; INTERP-SPEED task 7), the callee found by name through the scope
chain on every call (3.4%; B.6), the thread context read through
`_tlv_get_addr` (row 5).

### X4. Output is one system call per `say`

`say` to standard output flushes on every call, deliberately, since issue
#51 (a filter in a pipeline has to be heard while it runs;
[Builtins.cpp:5103-5116](../../../src/Builtins.cpp)). 500,000 lines take
321 ms to a pipe (Rakudo 409) and **685 ms to a file** (Rakudo 403), with
16,000 voluntary context switches. `write` is 38% of the `testfile`
workload. A handle opened by the program costs 34,300 instructions per
`$fh.say` (Rakudo 25,500), because the buffered branch re-copies its pending
buffer on each call (`buf = Value::str(buf.s + s)`,
[Builtins.cpp:5313](../../../src/Builtins.cpp)).

This is TEXT-PLAN T1 (a handle as a struct with a byte buffer). One decision
is the maintainer's: whether standard output to a **regular file** may be
block-buffered again (a pipe and a terminal stay as they are). It would cut
the file case to about a third; the cost is that `tail -f` on a log sees
blocks.

### X5. Grammar parse set-up, and gather

`.parse` has a fixed cost of about 34,000 instructions before the first
character: ten `make_shared` and twenty hook closures per call
([InterpreterRegex.cpp:2745-3445](../../../src/InterpreterRegex.cpp));
malloc and free are 35–40% of a small parse. A grammar applied to 30,000
short lines is still 4× faster than Rakudo, so this is headroom.
GRAMMAR-SPEED-PLAN owns it.

`take` costs 7,800 instructions, 40% of it swapping a 1,432-byte
`ExecContext` twice
([InterpreterOperators.cpp:1524-1663](../../../src/InterpreterOperators.cpp)).
A pointer swap would need the context to live behind a pointer everywhere.

### X6. Hash keys are `std::string`, and key lists are built whole

Every `.keys`, `.kv`, `.pairs` and `for %h` builds the complete list before
the first element is used (`%h.keys.head` is linear in the hash; `for %h.kv`
is row 50), and each key is copied from a `std::string` into a new Str body
(about 300 instructions a key;
[ValueHash.h:164-170](../../../src/ValueHash.h)). A hash that kept its keys
as shared Str bodies would hand them out by reference count. That is a
change of representation, with `ValueHash.h`, the iterators and every
`find(string_view)` caller in its path.

### X7. A user object is larger than Rakudo's

353 bytes for an object with two attributes, 612 with five, against 277 and
431. Each attribute is a 32-byte Value plus a container, and the instance
carries per-object maps. Everything else we store is two to five times
smaller than Rakudo's, so this stands out. OBJECT-SLOTS-PLAN is the place;
the number is new.

---

## 6. Defects found while measuring

### 6.1 A set operator returns `Str` keys past 4,096 elements

```raku
say ((set ^5000) (|) set(5001)).keys.map(*.^name).Bag;
# ours:   Bag(Int(904) Str(4097))
# Rakudo: Bag(Int(5001))
say ((^5000).Set (&) (^5000).Set).keys.map(*.^name).Bag;
# ours:   Bag(Int(2710) Str(2290))
```

`setRep` clears the table that maps identity strings back to values once it
holds more than 4,096 entries
([InterpreterCalls.cpp:4839-4845](../../../src/InterpreterCalls.cpp)), and
the operation in progress then finds no value for the keys it had entered
and falls back to the string. The comment beside it says a stale entry is
never wrong; a missing one is. The exact element count at which it shows
depends on what the thread did before. This is a correctness bug and should
be fixed on its own, ahead of the plan, under FIXING.md: sibling probes for
`(|) (&) (-) (^) (<=) (elem) (cont)` on Set, Bag and Mix at 5,000 elements.

### 6.2 Recursion stops at 100,000 frames

`sub d($n) { $n == 0 ?? 0 !! 1 + d($n - 1) }; d(128_000)` dies with "Too
many levels of recursion" after 3.8 s, 67.8 Gi and 1 GB of RSS. Rakudo runs
`d(1_000_000)` in 2.4 s and 1.07 GB. The limit is a guard, so this is a
decision, not a bug. Nearly all of the 67.8 Gi is the exception unwinding
100,000 frames (X1).

Measured per shape (`stack.zsh`,
[results/stack.tsv](perf-review-2026-12/results/stack.tsv)); the stack is
1 GiB, and the counter is `d > 100000` at `InterpreterCore.cpp:7772`:

| shape | stack a level, walk | rakupp stops between | stopped by | Rakudo |
|---|--:|--:|---|--:|
| sub, one expression | 10,358 B (80 B in a kernel) | 99,000 and 100,000 | the counter | 1,000,000 |
| sub, block body | 11,561 B | 80,000 and 99,000 | the stack | 1,000,000 |
| closure | 12,330 B | 80,000 and 99,000 | the stack | 1,000,000 |
| multi | 16,285 B | 49,000 and 60,000 | the counter, two a level | 1,000,000 |
| method | 22,838 B | 40,000 and 49,000 | the stack | 1,000,000 |

Half of a method level is one function's frame (`methodCallInner`, 11,280
bytes; [results/frames.txt](perf-review-2026-12/results/frames.txt)).

**Decided 2026-12-12: the target is a million levels.** Task 3.8 of
[BOTTLENECK-PLAN.md](../plans/BOTTLENECK-PLAN.md).

---

## 7. Checked, and not a problem

So that nobody measures these again:

- **Start-up**: 2 ms over an empty process. Embedded built-ins load lazily.
- **Parsing**: linear in all twelve constructs tried, 45,000–180,000
  instructions a line.
- **Arrays**: push, pop, shift, index, slices, sort, `.sum`/`.min`/`.max`
  (borrowed). `unshift` is row 31.
- **Hashes**: insert and lookup are flat to a million keys; 81 bytes an
  entry.
- **Strings**: `.chars` is cached; `eq`/`cmp`/`.contains`/`.index`/`.substr`
  run at memory speed on ASCII; `~=` is linear; `.split` 3.3 ns a
  character.
- **Numbers**: small-Rat lane, BigInt with four inline limbs, bigint to and
  from text linear.
- **Regex**: a static pattern is compiled once per thread; backtracking
  shapes tried are linear; the byte-set cache works; `.comb(/re/)` and
  `.split(/re/)` are direct loops.
- **Calls**: `return` inside `for`/`with` in a sub is cooperative; a `for`
  body's `next`/`last` statement is too; an `if` block costs about 200
  instructions; inherited and role methods cost no more than own ones.
- **Concurrency**: `await` waits on a condition variable; a channel's
  backlog is linear; `.hyper` per item is cheaper than serial; coroutine
  stacks are pooled; the race detector, profiler and sandbox cost one branch
  when off.
- **`mach_absolute_time` in profiles** is the allocator's own, not a clock
  read by the interpreter.
- **JSON**: `to-json`/`from-json` with JSON::Fast are linear.
- **Files**: `slurp` 65 instructions a byte, `.lines` 5,500 a line, both
  linear.

---

## 8. Findings against the existing lists

| finding | where it already is | what this review adds |
|---|---|---|
| S1 | row 25 is the `m:c` operator | the method form, 45× worse; the cause in `substSelect` |
| S3 | row 36 (`.join`) | `.tail`/`.head`/`.first`; quadratic use |
| S7, S9 | TEXT-PLAN T2, T7 | per-byte figures; the `.chop` and one-letter cliffs |
| S12 | TEXT-PLAN T3.1 | – |
| S16, Y6 | TEXT-PLAN T3.4, T3.5 | the split: engine 6% of a literal match |
| S20 | – | new |
| Y1 | rows 19, 23, 6 | the rule and the count (323) |
| Y2 | rows 16, 20; 2026-11 B.7 | the table by signature; the bind plan |
| Y3 | DISPATCH-PERF-PLAN | the hit costs a call again; the uncacheable list |
| Y5 | row 6 | which methods to do first |
| X1 | row 55 | 667,000 per frame; `next`/`last` in Code blocks |
| X3 | row 1, INTERP-SPEED-PLAN | kernels reach none of seven workloads |
| X4 | TEXT-PLAN T1 | file against pipe; the buffered branch's copy |
| X6 | row 50 | key representation |
| S2, S4, S5, S8, S10, S11, S13–S15, S17–S19, Y4, Y7, Y8, X2, X7 | – | new |

---

## Appendix: re-measuring

[perf-review-2026-12/README.md](perf-review-2026-12/README.md) has the
commands. The short form, from that directory:

```bash
./ops.zsh -r 3 -l interp,walk,cnp,rakudo -o results/ops.tsv
```

```bash
./ops-table.zsh
```

```bash
./scaling.zsh -o results/scaling.tsv
```

```bash
./progs.zsh -l interp,rakudo -o results/cliffs.tsv cliffs/*.raku
```

To see one finding move, name its probe: `./ops.zsh -l walk '^sub-named$'`.
