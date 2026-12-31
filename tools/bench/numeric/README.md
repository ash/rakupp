# Numeric kernels

The benchmarks of
[NUMERIC-KERNELS-PLAN.md](../../../docs/dev/plans/NUMERIC-KERNELS-PLAN.md).

| file | what it times |
|---|---|
| `kernels.raku` | one kernel a process, each with a checksum of its answer |
| `shapes.raku` | one numeric loop or list in each shape a program may write it |
| `complex-and-sort.raku` | loops over Complex numbers, and sorts of numbers by themselves, by a key or by a comparator |
| `run.raku` | the kernels on several engines, taking turns, answers compared |
| `bigint-and-lists.raku` | division, multiplication and gcd by size; bases; list forms |
| `scalars.raku` | Complex, `rand` and small `is-prime` in loops |
| `array-shapes.raku` | one loop over pushed, assigned and native arrays |
| `list-forms.raku` | sorting, reductions, hypers and maps over a million elements |

```bash
rakupp tools/bench/numeric/run.raku rakupp rakudo
```

```bash
rakupp tools/bench/numeric/run.raku --script=shapes.raku rakupp rakudo
```

A column can be named, and an engine can have options:

```bash
rakupp tools/bench/numeric/run.raku old=/path/to/rakupp new=build/rakupp --only=expmod2048
```

`run.raku` exits 1 when two engines answer a kernel differently. A `-` is a
kernel that failed or passed `--timeout` (60 seconds). The time printed is the
kernel's own, without the engine's start.
