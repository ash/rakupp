# The next release's CHANGELOG entry, collected as work lands

*Emptied at the v6.0.0 tag: everything collected here is in
[CHANGELOG.md](../../CHANGELOG.md). This is not a CHANGELOG entry yet:
[RELEASING.md](RELEASING.md) step 2 writes that at the tag, with the tag's
own gate figures. Add each item as it lands, in the CHANGELOG's own shape —
what changed, what it measured and how, with the commit — so the entry starts
from this page. Move each item into CHANGELOG.md at the tag and delete it
here.*

*Covered so far: the fixes below.*

---

### New

### Faster

### Fixed: silent wrong answers

### Fixed: crashes

### Behaves like Rakudo

- `:token{ … }`, `:rule{ … }` and `:regex{ … }` pass a block under that name.
  The block was read as a regex, a parse error (#417).
- `await` on a `Promise.allof` or `Promise.anyof`, and `whenever` over one,
  give `True`. They gave the Promise (#418).
- A literal parameter prints as its literal: `:("bla").raku` is `:("bla")`, in
  a multi's candidates and in "none of these signatures matches" too. It was
  `:($)` (#419).
- `await` and `.wait` on a supply wait for their own subscription, so
  `await $supplier.Supply.head` returns when `.head` has its value. They
  waited for the source to end (#412). A `.head` satisfied by what a
  `Supplier::Preserving` had kept is done too.
- A supply block's `CLOSE` runs when the block is read by `await`, `.wait`,
  `.list` or a method that takes the whole stream; it ran only under `.tap`
  (#416). After `.head(n)` it runs ahead of the tapper's `done`.
- `await` on a supply made from an empty list is `Nil`, not `Any`.
- `$promise.Supply` waits for the promise, emits its result and is done, or
  quits with the cause. It emitted the Promise itself, at once (#414).
- A `whenever` over a `Promise.allof`, a `Promise.anyof` or a process's promise
  inside a `supply` block waits for it. It ran at once, with the Promise.
- `Metamodel::ClassHOW.new_type` makes a new type each time, also under a name
  that another type has. The second replaced the first one's methods, and a
  declared class's too (#413). `.^set_name` to a taken name leaves that
  name's type as it was.
- Code in a regex reads the match so far wherever it stands: a subrule's or a
  method's arguments (`<payload(+$<head><size>)>`, `<p(+$0)>`), `** { … }`,
  `<{ … }>` and `$( … )`. Captures read as `Nil` there (#415).
- A subrule's `"…"` argument interpolates: `<lit("$q-")>` passed the text as
  it is written.

### Platforms and packaging

### Tools

### Left open
