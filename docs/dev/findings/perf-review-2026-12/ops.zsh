#!/bin/zsh
# Per-operation costs: runs every probe of ops.spec at N and 2N on each lane and
# prints one TSV row a probe and lane. See ops.spec for the program shape.
#
#   ./ops.zsh [-l interp,walk,cnp,rakudo] [-r REPS] [-o OUT.tsv] [NAME-REGEX]
#
# Lanes:  interp  build/rakupp as a user runs it
#         walk    the same with RAKUPP_NO_KERNELS=1: the tree walk alone
#         cnp     build/rakupp --cnp
#         rakudo  $RAKUDO
# Columns: name N lane ns/op instructions/op ms(N) ms(2N) peakRSS-KiB(2N) md5 status
# ns/op is from the best wall time of REPS runs (default 3); instructions/op from
# the fewest instructions retired, which a loaded machine does not move.
# Nothing here writes outside $TMPDIR.
zmodload zsh/datetime
here=${0:A:h}
repo=${here:h:h:h:h}
RAKUPP=${RAKUPP:-$repo/build/rakupp}
RAKUDO=${RAKUDO:-$HOME/.rakubrew/versions/moar-2026.11/install/bin/rakudo}
lanes=(interp walk rakudo); reps=3; out=/dev/stdout
while getopts l:r:o: f; do
  case $f in
    l) lanes=(${(s:,:)OPTARG}) ;;
    r) reps=$OPTARG ;;
    o) out=$OPTARG ;;
  esac
done
shift $((OPTIND - 1))
want=${1:-.}
tmp=$(mktemp -d ${TMPDIR:-/tmp}/ops.XXXXXX)
trap 'rm -rf $tmp' EXIT

measure() {   # lane file -> m_ms m_ins m_rss m_md5 m_ok
  local lane=$1 file=$2 r t0 t1 ms ins rss rc
  m_ms=999999999; m_ins=999999999999999; m_rss=0; m_ok=ok
  for r in {1..$reps}; do
    t0=$EPOCHREALTIME
    case $lane in
      interp) /usr/bin/time -l $RAKUPP $file >$tmp/out 2>$tmp/err ;;
      walk)   RAKUPP_NO_KERNELS=1 /usr/bin/time -l $RAKUPP $file >$tmp/out 2>$tmp/err ;;
      cnp)    /usr/bin/time -l $RAKUPP --cnp $file >$tmp/out 2>$tmp/err ;;
      rakudo) /usr/bin/time -l $RAKUDO $file >$tmp/out 2>$tmp/err ;;
    esac
    rc=$?
    t1=$EPOCHREALTIME
    (( rc != 0 )) && m_ok="rc=$rc"
    ms=$(( (t1 - t0) * 1000 ))
    ins=$(awk '/instructions retired/ {print $1}' $tmp/err)
    rss=$(awk '/maximum resident set size/ {print int($1/1024)}' $tmp/err)
    (( ms < m_ms )) && m_ms=$ms
    [[ -n $ins ]] && (( ins < m_ins )) && m_ins=$ins
    [[ -n $rss ]] && (( rss > m_rss )) && m_rss=$rss
  done
  m_md5=$(md5 -q $tmp/out)
}

print "name\tN\tlane\tns_op\tins_op\tms_N\tms_2N\trss_kib\tmd5\tstatus" > $out
grep -v '^#' $here/ops.spec | grep '@@' | while IFS= read -r line; do
  name=${line%%@@*};  rest=${line#*@@}
  n=${rest%%@@*};     rest=${rest#*@@}
  setup=${rest%%@@*}; body=${rest#*@@}
  name=${name// /};   n=${n// /}
  [[ $name =~ $want ]] || continue
  for k in 1 2; do
    print -r -- "$setup
my \$s = 0;
for ^$((n * k)) -> \$i { $body }
say \$s;" > $tmp/p$k.raku
  done
  for lane in $lanes; do
    measure $lane $tmp/p1.raku; ms1=$m_ms; ins1=$m_ins; ok1=$m_ok
    measure $lane $tmp/p2.raku; ms2=$m_ms; ins2=$m_ins
    [[ $ok1 != ok ]] && m_ok=$ok1
    printf "%s\t%d\t%s\t%.1f\t%.0f\t%.1f\t%.1f\t%d\t%s\t%s\n" $name $n $lane \
      $(( (ms2 - ms1) * 1000000.0 / n )) $(( (ins2 - ins1) * 1.0 / n )) \
      $ms1 $ms2 $m_rss ${m_md5[1,8]} $m_ok >> $out
  done
done
