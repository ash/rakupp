#!/bin/zsh
# Recursion: bytes of memory a call level takes, and how deep a plain
# recursion goes before "Too many levels of recursion".
#
#   ./stack.zsh [-o OUT.tsv]
#
# Bytes a level are the peak RSS at 2N levels minus the peak RSS at N, over N
# (N = 20,000, which every lane reaches). The depth is the last rung of the
# ladder below that ran to its answer; the ladder is fine where rakupp stops
# today and ends at the plan's target of a million.
# Columns: shape lane bytes_level deepest ms_at_deepest rss_mib_at_deepest.
zmodload zsh/datetime
here=${0:A:h}
repo=${here:h:h:h:h}
RAKUPP=${RAKUPP:-$repo/build/rakupp}
RAKUDO=${RAKUDO:-$HOME/.rakubrew/versions/moar-2026.11/install/bin/rakudo}
out=/dev/stdout
while getopts o: f; do case $f in o) out=$OPTARG ;; esac; done
tmp=$(mktemp -d ${TMPDIR:-/tmp}/stack.XXXXXX)
N=20000
shapes=(
  'sub'         'sub d($n) { $n == 0 ?? 0 !! 1 + d($n - 1) }; say d(N)'
  'sub-block'   'sub d($n) { my $r = 0; if $n > 0 { $r = 1 + d($n - 1) }; $r }; say d(N)'
  'method'      'class C { method d($n) { $n == 0 ?? 0 !! 1 + self.d($n - 1) } }; say C.d(N)'
  'multi'       'multi d(0) { 0 }; multi d($n) { 1 + d($n - 1) }; say d(N)'
  'closure'     'my &d; &d = -> $n { $n == 0 ?? 0 !! 1 + d($n - 1) }; say d(N)'
)
run() {   # lane file -> sets rss (bytes), ms, rc
  local t0=$EPOCHREALTIME
  case $1 in
    interp) /usr/bin/time -l $RAKUPP $2 >$tmp/out 2>$tmp/err </dev/null ;;
    walk)   RAKUPP_NO_KERNELS=1 /usr/bin/time -l $RAKUPP $2 >$tmp/out 2>$tmp/err </dev/null ;;
    rakudo) /usr/bin/time -l $RAKUDO $2 >$tmp/out 2>$tmp/err </dev/null ;;
  esac
  rc=$?
  ms=$(( (EPOCHREALTIME - t0) * 1000 ))
  rss=$(awk '/maximum resident set size/ {print $1}' $tmp/err)
}
print "shape\tlane\tbytes_level\tdeepest\tms\trss_mib" > $out
for name code in $shapes; do
  for lane in interp walk rakudo; do
    typeset -A r
    for k in 1 2; do
      print -r -- "${code//N/$((N * k))}" > $tmp/s.raku
      run $lane $tmp/s.raku; r[$k]=$rss
    done
    deepest=0; dms=0; drss=0
    for depth in 25000 40000 49000 60000 80000 99000 250000 500000 1000000; do
      print -r -- "${code//N/$depth}" > $tmp/s.raku
      run $lane $tmp/s.raku
      [[ $rc == 0 && "$(<$tmp/out)" == $depth ]] || break
      deepest=$depth; dms=$ms; drss=$rss
    done
    printf "%s\t%s\t%.0f\t%d\t%.0f\t%.0f\n" $name $lane $(( (r[2] - r[1]) * 1.0 / N )) $deepest $dms $(( drss / 1048576.0 )) >> $out
  done
done
