#!/bin/sh
# The push gate: no file of Roast that the newest release passed may fail now.
#
#   sh tools/roast-gate.sh [-j N] [RAKUPP]        # default: build/rakupp
#   sh tools/roast-gate.sh --rev                  # print the Roast revision it wants
#
# The baseline is docs/status/roast-lists/vX.Y.Z.list, the newest one, and Roast
# is taken at the revision that list was measured at (its .meta says which), so
# an upstream change to Roast cannot turn a push red. A release that archives its
# list moves both.
#
# ROAST=DIR uses that checkout as it stands. Without it the script clones Roast
# at the wanted revision into $TMPDIR, once.
#
# A few files measure wall time and lose under load, so a file that is missing
# from the list is run again with nothing beside it, three times at most and
# with a minute instead of the harness's ten seconds. One that passes then is
# reported and does not fail the gate. More than 40 missing files is not load,
# and nothing is run again.
#
# Exit code: 0 nothing lost, 1 files lost, 2 the gate could not run.
set -u

jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
want_rev=false
while [ $# -gt 0 ]; do
    case $1 in
        -j)    jobs=${2-}; shift 2 || exit 2 ;;
        --rev) want_rev=true; shift ;;
        -*)    sed -n '4,5p' "$0" >&2; exit 2 ;;
        *)     break ;;
    esac
done
repo=$(cd "$(dirname "$0")/.." && pwd)
rakupp=${1-$repo/build/rakupp}

# Numeric fields, not `sort -V`: v5.12.0 is newer than v5.9.0.
version=$(ls "$repo/docs/status/roast-lists" |
          sed -n 's/^v\([0-9][0-9]*\.[0-9][0-9]*\.[0-9][0-9]*\)\.list$/\1/p' |
          sort -t. -k1,1n -k2,2n -k3,3n | tail -1)
baseline=$repo/docs/status/roast-lists/v$version.list
rev=$(sed -n 's/.*| roast \([0-9a-f]\{7,40\}\).*/\1/p' "$baseline.meta" | head -1)
if [ -z "$version" ] || [ -z "$rev" ] || [ ! -s "$baseline" ]; then
    echo "roast-gate: no usable baseline in docs/status/roast-lists" >&2
    exit 2
fi
if $want_rev; then echo "$rev"; exit 0; fi
[ -x "$rakupp" ] || { echo "roast-gate: no rakupp at $rakupp" >&2; exit 2; }

if [ -z "${ROAST-}" ]; then
    ROAST=${TMPDIR:-/tmp}/rakupp-roast-gate-$rev
    if [ ! -f "$ROAST/spectest.data" ]; then
        rm -rf "$ROAST"
        git clone -q --filter=blob:none --no-checkout https://github.com/Raku/roast.git "$ROAST" &&
            git -C "$ROAST" checkout -q "$rev" || {
                echo "roast-gate: could not fetch Roast at $rev" >&2
                exit 2
            }
    fi
fi
export ROAST
echo "roast-gate: against v$version.list ($(grep -c . "$baseline") files), Roast $rev"

work=$(mktemp -d) || exit 2
trap 'rm -rf "$work"' EXIT
"$rakupp" "$repo/tools/run-roast.raku" -j="$jobs" --failed --list="$work/got" || {
    echo "roast-gate: the harness itself failed" >&2
    exit 2
}
[ -s "$work/got" ] || { echo "roast-gate: the run produced no list" >&2; exit 2; }

# LC_ALL=C on these alone: exported, it would reach the tests.
LC_ALL=C sort "$baseline" > "$work/want"
LC_ALL=C sort "$work/got" > "$work/have"
LC_ALL=C comm -23 "$work/want" "$work/have" > "$work/lost"
if [ ! -s "$work/lost" ]; then
    echo "roast-gate: ok, nothing lost"
    exit 0
fi

n=$(grep -c . "$work/lost")
if [ "$n" -gt 40 ]; then
    echo "roast-gate: FAIL, $n files lost:"
    cat "$work/lost"
    exit 1
fi

echo "roast-gate: $n lost in the full run; running each alone"
: > "$work/still"
while read -r file; do
    verdict=lost
    for try in 1 2 3; do
        # A PATTERN is a substring, so the list is asked for the exact path.
        ROAST_TIMEOUT=60 "$rakupp" "$repo/tools/run-roast.raku" -j=1 --failed --list="$work/one" "$file" \
            > "$work/log" 2>&1 < /dev/null
        if grep -qxF "$file" "$work/one" 2>/dev/null; then verdict="passes alone (try $try)"; break; fi
        rm -f "$work/one"
    done
    echo "  $file: $verdict"
    if [ "$verdict" = lost ]; then
        echo "$file" >> "$work/still"
        sed -n '/^Files not fully passing/,$p' "$work/log"
    elif [ "${GITHUB_ACTIONS-}" = true ]; then
        echo "::warning::Roast: $file failed in the full run and passes alone"
    fi
done < "$work/lost"

if [ -s "$work/still" ]; then
    echo "roast-gate: FAIL, $(grep -c . "$work/still") files lost since v$version:"
    cat "$work/still"
    exit 1
fi
echo "roast-gate: ok, nothing lost"
