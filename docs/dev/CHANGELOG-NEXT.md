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

- **`{ x => %h{$_} }` is a block**: the topic inside a subscript's braces was
  taken for a nested block's, so `.map({ "{$c}.{.uc}" => %h{$_} })` composed a
  Hash. With the item above, DSL::Entity::Geographics answers "Chicago United
  States" as under Rakudo.

### Fixed: crashes

### Behaves like Rakudo

### Platforms and packaging

### Tools

### Left open
