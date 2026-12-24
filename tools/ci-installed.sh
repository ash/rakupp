#!/bin/sh
# Installs Raku++ the way the README tells people to, from the public addresses,
# and checks what came. .github/workflows/installed.yml runs it on every
# platform install.sh serves, after a release and every night.
#
#   sh tools/ci-installed.sh <the release users should get> <the one before it>
#   sh tools/ci-installed.sh v5.13.0 v5.12.0
#
# It uses $HOME as a user would: on a machine that is not thrown away
# afterwards, give it another one (HOME=$(mktemp -d) sh tools/ci-installed.sh ...).
set -eu
want=${1:?usage: ci-installed.sh <tag> <previous tag>}
prev=${2:?usage: ci-installed.sh <tag> <previous tag>}
site=https://raku.online/install.sh

bad() { echo "ci-installed: $*" >&2; exit 1; }
is_version() { # rakupp tag
    got=$("$1" --version | sed -n '1s/^Raku++ \([^ ]*\).*/v\1/p')
    [ "$got" = "$2" ] || bad "$1 is $got, and $2 was due"
    echo "    it is $got"
}

echo "== the install command, as the README has it"
curl -fsSL $site | sh
rakupp=$HOME/.rakupp/bin/rakupp
is_version "$rakupp" "$want"
printf 'say "primes to 100: ", (1..100).grep(*.is-prime).elems;\n' > "$HOME/ci-installed.raku"
got=$("$rakupp" "$HOME/ci-installed.raku")
[ "$got" = 'primes to 100: 25' ] || bad "a program printed [$got]"
found=$(PATH=/usr/bin:/bin sh -c '. "$HOME/.rakupp/env"; command -v rakupp')
[ "$found" = "$rakupp" ] || bad "a new shell finds rakupp at [$found]"

echo "== the release before it, then rakupp upgrade"
curl -fsSL $site | sh -s -- --version "$prev" --dir "$HOME/.rakupp-before" --no-path --yes
is_version "$HOME/.rakupp-before/bin/rakupp" "$prev"
"$HOME/.rakupp-before/bin/rakupp" upgrade
is_version "$HOME/.rakupp-before/bin/rakupp" "$want"
echo "ci-installed: both ways give $want"
