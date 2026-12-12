#!/bin/zsh
# Growth of each scaling.spec shape between n and 8n, in instructions retired
# above an empty program's.   ./scaling.zsh [-o OUT.tsv] [-b BIN] [NAME-REGEX]
# Columns: name n ins(n) ins(8n) growth ms(8n) verdict. A shape whose n-run is
# costs less than the empty program has its n quadrupled, up to four times.
zmodload zsh/datetime
here=${0:A:h}
repo=${here:h:h:h:h}
bin=${RAKUPP:-$repo/build/rakupp}; out=/dev/stdout
while getopts o:b: f; do case $f in o) out=$OPTARG ;; b) bin=$OPTARG ;; esac; done
shift $((OPTIND - 1))
want=${1:-.}
tmp=$(mktemp -d ${TMPDIR:-/tmp}/scaling.XXXXXX)

run() {   # code -> r_ins r_ms r_ok
  print -r -- "$1" > $tmp/s.raku
  local t0=$EPOCHREALTIME
  /usr/bin/time -l $bin $tmp/s.raku >$tmp/out 2>$tmp/err </dev/null; local rc=$?
  r_ms=$(( (EPOCHREALTIME - t0) * 1000 ))
  r_ins=$(awk '/instructions retired/ {print $1}' $tmp/err)
  r_ok=ok; (( rc != 0 )) && r_ok="rc=$rc"
}
run ''; base=$r_ins
print "name\tn\tins_n\tins_8n\tgrowth\tms_8n\tverdict" > $out
grep -v '^#' $here/scaling.spec | grep '@@' | while IFS= read -r line; do
  name=${line%%@@*}; rest=${line#*@@}
  n=${rest%%@@*};    code=${rest#*@@}
  name=${name// /};  n=${n// /}
  [[ $name =~ $want ]] || continue
  run "${code//@N@/$n}"; a=$(( r_ins - base )); ok=$r_ok
  for grow in 1 2 3 4; do
    (( a >= base || r_ms > 1500 )) && break
    n=$(( n * 4 )); run "${code//@N@/$n}"; a=$(( r_ins - base )); ok=$r_ok
  done
  run "${code//@N@/$((n * 8))}"; b=$(( r_ins - base )); [[ $r_ok != ok ]] && ok=$r_ok
  g=$(( b * 1.0 / (a > 0 ? a : 1) ))
  v=linear; (( g > 16 )) && v=SUPERLINEAR; (( g > 40 )) && v=QUADRATIC; [[ $ok != ok ]] && v=$ok
  printf "%s\t%d\t%d\t%d\t%.1f\t%.0f\t%s\n" $name $n $a $b $g $r_ms $v >> $out
done
