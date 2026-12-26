# `sub f(Str $s is rw) { $s.subst-mutate(…) }` left the caller's typed variable as
# it was, and so did `s///` and `.substr-rw(…) = …`.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
sub mutate(Str $s is rw) { $s.subst-mutate('a', 'b', :g) }
sub subst(Str $s is rw) { $s ~~ s/b/c/ }
sub splice-in(Str $s is rw) { $s.substr-rw(2, 1) = 'Z' }
my Str $x = 'aaa';
mutate($x); check 'subst-mutate', $x, 'bbb';
subst($x); check 's///', $x, 'cbb';
splice-in($x); check 'substr-rw', $x, 'cbZ';
my Str @e = 'aaa';
mutate(@e[0]); check 'an element', @e[0], 'bbb';
my Str $y = 'aaa';
my $r := $y;
$r.subst-mutate('a', 'c'); check 'a bound name', $y, 'caa';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
