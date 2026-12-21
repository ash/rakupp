#!/bin/sh
# Make the profile a profile-guided (PGO) release build uses. Clang only.
#
#   sh tools/pgo-profile.sh [-j N] [-b BUILD-DIR] OUT.profdata
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DRAKUPP_PGO_PROFILE=$PWD/OUT.profdata
#
# Builds an instrumented rakupp for this machine's own architecture (default
# build-pgo-gen/), runs t/regression on it, and merges what it counted. The
# measurements are in docs/dev/findings/pgo-2026-12-21/README.md.
#
# The training set is t/regression because a checkout always has it. Left out:
#   - files that compile a program (--exe and the like): their time goes to the
#     C++ compiler, and an instrumented runtime archive does not link there;
#   - files that share code with a program in tools/bench. The benchmarks must
#     never be trained on, or they measure the training.
# A test that fails here is no error, since the suites judge the build and this
# only watches it run; but if one in twenty fails, something is wrong.
set -eu
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4); gen=build-pgo-gen
while getopts j:b: o; do
  case $o in j) jobs=$OPTARG;; b) gen=$OPTARG;; *) exit 2;; esac
done
shift $((OPTIND - 1))
[ $# -eq 1 ] || { sed -n '2,5p' "$0"; exit 2; }
case $1 in /*) out=$1;; *) out=$PWD/$1;; esac
cd "$(dirname "$0")/.."
case $gen in /*) ;; *) gen=$PWD/$gen;; esac

profdata=$(xcrun -f llvm-profdata 2>/dev/null || command -v llvm-profdata) ||
  { echo "pgo-profile: no llvm-profdata" >&2; exit 1; }
work=$(mktemp -d "${TMPDIR:-/tmp}/rakupp-pgo.XXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/raw" "$work/log"

# (cnp_extract runs while building and is instrumented too: its counts go nowhere)
export LLVM_PROFILE_FILE="$work/build-%m.profraw"
cmake -S . -B "$gen" -DCMAKE_BUILD_TYPE=Release -DRAKUPP_PGO_GENERATE=ON
cmake --build "$gen" -j "$jobs" --target rakupp

grep -LE -e '--(exe|aot|slim|bundle|standalone)' t/regression/*.raku |
  grep -v -e '/append-shapes-linear\.' -e '/cat-assign-shapes\.' -e '/object-kernel\.' > "$work/list"
cat > "$work/one" <<'ONE'
#!/bin/sh
# perl for the time limit: macOS has no timeout(1)
if perl -e 'alarm 60; exec @ARGV' "$PGO_BIN" "$1" > "$PGO_WORK/log/${1##*/}" 2>&1 < /dev/null
then echo ok; else echo "failed $1"; fi
ONE
chmod +x "$work/one"
export PGO_BIN="$gen/rakupp" PGO_WORK="$work"
export LLVM_PROFILE_FILE="$work/raw/r-%8m.profraw"
xargs -P "$jobs" -n 1 "$work/one" < "$work/list" > "$work/results" 2>/dev/null || true
total=$(wc -l < "$work/list" | tr -d ' '); bad=$(grep -c '^failed' "$work/results" || true)
echo "pgo-profile: trained on $total files, $bad of them failed"
grep '^failed' "$work/results" | head -20 || true
[ "$total" -gt 500 ] && [ $((bad * 20)) -lt "$total" ] || { echo "pgo-profile: not a profile to build from" >&2; exit 1; }
"$profdata" merge -o "$out" "$work"/raw/*.profraw
ls -l "$out"
