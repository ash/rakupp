#!/bin/zsh
# Whole programs: wall time, instructions retired and peak RSS of each given
# program on each lane, one TSV row a program and lane.
#
#   ./progs.zsh [-l interp,walk,cnp,rakudo] [-r REPS] [-o OUT.tsv] FILE.raku ...
#
# Lanes as in ops.zsh. Columns: name lane ms instructions peakRSS-KiB md5 status.
# ms is the best of REPS runs (default 3), instructions the fewest. A program
# is run with stdin from /dev/null and no arguments.
zmodload zsh/datetime
here=${0:A:h}
repo=${here:h:h:h:h}
RAKUPP=${RAKUPP:-$repo/build/rakupp}
RAKUDO=${RAKUDO:-$HOME/.rakubrew/versions/moar-2026.11/install/bin/rakudo}
lanes=(interp walk cnp rakudo); reps=3; out=/dev/stdout
while getopts l:r:o: f; do
  case $f in
    l) lanes=(${(s:,:)OPTARG}) ;;
    r) reps=$OPTARG ;;
    o) out=$OPTARG ;;
  esac
done
shift $((OPTIND - 1))
tmp=$(mktemp -d ${TMPDIR:-/tmp}/progs.XXXXXX)

print "name\tlane\tms\tinstructions\trss_kib\tmd5\tstatus" > $out
for file in "$@"; do
  name=${file:t:r}
  for lane in $lanes; do
    best=999999999; bins=999999999999999; brss=0; ok=ok
    for r in {1..$reps}; do
      t0=$EPOCHREALTIME
      case $lane in
        interp) /usr/bin/time -l $RAKUPP $file >$tmp/out 2>$tmp/err </dev/null ;;
        walk)   RAKUPP_NO_KERNELS=1 /usr/bin/time -l $RAKUPP $file >$tmp/out 2>$tmp/err </dev/null ;;
        cnp)    /usr/bin/time -l $RAKUPP --cnp $file >$tmp/out 2>$tmp/err </dev/null ;;
        rakudo) /usr/bin/time -l $RAKUDO $file >$tmp/out 2>$tmp/err </dev/null ;;
      esac
      rc=$?
      t1=$EPOCHREALTIME
      (( rc != 0 )) && ok="rc=$rc"
      ms=$(( (t1 - t0) * 1000 ))
      ins=$(awk '/instructions retired/ {print $1}' $tmp/err)
      rss=$(awk '/maximum resident set size/ {print int($1/1024)}' $tmp/err)
      (( ms < best )) && best=$ms
      [[ -n $ins ]] && (( ins < bins )) && bins=$ins
      [[ -n $rss ]] && (( rss > brss )) && brss=$rss
    done
    sum=$(md5 -q $tmp/out)
    printf "%s\t%s\t%.1f\t%d\t%d\t%s\t%s\n" $name $lane $best $bins $brss ${sum[1,8]} $ok >> $out
  done
done
