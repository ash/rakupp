# Attributes read and written through their accessors inside a kernel, nested
# `for`s with a computed start, and a statement left to the tree walk. A site
# knows a class by its own rules: every block here changes something the site
# had learned, or meets a class it must not take. Checked against Rakudo
# 2026.11, which differs from both lanes in A5, A6, A7 (it checks the type and
# the `where` of a compound assignment through an accessor) and A23 (a `div`
# by zero in a `try` throws where it stands).
class P { has $.x is rw; has $.y is rw; method bump($k) { $!x += $k; $!y -= $k; self }; method reset { $!x = 100; 1 } }
class Q is P { }                                   # an inherited accessor
class M { has $!v = 1; method x is rw { $!v } }    # a method of the name
class T { has Int $.x is rw = 0 }                  # a typed attribute
class W { has $.x is rw where * < 60 = 0 }         # a constrained one
class D { has $.x is rw is default(7) = 1 }        # one with a default
class R { has $.x = 5 }                            # a read-only one
class N { has num $.x is rw = 0e0 }                # a native one
class O is P { has $.x is rw = 1000 }              # shadows its parent's
class A { has @.x is rw = 1, 2; has $.n is rw = 0 }

{ my @p = (^4).map({ P.new(x => $_, y => 10 - $_) });
  for ^200 { for ^4 -> $i { my $a = @p[$i]; for ($i + 1) ..^ 4 -> $j { my $b = @p[$j]; my $d = $a.x - $b.x; $a.x -= $d; $b.y += $d * 2; $a.y = $a.y + 1 } } }
  say "A1 ", @p.map({ .x ~ "/" ~ .y }).join(" ") }
{ my @p = (^3).map({ P.new(x => 0, y => 0) });     # left to the walk: a method over the array
  for ^150 { for ^3 -> $i { my $a = @p[$i]; $a.x += $i }; .bump(2) for @p }
  say "A2 ", @p.map({ .x ~ "/" ~ .y }).join(" ") }
{ my @p = P.new(x => 1, y => 1), Q.new(x => 2, y => 2), O.new(y => 3);   # three classes at one site
  for ^120 -> $n { for ^3 -> $i { my $a = @p[$i]; $a.x += 1; $a.y = $a.x * 2 } }
  say "A3 ", @p.map({ .^name ~ .x ~ "/" ~ .y }).join(" ") }
{ my @p = M.new, P.new(x => 1, y => 0);            # an `is rw` method beside an attribute
  for ^120 -> $n { for ^2 -> $i { my $a = @p[$i]; $a.x += 3 } }
  say "A4 ", @p.map({ .x }).join(" ") }
{ my $t = T.new; my $r = "";                       # an Int until it is told to be a Rat
  for ^110 -> $n { $t.x += $n < 105 ?? 1 !! 0.5; CATCH { default { $r = .^name } } }
  say "A5 {$t.x} $r" }
sub typed($t, $step) { for ^110 -> $n { $t.x += $step }; $t.x }
say "A6 ", typed(T.new, 2), " ", (try typed(T.new, 0.5)) // "refused {$!.^name}";
say "A7 ", (try typed(W.new, 1)) // "refused {$!.^name}";
say "A8 ", typed(D.new, 1), " ", (try typed(R.new, 1)) // "refused {$!.^name}";
say "A9 ", typed(N.new, 0.5e0), " ", (try typed(N.new, 1)) // "refused {$!.^name}";
say "A10 ", typed(O.new, 1), " ", typed(P.new(x => 1/3), 1/3), " ", typed(P.new(x => 2**62), 2**60);
{ my $p = P.new(x => Any, y => "7");               # from undefined and from a Str
  for ^110 { $p.x += 1; $p.y *= 1 }
  say "A11 {$p.x.raku} {$p.y.raku}" }
{ my $p = P.new(x => 1, y => 0);                   # the type changes under the site
  for ^130 -> $n { $p.x = "s$n" if $n == 120; $p.y += $p.x.chars; $p.x = $n if $n > 122 }
  say "A12 {$p.x} {$p.y}" }
{ my $p = P.new(x => 0, y => 0);                   # the value expression writes the target first
  sub touch { $p.x = 100; 1 }
  my $n = 0; while $n < 110 { $p.x += touch(); $n++ }
  say "A13 {$p.x}" }
{ my $p = P.new(x => 0, y => 0); my $n = 0; while $n < 110 { $p.x += $p.reset; $n++ }; say "A13b {$p.x}" }
{ my @p = P.new(x => 0, y => 0) xx 3;              # one object three times
  for ^110 { for ^3 -> $i { my $a = @p[$i]; for ($i + 1) .. 2 -> $j { my $b = @p[$j]; $a.x += 1; $b.x += 10 } } }
  say "A14 {@p[0].x}" }
{ my $p = P.new(x => 0, y => 0); my $q = P.new(x => 5, y => 5); my $c = $p;   # the variable is another object half way
  for ^120 -> $n { $c = $q if $n == 110; $c.x += 1 }
  say "A15 {$p.x} {$q.x}" }
{ my $s = 0; my $lo = 1;                           # a start that stops being an Int: the walk takes the loop
  for ^130 -> $n { $lo = $n < 110 ?? 1 !! 1.5; for ($lo + 1) .. 5 -> $k { my $z = $k * 2; $s += $z } }
  say "A16 $s" }
{ my $s = 0; my $hit = 0;                          # …with a `last` and a `next` of its own in it
  for ^130 -> $n { my $lo = $n < 110 ?? 0 !! 0.5; for ($lo + 1) .. 9 -> $k { next if $k < 3; last if $k > 6; $s += $k }; $hit++ }
  say "A17 $s $hit" }
{ my $o = A.new;                                   # an array attribute
  for ^110 -> $n { $o.n += $o.x.elems }
  say "A18 {$o.n}" }
{ my $s = 0e0; for 1..200 -> $i { $s += sqrt($i); $s += sqrt(2e0 * $i); $s += sqrt(1/$i) }; say "A19 $s" }
{ my $n = 0; for ^120 -> $i { $n++ if sqrt($i - 110) ~~ NaN || sqrt($i - 110) != sqrt($i - 110) }; say "A20 $n" }
{ my $s = ""; sub sqrt($x) { "<$x>" }; for ^110 -> $i { $s = sqrt($i) }; say "A21 $s" }
{ my $s = 0; my $p = P.new(x => 0, y => 0);        # an increment through the accessor, and the assignment's value
  for ^110 -> $i { my $v = ($p.x += 2); $s += $v; my $w = ($p.y = $i); $s += $w }
  say "A22 $s" }
{ my $p = P.new(x => 0, y => 0); my $r = "";       # dies in the middle: what was written stays written
  try { for ^200 -> $i { $p.x += 1; $p.y = 1 div (150 - $i) }; CATCH { default { $r = .^name } } }
  say "A23 {$p.x} {$p.y} $r" }
{ my $u; my $r = ""; my $i = 0;                    # no object at all
  try { while $i < 110 { $i++; $u = P if $i > 105; $u.x = 1 if $i > 105 }; CATCH { default { $r = "died" } } }
  say "A24 $i $r" }
{ my $p = P.new(x => 1, y => 1) but role { method x { 42 } };   # a mixin's method wins
  my $s = 0; for ^110 { $s += $p.x }; say "A25 $s" }
{ my $s = 0; my @p = P.new(x => 1, y => 1), 5; my $r = "";      # an element that is no object
  try { for ^110 -> $n { my $a = @p[$n > 105 ?? 1 !! 0]; $s += $a.x }; CATCH { default { $r = .^name } } }
  say "A26 $s $r" }
{ my $tot = 0; for ^110 -> $n { my @l = 1, 2, $n; .&{ $tot += $_ } for @l }; say "A27 $tot" }
{ my @b = 1, 2, 3; my $k = 0; for ^110 -> $n { my $m = $n; $k += $_ + $m for @b }; say "A28 $k" }
# The loop variable of a `for` kernel as an invocant, and what may reach it
{ my $s = ""; for 1..110 -> $i { my $c = $i.base(16); $s = $c }; for ^110 { my $c = .base(2); $s ~= $c if $_ > 107 }; say "B1 $s" }
{ my @l = "aab", "cc", "d"; my $n = 0; for @l -> $l { $n += $l.comb.unique.elems }; say "B2 $n" }
{ my @l = "aab", "cc", "d"; my $n = 0; for @l { $n += .comb.unique.elems }; say "B3 $n" }
{ my @h = Any, 1, Any; my $n = 0; for @h -> $h { $n++ if $h.defined }; say "B4 $n {@h.raku}" }
{ my @h = [1], [2], [3]; for @h { .push(9) }; for @h -> $h { $h.push(8) }; say "B5 {@h.raku}" }
{ my @h; @h[2] = [5]; my $r = ""; for @h { .push(9) }; say "B6 {@h.raku}" }
{ my @p = P.new(x => 1, y => 1), Q.new(x => 2, y => 2); for ^60 { for @p -> $p { $p.x += 1; $p.y = $p.x }; for @p { .x += 1 } }; say "B7 ", @p.map({ .x ~ "/" ~ .y }).join(" ") }
{ my @w = "b", "a"; my $r = ""; for ^110 -> $i { $r = $i.fmt("%03d") ~ $i.Str.flip }; say "B8 $r" }
{ my $k = 0; for ^120 -> $i { my $x = $i; $k += $i.Str.comb.elems + $x.Str.comb.elems }; say "B9 $k" }
