#!/bin/sh
# The last step of a release: check that everything is here, then make it
# public in one go. The `publish` job in .github/workflows/release.yml runs it
# after every build has finished.
#
#   sh tools/ci-publish.sh check   <tag> <version> <dir>
#   sh tools/ci-publish.sh release <tag> <latest: true|false> <dir>
#
# check compares <dir> with tools/release-files.txt and every file with its
# .sha256. release does the check's opposite half: versioned copies, then the
# GitHub release. `gh release create` with files makes a DRAFT, uploads into
# it and publishes it last, so nobody ever sees a release with a file missing
# -- the installers follow "latest", and on 2026-12-24 a release that filled up
# in public gave them 404 for hours (docs/dev/plans/RELEASE-PLAN.md).
#
# POSIX sh; needs gh for release only, so check runs anywhere.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
list=${RELEASE_FILES:-$here/release-files.txt}

sum_of() { # file -> its SHA-256
    if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi |
        cut -c1-64
}

check() { # tag version dir
    tag=$1 ver=$2 dir=$3 bad=0 n=0
    known=$(mktemp)
    trap 'rm -f "$known"' EXIT
    # (a branch name may hold a slash, which no file name does)
    pats=$(grep -v '^#' "$list" | grep . | sed -e "s|@V@|$ver|g" -e "s|@TAG@|$tag|g")
    set -f      # the patterns are matched against <dir>, never against here
    for pat in $pats; do
        found=0
        set +f
        for f in "$dir"/$pat; do
            [ -f "$f" ] || continue
            found=$((found + 1))
            echo "${f##*/}" >> "$known"
            case $f in *.whl) continue ;; esac
            if [ ! -f "$f.sha256" ]; then
                echo "no checksum: ${f##*/}.sha256"; bad=1; continue
            fi
            echo "${f##*/}.sha256" >> "$known"
            # A bare hash, upper case, from Windows; "<hash>  <file>" elsewhere.
            want=$(tr -d '\r' < "$f.sha256" | grep -o '[0-9A-Fa-f]\{64\}' | head -1 | tr 'A-F' 'a-f')
            got=$(sum_of "$f")
            if [ "$want" != "$got" ]; then
                echo "checksum mismatch: ${f##*/} (its .sha256 says $want, it is $got)"; bad=1
            fi
        done
        set -f
        case $found in
            1) n=$((n + 1)) ;;
            0) echo "missing: $pat"; bad=1 ;;
            *) echo "$found files match $pat, and one should"; bad=1 ;;
        esac
    done
    set +f
    for f in "$dir"/*; do
        grep -qxF "${f##*/}" "$known" || { echo "not in release-files.txt: ${f##*/}"; bad=1; }
    done
    if [ "$bad" != 0 ]; then
        echo "ci-publish: the files above are wrong; nothing is published" >&2
        return 1
    fi
    echo "ci-publish: all $n files are here, and every checksum matches"
}

release() { # tag latest dir
    tag=$1 latest=$2 dir=$3
    case $latest in true|false) ;; *) echo "ci-publish: latest is '$latest'" >&2; return 1 ;; esac
    (cd "$dir" && sh "$here/ci-versioned-assets.sh" "$tag" rakupp-*)
    if gh release view "$tag" >/dev/null 2>&1; then
        # Made by hand, or by a run that got this far: fill it, then mark it.
        gh release upload "$tag" --clobber "$dir"/rakupp-* "$dir"/rakulang-* "$dir"/rakujs-* "$dir"/versioned/*
        gh release edit "$tag" --draft=false --latest="$latest"
    else
        gh release create "$tag" --verify-tag --title "$tag" --notes '' --latest="$latest" \
            "$dir"/rakupp-* "$dir"/rakulang-* "$dir"/rakujs-* "$dir"/versioned/*
    fi
}

case ${1-} in
    check)   [ $# = 4 ] || { echo 'usage: ci-publish.sh check <tag> <version> <dir>' >&2; exit 2; }
             check "$2" "$3" "$4" ;;
    release) [ $# = 4 ] || { echo 'usage: ci-publish.sh release <tag> <true|false> <dir>' >&2; exit 2; }
             release "$2" "$3" "$4" ;;
    *)       echo 'usage: ci-publish.sh check|release ...' >&2; exit 2 ;;
esac
