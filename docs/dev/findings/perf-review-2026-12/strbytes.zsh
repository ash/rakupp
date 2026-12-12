#!/bin/zsh
# Instructions per byte of ONE call of a Str method on a long string. Each cell
# is four runs: the method called 20 and 40 times, on a string of K and of 2K
# 16-byte units; the cost of the extra 20 calls on the longer string, less
# their cost on the shorter one, divided by the bytes added. Building the
# string and the loop cancel out. About 0 means the method does not read the
# whole string; a memcpy is about 0.1; a per-character table walk is 5-20;
# hundreds mean per-character work far from the bytes.
#   ./strbytes.zsh [-o OUT.tsv] [-b BIN]
# Columns: method ascii uni  (instructions per byte and call; `uni` has one
# two-byte letter in sixteen). The first row is building the string itself,
# once: `'unit' x N`.
here=${0:A:h}
repo=${here:h:h:h:h}
bin=${RAKUPP:-$repo/build/rakupp}; out=/dev/stdout
while getopts o:b: f; do case $f in o) out=$OPTARG ;; b) bin=$OPTARG ;; esac; done
K=4000; REP=20
calls=(
  '.chars' '.codes' '.chop' '.chomp' '.substr(5, 3)' '.substr(*-3)' '.substr(K, 3)'
  '.ends-with("zz")' '.starts-with("zz")' '.contains("zz")' '.index("zz")' '.rindex("zz")'
  '.uc' '.lc' '.tc' '.flip' '.trim' '.trim-trailing' '.comb.elems' '.words.elems'
  '.lines.elems' '.split(" ").elems' '.ords.elems' '.encode.elems' '.NFC.elems'
  '.subst("zz", "y")' '.subst("zz", "y", :g)' '.subst(/zz/, "y")' '.trans("z" => "y")'
  ' ~~ /zz/' ' ~~ /^ \w+ $/' '.match(/\w+/, :g).elems' '.comb(/\w+/).elems' ' eq $t' '.Int' '.hash'
  ' ~ "x"' '.raku.chars' '.gist.chars' '.fmt("%s").chars' '.indent(2).chars' '.samecase("A").chars'
)
ins() { /usr/bin/time -l $bin -e "$1" 2>&1 >/dev/null | awk '/instructions retired/ {print $1}'; }
print "method\tascii\tuni" > $out
row="(build: 'unit' x N)"
for unit in 'abcdefgh ijklmn ' 'abcdefgh ijklmé '; do
  for k in 1 2; do i[$k]=$(ins "my \$s = '$unit' x $(( K * k )); say \$s.elems"); done
  bytes=$(( K * ${#unit} )); [[ $unit == *é* ]] && bytes=$(( K * 17 ))
  row+=$(printf "\t%.1f" $(( (i[2] - i[1]) * 1.0 / bytes )))
done
print -r -- $row >> $out
for c in $calls; do
  row=$c
  for unit in 'abcdefgh ijklmn ' 'abcdefgh ijklmé '; do
    for k in 1 2; do
      for r in 1 2; do
        n=$(( K * k )); call=${c//K/$(( n * 8 ))}
        code="my \$s = '$unit' x $n; my \$t = '$unit' x $n; my \$r = 0; for ^$(( REP * r )) { my \$x = \$s$call; \$r++ }; say \$r"
        [[ $c == '.Int' ]] && code="my \$s = '1234567890123456' x $n; my \$r = 0; for ^$(( REP * r )) { my \$x = \$s.Int; \$r++ }; say \$r"
        i[$(( k * 2 + r ))]=$(ins $code)
      done
    done
    bytes=$(( K * ${#unit} )); [[ $unit == *é* ]] && bytes=$(( K * 17 ))
    row+=$(printf "\t%.1f" $(( ((i[6] - i[5]) - (i[4] - i[3])) * 1.0 / REP / bytes )))
  done
  print -r -- $row >> $out
done
