# The next release's CHANGELOG entry, collected as work lands

*Emptied at the v5.12.0 tag: everything collected here is in
[CHANGELOG.md](../../CHANGELOG.md). This is not a CHANGELOG entry yet:
[RELEASING.md](RELEASING.md) step 2 writes that at the tag, with the tag's
own gate figures. Add each item as it lands, in the CHANGELOG's own shape —
what changed, what it measured and how, with the commit — so the entry starts
from this page. Move each item into CHANGELOG.md at the tag and delete it
here.*

*Covered so far: nothing since v5.12.0.*

---

### New

### Faster

### Fixed: silent wrong answers

- **A `Whatever` subscript takes every key, wherever it came from**: `%h{$k}`
  with `$k = *` or `$k = Whatever` looked one key up and found nothing, and so
  did `$k = Whatever` under an adverb and in `%h{'US'; $k; 'Chicago'}` and
  `@a[$k; 0]`. Assigning through one dies, as `%h{*} = …` does; it stored under
  the key `""` or `"*"`. Compiled, `%h{a; b}` answered the whole hash for any
  keys, and `@a[@i; 0]` one element; both are right now.
- **`{ x => %h{$_} }` is a block**: the topic inside a subscript's braces was
  taken for a nested block's, so `.map({ "{$c}.{.uc}" => %h{$_} })` composed a
  Hash. With the item above, DSL::Entity::Geographics answers "Chicago United
  States" as under Rakudo.

### Fixed: crashes

### Behaves like Rakudo

### Platforms and packaging

### Tools

- **Three grammar kernels in `tools/run-bench.raku`**: `grammar-raw` (JSON, no
  actions), `grammar-actions` (JSON into data) and `grammar-lines` (5,000 short
  parses). No row ran a grammar before. `RAKUPP_GRAMMAR_FAST=1` in the
  environment times the compiled matcher, and the TSV header records it.
  Interpreted, default matcher against compiled: 115.8 → 18.6 ms,
  108.4 → 62.8 ms, 131.5 → 49.6 ms.

### Left open
