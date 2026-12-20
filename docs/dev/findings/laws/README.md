# What the laws found

*Written 2026-12-20. Oracle: Rakudo v2026.11.*

[RakuLaws](https://github.com/ash/RakuLaws) states the tests of Roast as laws,
each tried on generated values. With `--seed=20261219` Raku++ breaks 1,141 of its
12,993 laws, and Rakudo 580. These files are the bugs behind them: for each the
law, a short program, what both implementations print, and which is right and why.
The files ending in `-2` come from the second reading of Roast, the same day.

| File | Sections | Raku++ | Rakudo | Both |
|---|---|---|---|---|
| [S02-and-S15.md](S02-and-S15.md) | S02-literals, S02-lexical-conventions, S02-lists, S02-magicals, S02-names, S02-names-vars, S02-one-pass-parsing, S15-nfg, S15-unicode-information | 38 | 9 | 4 |
| [S02-types.md](S02-types.md) | S02-types | 24 | 7 | 0 |
| [S03-metaops-to-binding.md](S03-metaops-to-binding.md) | S03-metaops, S03-junctions, S03-smartmatch, S03-sequence, S03-binding, S03-buf | 29 | 2 | 0 |
| [S03-operators.md](S03-operators.md) | S03-operators | 24 | 5 | 0 |
| [S04-and-S06.md](S04-and-S06.md) | S04-* and S06-* | 27 | 10 | 8 |
| [S05-and-S09.md](S05-and-S09.md) | S05-* and S09-* | 27 | 15 | 3 |
| [S07-and-S10-to-S29.md](S07-and-S10-to-S29.md) | S07, S10-S14, S19, S22, S24, S26, S29 | 36 | 7 | 5 |
| [S32-lists.md](S32-lists.md) | S32-list, S32-array, S32-hash, S32-basics, S32-container and S32-scalar | 34 | 12 | 1 |
| [S32-numbers-and-S17.md](S32-numbers-and-S17.md) | S32-num, S32-trig, S32-temporal and S17-* | 23 | 8 | 1 |
| [S32-strings-and-S16.md](S32-strings-and-S16.md) | S32-str, S32-encoding, S32-io, S32-exceptions, S16-filehandles and S16-io | 19 | 15 | 1 |
| [S02-lexical-2.md](S02-lexical-2.md) | S02-lexical-conventions, S02-literals, S02-names, S02-magicals | 7 | 6 | 1 |
| [S02-types-2.md](S02-types-2.md) | S02-types, S03-binding, S03-buf, S03-feeds, S03-junctions | 13 | 4 | 5 |
| [S03-operators-2.md](S03-operators-2.md) | S03-metaops, S03-operators, S32-list and the rest of S03 | 37 | 7 | 14 |
| [S03-sequence-and-S04-2.md](S03-sequence-and-S04-2.md) | S03-sequence, S03-smartmatch, S04, S05-capture | 25 | 4 | 2 |
| [S05-2.md](S05-2.md) | S05 and S06-advanced | 13 | 11 | 3 |
| [S06-S07-S13-to-S16-2.md](S06-S07-S13-to-S16-2.md) | S06, S07, S09, S12-methods, S12-subset, S13, S14, S16 | 60 | 17 | 13 |
| [S09-to-S12-and-one-engine-2.md](S09-to-S12-and-one-engine-2.md) | S09-S12, and what one engine or neither has | 91 | 21 | 45 |
| [S05-S15-S17-2.md](S05-S15-S17-2.md) | S05, S12-methods, S15, S17 | 60 | 21 | 4 |
| [S17-supply-to-S32-arrays-2.md](S17-supply-to-S32-arrays-2.md) | S17-scheduler, S17-supply, S19-S29, S32-array, S32-basics, S32-container, S32-encoding | 62 | 14 | 6 |
| [S32-exceptions-io-2.md](S32-exceptions-io-2.md) | S32-exceptions, S32-hash, S32-io, S32-list, sockets | 17 | 7 | 1 |
| [S32-numbers-strings-2.md](S32-numbers-strings-2.md) | S32-num, S32-trig, S32-str, S32-scalar, S32-temporal, S02-literals | 42 | 16 | 8 |
| **Total** | | **708** | **218** | **125** |

- **None of these is fixed yet.** Every law that breaks on either implementation is
  named in an entry here. One bug often breaks several laws, and a few causes were
  met twice, in both readings, so there are fewer bugs than entries.
- **Some entries are features, not bugs**: what one implementation, or neither, has yet.
  A law that breaks on both has not been shown right by any implementation.
- **An entry is not proof.** Some rest on a test Roast marks as todo, and a few are a
  matter of judgement. Run the program on both before fixing anything.
- `file.raku#N` is the N-th law of that file. To see one break:
  `raku run.raku S32-list/seq --engine=build/rakupp -v --seed=20261219`.
