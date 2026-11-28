#!/bin/zsh
# usage: run.sh — runs every p*.raku under both engines, prints the divergent ones
R=${RAKUPP:?absolute path to rakupp}; RK=${RAKUDO:?absolute path to Rakudo, the reference}
run() { perl -e 'alarm 20; exec @ARGV' "$@" 2>&1 | head -6 | sed -E 's/ *in (block|sub|method|any) .*//; s/\(([A-Za-z:]+)\+\{[^}]*\}\)/(\1)/' ; }
: > same.txt; : > diff.txt; : > rakudo-dies.txt
for f in p*.raku; do
  a=$(run $R $f); b=$(run $RK $f)
  if [[ "$a" == "$b" ]]; then echo $f >> same.txt
  elif [[ "$b" == *"SORRY"* || "$b" == *"Redeclaration"* ]]; then printf '%s\n  RPP: %s\n  RKD: %s\n' "$f" "${a//$'\n'/ | }" "${b//$'\n'/ | }" >> rakudo-dies.txt
  else printf '%s\n  RPP: %s\n  RKD: %s\n' "$f" "${a//$'\n'/ | }" "${b//$'\n'/ | }" >> diff.txt; fi
done
echo "same $(wc -l < same.txt)  diverge $(grep -c '^p' diff.txt)  rakudo-refuses $(grep -c '^p' rakudo-dies.txt)"
