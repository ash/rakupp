# local-fixes-2026-11-27 — data for LOCAL-FIXES-2026-11-27.md

Probe kits and raw reports behind [`../LOCAL-FIXES-2026-11-27.md`](../LOCAL-FIXES-2026-11-27.md).
Engines: `build/rakupp` at `0d134015` (5.11.0-49) and Rakudo 2026.09 as the reference.

| directory | what | re-run |
|---|---|---|
| `shadow/` | 820 generated probes of a user declaration that reuses a built-in type's name. `diff.txt` holds the 272 that diverged, `rakudo-dies.txt` the 15 Rakudo refuses to compile | `raku gen.raku` in an empty directory, then `RAKUPP=/abs/rakupp RAKUDO=/abs/rakudo ./run.sh`, then `perl tally.pl` |
| `siblings-01-30/` | sibling probes for the 30 most recent issue-fix commits (`cNN-*.txt`, one probe per `###` block), `final.txt`, `REPORT.md` | `RAKUPP=… RAKUDO=… SCRATCH=/tmp/x perl run.pl cNN-name.txt` |
| `siblings-31-60/` | the same for commits 31–60 (`pN.txt`, one probe per `===` block), `REPORT.md` | `RAKUPP=… RAKUDO=… SCRATCH=/tmp/x perl run.pl pN.txt [--exe]` |
| `shortcuts/` | the shortcut and guard inventory (`REPORT.md`), the tier probes it ran (`tiers/*.raku`), the race-detector probe | by hand; each program is one line in the report |

The probes live on as the sibling gate, [`t/siblings/`](../../../../t/siblings/run.raku),
which is the place to run and extend them. This directory is the snapshot.

The three `REPORT.md` files are the audit agents' reports as delivered. One
correction: item 2 of the shortcut report (`subst-mutate`) reproduces only with
a variable invocant (`my $a = A.new; $a.subst-mutate(1)`), not with `A.new.subst-mutate(1)`.
