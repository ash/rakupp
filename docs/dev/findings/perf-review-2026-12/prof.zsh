#!/bin/zsh
# Self time per function (or per source line) of a rakupp run, from macOS
# `sample` on the -g build.
#
#   ./prof.zsh [-w] [-n TOP] [-m func|line] [-s SECONDS] FILE.raku | -e CODE
#
# -w runs with RAKUPP_NO_KERNELS=1 (the tree walk). Needs build-g/rakupp:
#   cmake -S . -B build-g -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-g
#   cmake --build build-g --target rakupp -j10
# The program must run for longer than 1 + SECONDS; a probe is looped for that.
here=${0:A:h}
repo=${here:h:h:h:h}
G=${RAKUPP_G:-$repo/build-g/rakupp}
top=25; mode=func; secs=3; walk=0; code=()
while getopts wn:m:s:e: f; do
  case $f in
    w) walk=1 ;; n) top=$OPTARG ;; m) mode=$OPTARG ;; s) secs=$OPTARG ;; e) code=(-e $OPTARG) ;;
  esac
done
shift $((OPTIND - 1))
out=$(mktemp ${TMPDIR:-/tmp}/prof.XXXXXX)
if (( walk )); then RAKUPP_NO_KERNELS=1 $G $code "$@" >/dev/null 2>&1 &
else $G $code "$@" >/dev/null 2>&1 &
fi
pid=$!
sleep 1
sample $pid $secs -mayDie -f $out >/dev/null 2>&1
kill $pid 2>/dev/null
python3 -I $here/selfline.py $out $top $mode
