#!/bin/zsh
# one.zsh SET FILE [LIBDIR] — one TSV row: set file status breaks reaches chains fusable uses methods usernamed
B=${RAKUPP:-$(git -C ${0:A:h} rev-parse --show-toplevel)/build/rakupp}
set=$1; f=$2; lib=$3
out=$(cd ${f:h} && $B ${lib:+-I$lib} --seal-report $f 2>&1); rc=$?
if [[ $rc -ne 0 ]] || ! print -r -- "$out" | grep -q '^sealed:'; then
  why=$(print -r -- "$out" | head -1 | tr '\t' ' ' | cut -c1-120)
  print -r -- "$set	$f	error	$why	0	0	0	0	0	0"; exit 0
fi
st=$(print -r -- "$out" | sed -n 's/^sealed: //p')
br=$(print -r -- "$out" | sed -n 's/^break: [0-9]* //p' | sort -u | paste -sd ';' -)
re=$(print -r -- "$out" | grep -c '^reach:')
ch=$(print -r -- "$out" | grep -c '^chain:')
fu=$(print -r -- "$out" | grep '^chain:' | grep -vc 'not fusable')
us=$(print -r -- "$out" | grep -c '^uses:')
me=$(print -r -- "$out" | sed -n 's/^methods: \([0-9]*\) calls, \([0-9]*\) to.*/\1	\2/p')
print -r -- "$set	$f	$st	$br	$re	$ch	$fu	$us	$me"
