# Sibling audit, issue-fix commits 31-60

Of 30 entries, 10 were skipped (docs: cf15cbdd, 50ad6482, 92996e64; installer: 9865151d; perf: 8378f148, 9e948ff3, 02b24803; micro:bit target: e0a0046b, 364ac7b2; test-only: 7a94daa1). Two merges (717848ca, 4ef269e2) are folded into their constituent commits. That leaves 18 rows.

Probes, harness and outputs are in `siblings-31-60/` (`p*.txt`, `run.pl`, `w/`, `c/`, `aot/`). Everything below was run under both engines unless marked otherwise.

## Table

| hash | issue | fix | verdict | how implemented |
|---|---|---|---|---|
| 846087b3 | rakudo#1266 | socket error text from a libuv-words table | n/a (wording only) | lookup table |
| 8f78649f | #265 | `--aot` trace prints no excerpt from a cwd file | **local** | one seed line in the aot entry only |
| 5161ce6e (its dbe463ff) | #262/#263 | lazy Seq read past 1,000,000 | **local** | shared `kDrainAll`, but one helper keeps the cap for a running gather |
| 41e0b608 | #263 | `for RANGE.map/grep` runs the block as the loop reads | **local** | AST-shape arm (`forListEval`), interpreter only |
| 48c5ea64 | #263 | Seq producers drop what was read | **local** | shared state, opt-in per producer |
| 5ee977c9 | #262 | path/handle readers stream | **local** | per-reader arms |
| 9cc330f2 | #262 | text handle reads a window; `.tell` by bytes | **local** (weak) | handle loader rewrite |
| 477a7194 | #263 | Seq drained by its one holder keeps nothing | general (results) | shared flag, opt-in per producer |
| a9c5615f | #264 | `-c` refuses an undeclared routine | **local** | run's check, gated to "every top-level statement is an ExprStmt" |
| 1a5145f1 | #264 | `--lint` reports the same | **local** (same gate; no Rakudo reference) | same helper |
| 901a4cca | #261 | `--exe` `CArray[size_t]`, run-time `Type[$T]` | **local** | parser predicate widened; `rtIndexGet` arm for one Type key |
| e2981dc5 | rakudo#6793, #4102, #1872 | `X~~ &code`; `.encode` unknown name; `:no-trailing-zeroes` | **local** (2 of 3 parts) | three arms |
| 13902c52 | rakudo#1987, #2109, #2595, #3598, #1266 | error wording | **local** (2 of 5 parts) | arms |
| 657626c7 | rakudo#5479, #5978, #5991 | `.AST` of a grammar rule | **local** | new regex-tree parser for rule bodies only |
| e60a6163 | rakudo#6134, #6137 | RakuAST names need no pragma | general | gate removed |
| 06212d97 | rakudo#1476, #3426, #4107 | adverb on a literal; word infix after a comma | **local** | two parser arms with hard-coded lists |
| d3059bf5 | rakudo#3775, #4927 | unquoted regex symbols refused | **local** | text scanner on the regex-literal path |
| ce54f928 | rakudo#2753 | `return` in a mainline `start` block | **local** | flag on the worker's first frame |

## Local verdicts (program → rakupp | Rakudo; axis)

**8f78649f** — tier. The commit's own program (`sub bye() { die "boom" }; bye();`) built with `--bundle` and run beside another `sink.raku` prints `1 | IMPOSTOR LINE ONE`. The message says `--bundle` was not affected. `--aot` is clean for die, X::Str::Numeric and X::Method::NotFound.

**5161ce6e / dbe463ff** — method family. With `G = gather { take $_ for ^1_200_000 }`:
- `G.Set.elems`, `G.Bag.total`, `(G »+» 1).elems`, `G.flatmap({$_}).elems`, `G.toggle(* >= 0).elems`, `G.duckmap({$_}).elems`, `sub f(*@a){@a.elems}; f(G)` → 1000000 | 1200000
- `G.first(* > 1_100_000)` → Nil | 1100001
- `1_100_000 ∈ G` → False | True
- `G.pairup.elems` → 500000 | 600000
- `my ($x, *@r) = G; @r.elems` → 999999 | 1199999
- `Seq.new($iterator).Set.elems` → 1000000 | 1200000
- `.elems .sum .sort .join .max .unique .kv .rotor` agree.

**41e0b608** — type, spelling, declarator, argument shape, tier. Only a literal Range with a one-argument arity-1 `.map`/`.grep` streams.
- `my @a = 0,1,2; for @a.map({ print "m$_ "; $_ }) { print "b$_ " }` → `m0 m1 m2 b0 b1 b2` | `m0 b0 m1 b1 m2 b2`
- Same eager order for: `my $r = ^3; for $r.map`, a `constant` range, a List, `'a'..'c'`, `0.5..2.5`, `.map.map`, `.map.grep`, `for map {…}, ^3`, arity-2 map, `.flatmap`, `.lines.map`, `.comb.map`, a sub returning the map.
- `for @a.map({…}) { last if $_ == 1 }` runs the block 5 times | 2.
- Under `--exe` the commit's own case, `for (^3).map(…)` (and `STMT for`, `.grep`), is eager again.

**48c5ea64** — method family. `for G2M.flatmap/.toggle/.duckmap/.produce` iterates 1,000,000 times and `.pairup` 500,000 (rakupp only at 2M; Rakudo confirmed at 1.2M for all but `.produce`). `for G Z (1..*)` iterates 10000 | all. Memory, rakupp only: `for G.head(1_900_000)` 159 MB and `.squish` 226 MB, against 9-11 MB for the listed producers.

**5ee977c9** — method family. `my $fh = open "f"; my @h = $fh.lines.head(2); say $fh.get` → Nil | `l3`.
- Same drain for `.first`, `.map(…).head`, `.grep(…).head`, `.pairs`, `.kv`, `.skip`, `$*IN.lines.head`, a Proc's `.out.lines.head`.
- `my $l = $fh.lines; $l.head(2); $fh.lines.elems` → 0 | 3.
- `[1]`, `for … last` and `.lines(2)` agree.
- Memory, rakupp only, 50 MB file: `for $path.comb(1000)` 1281 MB, `.split("\n")` 298 MB, `lines()` and `$*ARGFILES.get` 366 MB, `$fh.lines.head(3)` 122 MB; `for $fh.lines` is 13 MB.

**9cc330f2** — input shape. A UTF-8 BOM file: `$fh.get; $fh.tell` → 3 | 6, also on small files. Rakudo's `getc` count disagrees with its own `slurp.chars` on my mixed CRLF file, so I did not count the getc/tell diffs there.

**a9c5615f / 1a5145f1** — declarator, spelling. 17 of 35 shapes: `rakupp -c` exits 0 with "Syntax OK", `rakudo -c` exits 1.
- `sub f { 1 }; no-such-routine(f())`
- `use v6;` then the issue's own line
- `use Test; nope()`
- inside `if`, `for`, a bare block, `given`, `BEGIN`, `MAIN`, a statement modifier, `"{ nope() }"`
- bare `nope` without parens
- `say 1; NoSuchType.new`

For `sub f { nope() }; say 1`, `class C { method m { nope() } }` and `nope() if False`, a plain run also exits 0. `--lint` exits 0 on 14 of those 17, most of them programs rakupp itself then refuses to run.

**901a4cca** — argument shape. Tier parity holds for all 23 type probes.
- `my $K = Int; my $V = Int; my %h := Hash[$V, $K].new; %h.^name` → `Hash` | `Hash[Int,Int]`; `%h{"str"} = "x"` is accepted | X::TypeCheck.
- `Hash[Int, $K]` → `Hash`.
- `my $T = Int:D; Array[$T].new(1).push(Int)` is accepted | X::TypeCheck::Assignment.

**e2981dc5**
- Spelling × argument shape: `say (1, 2, 3) »~~» *.so` → `WhateverCode.new` | `(True True True)`. `X~~`, `Z~~`, `[~~]`, `infix:<~~>` and hyper with a block or `&var` agree.
- Argument shape: `"x".encode("")` and `.encode(" ")` return UTF-8 | X::Encoding::Unknown.
- Method family: `Buf.new(97).decode("cp1252")` and `"US-ASCII"` → `a` | dies; `.encode("utf-32")` and `"bin"` work | X::Encoding::Unknown.
- `:no-trailing-zeroes` is general across 9 probes.

**13902c52**
- Type: `my $r = (1..5) / 0; say $r.^name` → `Failure` | `Range` (Rakudo keeps `<1/0>..<5/0>`); only the Inf endpoint was studied.
- Operator family: `"ab".chars++` and `f()++` → X::Assignment::RO | X::Multi::NoMatch.
- MixHash.grab and subset-return siblings agree.

**657626c7** — declarator, spelling. 65 of 103 DEPARSE probes differ.
- Refused with "does not yet build": `my regex r { a+ }`, `my token`, `my rule`, `our token` or `my token` inside a grammar, `proto token`/`:sym<>`, `token t($x)`, `s///`, `S///`, `tr///`, and bodies with `<:Lu>`, `<x=foo>`, `<?{ }>`, `$0`, `\n \h \x41`, `<[a..z]-[aeiou]>`, `'(' ~ ')' <foo>`, `<foo: 1>`. The commit says it refuses what it does not build.
- Wrong tree: `grammar A { token t { a }; method m { 1 } }` deparses method first; `token t is export` loses the trait; `multi token` loses `multi`; `anon token { a+ }` → `/ a+ /`.
- The regex-literal path kept the old renderer: `m:i/ a+ /` → `/:i  a+ /` | `m:i/a+ /`; `/ <[a..z]> /` → `<[a..z]>` | `<+[a..z]>`.

**06212d97**
- Type (literal kind): `say v1.2:foo` prints `v1.2` | X::Syntax::Adverb. `"str":foo`, `'str':foo`, `42 :foo`, `42:!foo`, `<a b>:foo`, `[1,2]:foo`, `Inf:foo` are refused by both, but as X::Syntax::Confused | X::Syntax::Adverb.
- Operator family: `say 1, cmp 3` (also `leg`, `before`, `after`) prints `1(Any)` | X::Undeclared::Symbols.
- 30+ symbolic infixes after a comma compile | refused: `say 1, == 3` → `False`, `say 1, .. 3` → `1..3`, `say 1, <=> 3` → `Less`, `say 1, && 3` → `3`; also `=== =:= != > >= %% +& ∈ ∪ ≤ (elem) ^..`.
- Declarator: `sub and($x) { "mine $x" }; say 1, and 3` → `1` | `1mine 3`.

**d3059bf5** — declarator, spelling, symbol family. All of these are accepted and match | "Unrecognized regex metacharacter":
- `grammar G { token TOP { a,b } }`, `my token foo { a=b }`, `my rule foo { a-b }`, `anon regex { a,b }` (`my regex foo { a,b }` is refused)
- `s/a,b/x/`, `S/a,b/x/`
- `/ <?before a,b> a /`, `<!before …>`, `<?after a,>`
- `my $r = 'a,b'; / <$r> /`, `/ <{ 'a,b' }> /`
- `/ a #`(x) , b /`
- `/a~b/`, `/a·b/`; `/a}b/`, `/a]b/`, `/a>b/`, `/a:b/` (Rakudo gives other compile errors for the last four)
- `m:P5/a,b/` is also refused by Rakudo; that looks like a Rakudo quirk, not counted.

**ce54f928**
- Argument shape: `say await Promise.start(sub { return 5 })` → breaks with X::ControlFlow::Return | `5`. Same for `Promise.start(&g)`. This looks introduced by the fix: `--exe` prints 5, and inside a sub it is right.
- Spelling: `say "before"; try { return 5 }; say "after"` dies uncaught | `after X::ControlFlow::Return`. Same in `BEGIN`, `INIT`, `LEAVE` and with a `CATCH`. `END { return 5 }` is silent | error.
- Method family: `my $p = start { next; 5 }; try await $p; say $!.^name` → `Any` (cause Any) | X::ControlFlow; same for `last`, `proceed`, `succeed`. Mainline `try { next }` dies uncaught.

## Tally

18 examined: **15 local**, 2 general (e60a6163, 477a7194), 1 n/a. Two locals are weak: 9cc330f2 (one input shape) and 1a5145f1 (no Rakudo reference).

Axes missed, by commit count:
- method/operator family: 8
- other spelling of the same construct: 7
- declarator/scope: 5
- type or source kind: 5
- argument shape: 5
- tier: 3 (8f78649f `--bundle`; 41e0b608 `--exe`; ce54f928 where interpreter and `--exe` disagree)
- quote kind: 0 (`'…'` and `"…"` agreed everywhere probed)

The recurring mechanism is a hard-coded list or AST-shape test next to a shared mechanism: six words in 06212d97, five characters plus the regex-literal path in d3059bf5, a literal Range in 41e0b608, "plain statements only" in a9c5615f, per-producer opt-in in the Seq and reader commits.

## Unrelated divergences

- `my @b; @b.append(gather { take $_ for ^5 }); @b.elems` → 0 | 5; `.prepend` too.
- `(gather { take $_ for 3,1,2 }).minpairs` → `()` | `(1 => 1)`.
- `((^20_000) Z (1..*)).elems` → 10000 | 20000; `zip(gather {…}, 1..*)` → 0.
- `(1..*).first(* > 1_100_000)` → Nil | 1100001.
- `10 / (1..5)` → X::Numeric::DivideByZero | 2; `10 - (1..5)` → 10 | 5; `10 % (1..3)` dies | 1.
- `((1, 2) X+ (1|3)).elems` → 4 | 2.
- `1 ~~ -> { True }` → "Too many positionals" | True; `(1,2).grep(-> { True })` → `(1 2)` | dies.
- Proc pipe: `run("cat", f, :out).out.readchars(4)` → `""`, `.getc` → Nil, `:!chomp` ignored.
- `open(:nl-in(["\n","l"]))`: the array is ignored (5 lines | 10).
- Malformed UTF-8 is read silently by `.lines`/`.slurp` | dies.
- `pack` works without `use experimental :pack` | refused.
- `RakuAST::<Node>` → Any, bare `RakuAST` undeclared, with or without the pragma.
- `say Int:foo` prints `0` | X::InvalidTypeSmiley.
- `/ a ** {1,2} /` → X::Syntax::Regex::QuantifierValue | matches.
- Tier: `nativesizeof` of a CStruct with two int64 fields is 16 interpreted, 8 under `--exe`.
- In `--aot` and `--bundle` binaries, a frame in an embedded module is reported as `in sub boom at prog.raku line 2` (main file name, module's line).
