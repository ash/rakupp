#!/bin/sh
# Copies release assets under versioned names, for installers that read the
# version from the file name (rakupp-linux-x86_64.tar.gz ->
# rakupp-6.1.0-linux-x86_64.tar.gz). The unversioned names stay the primary
# assets: install.sh, install-windows.ps1, `rakupp upgrade` and the Dockerfile
# all fetch releases/latest/download/rakupp-<platform>.*, a link that must not
# change per release. These copies are an addition, never a replacement.
#
#   sh tools/ci-versioned-assets.sh <version> <file>...
#
# <version> is the tag without its leading v. Each <file> named rakupp-X is
# copied to versioned/rakupp-<version>-X, and a <file>.sha256 beside it gets a
# copy that names the new file (coreutils-style sidecars carry the file name;
# the Windows ones are a bare hash and copy unchanged). versioned/ keeps the
# copies apart from the release globs that already match rakupp-*.
set -eu
ver=${1:?usage: ci-versioned-assets.sh <version> <file>...}
shift
ver=${ver#v}
case $ver in
    [0-9]*.[0-9]*.[0-9]*) ;;
    *) echo "ci-versioned-assets: '$ver' is not a version" >&2; exit 1 ;;
esac
mkdir -p versioned
n=0
for f in "$@"; do
    [ -f "$f" ] || continue          # an unmatched glob, e.g. no .deb off Linux
    case $f in *.sha256) continue ;; esac
    base=${f##*/}
    case $base in
        rakupp-*) new=rakupp-$ver-${base#rakupp-} ;;
        *) echo "ci-versioned-assets: $base does not start with rakupp-" >&2; exit 1 ;;
    esac
    cp "$f" "versioned/$new"
    if [ -f "$f.sha256" ]; then
        sed "s|$base|$new|" "$f.sha256" > "versioned/$new.sha256"
    fi
    n=$((n + 1))
done
[ "$n" -gt 0 ] || { echo "ci-versioned-assets: no assets given" >&2; exit 1; }
ls -l versioned
