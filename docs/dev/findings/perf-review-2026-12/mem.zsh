#!/bin/zsh
# Bytes per retained element: peak RSS of a program that keeps N things alive,
# at N and 2N, on rakupp and Rakudo.   ./mem.zsh [-o OUT.tsv]
# Columns: shape N lane bytes/element peakRSS-MiB(2N).
here=${0:A:h}
repo=${here:h:h:h:h}
RAKUPP=${RAKUPP:-$repo/build/rakupp}
RAKUDO=${RAKUDO:-$HOME/.rakubrew/versions/moar-2026.11/install/bin/rakudo}
out=/dev/stdout
while getopts o: f; do case $f in o) out=$OPTARG ;; esac; done
tmp=$(mktemp -d ${TMPDIR:-/tmp}/mem.XXXXXX)
N=500000
shapes=(
  'array-int'      'my @a; @a.push: $_ for ^N; say @a.elems'
  'array-int-lit'  'my @a = ^N; say @a.elems'
  'array-num'      'my @a; @a.push: $_ * 1.5e0 for ^N; say @a.elems'
  'array-str'      'my @a; @a.push: "item $_" for ^N; say @a.elems'
  'array-native'   'my int @a; @a.push: $_ for ^N; say @a.elems'
  'array-rat'      'my @a; @a.push: $_ / 3 for ^N; say @a.elems'
  'array-pair'     'my @a; @a.push: $_ => 1 for ^N; say @a.elems'
  'array-array3'   'my @a; @a.push: [$_, 2, 3] for ^N; say @a.elems'
  'array-hash2'    'my @a; @a.push: %( a => $_, b => 2 ) for ^N; say @a.elems'
  'hash-str-int'   'my %h; %h{"k$_"} = $_ for ^N; say %h.elems'
  'hash-int-int'   'my %h; %h{$_} = $_ for ^N; say %h.elems'
  'set-str'        'my %h is SetHash; %h{"k$_"} = True for ^N; say %h.elems'
  'object-2attr'   'class P { has $.x; has $.y }; my @a; @a.push: P.new(x => $_, y => 2) for ^N; say @a.elems'
  'object-5attr'   'class P { has $.a; has $.b; has $.c; has $.d; has $.e }; my @a; @a.push: P.new(a => $_, b => 2, c => 3, d => 4, e => 5) for ^N; say @a.elems'
  'closure'        'my @a; for ^N -> $i { @a.push: { $i + 1 } }; say @a.elems'
  'string-1'       'my $s = ""; $s ~= "0123456789" for ^N; say $s.chars'
)
print "shape\tN\tlane\tbytes_elem\trss_mib" > $out
for name code in $shapes; do
  for lane in rakupp rakudo; do
    bin=$RAKUPP; [[ $lane == rakudo ]] && bin=$RAKUDO
    for k in 1 2; do
      print -r -- "${code//N/$((N * k))}" > $tmp/m.raku
      rss[$k]=$(/usr/bin/time -l $bin $tmp/m.raku 2>&1 >/dev/null | awk '/maximum resident set size/ {print $1}')
    done
    printf "%s\t%d\t%s\t%.0f\t%.1f\n" $name $N $lane $(( (rss[2] - rss[1]) * 1.0 / N )) $(( rss[2] / 1048576.0 )) >> $out
  done
done
