#!/bin/zsh
# Which C++ functions hold the stack of one Raku call level.
#
#   ./frames.zsh FILE.raku          # needs the -g build in build-g (see README)
#
# The program must call sleep() at the point of interest, for instance at the
# bottom of a recursion a few levels deep:
#
#   sub d($n) { $n == 0 ?? (sleep(0.001); 0) !! 1 + d($n - 1) }; say d(6)
#
# lldb stops in nanosleep and prints every frame with the bytes it holds. The
# lines between two appearances of the same function are one level. Runs on
# the tree walk (RAKUPP_NO_KERNELS=1) unless LANE=interp is set.
here=${0:A:h}
repo=${here:h:h:h:h}
RAKUPP_G=${RAKUPP_G:-$repo/build-g/rakupp}
[[ -x $RAKUPP_G ]] || { print -u2 "no $RAKUPP_G: build it first (README, 'A profile needs')"; exit 1 }
[[ ${LANE:-walk} == walk ]] && export RAKUPP_NO_KERNELS=1
lldb -b -o "command script import $here/frames.py" -o 'breakpoint set -n nanosleep' \
     -o run -o frames -o kill -- $RAKUPP_G "$@" 2>&1 |
  awk '/^\(lldb\) frames/ {on = 1; next} /^\(lldb\)/ {on = 0} on'
