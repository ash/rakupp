# Plan: grammar speed via a real workload — the pure-Raku JSON grammar

**Status: closed 2026-11-01.** The campaign ran for one day, 2026-08-13: the
workload, batch 1 and the findings below. Its open targets went to
[TEXT-PLAN.md](TEXT-PLAN.md) T5, "Grammars at 10 MB/s", written 2026-10-15:
lazy captures (target 2 below), scan-only tokens (part of target 3), and the
cost of `|` over subrules (the engine target under "Grammar-shape
experiments"). Target 1, the cost of an interpreted method call, belongs to
[INTERP-SPEED-PLAN.md](INTERP-SPEED-PLAN.md) and
[SPEED-BACKLOG.md](SPEED-BACKLOG.md) row 16. This file stays the record of
the workload, the corpus, the gates and the findings.

Re-measured at the close, 2026-11-01, on an Apple M4 (rakupp
5.5.0-342-gdcdf14ba, Rakudo 2026.09), with the corpus generated at
`--scale=2` as for the baseline. Best of 5, ms per parse; `canon` output is
byte-identical between the engines on all four files:

| file | rakupp | Rakudo | ratio | baseline ratio |
|---|---:|---:|---:|---:|
| api.json | 227 | 410 | 1.81× | 1.61× |
| deep.json | 342 | 453 | 1.32× | 1.50× |
| strings.json | 137 | 298 | 2.18× | 2.20× |
| numbers.json | 119 | 191 | 1.61× | 1.52× |

The baseline ran on the M3, so compare the ratios, not the milliseconds.
strings.json generates at 241 KB now, against the 243 KB given below. The
action layer is still the larger part: `--raw` parses api.json in 105 ms and
deep.json in 138 ms, so the actions take 54% and 60% of a parse, as in
batch 1.

*Started 2026-08-13 (user-set).* Method, set by the user: (1) write
a brand-new full-scale JSON parser as a pure Raku grammar — not the native
codec, not a port; (2) profile it on mid/high-difficulty documents; (3) make
the most of the speed, fixing BOTH the engine and the grammar, each finding
gated the standard way. The grammar is the workload we optimize against, and
every divergence or slowness it exposes is campaign material. This replaces
the abstract "compile grammars" question (measured and discarded the same
day — see REPRESENTATION-PLAN.md batch 3 for the surviving teardown work).

## The workload

[tools/bench/grammar-json/jg.raku](../../../tools/bench/grammar-json/jg.raku):
full RFC 8259 — every escape, `\uXXXX` with surrogate pairs, strict numbers
(no leading zeros/plus), unescaped control characters rejected — written
idiomatically (proto tokens for `value` dispatch, actions building real Raku
values: Hash/Array/Str/Int/Rat/Num/Bool). Deliberately NOT micro-tuned; it
must stay the shape a Raku programmer would write. 38-case self-test
(`jg.raku check`), canonical serializer for byte-exact cross-engine
comparison (`jg.raku canon FILE`), best-of-N timing (`jg.raku parse FILE N`).

Corpus: [gen-corpus.raku](../../../tools/bench/grammar-json/gen-corpus.raku),
deterministic (byte-identical on regeneration), four profiles — api.json
(203 KB realistic nested records), deep.json (161 KB, 48-deep
object/array chains), strings.json (243 KB escape-heavy incl. surrogate
emoji), numbers.json (146 KB int/decimal/exponent mix). All four validate
against the native codec, and `canon` output is **byte-identical between
rakupp and Rakudo on all four** — the correctness gate for every batch.

## Baseline — 2026-08-13, build-arm64 (post REPRESENTATION batch 3), Rakudo 2026.07

best-of-5 ms per parse:

| file | rakupp | Rakudo | ratio |
|---|---:|---:|---:|
| api.json (203 KB) | 323 | 520 | 1.61× |
| deep.json (161 KB) | 413 | 621 | 1.50× |
| strings.json (243 KB) | 214 | 470 | 2.20× |
| numbers.json (146 KB) | 187 | 285 | 1.52× |

~0.6 MB/s absolute. The native codec parses these same files in single-digit
ms — the gap IS the campaign.

## First profile (api.json, sample 8 s, main thread 6798 samples)

- **~44%** — the ParseNode→Match conversion walk WITH the action methods
  firing inside it: `invokeMethod` → `exec` per matched rule, `make`/`made`
  plumbing, Hash/Array construction in user code.
- **~38%** — matching (`GrammarMatcher::parse` → the matchNode CPS engine).
- ~18% — harness (outer sub call, assignment, timing) and misc.
- Memo teardown ~0 on the main thread — batch 3's reaper carries it.

So on a REAL grammar with actions, the top bucket is not the matcher: it is
Match-object construction plus per-action interpreter dispatch.

## Findings ledger (each = a fix candidate, gate per batch loop)

1. **`Rat.base(10)` unimplemented** (rakupp dies, Rakudo fine) — found by
   the canonical serializer's first run; worked around in jg.raku
   (`rat-dec`). Engine fix candidate.
2. **Quadratic positional string ops on non-ASCII strings — FIXED
   2026-08-13** (STRING-SCAN-QUADRATICS.md §7 has the full story): one
   `é` anywhere made every positional op re-decode the whole string per
   call. Fix = two byte-offset tables (per codepoint / per grapheme)
   cached on StrBody, CAS-installed once; seven nqp ops + method substr
   converted, indexing semantics preserved by construction. Micro-probe
   4041 → 22 ms; JSON::Fast api.json **52,820 → 335 ms** (158×),
   strings.json 9,355 → 425. Gates: clustering-content oracle probes
   byte-identical to Rakudo, suite 442/442, Roast **197,565** (day's
   best; S15 100% of run assertions, movers = known flappers), canon
   identical. perf-guard: no pre/post separation in interleave; the
   day-long machine noise wants one quiet-window confirmation.
3. **`--exe`: a class-scoped `my` used from a method fails to compile —
   FIXED 2026-08-13.** Codegen dropped class-BODY statements entirely, so
   the method referenced an undeclared C++ identifier. Now such a `my` is
   hoisted into the same globals table top-level `my` uses, with the
   body's initialisers run at class-registration time; C++ scoping then
   gives the Raku answer for anything a method declares or binds itself
   (a local or parameter of the same name shadows it). The one thing that
   table cannot express is TWO live bindings of one name — a class-body
   `my $n` beside a top-level `my $n`, or the same name in two class
   bodies — which would collapse into one global and let the later
   initialiser silently win inside the method. That case is now REFUSED
   (CodegenError → AOT bundling: slower binary, never a wrong answer),
   verified by a probe where the fallback binary matches Rakudo exactly.
   jg.raku's `%esc` is back inside its action class, and compiles natively.
4. **`--exe`: `now` returned 0 and `time` was unrecognized — FIXED
   2026-08-13.** Both fell through to "unknown bareword is a type object",
   so `now.Num` was 0 and every timing/timeout/timestamp in a compiled
   program silently read zero. Root cause was DUPLICATION: the bareword
   constants existed only in the interpreter's NameTerm eval, never in
   `rtNameTerm` (the codegen entry). Now one shared `nameTermConstant()`
   serves both, which also fixed `i` (the imaginary unit) in compiled
   code. Regression: `t/fixtures/native-terms.raku` + three checks in
   t/run.raku that diff interpreted against compiled output.
   Still open (pre-existing, unrelated to the fix): a user's own
   `sub now {…}` never wins in the INTERPRETER, and wins everywhere in
   `--exe` (sub hoisting), where Rakudo switches at the declaration
   point. Also, class-body statements other than `my` declarations
   (nested classes, `use`, lexical regexes) are still dropped by `--exe`.
5. **JSON::Native's C extension parsed quadratically above ~1 MB — FIXED
   2026-08-13** (in ~/raku-modules/JSON-Native, not this repo). Found while
   reconciling a user's fez.json timing against the built-in codec's: two
   "native" backends, 46× apart on one file. `jstring` sized its decode
   buffer to *the rest of the document*, and the callers malloc'd and freed
   a fresh one **per string** — so a document with K strings did K
   allocations of O(N) bytes, and the profile was `free_medium`/`madvise`,
   not parsing. Now one buffer per parse on the parser state, grown
   geometrically and bounded by the string actually being read (an object's
   key is copied out before its value recurses, since that reuses the same
   bytes). Per-doubling went ×1.9/×5.3/×9.1/×4.9 → a flat **×2, 65-70 MB/s
   at every rung**; fez.json **3,316 → 68 ms (48×)**, now faster than the
   built-in codec. Gates: module t/ green on both engines (35 + 122), the
   9.6 MB and 18.4 MB documents round-trip byte-identical to the built-in
   codec, and 7 targeted edge documents (buffer reuse across nesting,
   300-byte keys, empty and escape-heavy strings, surrogate pairs) match.
   The module's docs benchmarked ONE size, which is exactly what hid this;
   its README now carries the size ladder.

## The four-way picture (api.json, 203 KB — who parses JSON fastest where)

| parser | rakupp | Rakudo |
|---|---:|---:|
| jg.raku grammar (this campaign) | 323 ms | 520 ms |
| JSON::Fast (hand-written pure Raku) | **335 ms** (was 52,820 before finding #2) | 44 ms |
| native codec (`from-json` builtin) | ~2 ms | — |

The grammar path is rakupp's BEST pure-Raku option today because the
matcher runs in C++; hot hand-written scanner code is where the
interpreter gap bites. Under Rakudo the relation inverts: MoarVM's JIT
makes the hand-written scanner 7.6× faster than the grammar. Both gaps
are campaign material. See the 18 MB section above for the same table at
90× the size, where the grammar's lead over JSON::Fast opens to 2×.

## Batch 1 — action-path quick wins + the decomposition that redirects the campaign (2026-08-13)

Three contained fixes (Interpreter.cpp grammarParse, Regex.h/.cpp onRule):
a per-parse **action-method cache** (build() resolved the method through the
class chain — with guillemet string surgery — twice per node, every node);
the per-node `getenv("RAKUPP_DEBUG_MAKE")` became a static (profiled at
~1.5%); the completion log's ParseNode is now **moved** end-to-end instead
of deep-copied twice per action-bearing completion. Interleaved A/B under
identical load: **only −1-2%** — these were real but small.

The measurement that matters came from the new `--raw` harness switch
(parse WITHOUT the actions object; the Match tree still builds):

| file | full parse | raw parse | action layer share |
|---|---:|---:|---:|
| api.json | 319 ms | 143 ms | **55%** |
| deep.json | 435 ms | 175 ms | **60%** |

So the split is ~55-60% action layer (per-rule `invokeMethod`: Env
creation, `($/)` binding, dispatch, cooperative-return plumbing — PLUS the
interpreted action bodies), ~25% matcher, ~15-20% Match-tree build. At
~35k action calls per api.json parse that is ~5 µs per action call.
**The campaign's next battle is the per-call cost of an interpreted
method invocation** — REPRESENTATION-PLAN phase 3 territory (Env
~103 ns/call is only the floor; binding + dispatch + return handling is
the rest), measured here at grammar scale.

## The 18 MB real-world test — the zef/REA index (2026-08-13)

`~/.zef/store/rea/rea.json` (17.55 MB, one top-level array of 14,884 dist
objects; not committable — regenerate/refresh via zef). Single-rep,
`/usr/bin/time -l`:

The four-way, re-measured 2026-08-13 after the string-index fix
(finding #2), 1 rep, `/usr/bin/time -l`:

| parser | rakupp | peak RSS | Rakudo | peak RSS |
|---|---:|---:|---:|---:|
| jg.raku grammar | **16.2 s** | 6.2 GB | 25.9 s | 1.9 GB |
| JSON::Fast | 32.6 s | 0.72 GB | **2.05 s** | 0.50 GB |
| native codec | **0.21 s** | 0.33 GB | — | — |

(Grammar `--raw`, no actions: 7.6 s / 5.6 GB. Earlier full-parse figure
14.8 s was pre-string-fix; the 16.2 s here is a different day-state, not
a regression — see the perf note in finding #2.)

What it says:

1. **The quadratic is gone at scale, on real data.** The file holds 3,638
   non-ASCII bytes scattered through 18 MB, so the whole-document string
   is non-ASCII and every positional op used to re-decode all of it.
   JSON::Fast/rakupp scaled **97× for 90× more input** (335 ms on
   api.json → 32.6 s here) — linear, the shape the fix was for. The
   pre-fix binary on the same file **did not finish in 240 s** (killed,
   no output), against 32.6 s after: this document was not parseable by
   that path in practice, and the quadratic extrapolation from the
   203 KB measurement puts it in the days.
2. **The grammar is rakupp's best pure-Raku path, and the lead grows with
   size**: a tie at 203 KB (323 vs 335 ms), a **2× win** at 18 MB (16.2
   vs 32.6 s) — the matcher is C++, so it scales where an interpreted
   scanner loop does not. Under Rakudo the relation stays inverted
   (JIT'd scanner 12.6× faster than its grammar).
3. **Memory is our standing weakness**: 6.2 GB for the grammar path,
   3.2× Rakudo, ~350× the input. Rakudo's Match carries orig+from/to; we
   copy a substring per node into a ~344-byte Value. Lazy Match
   materialization (target 2) is a MEMORY fix as much as a speed fix.
   Note JSON::Fast/rakupp needs only 0.72 GB for the same result data —
   the 5.5 GB delta is Match trees, not user data.
4. Robustness holds: the ~15k-element CPS continuation chain survives on
   the big stack, and canonical output is **md5-identical to Rakudo's**
   at this scale.
5. The native codec is **77× faster than the grammar** and 158× faster
   than JSON::Fast-on-rakupp — the ceiling both pure-Raku paths are
   measured against.

## `--exe` and grammar-shape experiments (2026-08-13)

**Compiled (`--exe`) is ~20% faster, for free.** Per-parse cost by the
slope method (reps=6 minus reps=1, cancels startup — needed because the
harness cannot self-time in a binary, see finding #4):

| | api.json per parse | 18 MB wall | 18 MB peak RSS |
|---|---:|---:|---:|
| interpreted | 380-384 ms | 18.4 s | 6.17 GB |
| `--exe` | **288-318 ms** | **14.9 s** | **5.37 GB** |

Compilation takes 1.8 s and yields a 7.9 MB binary. The win is the
action bodies running as C++ instead of AST-walking; the matcher was
already C++, which is why it is 20% and not 2×.

**Grammar-shape experiments** (scratchpad `jgvar.raku`: three parsers,
same input, canon-compared — all "same"):

| variant | api | strings | numbers | deep |
|---|---:|---:|---:|---:|
| A baseline (proto dispatch, string sub-rules) | 307 | 231 | 179 | 381 |
| B string folded into one token, decoded in the action | **272** | 256 | 189 | 394 |
| C = B but plain `\|` alternation instead of the proto | 322 | 338 | 252 | 464 |

Two rules for writing fast grammars on rakupp fall out, both the
opposite of what one might guess:

1. **Keep protos.** Replacing proto dispatch with a plain `|`
   alternation over subrules cost **18-46%** everywhere. Cause is
   measured, not guessed: for the `|` alternation the NFA ranker runs
   (RANKDUMP confirms it is NOT falling back to the probe) and costs
   **+19% vs `RAKUPP_LTM=0`** on that shape, while for proto dispatch
   NFA and probe are within noise (±3%) — the union NFA is cached on
   `GrammarRuleMeta` and its scan is short, whereas the Alt path rescans
   long subrule-expanded prefixes at every position. **Engine target:
   make Alt-over-subrules as cheap as proto dispatch** — most real
   grammars use `|`, so this is worth more than it looks here.
2. **Do not move matcher work into action code.** Folding the string
   sub-rules into one token wins 11% only where strings are
   escape-free (api.json, where the action's `unless .contains('\\')`
   fast path skips everything) and LOSES 6-32% wherever the action must
   actually scan (strings.json escape-heavy). The C++ matcher is
   cheaper than interpreted scanning; keep work in the grammar.

Net: the baseline grammar is already close to its best idiomatic shape.
Grammar-side tuning is worth ~10% and is workload-dependent; the engine
targets below are worth multiples.

## Target list, in measured order (updated after batch 1)

1. **Per-call cost of an interpreted method invocation** (the 55-60%):
   profile ONE action call end-to-end (methodCall → bind → execBlock →
   return) at grammar scale; candidates: Env pooling for fixed `($/)`
   signatures, skipping the multi/trait machinery for plain methods,
   cooperative-return fast path. Gate on perf-guard's subcall kernel too —
   this path is shared with all method calls.
2. **Lazy Match materialization** (most of the raw parse's non-matcher
   half): actions mostly read `$<child>.made` and `~$/` — the full Match
   Value tree (with an `input.substr` COPY per node, O(text × depth) on
   containers) is built even when nothing reads it. Rakudo stores
   orig+from/to and computes .Str on demand; we eagerly copy.
3. **The matcher's ~25%**: memo construction interleaved with matching
   (grammar-split.raku decomposition applies), NFA-vs-probe balance
   (+18/+12/−4% at 100/400/1600 records — amortizes on large docs).
4. **Grammar-side tuning LAST**, and only idiomatic changes (e.g. `<.ws>`
   discipline, ratchet correctness) — the workload must stay honest.

## The compiled matcher, behind `RAKUPP_GRAMMAR_FAST` (2026-12-05)

A second matcher, `src/GrammarFast.inc`, for the grammars that need no
interpreter while they match. Off by default when it landed; **the default
since 2026-12-10** ([below](#the-default-2026-12-10)).

    (nothing), or =1           take every parse it can; the rest go to parse()
    RAKUPP_GRAMMAR_FAST=0      parse() alone, for bisecting
    RAKUPP_GRAMMAR_FAST=check  run both on every parse, compare, keep parse()'s answer
    RAKUPP_GRAMMAR_FAST_TRACE=1  one line a parse on stderr: taken, or why not, and the time

**What it is.** Each rule body (the `Regex::Node` tree the engine already
has) is lowered once per parse to a small tree and matched in direct style:
a node that can answer one way only returns where it ended, and a
continuation is threaded only through the nodes that can answer more than
once — an alternation with something after it, `%%`, a quantifier that gives
back. No per-rule `MState`, no packrat memo, no `FnRef` per atom. A class is
a 128-bit table, and an alternation or a proto whose branches cannot start
with the same byte is decided by that byte, without the LTM automaton.

**The contract is "parse()'s answer, or none".** It fills the same
`ParseNode` tree, so Match building and everything after it is untouched.
Actions are not run while it matches: each firing is logged, in completion
order, and `grammarParse` replays the log through `hooks.onRule` — the
grammars it takes run no code while matching, so nothing can tell "during"
from "right after". A completion that is fired and then left behind (its
branch failed, it sat in a lookahead) is remembered, as the packrat memo
remembers it, so it is not completed and fired a second time. Whatever is
outside the subset throws a decline, at lowering time or mid-match; nothing
has run by then, and `parse()` starts from the beginning. A text that does
not match declines too: `parse()` then fires what a failed parse fires and
notes the highwater for the diagnosis.

Its semantics are `matchNode`'s, not Raku's. Where the two differ — an
alternation inside a `token` is re-entered when what follows it fails — it
does what `matchNode` does. Leaves it does not decide itself (`:i`, `:m`,
anchors, a class with codepoints, any character that is not one ASCII byte)
are handed to `matchNode`, node by node.

**Taken:** `token` and `rule`; literals, classes, `.`, anchors, boundaries;
`? * + **` with `%` and `%%`, possessive or giving back (`!`, and the
quantifier a rule's space follows); `|` (ranked by the same automaton) and
`||`; `[ ]`, `$<x>=[ ]`; `<name>`, `<.name>`, `<a=name>`, `<a=.name>`,
built-in rules, `<ws>`, `<sym>`, protos; lookaheads.

**Declined:** code of any kind (`{ }`, `<?{ }>`, `:my`, `$var`), (at first:
`regex` rules and positional captures `( )` — taken since, see below),
subrule arguments and parameters, dynamic
variables, lookbehind, frugal quantifiers, `&`, `<( )>`, grammar methods, a
`find_method` metaclass, `RAKUPP_LTM=0`, an alternation or proto the LTM
automaton does not cover.

**Checked.** `check` mode compares the two trees node for node (names,
spans, named spans, child maps, list names, alias marks) and the two firing
logs. Zero mismatches on: `jg.raku check` and `canon` of the four corpus
files (160,000 firings); `t/fixtures/grammar-fast-probe.raku` (18 rules, 80
texts, three actions classes, 477 lines); every file under `t/`, `examples/`
and `showcase/` that declares a grammar or loads a module (some 480 files,
of which 106 run a grammar and 66 have at least one parse taken); the 63
Roast files that use grammars (693 parses taken). Output with the flag on is
the same in all of them. `t/regression/grammar-fast.raku` keeps the probe.

Why the others declined, by file: code in a rule 18, positional capture 17,
a `regex` rule 11, subrule arguments 10, dynamic variables 10.

**Measured** (`--scale=2` corpus, best of 5, a busy machine — the ratios
hold, the milliseconds wander by a third):

| file | | matcher | raw parse | with actions |
|---|---|---:|---:|---:|
| api.json | parse() | 313 | 355 | 899 |
| | compiled | 30 | 78 | 361 |
| deep.json | parse() | 401 | 366 | 1023 |
| | compiled | 35 | 91 | 652 |
| strings.json | parse() | 415 | 485 | 710 |
| | compiled | 52 | 92 | 268 |
| numbers.json | parse() | 232 | 246 | 520 |
| | compiled | 12 | 18 | 236 |

The first version, which asked the automaton at every alternation as
`parse()` does, took 170 ms where `parse()` took 260: the matcher was never
the cost, `LtmNfa::rank` was (1,170 of 2,700 samples). The byte dispatch is
what the table shows.

**What it leaves.** With the flag on the profile is malloc, `Match`
building and the action calls — targets 1 and 2 above, now alone. And a
parse of a short text is not faster at all (20,000 lines of 20 bytes: 60 µs
a parse either way): every parse builds a `GrammarMatcher`, compiles every
rule's `Regex` and the automata again. Next, in this order:

1. Keep the lowered grammar across parses (per grammar class, dropped when a
   rule is redeclared) — the short-text cost.
2. Build `Match` values lazily from the tree, or from a capture tape instead
   of `ParseNode`s — the raw parse's remaining three quarters.
3. Positional captures, then `regex` rules: the two commonest reasons a
   plain grammar is declined. (Done, below.)
4. `--exe`: emit the lowered tree as C++ instead of walking it.
5. Flip the default once `check` is silent over the module ecosystem run,
   keeping `RAKUPP_GRAMMAR_FAST=0` for bisecting. (Flipped 2026-12-10 with
   that run still owed, below.)

Known difference, on purpose: `matchNode` gives up a rule body after
8,000,000 + 16 × bytes steps; this matcher counts no steps, so a text that
ran `parse()` into that limit matches here.

### Kept across parses, and a Match built when it is read (2026-12-05)

Steps 1 and 2 of the list above, both only under `RAKUPP_GRAMMAR_FAST`.

**The grammar's image.** A parse used to compile every rule's `Regex`, the
automata and the lowered tree, and throw them away. Now `grammarParse` prints
the grammar (every rule's name, kind, pattern, parameters and literals) and
keeps, per thread, the last eight images under that print: the rule cache,
the rule metas and the lowered tree with its dispatch tables
(`GrammarMatcher::adoptImage` / `stashImage`, end of `src/GrammarFast.inc`).
An image is adopted only if the print is the same text and every rule still
answers `hasAction` / `hasMethod` as it did and every proto automaton is
`stillValid`; otherwise it is dropped and the parse compiles as before. A
parse that throws stashes nothing.

**A lazy Match.** A parse with no actions and no `{ make }` does nothing at
a node but file its captures, so the result is ONE Match that keeps the tree
and the subject; `matchForce` (`src/InterpreterRegex.cpp`) files one level of
captures the first time `pos` or `named` is asked for, the children being
lazy in turn. `MatchData` has the flag (`pending`), and the seven places that
hand out `pos` / `named` (`Value::arr`, `hash`, `arrS`, `hashS`, `setArr`,
`setHash`, `mdW`) force first. The filing code is the one `build()` runs,
moved into `fillMatchLevel`, so there is one copy. A level is filled under a
mutex, the flag is atomic: several threads may read one unread Match.
`stampMatchGrammar` stops at a pending Match, which hands its grammar to its
captures when it files them. With actions nothing changes: every node an
action sees is built when the action fires, as before.

What it costs: a Match kept from a parse keeps that parse's tree alive (the
subject it kept already), until it has been read.

**Checked.** `t/fixtures/grammar-lazy-probe.raku` reads a Match 32 ways
(keys, `.caps`, `.chunks`, `.raku`, a child kept after its parent, `make` on
an unread Match, `$/`, eight threads on one Match) — the same 78 lines flag
off and on, and `t/regression/grammar-fast.raku` runs it. The three-way
differential again, now through the image and the lazy Match: 276 files
(those under `t/`, `examples/`, `showcase/` that run a grammar or load a
module, and the 63 Roast grammar files), 948 parses taken in 84 of them, no
`MISMATCH`, output the same but for one line that prints a timing.

**Measured** (same corpus, best of 5, ms; "old" is the flag off):

| file | raw parse, old | raw, flag on | with actions, old | actions, flag on |
|---|---:|---:|---:|---:|
| api.json | 322 | 28 | 624 | 280 |
| deep.json | 302 | 28 | 797 | 413 |
| strings.json | 367 | 46 | 511 | 196 |
| numbers.json | 176 | 10 | 392 | 176 |

A raw parse is now the matcher's time and nothing else. Read in full
afterwards (a walk over all 91,859 nodes of api.json in Raku) it is 397 ms
against 687: the filing is paid at the read instead, and not twice. 20,000
parses of a 20-byte line: 563 → 189 ms raw, 1043 → 655 ms with actions.

**What is left** is the action path: of api.json's 280 ms the matcher is
some 30, the rest is building the Match each action receives and calling the
action method. Steps 3 to 5 above stand.

Known difference, on purpose: a left-recursive rule ends in X::Recursion
from the compiled matcher directly (after firing what `parse()` would have
fired), instead of running the guarded descent a second time.

### Positional captures and `regex` rules (2026-12-05)

Step 3 of the list: the two commonest reasons a plain grammar was declined.

**Positional captures.** A `( )` goes on the capture stack the named ones
use, as an entry that carries its flat slot instead of a name
(`GrammarFast::Ent::ci`). Cutting the stack back is then the whole undo, where
`matchNode` saves and restores `st.caps` and `st.capReps`; a frame's `$0 $1 …`
and the occurrences of a quantified capture are read off its entries when it
completes (`freeze`), the last one standing having the slot. A capture with
captures of its own (`( (a) <w> )`, `$<x>=( … )`) takes the entries pushed
since it was entered out of the enclosing frame and hangs them off itself
(`pushGroup`); in the continuation-passing path it puts them back if what
follows fails. matchNode's quirks come along because the same slots are read
at the same moments — `( $<in>=[x+] (y)? )+` shows the first round's `y` in
the second round on both.

**`regex` rules.** A call from a regex threads the caller's continuation
into the callee (`callRegex`, matchSubMeta's non-ratchet path): the callee's
frame is copied into this completion's node and set aside while the caller
goes on, and comes back if the caller says no; the action fires at every
completion, with no memo. A call written under `:ratchet` (`Node::noBack`, so
any call in a `token` or `rule`) takes the callee's first answer, as
`matchSubCommitted` does. A `regex` entry rule needed nothing: the entry
body always ran with the end of the text as its continuation.

Still declined here: a quantifier in a `regex` over something with more than
one answer (an alternation, a call to another `regex`), and a proto with a
`regex` candidate.

**Checked.** Two more probes under `t/regression/grammar-fast.raku`:
`grammar-fast-captures.raku` (20 capture shapes, 180 parses taken) and
`grammar-fast-regex.raku` (25 rules, 140 taken), flag off / on / check. Check
mode caught the committed call on the first run — `token t { [ <any> ',' ]+ }`
with `regex any { .* }` fails in `parse()`. The 276-file differential: no
`MISMATCH`; 92 files now have a parse taken (84 before). The reasons left, by
file: code in a rule 27, dynamic variables 14, subrule arguments 12, a
variable in a rule 6, frugal quantifier 5, rule parameters 5, a giving-back
quantifier over an alternation 5, a grammar method 4.

### Code in a rule (2026-12-05)

`{ … }` blocks, `<?{ … }>` and `<!{ … }>` are taken, through the hooks
`matchNode` calls (`runCursor`, `assertPassCursor` and their fallbacks), with
the frame's captures read off the stack as the cursor they expect. Three
things had to change, because a block is the program's own code: it runs once,
where `parse()` runs it, and cannot be taken back.

1. **No decline after the first block.** A grammar whose text has a `{` is
   lowered whole before the match (`prepareTop`): every rule the entry rule
   can reach, every alternation's automaton and dispatch table, every proto.
   Anything declined there declines the parse before it starts; a Code node
   is lowered only then, and runs only in a parse so prepared. A text that
   does not match after a block has run is reported as the failed parse it
   is (`fastParse` answers true with end -1) and `parse()` is not run; the
   failure highwater (`noteFail`) is kept in such a parse for the diagnosis.
2. **Order.** Actions are still logged, but the log is fired before each
   block (`flushFires`), so what blocks and actions push interleaves as it
   does in `parse()`, and `<?{ $<x>.made … }>` finds the value made.
3. **How often.** `matchSubMeta` memoises every ratchet rule at (rule, pos),
   failures too, so a body with a block runs once per position. Rules that
   can reach code (`FRule::effects`, a fixpoint over the prepared grammar)
   get that full memo here (`memoFull`); the others keep the light one. An
   alternation or proto with such a branch is not decided by the first byte
   alone — the automaton is asked, as `parse()` asks it — since a branch
   entered by mistake could not be forgotten.

The code runs in the scope its rule was written in (`homes_`, pushed around
the hook call). An exception from the program's code is the parse's.

Declined at first, and taken since (next section): code inside a lookahead,
`:my` and dynamic variables, `** { }`, variables and backreferences in the
pattern. Check mode cannot run a program twice, so it declines code, and this
part is checked by output alone.

**Checked.** `t/fixtures/grammar-fast-code.raku` (22 rules; blocks,
assertions, `make`, a counter, a log shared with the actions class; 144
lines the same flag off and on, 76 parses taken). The differential now
compares stdout, stderr and the exit code without tracing — tracing had been
hiding a real difference behind child-process noise, a block in a role's
token run outside the role's scope. 276 files: 274 the same in all three, the
other two print a timing and run no grammar. 103 files have a parse taken
(92 before), 24,663 parses (910 before; some 23,800 of them are two
regression tests that parse a short text in a loop — one of those,
`lookbehind-one-char-window.raku`, runs in 0.70 s against 1.24).

The reasons left, by file: dynamic variables 14, subrule arguments 12, a
variable in a rule 6, an unsupported node 6, frugal quantifier 5, rule
parameters 5, a giving-back quantifier over an alternation 5, code in a
lookahead or an unprepared grammar 4, a grammar method 4.

### Dynamic variables, arguments, variables in the pattern (2026-12-06)

All of it is the program's code in the sense of the section above: taken only
in a prepared parse, and `prepareTop` now runs for a grammar whose text has a
`{` or a `$`, or any rule with parameters.

**`:my` and `$*x`.** A rule whose text touches a dynamic variable is not
memoised, here as in `matchSubMeta` (`NameMeta::dynDep`). A `:my` rule
(`scoped`) saves the interpreter's scope before its body and restores it
after (`saveState` / `restoreState`), counting `dynScopeDepth_`; while that
is non-zero every node recorded, and every firing logged, carries the
dynamics live then (`captureDyn`), taken before the restore on the ratchet
path. One place differs from `parse()` by construction: an inlined
one-character rule fires on the spot there, inside the open scope, and here
its firing is logged — so the logged firing takes the snapshot with it.

**Arguments and parameters.** `<name(args)>`, and any call of a rule with
parameters, goes through `callArgs`: the argument values are folded into the
memo key (`evalArg`), `GrammarMatcher::compiledFor` hands back the body
compiled for those values — the same cache `parse()` uses, `multi`
candidates on literal values included — and that body is lowered when first
met (`ruleForRe`, kept in `State::byRe`) and matched like any rule's.
`scope_` and `homes_` get a frame per rule body, as `matchSubMeta` keeps
them, so code and arguments see the right parameters; a `regex` callee's
frame is off while its caller's continuation runs. Since a body for new
values is lowered mid-match, `prepareTop` lowers a stand-in first
(`trialBody`: every `$param` a literal `x`, and every `multi` candidate):
what would be declined is declined before the parse starts.

**In the pattern.** `$<name>` and `$0` backreferences are read off the frame.
Any other variable (`$param` where the text substitution does not reach,
`$*x`, a `:my` variable) asks the interpreter for its text (`hooks.str`).
`** { … }` asks for its bounds when the quantifier is entered
(`hooks.range`). Code in a lookahead runs in the lookahead's own frame, as
`matchNode` gives it a fresh state there.

**Checked.** `grammar-fast-dynamic.raku` (16 rules, 72 lines) and
`grammar-fast-args.raku` (33 rules, 144 lines) under
`t/regression/grammar-fast.raku`: the same output flag off and on, and every
parse of the second is taken. The differential: 273 of 276 files the same in
stdout, stderr and exit code; the other three print a timing or a memory
size and run no grammar. It found the inlined-rule case above
(`t/regression/grammar-action-my-dynamic.raku`). 115 files have a parse
taken (103 before).

The reasons left, by file: an unsupported node 6 (not broken down), an
alternation the LTM automaton does not cover 6, a giving-back quantifier over
an alternation 6, frugal quantifier 5, a grammar method 4, an interpolated
subrule 3, code in a grammar that could not be prepared whole 3.

### Alternations ranked by probing, quantifiers that give back, frugal ones (2026-12-06)

**An alternation the automaton does not cover.** Where `LtmNfa` reports a
model gap (`<:Lu>`, a class with a property, `&`, a lexical call with
arguments…) `matchNode` does not rank by declarative prefix: it matches each
branch once for where it ends, firing nothing, sorts longest first (ties in
the order written) and then commits in that order. `probeOrder` is that
probe: each branch through `mk` with a continuation that takes the first
answer, then `forget` — captures and logged actions both go.

What `parse()` keeps from a probe is its memo, and two things follow from it
that had to be mirrored exactly:

- *Cost.* A nest of such alternations (a parenthesised term in an expression
  grammar) is measured once, not once per level. While `probeDepth > 0` a
  ratchet rule's end at a place goes into `probeMemo` and answers from there;
  60 levels of parentheses parse in 1 ms.
- *What fires.* A rule a probe measured answers from the memo when it is
  called for real: a failure fails again without running, and a match fires
  its OWN action only. What completed inside it fired nothing under the probe
  and is fired when the node is built, in the build's order (by name), not in
  completion order. So a real call of a rule in `probeMemo` runs the body for
  its captures and then drops what the body logged (`dropFires`). Without
  that the actions ran in a different order than under `parse()`.

A probe measures without running the program, and `parse()` has rules of its
own for a block, an assertion on `.made` and a method under one. None of that
is mirrored: `prepareTop` refuses a grammar where code is reachable from such
an alternation (`State::gaps`, checked after the effects fixpoint), and one
inside a rule with parameters, whose body the State does not own.

**A quantifier that gives back over an item with more than one answer**
(`[ a | ab ]+ b` in a `regex`, `<p>+` over a `regex p`, a `rule`'s
quantifier before its space) and **a frugal one** (`.*?`, `+?`, `** 1..3?`)
go through `repCps`, `matchNode`'s own recursion: greedy tries one more item
and then what follows, frugal what follows first; an item is asked for its
next answer before the run gets shorter; an empty item ends an unbounded run
and counts in a bounded one. The iterative form stays for a greedy quantifier
over items with one answer. `matchNode` cuts its recursion at 256 iterations
with a loop; `repCps` does not, so a very long run of such a group can reach
the recursion limit where `parse()` does not.

**A bug in what was already committed.** `protoInfoFor` put its entry in the
map before filling it, so a decline part-way (a `regex` candidate) left a
half-made entry that the same parse then used: a crash in
`t/regression/token-commits-to-regex-subrule.raku`, hidden until now because
the frugal quantifier in that grammar declined first. The entry is built
aside and stored when whole.

**Checked.** `grammar-fast-alternation.raku` (22 grammars, 163 lines, with
and without actions) under `t/regression/grammar-fast.raku`: the same output
flag off, on and in check mode, which does cover this step. The differential:
275 of 276 files the same in stdout, stderr and exit code; the other prints a
timing. 121 files have a parse taken (115 before).

The reasons left, by file: an unsupported node 7 (not broken down), a grammar
method 5, code in a grammar that could not be prepared whole 4, an
interpolated subrule 3, an uncovered alternation in a rule with parameters 3,
arguments to a rule without parameters 2.

### `<(` and `)>` (2026-12-06)

"An unsupported regex node" was one thing in all seven files: the two marks
that trim what a rule reports. In `matchNode` they set the frame's
`capFrom` / `capTo`, taken back when the path is backtracked over; the rule
still ends where its body ended, and only the node's span (and so the
action's `$/`, the caller's capture and the top-level Match) is trimmed.

Here a mark is an entry on the capture stack (`FK::Trim`, slot `TRIM_FROM` /
`TRIM_TO`), so leaving a path takes it back with everything else the path
captured, and `freeze` reads the last one standing into the node's
`from` / `to`. The memo and the continuation keep the real end. A rule with
a mark is not answered from the probe memo, whose stand-in node has the
untrimmed span.

**Checked.** `grammar-fast-trim.raku` (14 grammars, 136 lines: marks in a
quantified group, on a branch that fails, in a lookahead, in a `regex`,
across two rules, under a probe-ranked alternation, read by an assertion and
by a backreference) under `t/regression/grammar-fast.raku`: the same output
flag off, on and in check mode, every parse taken. The differential: 275 of
276 files the same; the other prints a timing. 126 files have a parse taken
(121 before).

The reasons left, by file: a grammar method 5, code in a grammar that could
not be prepared whole 4, an interpolated subrule 3, an uncovered alternation
in a rule with parameters 3, arguments to a rule without parameters 2, and
one file each for lookbehind, code under an uncovered alternation, a top
rule with parameters, a proto with a `regex` candidate and a metaclass that
overrides `find_method`. Conjunction (`&`) and the conditional have their
own reason now and no file in the list uses them.

### A method of the grammar called as a subrule (2026-12-06)

`<.panic("…")>`, `<probe>`: a name that is no rule and no proto but an
ordinary method of the grammar. `matchSubMeta` calls it through
`hooks.callMethod` with a cursor as `self`; the Match it hands back is where
the parse goes on, and the cursor's own `self.rule(…)` comes back into the
same parse through `RxCursorCall`.

Here the call is the program's code, as a block is (`FNode::method`,
`callMethod`): the grammar is prepared whole, the actions logged so far fire
first, and every rule that can reach the call is memoised in full. Two
things are particular to it.

- **Every rule is prepared, not only what the entry rule reaches**, since
  the method may call any of them by name (`State::hasMethods`).
- **A grammar with a method and no `{` is not prepared by the first look**
  (`prepareTop` goes by the rule texts). The lazy lowering meets the method,
  sets `State::needPrep` and declines; nothing has run, so `fastParse`
  prepares the grammar and goes again, once per entry rule.

`RxCursorCall` has a `fast` pointer next to `gm` / `st`: with it set,
`callRule` is `GrammarFast::cursorRule` — the rule at the cursor's place for
its first answer, by `callName` or, with arguments or parameters, by
`callArgs` (now callable without an `FNode`) — and its actions fire before
the method goes on, as they have in parse() by then. `callBuiltin` (where
`callsame` in a `method ws` lands) reads the same text.

A method INSIDE a declarative prefix is a gap in the automaton
(`ltmResolve` answers 0), and parse() ranks such an alternation by a probe
with rules of its own for a method met on the way. That stayed declined with
this step, with code under an uncovered alternation (see the next section). A method after the prefix has ended
(after `||` or a `{}`, where the error idiom `[ … || <.panic(…)> ]` has it) is taken.

**Checked.** `grammar-fast-method.raku` (11 grammars, 105 lines: a method
that dies with arguments, one that hands on to a rule — capturing,
non-capturing, aliased —, a zero-width pass and a refusal, a rule with
parameters called from the method, a rule that calls a method in turn, under
`|`, in a quantifier, in a proto's candidate, inherited, after a `regex`
that comes back to it, `callsame` to the built-in `ws`, a dynamic variable,
a method that calls a method, one that answers no Match) under
`t/regression/grammar-fast.raku`: the same output flag off, on and in check
mode, 25 parses taken and none declined. The differential: 274 of 276 files
the same; the two others print a timing and memory sizes, and differ from
run to run with the flag off too. The five files that declined on a method
have 30 parses taken where they had 19.

The reasons left, by file: code in a grammar that could not be prepared
whole 4, an interpolated subrule 3, code or a method under an uncovered
alternation 3, an uncovered alternation in a rule with parameters 3, and one
file each for arguments to a rule without parameters, lookbehind, a top rule
with parameters, a proto with a `regex` candidate and a metaclass that
overrides `find_method`.

### Code and methods under a probe (2026-12-06)

An alternation the automaton does not cover is ranked by matching each
branch once for its end (`probeOrder`). Until now such an alternation with
code anywhere under it kept the whole grammar out. `matchNode` has three
rules for the program's code under a probe, and they are mirrored here.

- **A block written in the very rule whose alternation is being ranked is
  passed over** (`MState::probing`; here `probeHere`, a count kept per rule
  frame). A block in a rule called from a branch runs.
- **A method, and an assertion that reads `.made` or `.ast`, is a stand-in**:
  it passes without running and is counted
  (`GrammarMatcher::probeMethodHits_` / `probeMethodPos_`, the same two
  fields parse() uses). A branch that fails after one still ranks, by where
  it met it; a rule under which one was passed is not memoised on the
  probe's word.
- **Anything else runs** — an assertion, a variable in the pattern, the
  arguments of a call, `** { … }` — and what it did to the interpreter's
  dynamics is taken back when the ranking is done (`saveState` /
  `restoreState`, asked only where code is reachable).

No action fires under a probe. What was logged before it fires ahead of the
first code that runs, and no further (`flushCap`); what completes under the
probe is logged and forgotten with the branch, as before. A rule that can
reach code is memoised in full under the probe as anywhere, with
`FullMemo::fired` false: the first time it is asked for real its own action
fires and its code does not run again, which is `MemoEntry::fired`
(`replayFull`, shared by `callBody` and `callArgs`). What completed inside it
fires when the node is built.

The check in `prepareTop` that kept such grammars out is gone. An uncovered
alternation in a rule with parameters was still declined by this step (see
the next section).

**Checked.** `grammar-fast-probe-code.raku` (10 grammars, 116 lines: a method
in the declarative prefix, a branch that is only a method, a block in the
ranked rule and one below it, an assertion under the probe, one that reads
`.made`, a branch that fails after a method, nested uncovered alternations,
a dynamic variable changed under the probe, a `regex` that gives back across
a method, a proto's candidate) under `t/regression/grammar-fast.raku`: the
same output flag off, on and in check mode, 34 parses taken and none
declined. The differential: 274 of 276 files the same; the two others print
a timing and memory sizes and differ from run to run with the flag off.
`roast/6.c/S05-grammar/methods.t` and
`issue-64-grammar-method-subrule.raku` are taken whole now.

The reasons left, by file: code in a grammar that could not be prepared
whole 3, an interpolated subrule 3, an uncovered alternation in a rule with
parameters 3, and one file each for arguments to a rule without parameters,
lookbehind, a top rule with parameters, a proto with a `regex` candidate and
a metaclass that overrides `find_method`.

### Lookbehind, parameterised rules under a probe, and YAMLish (2026-12-06)

"Code in a grammar that could not be prepared whole" was three files, all
YAMLish, and two reasons one behind the other.

- **An uncovered alternation in a rule with parameters.** It was declined
  because such a body is not owned by the State and could not be checked for
  code afterwards; the last step made that check unnecessary, so the decline
  and `State::gaps` are gone.
- **Lookbehind** (`FK::Look` with `behind`): matchNode's scan. The inner
  pattern's width bounds the window (`Regex::nodeWidth`, cached on the node
  as matchNode caches it, with a state that knows the grammar so a subrule
  has its width); from each place in it, nearest first, the pattern is
  matched in a frame of its own for an answer that ends exactly here (`mk`
  with that continuation, so a quantifier inside gives back to fit).

**A bug of the last step, found by YAMLish.** A rule measured twice at one
place under a probe answered the second time from `probeMemo` with a node
that had only its span — fine while everything a probe captured was thrown
away. But a rule that can reach code is now memoised whole under a probe,
and it kept that empty node: `key` under `map-entry` came back with no
children, and every mapping key was `""`. The probe memo keeps the node now
where one was built (`probeNodes`), and a rule measured where nobody asked
for its node is matched again when somebody does.

**Checked.** `grammar-fast-lookbehind.raku` (10 grammars, 126 lines:
lookbehind over a literal, a class, a subrule, an alternation of two widths,
a multibyte character, a capture, a rule with an action, inside a `regex`
that gives back; an indentation grammar whose parameterised rule has an
uncovered alternation; the kept-node case) under
`t/regression/grammar-fast.raku`: the same output flag off, on and in check
mode, 31 parses taken and none declined. The differential: 275 of 276 files
the same; the other prints a timing. `yamlish-issue-100.raku`,
`grammar-alias-built-once.raku` and `lookbehind-one-char-window.raku` are
taken whole. YAMLish on a 1,800-line document (300 nested entries), best of
three, with the suite running beside it: 454 ms with the flag off, 235 ms
with it on.

The reasons left, by file: an interpolated subrule 3, and one file each for
arguments to a rule without parameters, a top rule with parameters, a proto
with a `regex` candidate and a metaclass that overrides `find_method`.

### Interpolated subrules (2026-12-06)

`<{ code }>`, an `@var` in a rule (which reaches the engine as a
`<{ … }>`), and `<$var>`: a pattern known only when it is called.
`FK::Sub` with `inl`, matched by `callInline`, which is matchInlineSub:

- the block runs through `hooks->dynRule` with the frame's captures (it is
  the program's code: `aboutToRun`), and answers a `Regex` the interpreter
  keeps for its life (`dynRxCache_`);
- that pattern is lowered when first met, per calling rule (`State::inl`),
  and matched by `callRegex` in a frame of its own: it can be asked for
  another answer, an aliased call records the frame as one node, it has no
  action and no memo, and code in it runs as the calling rule's (its home
  and its parameters);
- it may call any rule, so a grammar with one is prepared whole, every rule
  of it, as for a method (`needPrep`, `hasMethods`);
- a pattern with something this matcher does not lower (a conjunction, a
  Perl 5 regex) and nothing of the grammar in it is matched by matchNode in
  a state of its own. One that has both is still an error after code ran.

**Three faults of parse() itself, found by the fixture and by running it
under Rakudo, and fixed in both engines.**

- *An alternation inside a `<{ … }>` pattern failed from the second parse
  on.* The pattern's `Regex` outlives every matcher, and the automaton of
  its `|` was cached on the node, built over the rules of whichever matcher
  met it first — whose rule bodies were gone by the next parse. Such a
  pattern is marked (`Regex::guest_`) and its automata are kept by the
  calling matcher (`GrammarMatcher::guestNfa_`; `State::guestNfa` here, with
  the image).
- *Actions of the rules such a pattern calls fired during a probe.*
  matchInlineSub gave the callee's frame `probing` but not `probeAbove`, so
  under an uncovered alternation `val` in `<key> '=' <{ '<val>' }>` fired
  while the branch was only being measured, ahead of `key`. It is told now;
  and since what the callee matched is in nobody's tree (unless aliased), a
  memo entry could never fire it later, so the rule that made the call is
  not memoised from a probe (`probeMethodHits_`) and is matched again for
  real: `key`, `val`, `pair`, as Rakudo fires them.

- *A `token` gave back into the pattern.* `token TOP { <{ '\d+' }> \d }`
  matched "123": matchInlineSub threaded the caller's continuation through
  the callee whatever the caller was. Written under `:ratchet` (the node's
  `noBack`) the call takes the callee's first answer now, as a call of a
  named rule does and as Rakudo has it; in a `regex` it still gives back.

`t/regression/dynamic-subrule-second-parse.raku` has the three, and passes
on both engines and on Rakudo 2026.11.

**Checked.** `grammar-fast-interp.raku` (10 groups, 62 lines) under
`t/regression/grammar-fast.raku`: the same output flag off, on and in check
mode, 19 parses taken, none declined. The differential: 275 of 276 files the
same, the other printing a timing. 128 files have a compiled parse.

Against Rakudo the fixture differs in two ways that are not this step's:

- `<$var>` in a grammar rule, with `$var` a Regex of the program, does not
  match on either engine (`/ <$var> /` outside a grammar does);
- Rakudo fires the action of a rule that completed in a branch which then
  failed; parse() and this matcher fire it once (the memo).

And one seen on the way, in matchNode and nothing to do with grammars: the
first answer of `[\w+ & a .*]` on "abc!" is "abc!" where Rakudo's is "abc"
(the first term should bound the conjunction).

The reasons left, one file each: arguments to a rule without parameters, a
top rule with parameters, a proto with a `regex` candidate and a metaclass
that overrides `find_method`.

### Three kinds of call (2026-12-06)

Three of those four, each a small extension of what was there.

- **Arguments to a rule that declares no parameters** (`<part(:adverb)>`).
  They are evaluated all the same, and the rule's `%_` holds the named ones
  (`compiledFor` binds it). The call is an `argCall` like any other with
  arguments; a State with one keeps `scope_` / `homes_` in step
  (`usesParams`), which only a rule with parameters used to ask for.
- **An entry rule with parameters** (`.parse(:rule<plain>)` with
  `token plain($p = "ok")`). `run` binds the defaults through `compiledFor`,
  matches the body compiled for them (`ruleForRe`) and gives the entry frame
  what was bound, as parse() does. It is the program's code, so the grammar
  is prepared first.
- **A proto with a `regex` candidate.** The first-answer path needed nothing
  but the decline removed: `callName` already takes a `regex` candidate's
  first answer. A call that can be asked again (`callProtoK`: from a
  `regex`, or as the entry rule) is matchSubMeta's: the first candidate in
  the automaton's order that matches at all is the proto's answer, what
  follows may send the match back into it, and it never moves on to the
  next candidate. A call of such a proto is deterministic only under
  `:ratchet` (`protoBacktracks`).

**Checked.** `grammar-fast-calls.raku` (4 groups, 48 lines) under
`t/regression/grammar-fast.raku`: the same output flag off, on and in check
mode, 15 parses taken, none declined; under Rakudo 2026.11 it differs only
in an action fired for an entry rule whose parse then failed. The
differential: every file with a compiled parse the same (129 of them); the
three that differ print a timing or a memory size and have no grammar
parse.

The one reason left: a metaclass that overrides `find_method`
(`advent2011-day07.t`), where finding the rule is itself the program's code.

### Flag on against flag off (2026-12-06, at 26452c0f)

Best of five, ms, one machine at load 2–3. The `jg` rows are the parse
alone, timed inside the program; the others are the whole process.

| workload | off | on | |
|---|---:|---:|---:|
| jg api.json (203 KB) | 302 | 150 | 2.0× |
| jg deep.json (161 KB) | 350 | 206 | 1.7× |
| jg strings.json (243 KB) | 257 | 99 | 2.6× |
| jg numbers.json (146 KB) | 208 | 92 | 2.3× |
| YAMLish, 1,800 lines (7,203 parses) | 757 | 427 | 1.8× |
| showcase/json on api.json | 346 | 287 | 1.2× |
| showcase/python `--ast`, 13 KB | 291 | 231 | 1.3× |
| showcase/perl `--ast`, 20 KB | 218 | 204 | 1.07× |
| showcase/js `--ast`, 58 KB | 851 | 819 | 1.04× |
| showcase/raku-grammar on js.raku | 474 | 414 | declined |

The same output both ways everywhere. Three things to take from it:

- a grammar of tokens and protos with actions is about twice as fast;
- the JS and Perl grammars are taken whole and gain almost nothing: the JS
  parse is 543 ms of the 819. Sampled (`sample`, 1 ms, on the 58 KB input
  and on one six times as long): 81% of the parse is under `flushFires`,
  the grammar's action methods running in the interpreter (71% under
  `invokeMethod`, spread over frames, array stores, method dispatch and
  the cycle collector, with no one hot spot), and the matcher is the other
  19%. The share is the same at both sizes. So there is nothing for the
  matcher to win here: the cost is the actions' own Raku code;
- the same run grows faster than its input with the flag off and on alike
  (0.82 s at 58 KB, 11 s at 346 KB), half of it outside the parse: the
  interpreter's matter, not the grammar's;
- the largest grammar here, showcase/raku-grammar, is declined: "a proto
  the LTM automaton does not cover", a reason no file of the 276 has.

### A property class and a grammar's own `ws` end the prefix (2026-12-06)

What kept showcase/raku-grammar out was the automaton, not this matcher:
its identifiers are `<[A..Za..z_]> | <:L>`, a Unicode property class was a
model gap, and so every proto and alternation that can reach a name was
ranked by matching each candidate in full. Two changes to `LtmNfa`, both
read off Rakudo 2026.11 and both for parse() as much as for this matcher:

- **`<:L>` ends the prefix** (`accept`, a fair ranking point). Rakudo:
  `<:L> {} <:L>+ | <[a..z]> <[a..z]>` on "abc" is "ab", and with the classes
  exchanged "abc". (A first attempt made it a predicate that goes on
  through the prefix; that is not what Rakudo's automaton does.)
- **A call of `ws` ends the prefix whoever wrote the rule.** It did for the
  built-in one; a grammar's own `token ws { … }` was read into the prefix
  like any rule, and a branch grew by the whitespace after it. Rakudo:
  `'ab' | 'a' <.ws> 'b '` on "ab " is "ab" with `token ws { ' '* }`, and
  "ab " when the same rule has another name.

With true longest-token ranking the showcase grammar itself was wrong in
three places, each a candidate whose prefix is a bare name outranking a
keyword (`while` read as a type name, `default { … }` as a routine
declaration, a list operator's name as a bare name). An empty `{}` now ends
the prefix of `statement:sym<expr>`, of `term:sym<name>` and, after its
optional keywords, of `declaration:sym<routine>`. Its trees for js.raku
(23,947 lines) and perl.raku (19,654) are what they were before, flag off
and on, and every examples/ file parses again (59 of 59).

`t/regression/ltm-property-class-and-user-ws.raku` (nine checks) passes on
both engines and on Rakudo. The suite passes with the flag on and off
(2,493 checks each); the differential is the same but for three files that
print a timing or a memory size and have no grammar parse.

Best of five, the parse alone, ms:

| showcase/raku-grammar on | before | off | on |
|---|---:|---:|---:|
| js.raku (2,173 lines) | 488 | 263 | 159 |
| perl.raku | — | 211 | 130 |

"Before" is parse() ranking by full match. The JSON rows above are as they
were (api.json 316 / 156, strings.json 267 / 100).

Seen and left: `<id> [ <.sp> '+' ]*` against `'while' <!before \w> …` on
"while x" — Rakudo takes the keyword, both engines here the name.

### `--exe`: what is there already, and where its time goes (2026-12-06, at 78dddf6e)

Nothing had to be built for a compiled binary to use this matcher: the
runtime library has it, and `RAKUPP_GRAMMAR_FAST=1` in the environment of
an `--exe` binary turns it on. Measured before deciding what "a whole
compiled grammar" should mean there.

- **It works.** All 13 `grammar-fast-*` fixtures compiled with `--exe` give
  the same output with the flag off and on, every parse taken (1,081) and
  none declined. (Three of them differ from the interpreter's output with
  the flag off as well — a label, a file path in a backtrace, `callsame`
  in a method — which is `--exe`'s own business.)
- **jg, api.json, `--exe`:** 252 ms a parse with the flag off, 105 ms on.
  Of the 105, the matcher is 25 (the trace's own figure).
- **Sampled** (the binary has few symbols, so the split is coarse): the
  matcher 19%, the action methods 30%, `setMatchVar` 10%, and the remaining
  ~40% is grammarParse's own work around the actions — building each Match
  (`fillMatchLevel` is 18% of the same parse in the interpreter, where it
  can be named) and tearing the tree down.
- **The first parse** pays 2.2 ms once for lowering and the automata (a
  later parse of a 30-byte document is 0.02 ms, against 0.11 ms flag off);
  a process that parses one tiny document takes 9.9 ms against 9.4.

So in a compiled binary the matcher is already the small part. Generating
C++ for each grammar could at best halve a fifth of the parse; doing the
lowering at build time saves 2 ms a process. The larger piece is the Match
building around each action.

### Around the actions: what the profile had, and what it did not (2026-12-07)

The interpreter binary has symbols, so the same parse (jg, api.json, flag
on) was sampled there and split three ways: the action methods 56%, the
matcher 15%, and grammarParse's own work around them 30%.

**That 30% has no fat line in it.** It is one Match per node (four pool
allocations and the text), one hash insert per capture, the table of nodes
already built and fired, and freeing the parse tree at the end (8% on its
own). Each is a few percent, and each is what the present design of a Match
and a ParseNode costs. One thing was plainly wasteful and is gone: a node's
rule name was hashed three times (ask the table, file the node, intern the
name) — now once, and the interned name is looked up before it is copied.

**The action methods had two.** Neither is about grammars:

- Reading `$/` — which every `$<name>` in an action does — walked seventy
  `name == "literal"` compares for the special variables (`$*OUT`,
  `$?LINE`, …) before being looked up. Every one of those names is a single
  character or has `=`, `?` or `*` second; `$/` and `$_` are neither, and
  now skip the chain. 6% of the parse.
- `+"3.25"` ran three `std::regex_match` calls before reading the number.
  The radix and Rat patterns are now asked only of a string that could
  match them, and the float pattern is read by hand. 4% of the parse, and
  much more of a document that is mostly numbers.

jg, ms a parse, best of 7, flag on (flag off in brackets):

| | before | after |
|---|---|---|
| api.json | 150 (302) | 137 (283) |
| deep.json | 206 (350) | 190 (317) |
| strings.json | 99 (257) | 98 (255) |
| numbers.json | 92 (208) | 69 (178) |
| api.json, `--exe` | 94 (235) | 85 (231) |

Differential over the 276 grammar files: same with the flag off, on and in
check mode (three files differ only in a timing or a memory figure they
print). Suite: 2,493 checks pass with the flag on and off.

What is left around the actions is structural: a Match that allocates its
capture list and map only when it has captures, and a parse tree freed in
one piece rather than node by node. Both reach well outside the grammar
code.

### A Match that makes its capture containers when asked (2026-12-07)

Tried first of the two structural pieces, because the mechanism was there:
a lazy Match already builds its captures on first use (`matchForce`).
grammarParse's `subMatch` now makes every Match of a parse with actions
that way — `pending`, with no node to build from, so forcing only creates
the empty list and map. A leaf (a string's characters, a number) never
does. One direct reader of `md()->named` in InterpreterCore.cpp was moved
to `hash()`, which forces.

**It bought 1–2%** (jg flag on: api 137 → 135, deep 190 → 188, strings
98 → 97, numbers 69 → 67). The pool allocations were not the cost they
looked in the profile: most nodes that have an action have captures, and
their containers are made anyway.

**The parse tree was looked at and left.** Freeing it is 9% of the parse,
node by node: a ParseNode is two strings, a vector, a map and five shared
pointers, and it is copied into the fire log, the memo and the parent's
record. Making it cheap means a different ParseNode — interned names, one
shared body — and it is used throughout Regex.cpp, the interpreter's
matcher and this one. That is a change of its own, with the old matcher
in its path, and not one to make as a side step here.

### The default (2026-12-10)

`grammarFastMode()` answers 1 with nothing in the environment. `=0` (or
`off`) is the interpreter's matcher alone, and `check` is as it was. The same
holds in an `--exe` binary, whose runtime library has the matcher.

What was run on 8abfa3cf before the change, with the variable set, at load 5:

- Roast gives the same file list with the matcher off and on: 1,420 pass,
  the four files that fail on tests newer than the pinned revision, and
  `S17-procasync/stress.t` out of time in both.
- `tools/grammar-fast-compare.raku --corpus --dir=~/roast/S05-grammar`:
  178 programs, all the same, no MISMATCH in check mode.
- `tools/bench`, least of five, whole process: `grammar-raw` 128 → 20 ms,
  `grammar-lines` 130 → 45 ms, `grammar-actions` 113 → 64 ms. The 19 kernels
  with no grammar are within noise.

Owed: `check` over the module battery, which step 5 above asked for first. It
takes about an hour on a quiet machine and was not run.

The difference in the step limit, above, is now what a user meets: a text
that ran `parse()` into the limit matches.

### A rule only the program's code calls (2026-12-10)

`self.num` in a block, an assertion, `:my`, an argument or a quantifier's
count is a rule call no rule's text shows as `<num>`. `prepareTop` lowered
what the entry rule reaches by name, so `num` was lowered when the block
called it, mid-match, and a `num` with code of its own declined there
("code in a rule"): after code had run, inside the caller's block. The
block's runner lets through only the program's own errors, so the decline
vanished and the block simply ended at the call: nothing printed after it, an
assertion decided by whatever came before. The sibling gate had one such
probe (`grammar-self-is-the-cursor/rulecall-my`); of 35 written for the
class, 31 differed from the interpreter's matcher.

- **A rule whose text names the cursor asks for every rule** (`cursorNamed`,
  from `prepRule`): the word `self` anywhere in its pattern, its parameters
  or a `multi` candidate sets `State::hasMethods`, which is what a grammar
  method sets, and for the same reason. The cursor may be used at once,
  called by a name in a string, handed to a sub or kept in a variable for
  another rule's block; all of them start from the word. A pattern that
  matches the text `self` asks too, and costs only the lowering.
- **A decline in `cursorRule` is an error** (`gaveUpAfterCode`, the message
  `fastParse` already had for a decline after code): it cannot be the
  parse's decline any more, and it must not be lost in the block's runner.
  Nothing is known to reach it now.

A grammar with such code and a rule this matcher declines anywhere is now
declined whole, where before the rules the entry rule does not reach did not
count. That is what a grammar with a method already had.

**Checked.** `t/siblings/families/grammar-code-calls-rule.txt` (35 probes:
31 agree with Rakudo flag off and on; the other four differ in both
matchers and are listed) and `t/fixtures/grammar-fast-cursor.raku` under
`t/regression/grammar-fast.raku` (16 grammars, 76 lines the same flag off,
on and in check mode; 33 parses taken, none declined).

Open in both matchers, from those four: the Match a failed `self.rule`
answers (Nil here, a failed cursor in Rakudo), `.made` of what it answers,
a second call at the same place (memoised here: its block and its action
run once), and `$m<d>` after `<d>+` in the callee.

## Gates

Every batch: jg.raku check on BOTH engines, canon byte-identical on the
four corpus files on BOTH engines, then the standard batch loop (suite,
full Roast band, perf-guard).
