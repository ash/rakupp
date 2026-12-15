#!/bin/zsh
# What one statement executes, instruction by instruction: lldb single-steps
# the -g build from a breakpoint and the trace is cut at each return to it.
#
#   ./steps.zsh [-w] [-b FUNCTION] [-i IGNORE] [-n INSTRUCTIONS] [-o TRACE] FILE.raku [K [FN…]]
#
# With the default breakpoint, rakupp::Interpreter::exec, a period is one
# statement. Without K every period is listed with its size and its largest
# functions; with K that period is given by function and in order; with
# function names after K, by source line within them.
#
# -w runs with RAKUPP_NO_KERNELS=1 (the tree walk). -i skips that many arrivals
# first, so the trace starts in the loop and not in the set-up; make the loop
# long enough to be still running then. About 100 instructions a second.
# Needs build-g/rakupp (see prof.zsh). The counts are exact: `$y = 3` in a loop
# body is 559 here and 560 by `ops.zsh`.
#
# An existing trace is read again with
#   python3 -I steps.py TRACE [K [FN…]]
here=${0:A:h}
repo=${here:h:h:h:h}
G=${RAKUPP_G:-$repo/build-g/rakupp}
fn=rakupp::Interpreter::exec; skip=3000; n=6000; walk=0; out=
while getopts wb:i:n:o: f; do
  case $f in
    w) walk=1 ;; b) fn=$OPTARG ;; i) skip=$OPTARG ;; n) n=$OPTARG ;; o) out=$OPTARG ;;
  esac
done
shift $((OPTIND - 1))
[[ -n $out ]] || out=$(mktemp ${TMPDIR:-/tmp}/steps.XXXXXX)
env=(); (( walk )) && env=(-o "settings set target.env-vars RAKUPP_NO_KERNELS=1")
lldb -b -o "command script import $here/steps.py" $env \
  -o "breakpoint set -n '$fn' -i $skip" -o run -o "steps $n $out" -o kill -- $G $1 >/dev/null 2>&1
[[ -s $out ]] || { print -u2 "steps: no trace (did the program end before arrival $skip at $fn?)"; exit 1 }
shift
python3 -I $here/steps.py $out "$@"
