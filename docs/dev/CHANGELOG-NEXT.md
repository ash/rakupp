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

- **`rakupp install --no-deps`** installs what you name and none of its
  dependencies (github issue #409). It is for deb and rpm builds, where the
  package manager brings the dependencies and the installer used to put a
  second copy of each into the package:

      rakupp install --no-deps --to="$DESTDIR/usr/share/rakupp/site" .

  `RAKUPP_INSTALL_NO_DEPS=1` does the same for a whole build, and `--/no-deps`
  overrides it for one run. The build step and the test suite still run, with
  the dependencies found in any store `use` searches; one that no store holds
  is named in a warning. A program, or `--auto`, with `--no-deps` is refused.
  (d35a13bc)

### Faster

- **`.base`, `expmod` and `is-prime` on big numbers**, which did one long
  division a digit or a bit. They work on binary machine words now
  (`src/NumTheory.cpp`). Milliseconds, interleaved, Apple M4, Rakudo 2026.12:

  | | before | now | Rakudo |
  |---|--:|--:|--:|
  | `(3**80000).base(16)` | 3,239 | 0.80 | 14.7 |
  | `(3**80000).base(7)` | 4,584 | 39 | 813 |
  | `expmod`, 2048-bit | 130 | 1.4 | 1.8 |
  | `(2**1279 - 1).is-prime` | 480 | 0.61 | 21.5 |

  `%x`, `%o` and `%b` of a big Int gain as `.base` does.
- **Small `is-prime`:** `for 1..200_000 { $c++ if .is-prime }` takes 4.2 ms
  (69 before, Rakudo 8.4), and `grep(*.is-prime)` 17 (69, Rakudo 39).
- **A bare `.method` on a loop's topic** runs in a loop kernel, as `$_.method`
  did: `for ^N { $s += .sqrt }` was 18 ms and is 0.7.

### Fixed: silent wrong answers

- **Two composites were called prime**, 318665857834031151167461 and
  3317044064679887385961981: they pass the twelve bases the test used. Past
  3.3·10²⁴ `is-prime` is a Baillie-PSW test now, which has no known exception.
- **A long number in a Str, a Rat or a Num is read whole:**

      say (2**127 - 1).Str.is-prime;             # True, was False
      say sprintf('%d', '1180591620717411303424');   # that number, was 0
      say '1180591620717411303424'.UInt;             # that number, was 0
      say (2**70 / 3).Int;       # 393530540239137101141, was 9223372036854775807

  `expmod` too. Text that is no number is an error in `expmod` and in `%d`,
  `%x`, `%o`, `%b` and `%u`, where it counted as 0. `Int.is-prime`, on the type
  itself, dies as in Rakudo; it was False.

- **`sprintf` flags on a number past 64 bits** follow the rules of a short one:

      say sprintf('%#x', 2**70);      # 0x400000000000000000, was without 0x
      say sprintf('%+x', 2**70);      # 400000000000000000, was with a +
      say sprintf('%030.25d', 2**70); # filled with spaces, was with zeros

  `%o`, `%b`, `%X` and `%B` too. Both sizes go through one formatter now.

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
