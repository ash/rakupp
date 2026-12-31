# docs/dev/findings/ — what we ran, and what it found

The record of things measured against something outside this repo: Rakudo as the
oracle, the Roast suite, the module ecosystem, other engines, another language's
runtime. Where [`plans/`](../plans/) says what we intend and
[`experiments/`](../experiments/) says what we tried and sometimes reverted, this
directory says **what we pointed the engine at, and what came back**.

Every entry below names the date or version it is anchored to, because most of
these are snapshots and a snapshot with no date is a claim with no evidence. A
few are living logs, appended to as work continues; those are marked.

The annotated selection in the [dev index](../README.md) covers the divergence
logs and the reviews. This page is the complete list.

## Divergence logs — a corpus run under both engines

- **[BEHIND-THE-DOCS.md](BEHIND-THE-DOCS.md)** *(living; started 2026-09-28,
  Rakudo v2026.08)* — what writing the book *Raku Behind the Docs*
  (raku.online/deep/) found by re-probing every semantics-sheet item as a
  short program: prose in the sheets that Rakudo, or the sheet's own output,
  contradicts; Rakudo behaviours the sheets do not record; and every book
  example on which Raku++ differs from Rakudo, generated into
  [`behind-the-docs/`](behind-the-docs/).
- **[CORPUS-DIFF.md](CORPUS-DIFF.md)** *(living; rounds 1–4, 2026-07-18 →
  2026-07-22)* — byte-for-byte differential of the raku-corpus programs against
  committed Rakudo v2026.06 references, round by round: 1,443 of 1,789 exact
  matches at the first run, 1,532 of 1,812 (84.5%) by round four, with grammar
  and `Match` residue the largest remaining cluster. Data in
  [`corpus-diff/`](corpus-diff/).
- **[PWC-DIVERGENCES.md](PWC-DIVERGENCES.md)** *(living; swept 2026-07-14, round
  two 2026-08-20)* — 10,428 Perl Weekly Challenge solutions under both engines:
  byte-identical output went 2,663 → 4,056 of ~6,800 comparable programs over
  fifteen batches, and six authors hold 51% of the 2,707 remaining mismatches.
  Data in [`pwc/`](pwc/).
- **[COURSE-DIVERGENCES.md](COURSE-DIVERGENCES.md)** *(living; 2026-07-20 on
  rakupp 0.9.0, first swept 2026-07-13)* — 1,778 course.raku.org snippets, 1,698
  byte-identical (95.5%); the real divergences cluster in reactive/async
  (`await` on a Supply, `done` inside `react`, interval timers) and `rule`
  sigspace around `%`. Data in [`course-diff/`](course-diff/).
- **[SPEC-DIVERGENCES.md](SPEC-DIVERGENCES.md)** *(2026-07-20, Rakudo v2026.06)*
  — the 18 disagreements found by dual-verifying 260 examples across 111
  raku.online specification pages; 17 fixed, leaving native typed arrays boxed as
  `Array[int]`.
- **[RAKUDO-ISSUES-2026-11.md](RAKUDO-ISSUES-2026-11.md)** *(2026-11-12,
  Rakudo v2026.09)* — all 3,222 rakudo/rakudo GitHub issues, classified by
  area, kind and relevance to another engine. The code from 2,017 of them was
  run under both engines in a sandbox and 1,084 cases were judged:
  - 8 Raku++ crashes or hangs;
  - 160 issues with a wrong answer, 23 of them one bug (a phaser used as a
    value runs late);
  - 82 strictness gaps and 25 missing features;
  - 144 issues where Raku++ is right and Rakudo still is not;
  - 63 open Rakudo bugs Raku++ shares.

  Fix list, wins list and harness in
  [`rakudo-issues-2026-11/`](rakudo-issues-2026-11/).
- **[ROSETTACODE.md](ROSETTACODE.md)** — 333 RosettaCode Raku tasks under both
  engines: of the 197 comparable ones, 34 match byte-for-byte and 41% run to
  completion, parse errors the largest blocker. Eleven fixes landed.
- **[BUGS.md](BUGS.md)** *(living; from 2026-07-17, appended through 2026-08-09)*
  — article-series snippets cross-checked against Rakudo. Quantified-capture
  arity, Blob range slices and eager junction collapse fixed; non-Latin hash
  names, ideograph numerals shadowing identifiers, `+'+'` returning `0e0` and
  `$?FILE` in modules still open.
- **[BUGS-JS-SHOWCASE.md](BUGS-JS-SHOWCASE.md)** *(2026-07-19)* — fourteen
  divergences from writing the JavaScript/TypeScript interpreter in
  `showcase/js`: the four grammar/lexer bugs and both `CATCH` bugs are fixed;
  five runtime and three `--exe`-only divergences remain open.
- **[BUGS-SQLITE-SHOWCASE.md](BUGS-SQLITE-SHOWCASE.md)** *(2026-08-18)* — ten
  divergences from the NativeCall SQLite client in `showcase/sqlite` — `LEAVE`
  firing at its declaration in methods, `.throw` on any object, `Pointer`
  numification, NULL `char*` — all fixed and every workaround retired.
- **[TRIAGE.md](TRIAGE.md)** *(living; 2026-07-11, 07-12, 08-20, 08-31, 09-01, 09-07)* —
  behavioural gaps hit while writing real programs *outside* the harness: array
  assignment aliasing, `next` inside `.map`, `return` in `CATCH`, native `--exe`
  multi-method dispatch, role-body lexicals shared across composers, what the
  `END` phaser fix reaches and what it leaves to `--target=js`, each with a
  minimal repro.

## Ecosystem campaigns

- **[ECOSWEEP-2026-08.md](ECOSWEEP-2026-08.md)** *(living; 2026-08-23 →
  2026-08-30)* — every REA distribution put through `rakupp test` across six
  sittings: 624 of 2,524 green at the first pass, 746 of 2,526 after the fix
  campaigns, with 18 reproducible regressions and 383 distributions still
  dependency-blocked. Data in [`ecosweep/`](ecosweep/).
- **[rakuast/README.md](rakuast/README.md)** *(2026-09-11, Rakudo 2026.08)* — the
  RakuAST tree-oracle baseline over raku-corpus: 1,858 of 1,870 programs
  tree, 162,992 nodes, 213 classes; the 12 that do not, and the harness traps.
- **[FRESH100-2026-08-20.md](FRESH100-2026-08-20.md)** *(2026-08-20)* — the 100
  newest REA distributions under `rakupp test`: 16 pass, 49 are blocked by a
  dependency before their own suite runs, five parse gaps proved ours against
  Rakudo — and our own installer is the top blocker. Data in
  [`fresh100/`](fresh100/).

## Roast and the specification

- **[laws/](laws/README.md)** *(2026-12-20, Rakudo v2026.11)* — what
  [RakuLaws](https://github.com/ash/RakuLaws), Roast restated as 12,993 laws over
  generated values, found: 708 entries for Raku++, 218 for Rakudo and 125 for both,
  each with a short program and which answer is right. Nothing in it is fixed yet.
- **[ROAST-GAPS.md](ROAST-GAPS.md)** *(living; from 2026-07-11)* — every failing
  Roast file bucketed into six blocker classes (parser clusters, missing types
  and runtime subsystems, Unicode data, semantic bugs, S17 timing), with a
  suggested attack order.
- **[CONFORMANCE.md](CONFORMANCE.md)** *(historical, not maintained)* — all ten
  `FEATURES.md` sections walked against docs.raku.org, fixing every safely
  fixable divergence — `.raku` round-trips, `^^`, `~~ Callable`,
  `when`/`proceed`/`succeed`, `CATCH` in closures — and lifting Roast
  fully-passing from 224 to 249 with no regressions.
- **[ROAST-SNAPSHOTS.md](ROAST-SNAPSHOTS.md)** *(2026-08-21 → 2026-09-21)* — the
  dated per-sitting notes ROAST.md carried while the suite was being worked
  through, moved out at v5.0.0.

## Knowledge sheets — Rakudo's sources read at the release tag

- **[semantics/](semantics/README.md)** *(started 2026-09-17, Rakudo tag
  2026.08)* — behaviour that neither docs.raku.org nor Roast states, extracted
  from Rakudo's setting one type at a time as executable probes with the
  oracle's output recorded verbatim, for a later session to implement without
  the source open. The rule: features and semantics, never internals. Sheets so far:
  [Supply.md](semantics/Supply.md) — 69 items, 38 neither fully documented
  nor fully Roast-asserted, three Rakudo bugs flagged so that nobody copies
  them; IMPLEMENTED 2026-09-18 (rakupp differs on 7, four of them on purpose;
  Roast S17-supply went 27 → 55 of 58 files); [Nil-Any.md](semantics/Nil-Any.md) —
  Nil and Any as a one-element list, 50 items, 16 undeclared, rakupp
  differs on 43; [Str.md](semantics/Str.md) — Str, Stringy,
  the string half of Cool and the allomorphs, 66 items, 12 undeclared,
  rakupp differs on 60, ten Rakudo bugs flagged (three of them hangs);
  [List-Array.md](semantics/List-Array.md) — List, Array, Seq and Slip, 36
  items, 4 undeclared, rakupp differs on 29; [Hash-Map-Pair.md](semantics/Hash-Map-Pair.md)
  — Hash, Map and Pair, 20 items, 2 undeclared, rakupp differs on 16;
  [IO.md](semantics/IO.md) — IO::Path, IO::Handle, IO::Spec::Unix,
  IO::Special, IO::Pipe and IO::CatHandle, 26 items, 7 undeclared, rakupp
  differs on 24, one quirk (slurp throws where the docs say fail);
  [Range.md](semantics/Range.md) — Range and its operators, 33 items, 12
  undeclared, rakupp differs on 29, two Rakudo bugs flagged (`reverse` of a
  non-integral range, `first(:end, :kv)`); [Int-Num-Rat.md](semantics/Int-Num-Rat.md)
  — Int, Num, Rat, FatRat and the Real/Numeric roles, 28 items, 3 undeclared,
  rakupp differs on 26, six Rakudo bugs flagged (`7 mod 2.5`, a negative base
  to a negative power, `[lcm] ()`, `1 +< -64`, `narrow` losing the value,
  `polymod` with a non-Int divisor);
  [Sequence.md](semantics/Sequence.md) — the `...` operator, 29 items, 13
  undeclared, rakupp differs on 28, two Rakudo bugs flagged (a `none`
  endpoint taken for infinity, chained `^...^` keeping its end);
  [Promise.md](semantics/Promise.md) — Promise, await, start, sleep, Lock,
  Lock::Async, Lock::Soft and Semaphore, 36 items, 12 undeclared, rakupp
  differs on 36, four Rakudo bugs flagged (a dying `:synchronous` then, a Nil
  in a Channel hanging `await`, `sleep-timer NaN`, 32-bit Semaphore permits);
  [Date-Time.md](semantics/Date-Time.md) — Instant, Duration, Date and
  DateTime, 33 items, 4 undeclared, rakupp differs on 31, four Rakudo bugs
  flagged (Date ranges compared by Str, a date-only DateTime string throwing
  X::AdHoc, `.Str` rounding to second 60, `cmp` on DateTimes by Str);
  [Proc-Async.md](semantics/Proc-Async.md) — Proc, Proc::Async, `run` and
  `shell`, 37 items, 9 undeclared, rakupp differs on 36, two Rakudo bugs
  flagged (a pre-spawn `.exitcode` of 1 that freezes the status, `IO::Pipe.read`
  ignoring its count);
  [Code-Introspection.md](semantics/Code-Introspection.md) — Code, Block,
  Routine, Signature, Parameter, Attribute and WhateverCode, 37 items, 24
  undeclared, rakupp differs on 37, eight Rakudo bugs flagged (`.multi`
  answering 0, method signatures printing a double colon, `.prec` failing its
  own return check, `.raku` spellings that do not re-parse, hand-built
  Signatures that cannot bind, `Parameter.new` name handling, a null `.file`
  on a WhateverCode, ForeignCode gist);
  [Exception-Backtrace.md](semantics/Exception-Backtrace.md) — Exception,
  Backtrace, Failure and the control-exception protocol, 36 items, 15
  undeclared, rakupp differs on 35, three Rakudo bugs flagged (a rethrown
  CX::Return replacing the value, a bare `succeed` yielding an engine null,
  LEAVE running before NEXT in a loop);
  [Set-Bag-Mix.md](semantics/Set-Bag-Mix.md) — Set, Bag, Mix, their hash
  forms and the set operators, 44 items, 17 undeclared, rakupp differs on 44,
  four Rakudo bugs flagged (`.Bag` truncating the source Mix, an uninitialised
  `is Set` variable, set operators hanging on a Junction, a Hash intersection
  ignoring false values); [Blob-Buf.md](semantics/Blob-Buf.md) — Blob, Buf,
  the typed buffers and the encodings, 37 items, 21 undeclared, rakupp differs
  on 37, nine Rakudo bugs flagged (`.bytes` of native-Int blobs, `allocate`
  with an empty pattern hanging, `splice` past the end, signed `~&` and `~|`,
  two endless recursions, `read-bits` and `write-ubits` off by bits);
  [Grammar-Match.md](semantics/Grammar-Match.md) — Grammar, Match and
  Regex as objects, 41 items, 23 undeclared, rakupp differs on 39, five Rakudo
  bugs flagged (`.actions` answering NQPMu, a type-object topic warning instead
  of False, `:nth` with `:x`, `:x(Nil)`, `.substr` with a regex);
  [Compiler-Side.md](semantics/Compiler-Side.md) — the precedence table, the
  quote constructs and sink context, 34 items, 8 undeclared, rakupp differs on
  32, one Rakudo bug flagged (a brace-delimited `qx` running a nested brace
  group as its own command).

## Reviews — before and after a release

- **[REVIEW-1.0.md](REVIEW-1.0.md)** *(2026-07-12, updated 07-13)* — eight finder
  angles over the uncommitted native-codegen batch plus six module reviews before
  tagging v1.0: eleven codegen bugs, two kill-proof zombie mechanisms, silent
  wrong answers, and the subtest Pair-form no-op that had inflated the 418-file
  Roast baseline.
- **[REVIEW-2.0.md](REVIEW-2.0.md)** *(2026-08-06)* — nine parallel fresh-eyes
  passes over the ~57k-line hand-written `src/`, landing five gated batches.
  Copy-then-diverge was the dominant defect class; Roast rose from 194,980/589
  files to 197,060/593 with zero down-movers.
- **[REVIEW-3.5.md](REVIEW-3.5.md)** *(2026-08-19)* — a profile-first pass: an
  ASCII `uc` fast path cut a dispatch benchmark 28%, and the clone detector
  surfaced sigilless-name shadowing, `m:g` answering `Nil` instead of an empty
  `List`, and issue #22's junction autothreading.
- **[REVIEW-3.7.md](REVIEW-3.7.md)** *(2026-08-27, at v3.7.0+37)* — the red
  perf-guard turned out to be a stale baseline rather than a regression; the
  clone sweep found fifteen drifted clusters, worst of them compiled `[op]`
  reduce disagreeing with the interpreter, fixed in three same-day batches.
- **[REVIEW-PARALLEL-2026-10.md](REVIEW-PARALLEL-2026-10.md)** *(2026-10-21, at
  5.4.1-160)* — the week of parallel speed sessions read against each other:
  two filters built for one job on one afternoon, two copies of the Num lane,
  a closure-shared kernel calling the wrong closure's routine, the plain-sub
  lane missing the routine's own `$_`, and the BIND-POS alias behind most of
  BinaryHeap's gap; fifteen fixes, and a ledger of open items ranked by
  what a user sees. Three of them (O2–O4: text read from outside not NFC,
  five places counting codepoints for characters, `uc`/`chars` as subs
  skipping dispatch) were fixed the same day, and so was O23, what fixing
  them turned up (a handle's `.getc` counting codepoints, socket text not
  NFC, `Buf.uc` answering, three position edges), and O35, what fixing that
  turned up (a `:bin` handle reading text, INET `.recv($n)` counting bytes,
  the out-of-range Failure of `.index` and its kin).
- **[TOOLS-3.23.md](TOOLS-3.23.md)** *(2026-08-29, opening v3.23.0)* — every
  gate, benchmark and measuring tool this project runs, reviewed before the
  re-baseline: twenty-five defects fixed, including binaries picked by bare PATH
  lookup and hand-written lists that nothing compares against, and gate 7 shown
  to have no red path at all.
- **[LOCAL-FIXES-2026-11-27.md](LOCAL-FIXES-2026-11-27.md)** *(2026-11-27,
  5.11.0-49, Rakudo 2026.09)* — an audit of the habit of fixing the reported
  case and not its class. Siblings of the 60 most recent issue fixes: 34 of 40
  examined are local, most often missing another spelling of the same
  operation. A user declaration reusing a built-in type's name: 272 of 820
  probes diverge, because a type is its name. About 90 shortcuts with
  hand-written guards and no shared predicate: 22 divergences. Five structural
  causes; the plan is [`plans/GENERALISE-PLAN.md`](../plans/GENERALISE-PLAN.md).
  Data in [`local-fixes-2026-11-27/`](local-fixes-2026-11-27/).
- **[rule-ledger-pilot-2026-11-29/](rule-ledger-pilot-2026-11-29/README.md)**
  *(2026-11-29, 5.11.0-78, Rakudo 2026.11)* — can the rules of Raku this engine
  holds be written down? A pilot on the cheapest source, the header comments of
  the regression tests and sibling families: 1,782 headers gave 4,022 language
  rules, one sentence each, 3,527 of them in a test file Rakudo passes as
  written. Rakudo does not pass 178 of the 1,719 regression files; 105 of those
  drive rakupp itself and 73 are a list to triage. The sentences were extracted
  by a model and are not reviewed; a rule points at a whole test file, not a
  probe of its own. Published as
  [raku.online/spec/cases](https://raku.online/spec/cases/).

## Release-gate post-mortems

- **[OPEN-3.21.md](OPEN-3.21.md)** *(v3.21.0 sitting, 2026-08-29)* — seven
  findings: `flat` over a bound array shipped wrong RIPEMD digests, plus six gate
  defects — corrupted status lines, no archived baseline, a 1,253-process fork
  bomb, an unexplained perf-baseline move.
- **[GATES-3.22.md](GATES-3.22.md)** *(v3.22.0)* — each of those fixed and
  measured: a bound `@` parameter keeps a `List`, the Roast harness stops
  splicing child output into its status lines, and the moved perf baseline
  survives four more eliminations uncaused.
- **[OPEN-5.3.md](OPEN-5.3.md)** *(v5.3.0 sitting, 2026-10-08/09)* — what the
  release ships broken or degraded: interpreted calls 5–10% slower than v5.2.1,
  the deliberate Rakudo-compatible refusals that break three Raku Koans, three
  battery dists broken since v5.0.1, and the Raku.js and embedding gaps still
  open after the crash fix.

## Performance investigations

- **[STRING-SCAN-QUADRATICS.md](STRING-SCAN-QUADRATICS.md)** *(2026-08-09, at
  v3.0.1)* — seven per-character string operations rescanned the whole string on
  every call, making `JSON::Fast`'s parse quadratic in both the ASCII and
  non-ASCII lanes; caching the verdicts on the immutable `StrBody` left only the
  AST-walk gap to Rakudo.
- **[HASHFILL-AND-BIGINT.md](HASHFILL-AND-BIGINT.md)** *(2026-08-21 and
  2026-09-01)* — the two times an outside comparison said we were slower and did
  not say where: `hashfill` against perl, `bigint` against mutsu. What each
  turned out to be, why the competitor's own answer was the wrong answer both
  times, and the thing they had in common — a large share of both gaps was
  copying rather than computing.
- **[BENCHMARKS-HISTORY.md](BENCHMARKS-HISTORY.md)** *(2026-07 → 2026-09-20)* —
  BENCHMARKS.md as it stood before the v5.0.0 sitting: every dated re-snapshot,
  the campaigns behind each kernel's movement, and the Rosetta and machine
  corrections.
- **[DISPATCH-PROBES.md](DISPATCH-PROBES.md)** *(2026-09-29, at
  5.0.1-14-geb48f46c)* — where a tree-walker's time goes beyond the operations
  themselves. A ladder of five walkers on real `Value`s prices quickening,
  closure compilation, borrowed results and superinstructions. A profile of the
  engine found ~19% in thread-local-storage reads and ~11% in per-iteration
  block entry/exit. The second became `Block::entryWork`: −10 to −11% on loop
  kernels, with Roast, the corpus and the module battery unchanged.
- **[PYTHON-BINDING-PERF-2026-10-03.md](PYTHON-BINDING-PERF-2026-10-03.md)**
  *(2026-10-03, at v5.2.0)* — the Python binding's grammar benchmark on the
  library the PyPI wheel installs: parse from Python costs what it costs in
  `rakupp` (0.9×), eager tree conversion 1.5×. Lazy field-by-field access got
  a quarter to a half slower than with the 4.0.1 library while the engine-side walk
  did not, so the extra time is in crossing the C interface. Cause open.
- **[FORTRAN-LESSONS-2026-10-15.md](FORTRAN-LESSONS-2026-10-15.md)**
  *(2026-10-15, at 5.4.1-77-g0d779b9b)* — what makes Fortran fast, read from
  gfortran's, Flang's and LFortran's sources, set against Raku++ on the same
  numeric kernels. Fortran's speed comes from facts the language gives the
  compiler: fixed types, trip counts fixed at entry, contiguous arrays, no
  aliasing. Raku has most of them. The largest measured gaps are places where
  Raku++ does not use them:
  - `my num`/`my int` make `--exe -O` 90× slower than untyped variables (done
    in d0ba733b);
  - `-> int $i` keeps a loop out of `--cnp` (20×; done in 07775af3);
  - `@m[$i;$j]` keeps a matmul out of `--cnp` (630× C);
  - `.max` over a `num` array unpacks it (30–60×).

  Eight borrowings, ranked; loop versioning and one-block shaped arrays are
  the two larger ones.
- **[FLOAT-HEAVY-ISSUES-2026-10-22.md](FLOAT-HEAVY-ISSUES-2026-10-22.md)**
  *(2026-10-15 at 5.4.1-78-g52df8573, re-checked 2026-10-22 at 5.5.0,
  re-measured 2026-10-23 at 5.5.0-8-g15a27449)* — 23 issues from one
  float-heavy benchmark program, interpreted and under `--exe -O`, each with a
  minimal repro.
  - The same computation in Fortran runs 177× CPython, in Go 122×, and in
    Rust, C++ and TypeScript ~55×.
  - Raku++ `--exe` went from 2.5× to 3.2× with 5.5.0's `Num` fast path, and
    to 3.5× on 5.5.0-8.
  - The fix branch closed issues 9, 11 and 16–20. Issue 1 turned out
    misreported: Rakudo's `.Rat(0)` is not exact either.
  - Each fixed construct got 2–5× cheaper, but the whole program gained only
    1.06× compiled (1.24× for its native-typed copy). No function holds more
    than 4.3% of the profile, and array reads and loops did not move.
  - Open: issue 21 (an array-element lane), bundling over a list literal, a
    native array or `CATCH`, module-sub calls, `.pop`/`.splice` dispatched by
    name (22), and a native-typed program still 1.3× its untyped twin (23).
- **[FORTRAN-GAP-2026-10-24.md](FORTRAN-GAP-2026-10-24.md)** *(2026-10-24, at
  5.5.0-59-g64313848)* — why the float-heavy program stays 51× behind
  Fortran compiled, and what would close it.
  - About 3× of the gap is the program's layout. Rust, with the same layout,
    is 16× faster than Raku++.
  - libm is 0.3% of the compiled profile and bigints 0%; the rest is boxes.
    That answers NUM-UNBOX-PLAN's "other 12%".
  - Three kernels written the Fortran way (natives, fixed tables) run
    1.1–1.6× slower under `--exe -O` than untyped, and 5–11× slower with
    native arrays, which bundle the program.
  - Two defects:
    - in a bundled program, `-O` drops a routine that updates a file-scope
      variable;
    - `try` around a returned Failure answers differently compiled.
  - The lever beyond the plan: a routine declared all-native compiles to a
    plain C++ function with no bail. Native semantics are machine semantics,
    so such a routine may also write to file-scope native tables.
- **[PERF-REVIEW-2026-11-02.md](PERF-REVIEW-2026-11-02.md)** *(2026-11-02, at
  5.5.0-346-gfe9237a8)* — an independent review: what run-time work keeps
  Raku++ from Fortran, and which of it Raku's rules do not require. Kernels
  and instruments in [`perf-review-2026-11/`](perf-review-2026-11/).
  - Fortran-shaped native code under `--exe -O` is already 1.0–9× C. Raku as
    usually written is 25–900×.
  - The gap is five kinds of work:
    - names resolved at run time: a 1,800-literal method ladder, attributes
      in a hash, callees found by a scope-chain walk;
    - a twenty-step call protocol;
    - native declarations checked rather than used;
    - a boxed perimeter around native code;
    - cliffs between seven evaluators.
  - Rakudo lowers non-dynamic lexicals away (`LoweredAwayLexical`), which
    licenses frames without an `Env`.
  - Two defects: a written `num` compiles to an `int` lane (49× on a float
    loop), and a compiled `$obj.attr` is slower than an interpreted one.
- **[JSC-VALUES-2026-11-07.md](JSC-VALUES-2026-11-07.md)** *(2026-11-07, at
  5.6.3-46-gf402eeb2, against Bun 1.4.4 / WebKit d6375c72)* — how Bun runs
  untyped JavaScript near C, read from JavaScriptCore's sources and graph
  dumps, on the review's kernels ported to JS and timed under each JSC tier.
  Kernels and scripts in [`jsc-values-2026-11/`](jsc-values-2026-11/).
  - The NaN-boxed value is not the reason. JSC's interpreter uses it and is
    2–9× slower than Raku++'s on scalar loops and calls. The speed is the
    FTL's unboxed int32, int52 and double code, with its checks at function
    entry or hoisted out of the loop.
  - On scalar loops and recursion Raku++ already matches or beats Bun.
    `intloop` (integers past 2³¹) runs 11× faster under `--exe -O`, because
    JS falls back to doubles and `fmod`.
  - The gap is arrays (36–48× compiled) and objects (150–280×). JSC's arrays
    record their element kind and its objects their layout in their own
    headers, so one check at entry licenses the fast loop. An
    ahead-of-time compiler can use that without profiling.
- **[FORTRAN-PACKING-2026-11-07.md](FORTRAN-PACKING-2026-11-07.md)**
  *(2026-11-07, at 5.6.3-66 with self-packing arrays, against a native
  gfortran 16.2)* — the FORTRAN-LESSONS array kernels (sum, dot, axpy over
  ten million doubles, a 200×200 matmul) in Fortran, C, untyped Raku and
  native-typed Raku. Sources and `run.sh` in
  [`fortran-packing-2026-11/`](fortran-packing-2026-11/).
  - Compiled, untyped Raku runs sum and dot at gfortran's speed, matmul at
    3.3× its loop and axpy at 5.4×; boxed, it took 23–136×.
  - gfortran's `matmul` intrinsic is 18× Raku's loop.
  - The store undo log now copies the arrays at 1/16 of their size: compiled
    axpy 26.4 → 13.8 ms.
- **[V5-TO-V6-2026-12-31.md](V5-TO-V6-2026-12-31.md)** *(2026-12-31, on 0a948e82)*
  — 96 programs on v5.0.0, v5.13.0 and v6.0.0, taking turns. By set, v6 is 8 to 36
  times faster than v5.0.0 and 1.3 to 5.7 than v5.13.0; six kernels are 6 to 18%
  slower than in v5.13.0.
- **[NUMERIC-PARALLEL-BASELINE-2026-12-30.md](NUMERIC-PARALLEL-BASELINE-2026-12-30.md)**
  *(2026-12-30, on 5.13.0-97)* — 53 whole-array forms over ten million numbers,
  against C and Rakudo, with the memory and the unpacked arrays of each: the
  baseline of NUMERIC-PARALLEL-PLAN.
  - A native array that was unpacked once never gets a kernel again: `.sum` 6
    ms, 147 after a `.head`.
  - The same loop is 13 to 23 times slower on workers than on one thread.
- **[VALUE-POOL-INDEX-2026-11-10.md](VALUE-POOL-INDEX-2026-11-10.md)**
  *(2026-11-10, on the 32-byte `Value`)* — would it pay to keep every `Value`
  in one pre-allocated pool and have variables and elements hold a 32-bit
  index? A C++ probe of the representation
  ([tools/value-pool-probe.cpp](../../../tools/value-pool-probe.cpp)), not an
  engine change. Not pursued.
  - A pooled value is 40 bytes where an inline one is 32, and once the pool
    has aged an array builds 2.5× slower and reads 4–6× slower.
  - The whole win is a small Int held in the index itself (4 bytes an
    element, half the build time), and that part does not need the pool.
    It points at packed arrays.

## One-off bug reports

- **[BUG-SPAWNCAPTURE-HANG.md](BUG-SPAWNCAPTURE-HANG.md)** *(2026-08-18)* — two
  rakugrid generator hangs where the parent parked in a syscall inside
  `spawnCapture` after the child had exited and its zombie went unreaped;
  `SIGCONT`/`SIGCHLD` freed it, which points at a lost wakeup. Still
  unreproduced from a small script.

## Sub-series

- **[engines/](engines/README.md)** — nine implementations of dynamic languages
  read against this codebase, one findings doc each: Perl 5, PHP 7, CPython,
  Ruby, MoarVM, Rakudo, Lua/LuaJIT, JavaScriptCore and V8's front end. Each pairs
  an engine's primary sources with the measured state of our own structures and
  ranks what transfers. It has [its own index](engines/README.md), which also
  records which findings were already ours before the corresponding engine was
  read.

## Data directories

Raw output for the logs above, kept so a claim can be re-checked rather than
taken on trust: [`corpus-diff/`](corpus-diff/), [`course-diff/`](course-diff/),
[`ecosweep/`](ecosweep/), [`fresh100/`](fresh100/),
[`local-fixes-2026-11-27/`](local-fixes-2026-11-27/), [`pwc/`](pwc/),
[`rule-ledger-pilot-2026-11-29/`](rule-ledger-pilot-2026-11-29/).
