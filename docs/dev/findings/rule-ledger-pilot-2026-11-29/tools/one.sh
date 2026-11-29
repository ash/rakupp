#!/bin/zsh
# one.sh ENGINE FILE OUTDIR — run one regression file, record the verdict
# the way t/run.raku judges it: exit 0 and a last line of PASS, or clean TAP.
zmodload zsh/datetime
eng=$1; f=$2; out=$3; b=${f:t:r}
start=$EPOCHREALTIME
perl -e 'alarm 90; exec @ARGV' "$eng" "$f" > "$out/$b.out" 2> "$out/$b.err" < /dev/null
rc=$?
el=$(( EPOCHREALTIME - start ))
last=$(tail -1 "$out/$b.out" 2>/dev/null)
v=red
if [[ $rc == 0 ]]; then
  if [[ $last == PASS ]]; then v=green
  elif grep -qE '^1\.\.[0-9]+$' "$out/$b.out" && ! grep -q '^not ok' "$out/$b.out"; then v=green; fi
fi
[[ $rc == 142 ]] && v=timeout
printf '%s\t%s\t%s\t%.1f\n' "$b" "$v" "$rc" "$el" >> "$out/verdicts.tsv"
