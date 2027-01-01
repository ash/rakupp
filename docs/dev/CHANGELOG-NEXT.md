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
- `{ make … }` in a grammar's rule runs where the match comes to it, so
  `$<n>.made` has its value in the blocks, assertions, counts and arguments that
  follow. It was put off until the parse was over, and they read `Nil`. A `die`
  in such a block leaves the parse; it was dropped.
- `.list` and `.Seq` of a supply fed by a Supplier wait for its values as they
  are read: `$supplier.Supply.head(2).list` was empty. A quit is raised by the
  reading.
- A slice assignment to an object of a class stores each key on its own:
  `%h<a b> = 1, 2` calls `ASSIGN-KEY` for `a` and for `b`. It called it once,
  with the list as the key (#420). Without an `ASSIGN-KEY` the values go through
  what `AT-KEY` answers, and `@a[0, 1] = …` through `AT-POS`; both were lost.
- A `postcircumfix:<{ }>` (or `<[ ]>`, `<[; ]>`) that a program declares for a
  class of its own takes assignments too. `$h<a> = v` and `$h<a>:adv = v` call
  the candidate with room for the value, as Rakudo 2026.12 does; otherwise an
  adverbed one is assigned to the `Proxy` or container the operator answers, and
  so are `op=`, `++`, `//=` and a list assignment. They stored nothing (#421).
  Several adverbs, `:$name` and `:name($var)` reach the operator as the named
  arguments they are.
- `my $x := $obj<k>` and `$x := $obj[1]` on an object of a class bind what its
  `AT-KEY`, `AT-POS` or the program's own operator answers. They replaced the
  object itself with an empty Hash, or lost what was then assigned to `$x`.
- On a live supply, a step after `.head(n)` or `.first` sees the last value and
  the end: `.head(2).map({ … })` passed the second value on as it was.
- What `await` raises for a supply that quit does `X::Await::Died`, as for a
  broken promise.
- Threads that awaited a failure at the same time could crash the program:
  `start { await start { die } }`, a hundred at once. Each put the class of its
  marked exception into a table the others were reading.

### Platforms and packaging

### Tools

### Left open
