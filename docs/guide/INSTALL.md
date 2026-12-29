# Installing Raku++

Every way to get a working `rakupp`, from the one-liner to the source build,
arranged by the machine you are sitting at. Which compiler and architecture to
prefer, per platform, is a separate page: [COMPILERS.md](COMPILERS.md).

## One command

**macOS, Linux, and the BSDs:**

```sh
curl -fsSL https://raku.online/install.sh | sh
```

**Windows**, in a PowerShell window:

```powershell
irm https://raku.online/install-windows.ps1 | iex
```

Either one downloads the release archive for the machine it is running on,
checks it against the published SHA-256, unpacks it into a per-user prefix,
where the engine answers to both `rakupp` and `raku++`, asks whether you also
want it under the name `raku`, and puts its `bin/` on your `PATH`. Neither
needs root or an administrator. Re-running either upgrades in place, and so
does `rakupp upgrade`.

**Docker**, with nothing installed on the machine — see [Docker](#docker):

```sh
docker run --rm -it ghcr.io/ash/rakupp
```

After either installer, open a **new** terminal — a running one keeps the
environment it started with, though the one-liner prints the line that updates
it in place — and:

```sh
rakupp -e 'say 6 * 7'
```

The rest of this page is the detail: what each installer does, the other routes
per platform, and how to undo any of it.

## macOS

The one-liner above needs nothing on the machine first — no package manager,
no Xcode. Homebrew is the other route, if you already have it:

```sh
brew tap ash/rakupp
brew install rakupp        # or: brew install --HEAD rakupp   (latest main)
```

Apple Silicon installs a **prebuilt binary** (no compile); Intel builds from
source. Homebrew itself requires the Xcode Command Line Tools — if `brew install`
says to install them, run `xcode-select --install` first.

The two are separate installs and neither knows about the other: `brew upgrade
rakupp` updates the Homebrew one, `rakupp upgrade` updates the one-liner's. If
both are on your `PATH`, whichever comes first wins — the one-liner names the
other when it finds it, and `--prepend` puts its own first.

## Linux

```sh
curl -fsSL https://raku.online/install.sh | sh
```

x86-64 and ARM64 both have a prebuilt archive, so nothing is compiled. The
binary carries its own libstdc++ and needs nothing beyond glibc 2.18 (2013)
or newer, so there is no dependency to satisfy first. What each platform's
binary needs at run time — and what the programs it compiles need — is one
table in [COMPILERS.md](COMPILERS.md#what-runs-where).

**RISC-V** (riscv64) has an archive too, with a higher floor: glibc 2.35,
which is Ubuntu 22.04, Debian 13 or newer. CI cross-compiles it against
Ubuntu 22.04 and runs its tests on that release under emulation. It also
builds from source on the board itself — a user has built it on a Milk-V
Pioneer (64 cores at 2 GHz) — and
[cross-compiles on a Mac](COMPILERS.md#linux-on-risc-v-built-on-a-mac).
`gather` runs on the same hand-written coroutine switch as on x86-64 and
ARM64, so it is just as lazy. One thing differs: `--cnp` has no native
stencils for the architecture, so its kernels run interpreted.

**Alpine**, and any other Linux whose C library is musl, has archives of its
own for x86-64 and ARM64, and the one-liner picks them: it asks `ldd` which
libc the system runs on. The glibc archive does not start on musl at all — the
shell says "not found" about a file that is there — and the musl one does not
start on glibc. They are built on Alpine 3.21 and need musl 1.2.5, which is
Alpine 3.21 or newer. `--exe` needs a C++ compiler there too: `apk add g++`.

### Debian and Ubuntu: a `.deb`

The same release as a Debian package, for x86-64 and ARM64, if you would
rather have apt own the files:

```sh
curl -fLO https://github.com/ash/rakupp/releases/latest/download/rakupp-linux-x86_64.deb
sudo apt install ./rakupp-linux-x86_64.deb
```

That installs for every account; `sudo rakupp install --to=site Foo` then
installs a module for every account too ([For every user](#for-every-user)).

On ARM64 the file is `rakupp-linux-aarch64.deb`. It installs `/usr/bin/rakupp`
and `/usr/bin/raku++`, the runtime `--exe` links against in `/usr/lib` and
`/usr/include/rakupp`, and nothing else. There is no `raku` name, because
Debian's `rakudo` package already owns `/usr/bin/raku`. `--exe` needs a C++
compiler: `sudo apt install g++`. The package needs Debian 12 or Ubuntu 22.04
or newer.

It is a file, not an APT repository, so `apt upgrade` does not see new
releases: download the new `.deb` and run the same `apt install` again.
`sudo apt remove rakupp` takes it all away.

Two Linux cases have a route of their own rather than an archive:
[**Nix**](#nix--nixos), which cannot run a generic Linux binary at all, and
[**Guix**](#gnu-guix-linux), which has a channel.

## BSD

OpenBSD has a prebuilt archive, built in a CI virtual machine each release, and
the one-liner finds it:

```sh
curl -fsSL https://raku.online/install.sh | sh
```

On FreeBSD and NetBSD, [build from source](#build-from-source) — the one-liner
says so and prints the three commands rather than downloading something that
cannot run.

## For every user

The one-liner installs for the account that runs it. For a machine where every
account should have rakupp, and the same modules, install it once into a
shared prefix as root:

```sh
curl -fsSL https://raku.online/install.sh | sudo sh -s -- --dir /opt/rakupp --raku-alias --no-path --yes
```

`--no-path` because under `sudo` the `PATH` line would go into root's startup
files and nobody else's. Put the prefix on every account's `PATH` instead. On
Linux, a file in `/etc/profile.d`:

```sh
echo 'export PATH="/opt/rakupp/bin:/opt/rakupp/share/rakupp/site/bin:$PATH"' | sudo tee /etc/profile.d/rakupp.sh
```

On macOS, a file in `/etc/paths.d`:

```sh
printf '/opt/rakupp/bin\n/opt/rakupp/share/rakupp/site/bin\n' | sudo tee /etc/paths.d/rakupp
```

The second directory is where commands installed with modules go. A link
works too: `sudo ln -s /opt/rakupp/bin/rakupp /usr/local/bin/rakupp`, since
rakupp follows a link to where it really lives.

**Modules for everybody** go into the site store, `/opt/rakupp/share/rakupp/site`,
which every account's `use` searches after its own `~/.raku`:

```sh
sudo /opt/rakupp/bin/rakupp install --to=site JSON::Fast
```

The full path because `sudo` does not read the user's `PATH`. A plain `sudo
rakupp install Foo` writes root's own `~/.raku`, which no other account
searches. A user can still install a module into their own `~/.raku`, and
their copy wins. The site store and `--to=site` are new in v5.13.0; on
v5.12.0 and older, `--to=site` is a directory named `site`. More in
[installing for every user](CLI.md#installing-for-every-user).

To upgrade, run the same one-liner again, or `sudo /opt/rakupp/bin/rakupp
upgrade`. To remove it, run
`sudo sh /opt/rakupp/install.sh --uninstall --dir /opt/rakupp`, then delete the
`PATH` file you added.

The `.deb` is a system-wide install by itself: it puts `rakupp` in `/usr/bin`,
and its site store is `/usr/share/rakupp/site`.

### Packaging a module as a deb or rpm

`rakupp install --no-deps` installs one module and none of its dependencies,
so that the package manager can bring those. In the package's build script,
from the module's directory:

```sh
rakupp install --no-deps --to="$DESTDIR/usr/share/rakupp/site" .
```

`$DESTDIR` is the directory the package is built from (`%{buildroot}` in an rpm
spec). Without `--no-deps`, the installer finds no dependencies in that empty
directory and puts a copy of each into the package. The build step and the
tests still run, and use the dependencies installed on the build machine; add
`--no-test` to skip the tests. For every install in a build at once, set
`RAKUPP_INSTALL_NO_DEPS=1`.

Both are new after v5.13.0. More in
[without the dependencies](CLI.md#without-the-dependencies).

## The Unix installer in detail

`tools/install.sh` is POSIX `sh`, so it runs under dash on Debian, ash on
Alpine and `/bin/sh` on the BSDs. It writes nothing outside its prefix and your
shell startup files.

A pipe cannot pass arguments, so options go through `sh -s --`:

```sh
curl -fsSL https://raku.online/install.sh | sh -s -- --raku-alias --prepend
```

| Option | |
|---|---|
| `--version vX.Y.Z` | a particular release instead of the latest |
| `--dir DIR` | install somewhere else (default `$HOME/.rakupp`) |
| `--raku-alias` / `--no-raku-alias` | answer the `raku` question up front (`raku++` is not a question) |
| `--prepend` | put `bin/` *first* on `PATH`, ahead of any other Raku |
| `--no-path` | leave your shell startup files alone |
| `--archive FILE` | install an archive you already downloaded |
| `--skip-checksum` | install without checking the download against its `.sha256` |
| `--uninstall` | remove the prefix and the `PATH` lines |
| `--yes` | never ask anything |

The same four decisions read from the environment, for a box where the
one-liner cannot take arguments: `RAKUPP_VERSION`, `RAKUPP_INSTALL_DIR`,
`RAKUPP_RAKU_ALIAS=1`, `RAKUPP_NO_PATH=1`.

**`PATH`.** The installer writes `<prefix>/env`, a small `sh` snippet that adds
`bin/` to `PATH` if it is not already there, and adds **one line** to each
shell startup file that applies — `~/.profile`, and `~/.zshrc`, `~/.bashrc`,
`~/.bash_profile` or `~/.config/fish/config.fish` as your shell requires:

```sh
. "$HOME/.rakupp/env"  # rakupp
```

Nothing else in those files is touched, and `--uninstall` removes exactly those
lines and leaves every other byte where it was. Re-running the installer adds
nothing a second time.

A startup file is read when a shell starts, so the terminal that ran the
installer still has its old `PATH`. Open a new one, or run that line in it —
the installer prints it for your shell (`source "$HOME/.rakupp/env.fish"` under
fish).

**The other names.** `rakupp` is the engine, the one binary; the other names
are symlinks to it inside `bin/`. `rakupp` finds its runtime relative to its
own executable's real path, so a link there is a complete engine and not a stub
— `raku++ --exe prog.raku` compiles exactly as `rakupp --exe` does. `raku++`,
the product's own name, is always there: nothing else claims it, so it is not a
question, and it is in the release archive itself. It is a symlink or nothing —
on a filesystem that refuses symlinks the installer says so and makes no copy.
`raku` is the one the installer asks about. Both links are relative, so the
prefix can be moved afterwards. If a Rakudo `raku` is already on your `PATH`,
the installer names it and says which of the two will win; `--prepend` swaps
them.

**Undo.** The install leaves a copy of the script in the prefix:

```sh
sh "$HOME/.rakupp/install.sh" --uninstall
```

and the piped form needs nothing on disk:

```sh
curl -fsSL https://raku.online/install.sh | sh -s -- --uninstall
```

The one-liner is also served from the repository, for anyone who would rather
fetch it from GitHub than from the site — the two files are identical, and CI
checks that they stay so:

```sh
curl -fsSL https://raw.githubusercontent.com/ash/rakupp/main/tools/install.sh | sh
```

## Which version

Install a **release**: what the installers, Homebrew, the `.deb`, Docker's
`:latest` and the Releases page hand out. `main` is development: between
releases it carries work in progress, and nothing is promised about it until
it is tagged.

What the version numbers promise:

- **A patch release (`x.y.z`) holds fixes only.** The newest minor gets them,
  cut from a release branch (`release/x.y`) when one is needed, so taking a
  patch release does not bring new features or changed behaviour with it.
  (Before this was written down, a patch release was simply the next tag,
  carrying every commit since the last one: v5.2.1 had 17, features included.)
- **A minor release (`x.y.0`)** adds features and fixes. It does not break
  working programs on purpose; where it changes behaviour, the change is in
  [CHANGELOG.md](../../CHANGELOG.md).
- **Breaking changes come only in a major (`x.0.0`)**, with a deprecation
  warning one minor ahead where that is possible.

"Latest" is the newest release by version: a patch release for an older minor
(a `5.3.1` after `5.4.0`) does not become the latest, so the one-liner,
`rakupp upgrade` and `releases/latest/download/` links keep pointing at the
newest minor. Take an older minor's patch by name: `--version v5.3.1`, or
`ghcr.io/ash/rakupp:5.3`.

## Updating

```sh
rakupp upgrade             # replace this binary with the latest release
rakupp upgrade --check     # what is available; install nothing
```

`rakupp upgrade` is a Raku program carried **inside** the binary, like `rakupp
install` and `rakupp doc`, so it works the same on every platform and there is
no script on disk to keep in step with the engine. It replaces the prefix in
place: same location, same `PATH` entry, `raku++`, and the `raku` name if you
had one. It verifies the download against the published SHA-256 before swapping
anything, and puts the old binary back if the new one does not run.

`--version vX.Y.Z` takes a particular release, including an older one;
`--force` reinstalls the version you already have.

It only updates an install one of the two installers made — the receipt they
leave, `<prefix>/rakupp-install.json`, is how it tells. Any other rakupp belongs
to whatever put it there, and `rakupp upgrade` names that instead of
overwriting it:

| Where it came from | What updates it |
|---|---|
| the one-liner, macOS, Linux and the BSDs | `rakupp upgrade`, or re-run the one-liner |
| the one-liner, Windows | re-run the one-liner; from v5.14.0 on, also `rakupp upgrade` |
| the Windows wizard | the new release's wizard |
| Homebrew | `brew upgrade rakupp` |
| the `.deb` | the new release's `.deb`, through `sudo apt install ./…` again |
| Nix | `nix profile upgrade --no-write-lock-file rakupp` |
| Guix | `guix upgrade rakupp` |
| a source checkout | `git pull && cmake --build build -j 4` |

## Windows

Two installers, both per user, neither needing admin rights. They install to the
same place by default, so pick one per machine rather than layering them.

### The wizard

**[Download rakupp-setup-windows-x64.exe](https://github.com/ash/rakupp/releases/latest/download/rakupp-setup-windows-x64.exe)** — that link always
resolves to the latest release — and run it. It asks for the install location,
makes `raku++.exe` a symlink to `rakupp.exe` where Windows allows one (see
below), offers a checkbox for the command name `raku`, and another for putting
`bin\` on your `PATH` — and it registers with Add/Remove Programs, so it comes
off the way any other Windows program does.

The file is **not code-signed**, so SmartScreen will call the publisher unknown
for as long as it takes the file to earn a reputation: **More info → Run
anyway**. The one-liner below is a script, and no SmartScreen check applies to
it.

It takes Inno Setup's own switches for unattended installs:

```powershell
rakupp-setup-windows-x64.exe /VERYSILENT /TASKS="rakualias,addtopath"
```

`/DIR="C:\rakupp"` picks the location, `/TASKS=""` takes neither checkbox, and
`/ALLUSERS` — from an elevated prompt — installs into Program Files and edits
the machine `PATH` instead of yours.

### One command in PowerShell

```powershell
irm https://raku.online/install-windows.ps1 | iex
```

In a **PowerShell** window — Start menu → "PowerShell", or the PowerShell tab of
Windows Terminal. `irm` and `iex` are PowerShell's own aliases for
`Invoke-RestMethod` and `Invoke-Expression`, so the line means nothing to
`cmd.exe` or to a Unix shell, which answer that there is no such command.

It downloads the latest `rakupp-windows-x64.zip`, checks it against the
published SHA-256, unpacks it into `%LOCALAPPDATA%\Programs\rakupp`, makes
`raku++.exe` a symlink to `rakupp.exe` where Windows allows one, asks whether
you want the engine under the name `raku` as well, and puts `bin\` on your user
`PATH`. Then open a *new* terminal — a running one keeps the environment it
started with.

`| iex` cannot pass arguments. To give the script options, hand it to a script
block instead:

```powershell
& ([scriptblock]::Create((irm https://raku.online/install-windows.ps1))) -RakuAlias -Prepend
```

| Option | |
|---|---|
| `-Version v3.26.0` | a particular release instead of the latest |
| `-Dir C:\rakupp` | install somewhere else |
| `-RakuAlias` / `-NoRakuAlias` | answer the `raku` question up front |
| `-Prepend` | put `bin\` *first* on `PATH`, ahead of any other Raku |
| `-NoPath` | leave `PATH` alone |
| `-Archive <zip>` | install a zip you already downloaded |
| `-SkipChecksum` | install without checking the download against its `.sha256` |
| `-Uninstall` | remove the prefix and the `PATH` entry |
| `-Yes` | never ask anything |

The four decisions worth automating also read from the environment, for a box
where the one-liner cannot take arguments: `RAKUPP_VERSION`,
`RAKUPP_INSTALL_DIR`, `RAKUPP_RAKU_ALIAS=1`, `RAKUPP_NO_PATH=1`.

**The other names.** `rakupp` finds its runtime relative to its own executable,
so another name inside `bin\` is a complete engine, not a stub. `raku++.exe` is
a symlink to `rakupp.exe` or nothing, never a copy: the zip carries none, since
a zip stores no links, and the script, the wizard and `rakupp upgrade` make it.
Windows lets an ordinary user make a symlink only with **Developer Mode** on
(Settings → System → For developers); an elevated prompt always can. Where
neither holds, the install goes ahead without `raku++.exe` and says so — turn
Developer Mode on and re-run it to get the name. `raku.exe`, when asked for, is
a hard link the script makes (a copy, where the filesystem refuses one) and a
copy the wizard installs, which is what lets the wizard own the file for
upgrades and rollback. If a Rakudo `raku` is already on your `PATH`, the script
names it and says which of the two will win; `-Prepend` swaps them.

Nothing is written outside the prefix and `HKCU\Environment`, so neither install
needs elevation — and both come off again. The script's last lines print the
undo command; normally that is the copy of itself it leaves in the prefix:

```powershell
& "$env:LOCALAPPDATA\Programs\rakupp\install-windows.ps1" -Uninstall
```

The script-block form does the same and needs nothing on disk:

```powershell
& ([scriptblock]::Create((irm https://raku.online/install-windows.ps1))) -Uninstall
```

Either takes the prefix's entry back out of `PATH` and leaves the rest of the
value exactly as it found it, then deletes the prefix. The wizard's uninstaller,
in Add/Remove Programs, does the same for a wizard install.

A script *file* is also subject to the execution policy, which the piped
one-liner is not:

```powershell
powershell -ExecutionPolicy Bypass -File .\install-windows.ps1
```

## Docker

Every release is also an image, `ghcr.io/ash/rakupp`, for `linux/amd64` and
`linux/arm64` — so Docker on an Apple Silicon Mac runs it natively. Nothing is
installed on the machine itself:

```sh
docker run --rm -it ghcr.io/ash/rakupp
```

That is the REPL. The engine is the image's entry point, so everything after
the image name is a `rakupp` argument, and `/work` is the working directory —
mount the current one there to run a file from it:

```sh
docker run --rm ghcr.io/ash/rakupp -e 'say 6 * 7'
docker run --rm -v "$PWD:/work" ghcr.io/ash/rakupp script.raku
echo 'say 1 + 2' | docker run --rm -i ghcr.io/ash/rakupp
```

The tags are `latest`, the version (`5.13.0`) and the minor (`5.13`). The image
is the release archive for its architecture, checked against the published
SHA-256 and unpacked into `/opt/rakupp` on `debian:bookworm-slim`, with the
names `raku++` and `raku` beside `rakupp`. Nothing in it is built separately,
so it runs exactly the engine the archive does.

`rakupp install` works inside it — `curl`, `tar` and the CA certificates it
needs are in the image, as are `libffi` and `libssl` for NativeCall and the
OpenSSL-backed modules. Modules go to `/root/.raku`, which lives as long as
the container does; to keep them, build on the image:

```dockerfile
FROM ghcr.io/ash/rakupp:5.2
RUN rakupp install JSON::Fast
COPY . /work
CMD ["main.raku"]
```

There is **no C++ compiler** in the image, so `--exe` has nothing to compile
with. The runtime it links (`lib/`, `include/`) is there, so adding one brings
it back:

```dockerfile
FROM ghcr.io/ash/rakupp:5.2
RUN apt-get update && apt-get install -y --no-install-recommends g++ \
 && rm -rf /var/lib/apt/lists/*
```

To build the image yourself, from a checkout — it downloads the archive, so
the source tree is not read:

```sh
docker build -t rakupp .
docker build --build-arg RAKUPP_VERSION=v5.0.1 -t rakupp:5.0.1 .
```

## Prebuilt archives

Every release ships nine self-contained archives on the
[Releases page](https://github.com/ash/rakupp/releases/latest), each with a
`.sha256` beside it, and each built and smoke-tested in CI on the platform it
targets — except RISC-V, which is cross-compiled and tested under emulation:

| Platform | Archive |
|---|---|
| macOS 11+, Apple Silicon and Intel | `rakupp-macos-universal.tar.gz` — one universal binary for both |
| Linux, x86-64 | `rakupp-linux-x86_64.tar.gz` — static libstdc++, glibc 2.18+ (Ubuntu 14.04, Debian 8 and newer; not CentOS 7) |
| Linux, ARM64 | `rakupp-linux-aarch64.tar.gz` — Raspberry Pi, Graviton, Ampere; glibc 2.18+ |
| Linux, RISC-V | `rakupp-linux-riscv64.tar.gz` — static libstdc++, glibc 2.35+ (Ubuntu 22.04, Debian 13) |
| Linux, x86-64, musl | `rakupp-linux-x86_64-musl.tar.gz` — Alpine 3.21+ and other musl systems; static libstdc++ |
| Linux, ARM64, musl | `rakupp-linux-aarch64-musl.tar.gz` — the same, for ARM64 |
| OpenBSD, x86-64 | `rakupp-openbsd-x86_64.tar.gz` — base clang, for the OpenBSD release it was built on |
| Windows, x64 | `rakupp-windows-x64.zip` — MSVC, static CRT, no redistributable |
| Windows, x64 (MinGW) | `rakupp-windows-x64-mingw.zip` — for a MinGW-w64 / MSYS2 toolchain |

Each archive is also attached under a name that carries the version,
`rakupp-<version>-<platform>`: `rakupp-6.1.0-linux-x86_64.tar.gz` is the same
file as that release's `rakupp-linux-x86_64.tar.gz`. Use the versioned name
when a tool reads the version from the file name, and the plain one for a link
that always means the newest release (`releases/latest/download/…`).

Every installer on this page is this section done for you — download, checksum,
unpack, `PATH`. To do it by hand, unpack keeping the `bin/ lib/ include/`
layout together (that's what `--exe` uses) and put `bin/` on your `PATH`. A
POSIX archive's `bin/` holds `raku++` too, a relative link to `rakupp`; a
Windows zip holds `rakupp.exe` alone, and `mklink raku++.exe rakupp.exe`, run in
`bin\` with Developer Mode on or from an elevated prompt, adds the name.

**Anywhere else** — another BSD, a Linux architecture not listed, a system too
old for the archive — [build from source](#build-from-source). It needs CMake
and a C++17 compiler and nothing else: there are no third-party libraries to
find first, which is what keeps the list above short rather than a matrix.

`rakupp` locates the runtime library `--exe` needs relative to its own binary,
so it works from any directory whether run out of `build/` or from an install
prefix. If you copy the binary somewhere on its own, point it back with
`RAKUPP_HOME=<prefix>`.

`rakupp install` is a Raku program, `install.raku`, and it travels **inside**
the binary. So do `rakupp doc`, together with the two guides it reads, and
`rakupp upgrade`. There is no script to place, no path to get right, and no
version of a tool that can drift from the engine that dispatches to it:

```dockerfile
COPY bin/rakupp /usr/local/bin/rakupp
# that is the whole installer — `rakupp install Foo` works from here
```

The same goes for a lone `rakupp.exe` lifted out of the Windows ZIP, and for
any packaging route that ships `bin/` without `libexec/` — Homebrew's prebuilt
macOS binary does, and it no longer matters.

Up to and including v3.26.0 the script was shipped beside the binary in
`libexec/rakupp/install.raku`, and a binary on its own answered "cannot find
install.raku beside this binary". Nothing is written to `libexec/rakupp/` any
more; a copy left there by an older install is read by nothing, and can be
deleted.

### macOS: “rakupp” Not Opened

The macOS binary is **not notarized**, so Gatekeeper refuses it — “Apple could
not verify “rakupp” is free of malware” — when the archive was downloaded in a
browser and unpacked in Finder. The browser marks the download as quarantined,
and Finder passes the mark on to what it unpacks. `tar` does not, so unpack it
in a terminal:

```sh
tar -xzf ~/Downloads/rakupp-macos-universal.tar.gz -C ~/Downloads
```

If it is unpacked already, click **Done** rather than **Move to Bin**, and take
the mark off. That skips Gatekeeper's check for this directory, so do it only
for an archive that came from the Releases page:

```sh
xattr -dr com.apple.quarantine ~/Downloads/rakupp
```

The one-liner at the top of this page downloads with `curl`, which sets no such
mark, and checks the archive against its `.sha256`.

## Build from source

```sh
# Needs a C++17 compiler + CMake → produces build/rakupp
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4

# Install onto $PATH (binary + the runtime that --exe links against)
cmake --install build --prefix ~/.local   # → ~/.local/{bin,lib,include/rakupp}
                                          #   bin/ holds rakupp and raku++
```

`-j 4` compiles four files at a time: about 45 s on an Apple M3, where a
serial build takes three minutes. With the cores and the memory for eight
compilers, `-j 8` brings it to about 25 s; the floor is the longest single
file, `src/InterpreterCore.cpp`, at about 20 s. A bare `-j`, with no number,
starts every compile at once under the default Makefiles generator.

With Clang, a profile-guided build runs ordinary programs about a fifth faster,
as the macOS and Linux releases do. It takes a second build and a run of the regression
tests, from the top of the checkout (a little over two minutes on an Apple M4):

```sh
sh tools/pgo-profile.sh rakupp.profdata
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DRAKUPP_PGO_PROFILE="$PWD/rakupp.profdata"
cmake --build build -j 4
```

On Linux this also needs `llvm-profdata` and Clang's profile runtime: the
packages `llvm` and `compiler-rt` on Fedora, RHEL and Alpine. A profile fits the
source it was made from: make it again when you update.

On Windows (MSVC), build from a *Developer Command Prompt* and pass the
configuration to the build step — the Visual Studio generator is
multi-config, so `-DCMAKE_BUILD_TYPE` alone is not enough:

```sh
cmake -S . -B build
cmake --build build --config Release      # → build/Release/rakupp.exe
```

## GNU Guix (Linux)

The repository is also a Guix channel
([PR #6](https://github.com/ash/rakupp/pull/6), contributed from outside the
project). Build directly from a checkout:

```sh
guix build -f .guix/modules/rakupp-package.scm
```

or add the channel to `~/.config/guix/channels.scm` and install:

```scm
(channel
  (name 'rakupp)
  (url "https://github.com/ash/rakupp")
  (branch "main"))
```

```sh
guix pull && guix install rakupp
```

## Nix / NixOS

NixOS can't run the generic prebuilt Linux binary (it has no global ELF
interpreter — [issue #5](https://github.com/ash/rakupp/issues/5)), so build
from source through the repository's flake:

```sh
nix run --no-write-lock-file github:ash/rakupp -- -e 'say 42'
```

```sh
nix profile install --no-write-lock-file github:ash/rakupp
```

The repository commits no `flake.lock`, and Nix cannot write one into a flake
it fetched from GitHub. Without `--no-write-lock-file` it stops with `cannot
write modified lock file of flake 'github:ash/rakupp'`; with it, Nix resolves
nixpkgs in memory and goes on.

These commands use two Nix features, `nix-command` and `flakes`, that a stock
Nix or NixOS install leaves off. If Nix answers that an experimental feature is
disabled, put the option straight after `nix`:

```sh
nix --extra-experimental-features 'nix-command flakes' profile install --no-write-lock-file github:ash/rakupp
```

or turn them on for good with `experimental-features = nix-command flakes` in
`~/.config/nix/nix.conf`.

Nix 2.30 renamed `profile install` to `profile add`. The old name still works
there, with a warning that it is a deprecated alias, and it is the only one
that Nix 2.29 and earlier and Lix know.

From a checkout, `nix build` produces `./result/bin/rakupp`.
