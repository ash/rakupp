# Rule ledger pilot — 29 November 2026

The question: can the rules of Raku that this engine holds be pulled out and
written down? This pilot took the cheapest source, the prose around the
regression tests, and turned all of it into one record per rule.

Result: **4,022 language rules** from 1,782 test headers, 3,527 of them backed
by a probe file that Rakudo 2026.11 passes. The format holds. Three gaps are
listed at the end.

## What was read

| Source | Count |
|---|---|
| `t/regression/*.raku` | 1,719 files |
| `t/siblings/families/*.txt` | 63 families (3,022 probes, Rakudo's answers committed) |
| Commits that added them | 1,309 |
| Header text | 20,659 comment lines, 1.25 MB |

Two files have no header. One family was untracked work from another session.

Each test was joined to the commit that added it (`git log --diff-filter=A`),
so a commit subject and the test header it came with count as one source, not
two.

## What came out

Ten readers each took about 179 headers and wrote records under
[tools/brief.md](tools/brief.md). All 1,782 sources yielded at least one
record.

| | Records | After merging identical wording |
|---|---|---|
| Language rules | 4,142 | 4,022 |
| Engine-only (crash, speed, a backend, the CLI) | 405 | 405 |
| Deliberate divergence from Rakudo | 90 | 89 |
| Total | 4,637 | 4,516 |

A header holds 2.6 rules on average: 710 sources gave one rule, 549 two, 213
three, 99 four, 70 five, 141 six or more. The yield falls over time, from
3.3–3.5 per file in July–September (batch files) to 1.8 in November (one fix,
one file).

Language rules by area:

| Area | Rules | Area | Rules |
|---|---|---|---|
| oo-roles-mop | 361 | modules | 141 |
| signatures-dispatch | 357 | numerics | 137 |
| regex-grammar | 313 | exceptions-control | 135 |
| syntax | 305 | strings-unicode | 129 |
| lists-laziness | 265 | compile-time-errors | 126 |
| containers-assignment | 257 | hashes-sets | 111 |
| operators | 233 | stringification | 104 |
| io-process | 223 | native-ffi | 104 |
| scoping-phasers | 202 | other | 91 |
| types-coercion | 180 | datetime | 45 |
| concurrency | 169 | rakuast | 34 |

## What Rakudo says

Every regression file was run under Rakudo 2026.11 and judged as `t/run.raku`
judges it. A serial rerun of the failures gave the same verdicts, so none is an
artifact of running six at a time.

| Verdict | Files |
|---|---|
| Passes on Rakudo | 1,541 |
| Fails | 171 |
| Times out at 90 s | 7 |

Of the 178 that do not pass, 105 drive rakupp itself (`--exe`, `--target`,
`$*EXECUTABLE` with rakupp flags), which Rakudo cannot run. The other 73 are
the list to triage: 36 fail some assertions, 17 are refused at compile time, 13
die at run time, 7 time out. 52 of the 73 have headers that state only language
rules. Each is either a rule Rakudo changed since the test was written, a
missing module, or a place where the engine asserts something Rakudo does not
do. The pilot did not open them. See
[rakudo-2026.11-verdicts.tsv](rakudo-2026.11-verdicts.tsv), column `cause`.

Carried to the rules: 3,527 language rules have a probe file Rakudo passes, 485
sit in a file Rakudo fails, 10 in one that times out.

## What Raku++ says

"Passes on Rakudo" says nothing about Raku++, so the same run was made under a
clean build of commit ed20744b (5.11.0-81): 1,717 of that commit's 1,720
regression files pass, and the other 3 need an ecosystem module that does not
load (`#?requires`; the suite skips them too).

For the sibling families the comparison is already recorded, and it is not
flattering: `t/siblings/known.txt` lists 559 of the 3,111 probes as places
where Raku++ differs from Rakudo. Only 11 of the 64 families agree on every
probe. A family's rule is what Rakudo does; Raku++ does not yet do it for every
sibling.

So of the 1,563 tests that hold a language rule, 1,397 are confirmed on both
engines: both pass the file, or Raku++ gives Rakudo's answer on every probe of
the family. `cases.tsv` carries both verdicts (`rakupp`, `rakudo`) and, for a
family, `nprobes` and `agree`.

One of the three skipped tests turned up a bug. `cro-live-server` is skipped
because `Cro::HTTP::Cookie` no longer parses: at ed20744b a hyphenated array
name in a regex, `token t { 'S=' @same-site }`, is refused with "Unrecognized
regex metacharacter -". Rakudo accepts it. The gate cannot see this, because a
`#?requires` module that fails to load is a skip.

## Deduplication

Merging on identical wording removed 121 records. Word overlap is no use beyond
that: at 0.6 Jaccard it proposed 12 pairs and none was a duplicate; at 0.45 it
proposed 52 and about one in four was. What it finds are siblings — the same
rule for `package`, `role` and `subset`, or for an instance and a type object —
which is the class structure `t/siblings` already models, not redundancy.

True duplication under different wording was not measured. Finding it needs a
reader per area (100–360 rules each).

## Commits that added no test

2,361 commits added no regression file. In a sample of 118 subjects, 32 state a
concrete language rule ("A leading `||` is a prefix, not a subscript marker"),
which puts the total near 640 (450–830). Their probe is Roast or nothing. They
were not harvested.

## Files

- [rules.jsonl](rules.jsonl) — the ledger, one rule per line, sorted by scope,
  area, wording. Fields: `id`, `scope`, `area`, `rule`, `example`, `probes`
  (test paths), `rakudo` (`agrees`, `differs`, `timeout`, `n/a`), `commits`,
  `refs`, `sure`.
- [rakudo-2026.11-verdicts.tsv](rakudo-2026.11-verdicts.tsv) — one line per
  regression file.
- [cases.tsv](cases.tsv) — the language rules and divergences as the site
  reads them: raku.online's `sites/spec/src/data/cases.tsv` is a copy, and
  `sites/spec/cases.raku` builds [raku.online/spec/cases](https://raku.online/spec/cases/)
  from it. A rule's id there is its test's name and its number in that test's
  header.
- [records.jsonl](records.jsonl) — the 4,637 records as the readers wrote
  them, before merging: `src`, `n`, `scope`, `rule`, `area`, `example`, `refs`,
  `sure`. Everything else here is derived from this file and from git.
- [tools/](tools/) — the brief the readers worked from and the scripts as they
  ran: `join.py` (tests to commits), `chunk.py`, `one.sh` (run one test under
  an engine), `merge.py` (merge, verdicts, clustering, `cases.tsv`). They
  expect the pilot's working directory: `added.txt` from
  `git log --diff-filter=A --name-only --format='@@%H%x09%ad%x09%s' --date=short -- t/regression t/siblings/families`,
  `raw.json` and `chunks/` written by `join.py` and `chunk.py`, the records
  split under `rules/`, and `one.sh`'s `verdicts.tsv` under `rakudo-out/` and
  `rakudo-serial/`.

## What the format lacks

1. **A probe is a file, not an assertion.** A rule points at the test file it
   came from, and that file holds 2.6 rules on average. `rakudo: agrees` means
   the file passes, which confirms the rule only if the file asserts it; nobody
   checked that. `differs` may mean one assertion out of twenty.
2. **Half the rules have no example.** 1,915 of 4,022 carry a code-and-result
   line taken from the header. The rest need one written and run.
3. **The wording is unverified.** 371 language rules are marked `sure: false`
   by their reader. A spot check of 22 random records found each specific
   enough to write a probe from, but no rule sentence was run against Rakudo on
   its own.

The fix for all three is the same step: for each rule, a one-line probe and
Rakudo's answer, in the `t/siblings` family format, which already carries
exactly that.

## Cost

Ten readers, about 2.5 million tokens in total, 9 to 18 minutes each. The
Rakudo run took 2,358 CPU-seconds.
