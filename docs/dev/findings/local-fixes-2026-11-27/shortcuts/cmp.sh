#!/bin/zsh
# usage: cmp.sh 'program'  -> prints rakupp and rakudo outputs
P="$1"
echo "PROG: $P"
echo "  rakupp: $(${RAKUPP:-build/rakupp} -e "$P" 2>&1 | head -6 | tr '\n' '|')"
echo "  rakudo: $(${RAKUDO:-rakudo} -e "$P" 2>&1 | head -6 | cut -c1-200 | tr '\n' '|')"
