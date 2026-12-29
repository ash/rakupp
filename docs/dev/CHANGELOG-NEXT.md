# The next release's CHANGELOG entry, collected as work lands

*Emptied at the v5.13.0 tag: everything collected here is in
[CHANGELOG.md](../../CHANGELOG.md). This is not a CHANGELOG entry yet:
[RELEASING.md](RELEASING.md) step 2 writes that at the tag, with the tag's
own gate figures. Add each item as it lands, in the CHANGELOG's own shape —
what changed, what it measured and how, with the commit — so the entry starts
from this page. Move each item into CHANGELOG.md at the tag and delete it
here.*

*Covered so far: the release and installer work of 24 December.*

---

### New

### Faster

### Fixed: silent wrong answers

### Fixed: crashes

### Behaves like Rakudo

- **A body that ends in `CATCH` or `CONTROL` answers with the value before
  it**, as Rakudo 2026.12 does. It was Nil, as in Rakudo 2026.11:

      sub f { 1; CATCH { } }
      say f();                                         # 1
      say (1, 2, 3).grep({ $_ > 1; CATCH { } });       # (2 3), was ()

  The statement before the handler is still in sink context: a Failure there
  goes to the `CATCH`, and a list, a loop or an `if { … }` leaves Nil.
  `S06-advanced/return.t` needs this from Roast `71495ac0a` on.

### Platforms and packaging

- **A release becomes public complete.** Every build used to attach its own
  files, and the first to finish made the release the latest one. For v5.13.0
  the install command then answered 404 on Linux for up to an hour and on macOS
  for five. Now one job publishes when every file is there, and until then the
  installers give the release before.
- **The installers explain a missing archive.** `install.sh`,
  `install-windows.ps1` and `rakupp upgrade` say which file the release lacks,
  or that the version does not exist, where they printed curl's error. The two
  installers name the newest release that has the file:

      rakupp install: v5.14.0 has no rakupp-linux-x86_64.tar.gz.
          It may still be on its way. To install v5.13.0, which has it:
              curl -fsSL https://raku.online/install.sh | sh -s -- --version v5.13.0

- `rakupp upgrade` downloads the release it announced. It asked for "latest"
  a second time, and a release published in between was installed under the
  older one's number. A failed upgrade no longer leaves `.rakupp-upgrade` in
  the prefix.
- **`rakupp upgrade` works on Windows.** It refused every install there,
  because `install-windows.ps1` left no record for it to read. An install from
  before this release needs its last re-run of the one-liner:

      irm https://raku.online/install-windows.ps1 | iex

### Tools

### Left open
