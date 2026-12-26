# Compiled with --exe, a multi method's candidates were tried as declared:
# `m($n)` took `.m(5)` from `m(Int $n)`, and `k(@n)` took it and died.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
class C {
    multi method m($n)     { 'any' }
    multi method m(Int $n) { 'int' }
    multi method k(@n)     { 'array' }
    multi method k(Int $n) { 'int' }
}
check 'typed', C.new.m(5), 'int';
check 'untyped', C.new.m('x'), 'any';
check 'beside an array', C.new.k(5), 'int';
check 'an array', C.new.k([5]), 'array';
check 'a junction', C.new.k(1|2).raku, 'any("int", "int")';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
