# Plan: releases people can rely on

*Written 2026-12-24, on the day of v5.13.0, before any change to the
workflow. The steps of a release are in [RELEASING.md](../RELEASING.md); this
is about what those steps leave to luck. Steps 1 to 3 were written the same
day and have not run on GitHub yet: the trial run before the next release
(`gh workflow run release.yml`) is the first test of the `publish` job, and the
Windows half of steps 2 and 3 has been run nowhere.*

## Why now

People install Raku++ with one command and expect it to work at any moment.
On 24 December it did not:

| Time (UTC) | |
|---|---|
| 10:11 | `v5.13.0` is pushed |
| 10:23 | the OpenBSD build finishes first, creates the release and makes it latest |
| 10:26 | GitHub cancels the macOS build: no runner took it in 15 minutes |
| 10:29 | a user on Linux x86-64 runs the install command and gets a 404 |

    curl -fsSL https://raku.online/install.sh | sh
    curl: (22) The requested URL returned error: 404

`install.sh`, `install-windows.ps1` and `rakupp upgrade` all follow the latest
release. That morning's trial run took between 12 minutes and an hour and a
half, depending on the platform, so every release so far has had such a gap.
A build that fails makes the gap last until somebody restarts it. We heard of
this one because the user wrote to us.

## The order

| | What | When |
|---|---|---|
| 1 | Publish a release only when it is complete | written, to be tried on GitHub |
| 2 | Run the real install commands after publishing, and every night | written, to be tried on GitHub |
| 3 | An installer that explains a missing archive | written; reaches raku.online with the next release |
| 4 | A release candidate before each minor release | to decide |
| 5 | Rules for changes that break programs | to decide |
| 6 | Homebrew and PyPI without hand work | later |

## 1. Publish only when complete

*Written: the `publish` job in `release.yml`, `tools/ci-publish.sh`,
`tools/release-files.txt`, and a gate for them, `t/unix/publish.sh`.*

Five steps in `release.yml` said "Attach to Release", and each could create the
release. Instead:

- each build uploads its files as a workflow artifact and touches no release;
- one `publish` job needs every build. It downloads the artifacts, compares
  the file names with a list kept in the repository, checks each `.sha256`,
  creates the release with all the files, and makes it latest if
  `release-meta` says the tag is the newest;
- `docker` needs `publish`, since it downloads from the public release.

With a build missing, `publish` does not run and latest stays where it was.
`gh run rerun ID --failed` then builds the missing part and publishes.

A draft release that the builds fill would also work. It is second choice:
several builds may each create a draft for the same tag, and a draft's files
have no public address for `docker` to use.

**Done when** a release with one build cancelled leaves latest alone, and its
rerun publishes everything. Try it on a tag such as `v0.0.0-test1` in a fork,
not here.

## 2. Test what users run

*Written: `.github/workflows/installed.yml` and `tools/ci-installed.sh`. The
script passes on macOS for v5.13.0 and fails for v99.0.0.*

A workflow, started after `publish` and every night, on Linux x86-64 and
arm64, Alpine, macOS and Windows:

- the install command exactly as README prints it, then `rakupp --version`
  and one program;
- the same with `--version` and the previous release, then `rakupp upgrade`;
- on a release, that the version installed is the tag.

The builds test the archive they made. Nothing today tests the address, the
copy of the installer on raku.online and the archive together.

**Done when** the workflow is green on the current release and goes red when
pointed at a version that does not exist.

## 3. An installer that explains itself

*Written, with checks in `t/unix/install.sh`, `t/windows/install.ps1` and
`t/regression/rakupp-upgrade.raku`.*

When the latest release had no archive for the machine, `install.sh` and
`install-windows.ps1` printed the curl error only. They should say:

    rakupp install: v5.14.0 has no rakupp-linux-x86_64.tar.gz.
    It may still be on its way. To install the release before it:
        curl -fsSL https://raku.online/install.sh | sh -s -- --version v5.13.0

`tools/upgrade.raku` asked for the latest tag and then downloaded from
`latest/download`, two questions that may get different answers. It should
download from the tag it was given, and leave the installed version in place
with the same message when the archive is missing.

The site's copies change with the release, not before
([RELEASING.md](../RELEASING.md) says why).

**Done when** a regression case for each of the three runs against an address
without the archive.

## 4. Release candidates (to decide)

`vX.Y.0-rc1` a day or two before a minor release runs the whole pipeline on
the real tag path and gives users something to try. `release-meta` already
keeps a tag with a suffix from becoming latest. Missing: marking it as a
pre-release, a line in INSTALL.md on how to install one, and a check that the
Docker job gives such a tag no `X.Y` image tag.

v5.13.0 needed three fixes between the first trial run and the tag: the
Windows link, a header on Linux, and an entry in the TSan list.

**To decide:** for every minor release, or only for large ones.

## 5. Changes that break programs (to decide)

v5.13.0 removed `--jit` in a minor release, with a message that names its
replacement but no release in which it still worked and warned. Proposed:

- an option, a variable or a documented function is deprecated for one minor
  release, with a warning, before it goes;
- an answer that changes because Rakudo's differs is a fix and needs no
  notice, but the CHANGELOG names the ones likely to be met;
- every CHANGELOG entry starts with "Before you upgrade", if only to say that
  there is nothing;
- a serious bug in a release gets a patch release from its branch within days.
  RELEASING.md has the steps.

**To decide:** whether one release of warning is enough, given that minor
releases have come four days to sixteen days apart lately.

## 6. After the tag

By hand today: the Homebrew formula, PyPI, and raku.online.

- **Homebrew**: a job after `publish` writes the version, the addresses and the
  checksums into the formula, and opens a pull request in the tap. It needs a
  token for that repository.
- **PyPI**: stays a decision, as `pypi.yml` explains. The release job can print
  the command to run.
- **raku.online**: measuring needs the machine the other points were measured
  on, so it stays by hand. The version figures on the front and install pages
  can come from one file that the build fills in.
