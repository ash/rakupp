# `my atomicint $n = 1; $n = "a"` made $n a Str, and `$n = 2.5` a Rat: a plain
# store into an atomicint, and an operator's into any native variable, was not checked.
use Test;
plan 27;
sub v(\x) { x }   # (a value the compiler cannot see)
sub kept(&store) { my $r = 'refused'; try { store(); $r = 'taken' }; $r }
{ my atomicint $n = 1;
  for "a", 2.5, 3e0, Int, 2**70 -> \w { is kept({ $n = v(w) }), 'refused', "an atomicint refuses {w.raku}" }
  is $n, 1, '…and keeps its value';
  $n = v(True); is $n.raku, '1', 'a Bool is stored as its number'; $n = v(<5>); is $n.raku, '5', '…and an allomorph too';
  $n ⚛= 2.5; is $n, 2, 'an atomic store converts';
  $n = 2**63 - 1; $n⚛++; is $n, -(2**63), '…and wraps' }
sub f { my atomicint $n = 1; try { $n = v("a") }; $n } 
is f(), 1, 'in a routine';
{ my int $i = 7; is kept({ $i /= 2 }), 'refused', 'an int refuses what /= makes'; is $i, 7, '…and keeps its value';
  is kept({ $i ~= "a" }), 'refused', '…and what ~= makes'; is $i.raku, '7', '…still a number';
  is kept({ $i = v([1, 2]) }), 'refused', 'an Array is no int'; $i *= 3; is $i, 21, 'an Int is stored' }
{ my num $f = 1e0; is kept({ $f = v("2") }), 'refused', 'a num refuses a Str'; is $f, 1e0, '…and keeps its value' }
{ my str $s = "q"; is kept({ $s = v(5) }), 'refused', 'a str refuses an Int'; is kept({ $s = v(Str) }), 'refused', '…and a type object';
  $s ~= 5; is $s, "q5", '~= leaves a string'; is kept({ $s += 1 }), 'refused', '+= does not'; is $s, "q5", '…and it is kept' }
{ my int $a = 1; my str $b = "x"; my $r = 'refused'; try { ($a, $b) = v("p"), v("q"); $r = 'taken' }; is $r, 'refused', 'a list assignment checks each'; ($a, $b) = 3, "y"; is "$a$b", "3y", '…and stores what fits' }
{ my int $t = 0; my str $s = ""; for ^1000 { $t += $_; $s ~= "ab" }; is "$t {$s.chars}", "499500 2000", 'loops add up as before' }
