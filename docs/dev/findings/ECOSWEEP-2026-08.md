# The whole ecosystem, under `rakupp test`

The full-population successor to [FRESH100-2026-08-20.md](FRESH100-2026-08-20.md):
**every distribution in the REA index — latest release of each —** put through
`rakupp test` (build hook, dependency install, own suite), then a fix campaign
over the failure clusters, then the population measured again. Six sittings,
2026-08-23 … 2026-08-30; the population was 2,524 dists at the first and
**2,526 at the last**, which is why the denominator moves. The standing figure
is the most recent line of the Timeline below, not the first table.
Every distribution and its verdict is browsable at
[raku.online/modules/ecosystem](https://raku.online/modules/ecosystem/)
(regenerate its snapshot with `sites/modules/tools/distill-ecosweep.raku` in
the raku.online repo when a sweep updates these TSVs).

## Method

- Index: REA `META.json` of 2026-08-23 — 14,997 dist-versions, 2,524 dists.
- The installer lesson from fresh-100 became tooling first:
  [`tools/eco-fresh/rank-deps.raku`](../../../tools/eco-fresh/rank-deps.raku)
  ranks reverse dependencies (476 modules are named by ≥ 2 dists) and
  [`seed-store.raku`](../../../tools/eco-fresh/seed-store.raku) installs them
  into the sweep store with `--no-test`. A dist's own verdict is untouched —
  `rakupp test` always runs the suites of the dists it was NAMED — but its
  dependencies are already present, so the whole budget goes to its own suite.
  Measured effect: fresh-100 averaged ~45 s per dist; the seeded sweep averaged
  **~1.5 s**, and the full population fits in an afternoon on four shards.
- Budget 120 s per dist (`perl -e alarm`; macOS has no timeout(1)); stores per
  shard; `OPENSSL_PREFIX=/opt/homebrew/opt/openssl@3` (the two-Homebrews trap
  from fresh-100). Engines pinned per pass: the sweep on v3.6.0-50, the re-run
  on v3.6.0-63 plus that day's batch.

## Results

First pass, all 2,524 ([ecosweep/results-2524.tsv](ecosweep/results-2524.tsv)):

| verdict | dists |
|---|---:|
| pass | 624 |
| self-fail | 1,341 |
| dep-fail | 425 |
| other | 95 |
| build-fail | 23 |
| dep-build-fail | 13 |
| fetch-fail / unresolved | 3 |

Re-run of the 1,900 non-pass dists on the fixed engine
([ecosweep/rerun-1900.tsv](ecosweep/rerun-1900.tsv), clusters in
[ecosweep/RERUN-REPORT.md](ecosweep/RERUN-REPORT.md)): **13 converted to
pass** — Crypt::Bcrypt, Date::Calendar::Julian, Digest::SHA1::Native,
Digest::SHA256::Native, FastCGI::NativeCall, Linenoise, Log::Async,
Math::DistanceFunctions::Edit, App::FIT2GPX, Term::termios, Test::Assertion,
Text::Caesar, XML — five of them the native-compiling `builder` family that
could not build at all before. **Green total: 637 of 2,524**
([ecosweep/green.txt](ecosweep/green.txt)).

Timeline (the raku.online dashboard mines these dated lines verbatim — keep
the `- YYYY-MM-DD: N of M` shape in every sweep write-up):

- 2026-08-23: 624 of 2,524
- 2026-08-25: 637 of 2,524
- 2026-08-30: 746 of 2,526
- 2026-09-05: 824 of 2,530
- 2026-09-12: 860 of 2,529
- 2026-09-29: 1,019 of 2,547
- 2026-09-14: 972 of 2,529
- 2026-09-15: 989 of 2,529
- 2026-09-17: 1,006 of 2,529
- 2026-11-18: 1,182 of 2,584
- 2026-12-25: 1,313 of 2,629 (1,283 earlier that day, before its regressions were fixed)
- 2026-12-26: 1,322 of 2,629

The points from 2026-09-12 on are **boards** rather than fresh whole-ecosystem
runs: every distribution carries a verdict, but only the dists a cycle touched
get re-measured and the rest carry forward — the v4.0.0 board re-measured 296 of
them. Each board is kept in `ecosweep/board-*.tsv`. They sit on this line
because they are the numbers the README and the front page publish; a reader
comparing a board against a sweep above is comparing the same question asked of
a warm store, not two different instruments.

The modest conversion count is the honest shape of the terrain: each fix tends
to move its cluster ONE RUNG — a dist that failed to parse now runs its suite
and fails a real assertion instead (Form: silent regex swallow → a formatting
assertion; Docker::File: end-of-file mis-scan → an undeclared-variable report
deep in its grammar actions). The ladder is climbed per-dist, and "pass" is
the top rung, not the next one.

## The fix campaign (all committed, each oracle-verified against Rakudo 2026.07)

Batch one — what the sweep's first hours taught the parser and lexer:
`given`/`with` bind `$_` without itemizing; `#`{{ … }}` repeated-bracket
comments; quoted brackets inside regex groups (a SILENT source swallow);
`<?[…]>`/`<![…]>` lookahead classes; sigilless condition binders
(`if EXPR -> \x`); `!(elem)` negated parenthesized set ops; serial
`.hyper`/`.race`.

Batch two — the top-50 push (37 → 41 of the measured top-50 green):
JSON::Fast fast-path allomorph/enum/Mu fixes; `.^method_table`; an
inspectable `&trait_mod:<is>`; socket `.get`/`.lines`; Rakudo-faithful
`.trans`; coercion params ranked by FROM-type in multi dispatch (AST cache
v10); the `builder` META protocol with a hook-scoped `$*VM` toolchain shim;
typed declarations keep `[T]`; `cglobal(&LIB, …)`.

Batch three — what the re-run and the DBIish ladder surfaced (2026-08-24):
- **The u64/u128 lane**: values in [0, 2^64) — SHA-512's whole working set —
  fell into base-1e9 BigInts, where a bit op is a radix conversion. Both
  operands u64/u128-representable → the op runs on machine words (signed
  i128 window for `+&`/`+|`/`+^`, so `+^$x +& $z` with its negative
  intermediate stays native).
- **Expression `BEGIN` evaluates once per node** — it had `do` semantics, and
  Digest::SHA2 indexes `(BEGIN blob64.new: map { frac 3√$_, 64 },
  @primes[^80])[$t]` inside its round loop: the whole 80-root FatRat table
  was recomputed per round, 6,400 square roots per block. The two fixes
  together take 1KB of sha512 from **55 s to 0.16 s** (Rakudo: 0.09 s).
- Every method carries the implicit `*%_`, signature or none.
- `%h{$k} //= RHS` no longer leaves a vivified key when RHS throws.
- A missing native library throws **X::AdHoc**, as Rakudo's does.
- `is native(LIB)` resolves LIB in the DECLARING module (two drivers with
  same-named constants stayed apart), and an undefined lib means the default
  namespace — DBDish::SQLite's natives dlopen'd Pg's `pq` before this.
- Computed name adverbs on classes (`:ver($?DISTRIBUTION.meta<ver>)`) reach
  `.^ver`; the Distribution meta carries Rakudo's `ver` alias.
- The binary-relative `rakulib/` joins the module search path, carrying the
  engine's **shadow modules**: NativeHelpers::Blob and NativeHelpers::CStruct
  reimplemented over engine primitives (`Rakupp::Internals::Blob`) — the
  ecosystem dists of those names scan MoarVM's REPR memory layout by design
  and cannot run on any other engine. DBIish's 01-basic goes fully green on
  the machine's five shipped drivers with this.

Regression pins: `t/regression/ecosweep-batch-three.raku` (+ the
`nativelib-isolation` fixtures), alongside the batch-one and batch-two files.

## The biggest remaining clusters (from the re-run report)

- **77 × "1 of 1 tests failed" + 68 × "(nothing captured)"** — heterogeneous
  tails, one dist at a time.
- **39 × native library missing** — environment (libsndfile, libmagic, zmq…),
  not engine.
- **24 × `make` exited 2** — the builder protocol now RUNS these hooks; the
  Math::Libgsl family's Makefiles want gsl headers and Linux-flavored flags.
  Part environment, part shim tuning.
- **21 × parse: Confused (got '}')** — the P5-compat family and
  Pod::To::HTML/Mustache share a construct worth one parser sitting.
- **15 × parse: expected ) (got ':')** and **15 × expected } at EOF** — two
  more parser clusters (Intl::* and the grammar-heavy set).
- **12 × `.legacy` / nqp surface** (Cro::HTTP among them) and
  **12 × `.AST` (L10N family)** — the metamodel/RakuAST frontier.
- **11 × Sparrowdo::Core::DSL::Template not found** — one resolution question
  holding the whole Sparrowdo constellation.
- **DBIish's 30-pg** wants per-iteration Match lists for quantified positional
  capture groups (`( <a> | <b> )*` with `$0[n].values[0].ast`) — a scoped
  regex-engine feature, the next big single lever.

## Top-50 standing

41 of the measured top-50 pass end-to-end. The rest, by cause: Cro::HTTP
(`nqp::open`), Cro::Core (untriaged hang), HTTP::UserAgent (cookies),
DBIish (01-basic green; suite continues to the quantified-capture gap),
Digest (u128 lane landed — needs a fresh timed run), LWP::Simple (16/18;
the two w3.org files need TLS SNI through the ecosystem IO::Socket::SSL),
Math::Libgsl::Constants (ldconfig-only library finder — fails under macOS
Rakudo too), NativeHelpers::Blob (MoarVM-guts by design; its DEPENDENTS run
via the shadow), PDF::Lite (blocked by Getopt::Long).

## Sitting four (2026-08-25, post-v3.7.0): the cluster levers

The rerun's cluster tables named the levers; this sitting pulled the five
biggest. Each fix oracle-verified against Rakudo 2026.07/08; gates per batch:
t/run 514/514, six roast slices (S02/S04/S05/S06/S12/S32) file-identical
against a clean HEAD-baseline build, perf guard neutral. Regression files:
`t/regression/dynamic-var-caller-chain.raku`,
`t/regression/ecosweep-batch-five.raku` (the latter passes byte-for-byte
under Rakudo too).

**The `if` dist and its cluster (12 dists).** Three fixes in one story:
`Raku.legacy` answers True on the type object (and dies on the instance, as
Rakudo's `Raku:U:` constraint does); the `use Foo:if(EXPR)` adverb is honored
NATIVELY (both of the dist's own implementations patch Rakudo compiler
internals that don't exist here — its EXPORT failure warning is suppressed for
exactly this module); and the real find — **dynamic variables resolved in the
wrong order**. Reads walked the caller chain before the current frame, so a
routine's own `my $*X` lost to its caller's; writes resolved through the
lexical chain only, so a callee's `$*PACKAGE_LOADED++` (the `if` suite's
fixture EXPORT) minted a throwaway local. One resolver now serves reads and
writes: current frame first (frame-bounded at the routine activation), then
each caller innermost-out, then the historical lenient fallbacks. Thirteen
probe cases, all byte-identical with Rakudo.

**The P5* native family (P5getpwnam, P5getgrnam, P5getnetbyname,
P5getprotobyname, P5getservbyname, P5localtime — all green).** The angle
spelling of NativeCall traits — `is repr<CStruct>`, `is symbol<getpwuid>`,
`is native<lib>` — was unparsed (the repr case silently derailed the whole
class body into a forward declaration). Behind it: `has CArray[Str]` dropped
its `[Str]` (the field read back int64 pointers, and P5getgrnam's
walk-until-undefined SIGBUSed past the NULL terminator — elements now deref to
Str with NULL as the undefined Str), `--> PwStruct` where PwStruct is a
CONSTANT aliasing a per-kernel class now boxes, and `$*USER`/`$*GROUP` exist
as IntStr allomorphs.

**Getopt::Long, 0/45 → 34/45.** The single biggest dep-blocker (55 dists
name it). Ten general fixes fell out: `is CORE::Exception` resolves to the
setting's type; package-relative MULTI-SEGMENT type names in multi params
(`Argument::Boolean` inside `unit module Getopt::Long`) — every suffix of a
class name now registers as an alias; `my/state %h{Any:U}` object hashes
(smiley key shapes parse, pair-list init keys type objects distinctly, enum
TYPES subscript as one key, not a slice); Capture `eqv`/`is-deeply` compares
nameds as a map; attribute defaults see the CONSTRUCTED values of earlier
attributes (named args bind during the BUILD walk, not after it); `Mu ~~ Any`
is False; typed `@`/`%` params report `Positional[T]`/`Associative[T]` with
`.of`; `named_names` orders innermost-first (`:fooo(:f(:@foo))` is
`("foo","f","fooo")` — the option key was wrong before);
`Parameter.constraints` is the `all(…)` junction; enums answer the meta
protocol (`.HOW ~~ Metamodel::EnumHOW` for user enums AND builtin
Order/Endian/Bool, `Order.WHO`, `^enum_from_value`). The last 11 tests hang on
one feature: `does ROLE(arg)` mixins on Code/Parameter values plus
`where ROLE` dispatch (`is getopt` traits) — the next metamodel sitting.

**The Crypt::Random chain (Crypt::Random, UUID::V4, Date::Utils green; the
chain unblocked Date::Event and Cro::APIToken one rung each).**
`nqp::open`/`nqp::readfh`/`nqp::closefh` exist now (raw-fd trio;
/dev/urandom short-reads loop to length) — this is also Cro::HTTP's named
blocker. Behind it: `.sprintf(@array)` spreads the array into the directives
(UUID::V4's `"%08x-…".sprintf(@unpacked)` formatted the element count
before); a JUNCTION subscript key autothreads the whole subscript, adverbs
included (`%response{all(<r s i>)}:exists` — Auth::SCRAM::Async, whose
RFC 5802/7677 vectors now pass); same-bare-name attributes of different
sigils (`has Digest $.digest` beside `has &!digest`) no longer clobber one
slot; an unfilled optional SUBSET param outranks a plain-typed twin on
zero-arg dispatch (Rakudo's rule — Date::Utils's `.etype` pair); named params
typed by SUBSETS type-check subset-aware in dispatch; `enum … is export`
inside a `unit class` exports its members; `isa-ok $v, UInt` accepts what the
subset accepts; `class Foo is rw` parses (every public attr writable —
Compress::Zstd); dlopen candidates include /opt/homebrew/lib.

**Closed as not-ours:** the 11-dist Sparrowdo constellation is upstream
bit-rot — their `depends: Sparrowdo` resolves to modern Sparrowdo (0.1.55),
which dropped the `Sparrowdo::Core::DSL::*` API after 0.0.45; they fail under
Rakudo/zef identically. POSIX::PWDENT's source carries its own quirks
(`has Int $.gid:` with a stray colon).

**The Date::Event finish (and what it taught).** Attribute `where`
constraints are now enforced at construction and assignment (`has Numeric
$.lat where { -90 <= $_ <= 90 }`); `enum … is export` inside a `unit class`
exports its members; an enum called with an unknown value answers a FAILURE
(Rakudo's X::Enum::NoValue), with member passthrough and the `but`-mixin
probe (`day($x)` where `$x = 'Today' but day(Tue)`) checked first. The
instructive part: making that Failure DIE where the dist expects took three
wrong attempts before roast S06-advanced/return.t stated the law — **a
Failure passes through any return typecheck untouched, and Nil satisfies
every return constraint**; the real mechanism is that BUILD/TWEAK results
are SUNK, and an unhandled Failure discarded by construction detonates
there. `--> T` return constraints now hold for METHODS exactly as for subs,
and a SUBSET return type rejects an undefined non-Nil value (`--> UInt`
against a hash-miss Any dies, as Rakudo does). Six-slice A/B against a
clean-HEAD build: all gains (S12-attributes/defaults 33→37/37,
S06-advanced/return 94→96/109, S12-class/attributes-required 4/4→6/6,
type-capture 4→7/10, +1 each in instance/attributes/subtypes/type).
Date::Event's five files all pass — the twelfth confirmed conversion.

**Still-open frontiers, sharpened:** Test::Async's `unit test-hub` custom
declarator (EXPORTHOW) gates its four dependents; Parameterizable's
`^parameterize` protocol gates BinaryHeap → Graph → LLM::Graph; the
`does`-mixin-on-values feature gates Getopt::Long's tail and its 55
dependents.

## Sitting five (2026-08-30): the Getopt::Long gauntlet, closed

The frontier named directly above. **Getopt::Long's suite is green**, so the
single biggest dep-blocker in the population — 55 dists name it — no longer
blocks anything. It took six fixes, and only the first was the one the
frontier note predicted.

**A parameter's user traits never ran at all.** `sub f(:$foo is
option("=s%"))` should call `trait_mod:<is>(Parameter, :option("=s%"))`; the
parser consumed the trait word and its parenthesised argument and threw both
away, so no handler ever saw them — the whole `is option` / `is getopt`
surface the module reads its option specs through was inert. Parameters now
carry `userTraits` exactly as attributes do, and the traits are dispatched
where the routine is declared. Three things had to hold for the mixin the
handler applies to survive: the Parameter meta-object is built ONCE and
cached on the Param (`.signature.params` renders a fresh hash from the struct
every time it is asked, so a copy would forget the trait one line later); a
`does` on a Parameter meta-object mixes in PLACE, as the Attribute branch
already did; and both the role check and the accessor fall back to the
mixed-in role's keys, again as attributes do. Anonymous subs and pointy
blocks run them too — `sub (Str :$foo is option(*.flip)) {}` is handed to the
module inline and reaches none of the declaration paths.

**`does R(:name(value))` made an anonymous parameterized role.** The
positional preset (`does R(7)`) was honoured and the named spelling was not,
so `$param does Formatted::Named(:$argument)` — the form a trait_mod reaches
for when the value is already in a variable of that name — came back matching
nothing. Both spellings now preset the role's attributes, on an object, on a
routine, and on a meta-object.

**A role mixed into a ROUTINE left its type alone.** The mixin is recorded on
the Callable so the object keeps its identity (Path::Finder needs that), but
nothing renamed the type: `.WHAT` still answered the bare `Sub` while `~~` and
the accessors said otherwise. `&main1.WHAT !=== Sub` and a `.^name` carrying
the role's name are two of the suite's assertions.

**Coercion types answered nothing.** `Foo(Str) :$foo` reported a bare `Foo`,
so a module could not tell a coercion from a plain type. A coercion parameter
now reports `Foo(Str)`, its `.HOW` is a `Metamodel::CoercionHOW`, and
`^constraint_type` / `^target_type` / `^coerce` answer — the last running the
target's own `COERCE`.

**`KEY => my $x` now carries the CONTAINER.** The out-parameter idiom:
`get-options-from(@args, 'foo' => my $foo)` hands the module a place to put
the parsed option, and binding the pair's value into a hash then assigning
through it has to reach `$foo`. Scope, stated plainly: Rakudo preserves the
container for ANY variable on the right of `=>`; this does it for the
DECLARATION form only, which is where the idiom lives — `k => $x` still
copies. Two consequences fell out and are fixed with it: a container is
transparent to a type test (a bound scalar is not `Associative`, which is
what `given .value { when Associative {…} }` was reading it as), and it gists
as what it holds rather than as its own FETCH/STORE pair, which `.raku`
already did.

**And the one that was actually costing the last two assertions:** a
non-Positional value is its own single element, `42[0] === 42`. That held for
Int and Str and not for a Regex or a plain object, so `/ ^ (\w+) /[0]` — how
the module spells the match it wants — answered `Any`, the smartmatch became
`$key ~~ Any`, and every option was named "True". Regex and objects
self-index now; an object with its own `AT-POS` never reaches that arm.

**Gates.** t/run 589/589 (the case is
`t/regression/getopt-long-parameter-traits.raku`, and it passes byte-for-byte
under Rakudo 2026.08 too); six roast slices (S02/S04/S05/S06/S12/S32)
**file-identical** against a clean-HEAD baseline build — 306 fully-passing
files before and after, no losses and no gains; perf guard neutral (every
kernel within noise, several a shade faster).

**Measured effect on the blocked cohort.** All 55 dists that named
Getopt::Long, re-run against a scratch store: **3 convert to pass**
(Base64::Native, RKDS, App::Prove6) and the other 52 now RUN their own suites
for the first time — the one-rung-up shape this campaign keeps meeting, and
52 fresh first-errors for the next triage to cluster. Four conversions in
all, counting Getopt::Long itself. The population total is not restated here:
it was last measured on a different engine, and only a re-sweep can move it.

## The re-sweep (2026-08-30, on v3.23.0-8-g5e23726): 746 of 2,526

The population measured again, end to end, on the engine as it stands after
sitting five — the first full re-measurement since 2026-08-25, and the one
v3.23.0 deliberately left undone (its CHANGELOG says so: the 637 figure was
carried forward, not measured). Index refreshed the same day: 15,029 archived
releases, **2,526 dists**, two more than August's population. Per-dist results
in [ecosweep/resweep-2526.tsv](ecosweep/resweep-2526.tsv), the green list in
[ecosweep/green-2526.txt](ecosweep/green-2526.txt).

| verdict | dists | August |
|---|---:|---:|
| **pass** | **746** | 637 |
| self-fail | 1,228 | 1,341 |
| dep-fail | 337 | 425 |
| other | 67 | 95 |
| build-fail | 51 | 23 |
| timeout | 49 | — |
| dep-build-fail | 46 | 13 |
| fetch-fail | 2 | 3 |

`timeout` is a new bucket, not a new failure: August's harness could not tell
a suite that ran out of time from one that exited strangely, and both landed
in `other`. Read `other` + `timeout` = 116 against August's 95 if you want the
comparable pair. `build-fail` and `dep-build-fail` rising while `dep-fail`
falls is the same effect one rung along — dists that never reached their build
step now reach it.

**637 → 746 decomposes as 125 conversions, 18 regressions, 2 new dists** (both
passing). The regressions are real: every one of the 18 was re-measured alone,
single-threaded, on an idle machine, and every one reproduced.

- Eleven fail their own suites — Algorithm::Tarjan, Context, DB::ORM::Quicky,
  Date::Calendar::Gregorian, Date::Calendar::Julian, HTML::Tag,
  JavaScript::D3, Rmv::JIRA, URL, and behind URL its dependent
  HTTP::API::MusicBrainz.
- Four now time out at 120 s: Log::Async and P6TK, plus WebService::Nominatim
  and WebService::Overpass — the last two call remote APIs, so upstream rate
  limiting is not excluded and they are worth re-checking before being read as
  engine work.
- Three fail their native build: Device::Velleman::K8055, RPi::Device::SMBus
  (and RPi::Device::PiGlow behind it), Terminal::Readsecret.

Date::Calendar::Julian and Log::Async were two of the thirteen that August's
re-run converted TO pass, so both have moved twice.

**Getopt::Long blocks nothing.** It passes, and no dist in the population now
names it among its failing dependencies — sitting five's 55-dist cohort,
confirmed at population scale. The blocked cohort is 383 dists (was 421),
waiting on 486 distinct distributions, 288 of them on more than one. The
blockers the most dists wait on are now the async and serialization
constellation: IO::Socket::Async::SSL 63, Log::Timeline 62, CBOR::Simple 62,
IO::Path::ChildSecure 60, IO::Capture::Simple 36, HTTP::UserAgent 36,
NativeHelpers::Blob 30, Slangify 22.

### What the sweep's own instrument got wrong

The first attempt at this sweep produced a complete-looking result file that
was almost entirely fabricated, and the two defects behind it are worth
recording because neither was visible in the output.

**One distribution took the machine down.** Test::Selector 0.4.2's
`t/all.rakutest` re-invokes itself through a generated temp script without
bound under rakupp. The 120-second budget did not stop it: `perl -e alarm`
exec'd the shell, so the alarm killed perl and merely ORPHANED the `sh` and
the `rakupp test` below it, which went on spawning. It reached 2,905 processes
against a 4,000-process ceiling, and nothing on the machine could fork —
including the commands needed to diagnose it.

**The sweep then invented 2,400 verdicts.** `classify()` has no bucket for
"the child never started", so a failed fork fell through to the verdict
`other`, in zero seconds, and the run sprinted to the end of every shard
writing rows that were indistinguishable from measurements except by their
timings. Both are fixed in `tools/eco-fresh/sweep-fresh.raku` (commits
"The sweep's timeout killed one process and orphaned the tree below it" and
"The abort guard called a malformed distribution a broken machine"): perl
forks rather than execs and the alarm kills the process GROUP, and a sweep
that cannot start a child aborts with what it saw instead of recording it.
The guard's first form was too eager — it read the clock alone and stopped a
run over FindBin-libs, whose archive genuinely has no META6.json and which
legitimately fails in 0.8 s — so it now asks whether `rakupp test` ever spoke
and reserves the abort for silence plus an exit code only the wrapper emits.

Test::Selector was measured last and alone, with a process-table watchdog
armed: it reached 1,549 processes, the watchdog killed the tree, and it
records `self-fail`. That is the one verdict in this sweep reached with
intervention rather than on its own.

**Method, for repeatability.** Four shards over four private stores, seeded
first with the 476 modules named by two or more dists (`rank-deps.raku` then
`seed-store.raku`, 450 of 476 installed); budget 120 s per dist;
`OPENSSL_PREFIX=/opt/homebrew/opt/openssl@3`. Run two shards at a time under
`nice -n 10` rather than four, to keep the machine usable — the sweep is
long, not urgent. Zero harness aborts and no watchdog firing across all
2,525 shard dists.

## Sitting six (2026-09-05, on v3.25.0-35-g83e66a6 + the batch below): 824 of 2,530

The population measured again end to end, on a snapshot binary built for the
run. Index of 2026-09-04: **2,530 dists**, four of them new since August.
Per-dist results in [ecosweep/sweep-2530.tsv](ecosweep/sweep-2530.tsv), the
green list in [ecosweep/green-2530.txt](ecosweep/green-2530.txt).

| verdict | dists | 2026-08-30 |
|---|---:|---:|
| **pass** | **824** | 746 |
| self-fail | 1,268 | 1,228 |
| dep-fail | 224 | 337 |
| other | 67 | 67 |
| build-fail | 53 | 51 |
| dep-build-fail | 50 | 46 |
| timeout | 42 | 49 |
| fetch-fail | 1 | 2 |

Test::Selector stays quarantined and is the one dist of the 2,530 with no row
(it recorded `self-fail` in August, measured last and alone).

**746 → 824 decomposes as 94 conversions, 18 regressions, 4 new dists** (two of
them passing: LeftistHeap and RealDentalCosts::API). The blocked cohort is down
to **274** dists (was 383) and no single blocker holds more than eleven —
Math::Libgsl::Complex 11, Font::FreeType 11, Inline::Perl5 9,
as-cli-arguments 8, Implementation::Loader 7. The era of one dist gating dozens
is over; what is left is a long tail.

**The 18 regressions, each re-measured alone against a clean-HEAD baseline
build.** Six do not reproduce at all — Cro-HTTP-Middleware-GoatCounter,
IRC::Client, JSON::JWT, WWW--CloudHosting--Hetzner, LocalTime and Alma pass
when run on their own, so the population figure is conservative by about that
much. The other twelve reproduce IDENTICALLY on the baseline, which means they
arrived between the August sweep engine (v3.23.0-8) and HEAD and are not this
batch's doing: Statistics, Audio::Liquidsoap, Audio::Playlist::JSPF,
DSL::English::ClassificationWorkflows, DSL::Entity::Foods, Pakku::RecMan::Client,
Retry, Scheduler::DelayBetween, Test::Assertion, Text::Diff::Sift4,
Usage::Utils, as-cli-arguments. Retry's `we can retry for *` and
Text::Diff::Sift4's `Target is not assignable` are the two worth starting from.

### The batch that moved it

Fourteen engine fixes, each oracle-verified against Rakudo 2026.08 and pinned in
`t/regression/ecosweep-2026-09.raku` (which passes byte-for-byte under Rakudo
too, fixtures in `t/regression/eco-lib/`). Gates per batch: t/run 685/685, eight
roast slices (S02/S03/S04/S05/S06/S11/S12/S32) file-identical against a
clean-HEAD baseline build.

- **A pseudo-package key may be COMPUTED or INTERPOLATED.** `MY::{$n}`,
  `MY::<<$n>>` and the chain form `OUTER::MY::` — each OUTER steps one scope out,
  for `:exists` and for the read. PROCESS keeps its own `evalIndex` path, where
  its symbols are the `$*NAME` dynamics rather than Env slots.
- **An import inside a block or routine is LEXICAL.** It shadows an outer routine
  there, does not reach out and replace an existing global, and never lands on a
  name the importing scope declares itself. Time::gmtime's own `my sub gmtime`
  says `use P5localtime; populate(gmtime($time))` in its body and meant the
  imported one — it called itself, 41,367 frames deep. A plain `is export` sub is
  now recorded with its tags, so the second `use` in a routine called twice
  imports as lexically as the first.
- **`use lib 'lib', 't/lib'` kept the first path and dropped the rest.** The
  one-string form still keeps its path as text (the native backends read it
  there); a comma list parses as an expression.
- **`our $x is export` in a module is ONE container.** It was copied out at
  publish time, so every later write by the module landed where no importer could
  see it — Time::gmtime's `:FIELDS` variables read back undefined however many
  times gmtime() had filled them in.
- **`subset CC of Str() where …`** — a coercion base type parses, matches by
  coercing first, and BINDS the coerced value (which means excluding it from the
  simple-signature fast path, or a plain `$` parameter never sees it).
  Business::CreditCard's suite passes card numbers as Int literals.
- **`--> CONSTANT` is a return VALUE, not a constraint.** An enum member or a
  constant as the return type makes the routine answer it, and Rakudo sinks
  whatever the body evaluated to.
- **`* => 1` and `"a" => *` are WhateverCodes**, a bareword key (`a => *`) stays
  a Pair, and `codeArity` now reports a WhateverCode's arity — so
  `<1 2 3 4>.map(* + *)` is (3, 7) and `%h.kv.map($ns ~ * => *)` pairs each key
  with its value. A constant Map written as `<US MX>.map(* => Discover)` read
  back empty before this.
- **A nested class shadows an outer one of the same name** for the types written
  in its parent's body — re-resolved after the class body runs, which is when the
  nested class exists. JSON::Unmarshal declares both in one file, and every
  element its custom unmarshaller built failed its own container's type check.
- **A Unicode routine name in string interpolation.** `"$n.&mööse()"` truncated
  at the ö, left the call uncommitted, and the `&name(` branch then compiled
  `mööse()` with NO invocant.
- Missing surface: enum `SeekType`, `$*DEFAULT-READ-ELEMS` (65536),
  `Exception.Failure`, `Real.base` on Num and Rat, `.nl-out` writable per
  instance on an IO::Handle subclass, `nqp::indexic`/`indexim`/`indexicim`,
  `Iterable.hyper.configuration`.

**Neither regression this batch introduced was caught by the roast slices.**
They were file-identical against baseline while (a) Compress::Zlib SEGFAULTED —
the lexical import had replaced the module's own `our sub uncompress` with the
four-argument NATIVE of that name from the module it `need`s; and (b) YAMLish
built pairs with `*` values. Both were found by running real distributions. The
slices are necessary and not sufficient: after any change to imports, dispatch or
currying, run a handful of ecosystem suites before believing the gate.

### What the sweep's own instrument got wrong, again

**Stopping the sweep is the dangerous part.** `pkill -f sweep-fresh.raku` kills
the shard drivers and orphans every `rakupp test` below them — including the
perl whose alarm enforces the 120-second budget, so the children run forever.
Two such stops (one to add `OPENSSL_PREFIX`, one to fix the YAMLish regression)
left six orphans running over an hour and took the machine to **load 500**. At
that load the sweep's own network fetches began failing and it wrote **614 bogus
`fetch-fail` rows** — a verdict that means "the machine is sick", never "the dist
is broken". Both out files were truncated at the first such row and the run
resumed; the runner now traps EXIT/TERM/INT and kills the tree by the snapshot
binary's name (macOS has no `setsid`, so it cannot lead its own process group).

**`OPENSSL_PREFIX` has to be set when the store is SEEDED, not just when the
sweep runs** — OpenSSL's build hook is what reads it, and the seeded store had
`/usr/local`'s x86_64 libssl written into its `resources/libraries.json`. Forty
rows across the TLS constellation recorded that as a failure; the stores were
repaired mid-run and those rows re-measured.

**A copied binary is killed on sight.** The sweep runs
`build-arm64/rakupp-sweep` (a copy, so binary-relative `rakulib/` and `tools/`
still resolve) and macOS SIGKILLs an unsigned copy with no message at all —
`codesign -s - -f` it and check `--version` speaks before launching.

## Sitting seven (2026-09-29, the v5.0.0 release binary): 1,019 of 2,547

The whole index again, on `5.0.0-gccc293b9`: REA of 2026-09-28, **2,548 dists**,
Test::Selector quarantined as before, so 2,547 measured. Two shards on two
private stores, each seeded with the 478 modules named by two or more dists
(468 installed), budget 120 s per dist, `nice -n 10`. The sweep itself took 85
minutes, against eight hours for the sittings above. Per-dist results:
[ecosweep/sweep-2548.tsv](ecosweep/sweep-2548.tsv).

| verdict | dists | 2026-09-05 |
|---|---:|---:|
| **pass** | **1,019** | 824 |
| self-fail | 1,175 | 1,268 |
| dep-fail | 216 | 224 |
| other | 67 | 67 |
| timeout | 34 | 42 |
| build-fail | 24 | 53 |
| dep-build-fail | 11 | 50 |
| fetch-fail | 1 | 1 |

The fetch-fail is `bamboo` 0.0.3, whose archive is missing from REA; it fails
the same way every sitting. The number to compare against is the reachable set:
Rakudo, run through the same harness on 2026-09-16, passed 1,791 of that day's
2,529 ([RAKUDO-BASELINE-2026-09-16](ecosweep/RAKUDO-BASELINE-2026-09-16.md)).


## Sitting eight (2026-11-18, the v5.9.0 release commit): 1,182 of 2,584

The whole index again, on `5.9.0-ga1404917`, the `Version 5.9.0` commit before
it was tagged. The REA index fetched 2026-11-17 lists **2,589 dists**. Five are
not counted: Test::Selector, quarantined as in every sitting, and the four
DuckDB dists (below), so 2,584 were measured. Two shards on two private stores,
each seeded with the 489 modules named by two or more dists (466 installed),
budget 120 s per dist, `nice -n 10`. Seeding took 17 minutes, store after
store, and the sweep 61. Per-dist results:
[ecosweep/sweep-2589.tsv](ecosweep/sweep-2589.tsv); the regressions re-measured
alone: [ecosweep/rerun-2589.tsv](ecosweep/rerun-2589.tsv).

| verdict | dists | 2026-09-29 |
|---|---:|---:|
| **pass** | **1,182** | 1,019 |
| self-fail | 1,050 | 1,175 |
| dep-fail | 198 | 216 |
| other | 67 | 67 |
| dep-build-fail | 34 | 11 |
| build-fail | 32 | 24 |
| timeout | 20 | 34 |
| fetch-fail | 1 | 1 |

**1,019 → 1,182 decomposes as 198 conversions, 53 regressions and 18 passes
among 38 dists new to the index.** Every one of the 53 was re-measured alone,
one at a time on an idle machine, and every one reproduced.

**About eleven of the 53 are this machine, not the engine.** The arm64
Homebrew had been pared down to 26 formulae since September; libmagic, zeromq,
xxhash, snappy, cmark, libgcrypt, libnotify, taglib, libusb, libidn2 and libpq
are gone. Filetype::Magic, Net::ZMQ, TagLibC, Desktop::Notify and its
::Progress, LibUSB and BusyIndicator, Digest::xxHash, Crypt::LibScrypt,
CommonMark and Compress::Snappy all stop at `Cannot locate native library`.
Net::LibIDN2, Pg::Notify and DBIish::Transaction probably fail the same way and
are not yet confirmed. Reinstall those formulae before the next sitting, or
this cluster will be counted again.

**None of the other 42 is new in v5.9.0.** All 42 were run through a v5.8.0
build against a copy of the same store, and none passes there either: they
broke somewhere between v5.0.0 and v5.8.0, and every gate in between missed
them. The clusters worth a bisect:

- `Invalid typename 'LanguageTaggish'`: Intl::UserLanguage,
  Intl::Number::Plural, IntlPromptYesNo.
- `No such method 'year' for invocant of type 'Instant'`: Datetime::Math,
  DateTime::Math, DateTime::Utils.
- A parse error compiling Math::Fraction: Astro::Utils, DateTime::Julian.
- `.raku` on a type object: Hash::Ordered, Map::Ordered.
- Parse errors in Operator::feq and Geo::WellKnownBinary; Operator::DynvarOr's
  `Variable '$a' is not declared`; Geo::Region's missing `&World`; OO::Actors'
  `await` of a Str; List::Utils' `expected Positional but got Seq`;
  Pod::Utils and Pod::Utilities on Pod tables; PDF::Grammar; Date::Discordian.
- ForwardIterables and ReverseIterables now time out.

### What the sweep's own instrument got wrong, a third time

**One dependency took the load to 95.** Alien::Libduckdb (first released
2026-10-26) builds DuckDB from source with `cmake --build … --parallel 10`, and
seeding DB::DuckDB pulled it in. Killing the compiler is not enough: the build
hook starts it again, so the `rakupp install` above it has to go too. The four
dists that need it (Alien::Libduckdb, DB::DuckDB, Red::Driver::DuckDB,
App::DuckETL) were taken out of the seed list and the shards, and a guard
killed any DuckDB build the sweep started anyway. App::DuckETL had already run
and its `other` row was dropped. None of the four was in the 2026-09-29 index,
so the comparison above is unaffected. Measuring them needs a build budget of
its own, not the sweep's 120 s.

**`pick-fresh.raku --top=N` pads past the end of the index** with undefined
rows when N is larger than the dist count; pass the count it reports.
`rank-ecosystem.raku --top=N` (battery repo) does the same. Both tools also
take options only before their positional, as `sweep-fresh.raku` does.

The Rakudo figure to compare against is unchanged: 1,791 of 2,529 on
2026-09-16 ([RAKUDO-BASELINE-2026-09-16](ecosweep/RAKUDO-BASELINE-2026-09-16.md));
the baseline was not re-run.

## Sitting nine (2026-12-25, main before v6.0.0): 1,283 of 2,629

The whole index on `5.13.0-12-g8469172f`, a plain Release build without the
release's profile. The REA index of 2026-12-24 lists **2,637 dists**. Eight are
not counted: Test::Selector, quarantined as in every sitting, and the seven that
need DuckDB's source build (Alien::Libduckdb, DB::DuckDB, Red::Driver::DuckDB,
App::DuckETL, Arrow::IPC, Duckula, Rakuish), so 2,629 were measured. Method as
in sitting eight: two shards, two stores, each seeded with 488 modules (462
installed), 120 s per dist, `nice -n 10`. Seeding took 14 minutes and the sweep
64. Per-dist results: [ecosweep/sweep-2637.tsv](ecosweep/sweep-2637.tsv); the
31 that had stopped passing, tested again alone:
[ecosweep/rerun-2637.tsv](ecosweep/rerun-2637.tsv). Two of them passed then
(LocalTime, App::Rak::Markdown), and the table counts them as passing.

| verdict | dists | 2026-11-18 |
|---|---:|---:|
| **pass** | **1,283** | 1,182 |
| self-fail | 994 | 1,050 |
| dep-fail | 189 | 198 |
| other | 68 | 67 |
| dep-build-fail | 44 | 34 |
| build-fail | 31 | 32 |
| timeout | 19 | 20 |
| fetch-fail | 1 | 1 |

**1,182 → 1,283 is 104 conversions, 29 regressions and 26 passes among the
46 measured dists new to the index.** Some of the conversions are this machine:
the eleven Homebrew libraries sitting eight missed were installed first.
FreeType, fontconfig, HarfBuzz and GTK are still absent here, and the dists that
need them fail for that.

**24 of the 29 regressions are the engine's.** The 29 were run on builds of
v5.9.0, v5.11.0, v5.12.0 and v5.13.0 against copies of the same store. These 24
pass on v5.11.0:

- broken by v5.12.0 (18): Air::Plugin::Hilite, Air::Plugin::Rakudoc,
  Config::DataLang::Refine, Cro::HTTP, Dist::META, EBNF::Grammar, File::file,
  FunctionalParsers, GTK::Simple, Github::PublicKeys, Hilite, Hilite::Simple,
  Inline::BASIC, OpenRouter::API, RPi::Device::PiGlow,
  Rakuast::RakuDoc::Render, Test::Coverage, fornax.
- broken by v5.13.0 (6): AccountableBagHash, JSON::Native, Kubernetes,
  Math::SparseMatrix, Template::Mustache, URI.

Inline::BASIC and AccountableBagHash fail by a wrong value, not an error. The
other five do not pass on any of the builds tried, or only time out: Bits and
Sparky::Minimal have new releases, LWP::Simple, HexDump::Tiny and Cro::RPC::JSON
do not. The Gnome:: family stopped building for a reason of its own: the build
script of Gnome::N 0.1.57 runs `ldconfig`, which macOS lacks, and a Rakudo
running the same step dies the same way.

The Rakudo baseline (1,791 of 2,529, 2026-09-16) was not re-run.

### The same day, with the regressions fixed: 1,313 of 2,629

All 24 were fixed (the commits `2b10c6ed` to `69104daa`), and the whole index
was swept again: the same lists, method and machine, new stores. That sweep
found that one of the fixes had broken Trap: `with $!tee { $!tee := $_ }` bound
the attribute to itself. No gate had the shape. Trap was fixed, five modules
that had failed for older reasons were fixed with it, and the index was swept a
third time, on `5.13.0-29-gfa9f3531`. Per-dist results of the third sweep:
[ecosweep/sweep-2637-fixed.tsv](ecosweep/sweep-2637-fixed.tsv).

| verdict | third sweep | first |
|---|---:|---:|
| **pass** | **1,312** | 1,281 |
| self-fail | 962 | 995 |
| dep-fail | 182 | 190 |
| other | 68 | 68 |
| dep-build-fail | 44 | 44 |
| build-fail | 31 | 31 |
| timeout | 29 | 19 |
| fetch-fail | 1 | 1 |

Both columns are as swept, before anything was tested again. 34 dists were
gained: the 24, and App::Gitstatus, App::Rak::Markdown, Date::Discordian,
ECMA262Regex, Geo::WellKnownBinary, JSON::Tiny, Locale::Dates,
MoarVM::Bytecode, Scientist and Today. Three were lost:

- **P5each** ran into the time limit. Its suite takes more than a minute on any
  build, and over two with other work on the machine. Tested alone it passes:
  1,313 ([ecosweep/rerun-2637-fixed.tsv](ecosweep/rerun-2637-fixed.tsv)).
- **OpenSSL::Socket** passes in about half of the runs, on the builds from
  before the fixes as well. Its thread stress test loses a connection at times.
  It is not counted.
- **MinG** passes in some runs and fails in others, also on the older builds: a
  `start` block at times does not find the type `Priority`. It is not counted.

Two more depend on something besides the engine. LocalTime, which sitting nine
counted from its second run, is not counted here: it evaluates a class under a
name it draws at random, and some names do not parse. Tika needs a server on
port 9998; it passed in the second sweep only.

The 24, Trap, the five fixed with it, the lost ones named above except MinG, and
one passing dist in 22, 88 in all, were tested again on the build with the last fixes, `5.13.0-35-g07d4499b`. All pass but
OpenSSL::Socket, and Cro::HTTP, whose http2-request-parser test races with its
own plan: it failed once there, then passed 25 runs of 25. The build of the
sweep failed it once in 25.

### 2026-12-26: 1,322 of 2,629

The same lists were swept a fourth time, with new stores, on
`5.13.0-46-g372b37a8`. The network dropped during the sweep and 63 dists could
not be fetched, so 89 dists were tested again with a limit of 240 seconds: those
63, the ones that had run out of time, and those whose verdict had changed.
Per-dist results: [ecosweep/sweep-2637-dec26.tsv](ecosweep/sweep-2637-dec26.tsv)
and, for the 89, [ecosweep/rerun-2637-dec26.tsv](ecosweep/rerun-2637-dec26.tsv).

| verdict | with the 89 | as swept | third sweep, with P5each |
|---|---:|---:|---:|
| **pass** | **1,322** | 1,296 | 1,313 |
| self-fail | 961 | 948 | 962 |
| dep-fail | 183 | 183 | 182 |
| other | 68 | 40 | 68 |
| dep-build-fail | 44 | 44 | 44 |
| build-fail | 31 | 31 | 31 |
| timeout | 19 | 24 | 28 |
| fetch-fail | 1 | 63 | 1 |

Ten were gained: DataStar, DBIish, DBIish::Transaction, Geo::Region,
KeyNub::LicDongle, LocalTime, MinG, Pg::Notify, Tika and UNIX::Daemonize. Three
of them do not pass every time, as the third sweep's notes say: LocalTime, MinG
and Tika. That sitting left them out, and this one counts them; without them it
is 1,319.

One was lost, DirHandle, and its earlier pass said nothing: the test skipped
itself, because opening a directory failed. It opens now, and 2 of its 13 tests
fail. The module sets the caller's `$_` through `CALLER::LEXICAL::<$_>`, and
Raku++ ignores that store. Older builds do the same.

The build has none of what went into main later that day: the fixes from the
classification of the failing modules
([ecosweep/CLASSIFY-2026-12-25.md](ecosweep/CLASSIFY-2026-12-25.md)), and the
ones after them.
