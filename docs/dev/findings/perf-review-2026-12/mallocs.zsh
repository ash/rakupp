#!/bin/zsh
# Allocations per operation: every probe of ops.spec at N and 2N under
# tools/malloc-census.c, one TSV row a probe and lane.
#
#   ./mallocs.zsh [-l interp,walk] [-o OUT.tsv] [NAME-REGEX]
#
# Columns: name N lane mallocs/op bytes/op. The census counts malloc, calloc,
# realloc and operator new (they all reach the default zone); a value that
# comes from one of the interpreter's own pools is not a malloc and is not
# counted, which is the point: what is left is what the pools do not cover.
here=${0:A:h}
repo=${here:h:h:h:h}
RAKUPP=${RAKUPP:-$repo/build/rakupp}
lanes=(interp walk); out=/dev/stdout
while getopts l:o: f; do
  case $f in
    l) lanes=(${(s:,:)OPTARG}) ;;
    o) out=$OPTARG ;;
  esac
done
shift $((OPTIND - 1))
want=${1:-.}
tmp=$(mktemp -d ${TMPDIR:-/tmp}/mallocs.XXXXXX)
cc -dynamiclib -O2 $repo/tools/malloc-census.c -o $tmp/census.dylib || exit 1

census() {   # lane file -> c_calls c_bytes
  local line
  if [[ $1 == walk ]]; then
    line=$(RAKUPP_NO_KERNELS=1 DYLD_INSERT_LIBRARIES=$tmp/census.dylib $RAKUPP $2 2>&1 >/dev/null | grep '^calls ')
  else
    line=$(DYLD_INSERT_LIBRARIES=$tmp/census.dylib $RAKUPP $2 2>&1 >/dev/null | grep '^calls ')
  fi
  c_calls=${${=line}[2]:-0}; c_bytes=${${=line}[4]:-0}
}

print "name\tN\tlane\tmallocs_op\tbytes_op" > $out
grep -v '^#' $here/ops.spec | grep '@@' | while IFS= read -r line; do
  name=${line%%@@*};  rest=${line#*@@}
  n=${rest%%@@*};     rest=${rest#*@@}
  setup=${rest%%@@*}; body=${rest#*@@}
  name=${name// /};   n=${n// /}
  [[ $name =~ $want ]] || continue
  n=$(( n / 10 ))     # counts are exact, so a tenth of the timed size is enough
  for k in 1 2; do
    print -r -- "$setup
my \$s = 0;
for ^$((n * k)) -> \$i { $body }
say \$s;" > $tmp/p$k.raku
  done
  for lane in $lanes; do
    census $lane $tmp/p1.raku; c1=$c_calls; b1=$c_bytes
    census $lane $tmp/p2.raku
    printf "%s\t%d\t%s\t%.2f\t%.0f\n" $name $n $lane \
      $(( (c_calls - c1) * 1.0 / n )) $(( (c_bytes - b1) * 1.0 / n )) >> $out
  done
done
