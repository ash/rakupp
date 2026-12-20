# Plan: Raku++ passes RakuLaws

*Written 2026-12-21. RakuLaws at 0cfde2e, Test::Laws 0.0.4, Rakudo 2026.11.*

**Status: registered, not started. Nothing is fixed yet; the bugs are written
down in [findings/laws/](../findings/laws/README.md).**

[RakuLaws](https://github.com/ash/RakuLaws) states Roast as laws: each law is a
name, a domain of generated values and a predicate that must hold for every one
of them. Every hand-written test of Roast, 43,475 of them, is mapped to the
laws that break if an implementation gets that test wrong (43,175), or to the
reason why no law does (300). So passing RakuLaws asks at least what Roast asks,
and on many more values than Roast tries.

The goal: **Raku++ breaks no law of RakuLaws**, with the pinned seed and with
any other.

## Where we start

With `--seed=20261219`, on 2026-12-20:

| | Laws broken | of |
|---|---|---|
| Raku++ | 1,141 | 12,993 |
| Rakudo 2026.11 | 580 | 12,993 |
| both | about 290 | |

Raku++ breaks laws in 443 of the 725 law files. By synopsis, from one run
(the second number is how many of them Rakudo breaks too):

| | Broken | Also on Rakudo | | Broken | Also on Rakudo |
|---|---|---|---|---|---|
| S02 | 173 | 48 | S14 | 26 | 6 |
| S03 | 136 | 36 | S15 | 33 | 15 |
| S04 | 75 | 32 | S16 | 12 | 5 |
| S05 | 98 | 30 | S17 | 89 | 8 |
| S06 | 84 | 34 | S19 | 5 | 1 |
| S07 | 6 | 0 | S22 | 2 | 0 |
| S09 | 40 | 8 | S24 | 5 | 1 |
| S10 | 9 | 0 | S26 | 44 | 6 |
| S11 | 18 | 1 | S28 | 1 | 0 |
| S12 | 94 | 31 | S29 | 7 | 1 |
| S13 | 3 | 0 | S32 | 176 | 30 |

Every broken law, on either engine, is named in an entry of
[findings/laws/](../findings/laws/README.md): 708 entries for Raku++, 218 for
Rakudo and 125 for both, each with a short program, what both print, and which
answer is right and why. One bug often breaks several laws, so there are fewer
bugs than broken laws.

To run it:

```
cd ~/RakuLaws
/Users/ash/rakupp/build/rakupp run.raku --seed=20261219            # all, ~3 minutes
/Users/ash/rakupp/build/rakupp run.raku S32-list/seq -v --seed=20261219
```

## Rules

- **Fix the class, not the case.** Each entry is a symptom. Work as
  [FIXING.md](../FIXING.md) says: sibling probes in t/siblings first, fix the
  shared routine, run the sibling gate. Many entries in different files will
  turn out to be one cause.
- **A law that breaks on both engines is a suspect.** About 290 do, and no
  implementation has shown them right. Before fixing Raku++ for one, check the
  law against Roast and the documentation. If the law is wrong, fix it in
  RakuLaws, not here.
- **Laws are fixed in RakuLaws, never skipped here.** A law keeps its number,
  since coverage/ cites it; a new law goes before `done-laws`. After changing
  which law stands for a test, update coverage/ and run
  `raku check-coverage.raku --roast=/Users/ash/roast`.
- **Rakudo bugs stay local.** The Rakudo entries are for comparison: they say
  where Rakudo is no oracle. Nothing is posted to Rakudo.
- The usual: no header edits during a gate run, the line budgets, human-oriented
  commit messages.

## Phases

**P0. A gate.** RakuLaws as a gate beside Roast and t/run.raku: a pinned
RakuLaws commit, the pinned seed, and a list of laws Raku++ is known to break,
like t/siblings/known.txt. The gate fails when a law breaks that is not on the
list, and says so when a listed law holds, so the list only shrinks. It takes
about 3 minutes.

**P1. Crashes, hangs and memory.** Where a law file stops before its end, a
law fills memory or a thread crashes the process, every later law in that file
is lost too. Among them: `(-2**70 .. 1/2).min` fills memory, `+>` and `+<` on a
large Int crash when another thread assigns to the variable, `leave` in EVAL
ends the program, `sleep *` returns at once.

**P2. What only Raku++ gets wrong**, about 850 laws, cause by cause, the
largest first. The entries group themselves: live supplies that answer with
the methods of a list (29 laws), quote words inside `<…>` and `«…»`, a Seq as
an operand of a chain of X or Z, native and shaped arrays, Pod tables,
Rat and FatRat identity, Cool classes whose Numeric is not asked.

**P3. What both get wrong**, about 290 laws. For each, decide first whether the
law is right (see Rules), then fix Raku++. These are where Raku++ can be ahead
of Rakudo.

**P4. Any seed.** Run the whole suite with random seeds, nightly or before a
release, and treat a law that breaks on one seed in ten as broken. Two laws
still depend on timing (S17-supply/whenever#8 on Raku++,
S12-coercion/coercion#18 on Rakudo); their entries say why.

## Done when

- `rakupp run.raku --seed=20261219` prints `0 broken`;
- five random seeds in a row do too;
- the known list of P0 is empty, except laws filed in RakuLaws as wrong.

## Decisions open

1. Where the gate gets RakuLaws: a checkout at a fixed path, pinned like Roast,
   or a copy vendored into t/.
2. Whether the gate runs in CI on every push (3 minutes) or only before a
   release.
3. Whether a law that breaks on both engines counts against the goal before
   Rakudo passes it, or only after the law has been checked.
