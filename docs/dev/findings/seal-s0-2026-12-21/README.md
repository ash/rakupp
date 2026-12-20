# Sealed programs, phase S0: the census and the hand-fused chain

[SPEED-PLAN](../../plans/SPEED-PLAN.md#part-s-sealed-programs) Part S, phase
S0, measured on 2026-12-21 at 91ef6282 with the new `--seal-report`. Nothing
here changes what the engine does.

**Verdict.** Two of the three go criteria hold, and the third fails in a way
that changes S3:

| criterion | wanted | measured | |
|---|---|---|---|
| corpus sealed | at least 80% | **98.6%** (900 of 913 Raku programs) | holds |
| workloads sealed | all | **all 7** | holds |
| hand-fused chain | at least 25% of `pipeline` | **22%**, and **−5%** with the kernels off | fails |

Go on with S1 and S2. Re-scope S3: fusing a chain into one loop saves nothing
by itself. The saving appears only when the fused loop runs compiled, which
today means in an integer kernel.

## `--seal-report`

```bash
build/rakupp --seal-report FILE
```

It parses, walks the tree once with `walkAst` (the walker the AST cache's field
lists drive, so it cannot fall behind Ast.h), and prints `key: value` lines,
starting with `sealed: yes|no`:

- **break**: a construct that unseals the program. These are the run-time
  reaches Pads already watches (`EVAL`, `&EVAL` as a value, `callframe`,
  `CALLER::` and the other dynamic pseudo-packages, a symbol named at run time),
  plus what changes a type: `augment`, a meta-object call that writes
  (`.^add_method`, `.^compose`, …), `.wrap`, `Metamodel::….new_type`, a
  class or routine named at run time, and `require` of a computed name or file.
- **reach**: something softer. A run-time method name (`$o."$m"()`), a role
  mixed into a value (`but`, `does`), a regex that may name things at run time.
  Each leaves its own site unsettled but changes no other name.
- **uses**: the modules loaded with `use`, `need` or a literal `require`. A
  module is a boundary, sealed or not by itself.
- the sites sealing would settle: name sites by kind, routine calls (to user
  subs, to multis, to built-ins), method calls (on `self`, to a name a user type
  declares, accessors, private, meta) and type names;
- **chain**: each `.map`/`.grep`/`.first` chain of two or more links, method
  form or sub form (`sum grep {…}, map {…}, …`), marked fusable when every link
  is in S3's first set and no user type declares a method of that name.

## The census

[one.zsh](one.zsh) turns one file into one row; [census.tsv](census.tsv) has
all 3,811 rows.

| set | files | sealed | not sealed | do not parse |
|---|--:|--:|--:|--:|
| raku-corpus | 944 | 900 | 13 | 31 |
| `examples/` | 57 | 57 | 0 | 0 |
| the seven workloads | 7 | 7 | 0 | 0 |
| `tools/bench` | 28 | 28 | 0 | 0 |
| module battery, files | 2,775 | 2,528 | 218 | 29 |
| module battery, distributions | 308 | 202 | 98 | 8 |

The 31 corpus files that do not parse are not Raku: 30 are inputs to the
`lingua` language in `programs/lingua/t/`, and one snippet is broken on
purpose. All 13 unsealed programs exist to show the construct that unseals
them: eight `EVAL` (the one-liner book's chapter 53, two Advent of Code
calculators, one challenge, the lingua calculator), four `.wrap`
demonstrations and one `.^add_method` exercise. No break was a false alarm.

Only 33 corpus programs load a module, mostly Cro, Arduino and MicroBit.

**Libraries are another matter.** A third of the distributions break their own
seal. What breaks it, counted per file:

| break | files |
|---|--:|
| a symbol named at run time | 84 |
| `require` of a computed name (plugin loaders) | 62 |
| `EVAL` | 62 |
| the meta-object protocol changes a type | 37 |
| `.wrap` | 18 |
| a type made at run time | 12 |
| `callframe` or `CLIENT::` | 11 |
| `augment` | 4 |
| a caller's variable | 4 |

S1 needs a rule for this. A module that augments or rewrites a type it does
not own (FatRatStr, Hash::Merge, Listicles and Locale::Dates augment core
classes) changes that type for every program that loads it. So loading such a
module unseals the type in the program, not just in the module.

### What sealing would settle

Static site counts, summed over the 900 sealed corpus programs and the seven
workloads:

| sites | corpus | workloads |
|---|--:|--:|
| lexical names | 4,024 | 198 |
| dynamic names (`$*x`) | 63 | 0 |
| attributes (`$!x`) | 17 | 10 |
| calls to user subs (to multis) | 557 (45) | 16 (0) |
| calls to built-ins | 2,018 | 21 |
| method calls | 2,020 | 139 |
| …to a name a user type declares | 59 | 4 |
| user type names | 121 | 4 |
| chains | 121 in 99 programs | 9 |
| …fusable with S3's first set | 46 | 9 |
| …fusable with sources and folds too | **119** | 9 |

What keeps a chain out of S3's first set is nearly always a source at its
start (`.lines`, `.split`, `.comb`, `.words`, `.keys`) or a fold at its end
(`.max`, `.min`, `.Bag`). With those added, 119 of the 121 corpus chains fuse.

## The hand-fused `pipeline`

[pipeline-fused.raku](pipeline-fused.raku) is the workload with each fusable
chain written as the one loop S3 would make: the mean (line 11) and the two
chains over `1 .. 200_000` (lines 13 and 14). Line 10's `.sort.head` already
ends at the sort. The output is identical. Instructions are the fewest of
three runs, in millions; times are on a loaded machine.

| | chains | fused | saved |
|---|--:|--:|--:|
| `pipeline`, default lanes | 4,891 | 3,826 | **22%** (200 → 160 ms) |
| `pipeline`, `--cnp` | 4,891 | 3,826 | 22% |
| `pipeline`, `RAKUPP_NO_KERNELS=1` | 4,913 | 5,159 | **−5%** |

Split by statement ([seg/](seg/), each a program of its own; the empty
program is 30 M):

| statement | chain | fused | kernels off: chain | fused |
|---|--:|--:|--:|--:|
| line 13, `(1..200_000).map(* ** 2).grep(* %% 3)` | 668 | 80 | 682 | 1,102 |
| line 14, `(1..200_000).grep(* %% 2).map(* + 1).sum` | 503 | 48 | 503 | 352 |
| one `.map` over a Range, WhateverCode / block | 403 / 546 | 77 | | |
| `.map{}.grep{}` over an Array of 200,000 | 972 | 1,180 | | |
| lines 7–8, `.grep` then `.map` over 30,000 hashes | 797 | 782 | | |

What this says:

1. **The saving comes from the kernel, not from fusing.** The rewritten loops
   run `for` over a Range with an integer body, which IntKernel takes. With the
   kernels off, the fused loop is no cheaper than the chain, and line 13 is
   1.6× dearer. Per element, a `for` body on the walk costs what a `.map` block
   costs.
2. **Where it applies, it is large.** A chain over a Range whose blocks a
   kernel can take drops by 88–90%. Even a single `.map` over a Range is 5–7×
   its `for` loop.
3. **Over an Array of values, rewriting into a loop costs.** 1,180 against
   972: the walk's `for` with a `my` and a `push` per element is dearer than
   the chain's machinery.
4. **`pipeline` misses 25% because of its data.** Its two chains are 1,171 M of
   4,891. The rest is building 30,000 hashes and the single `.grep`, `.map`,
   `.classify` and `.max` calls over them, which no fusion touches. S3's
   target of 3,500 Mi for `pipeline` is out of reach for fusion alone.

## What changes in the plan

- **S1 and S2 go ahead.** The census leaves no doubt that ordinary programs
  are sealed, and S1 adds the rule for modules that rewrite types they do not
  own.
- **S3 becomes "chains into compiled loops".** First, a chain (or a single
  `.map`/`.grep`) whose source is a Range or a native array and whose blocks a
  kernel can take lowers onto that kernel: lines 13 and 14 go from 1,171 M to
  about 130 M. General fusion waits for the register tier (R2), where a fused
  loop's body is compiled and the call per element really goes away. Its set
  includes sources (`.lines`, `.split`, `.comb`, `.words`, `.keys`, `.values`)
  and folds (`.min`, `.max`, `.Bag`, `.Set`, `.unique`).
- **`pipeline`'s remaining cost is records.** That is S2 (slots for sealed
  classes) and tier 3 (values and memory), not S3.
