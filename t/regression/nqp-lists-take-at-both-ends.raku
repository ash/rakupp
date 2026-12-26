# `nqp::unshift` and its typed spellings, `nqp::shift_s`, `_n` and `nqp::push_n`
# were no such op (P5opendir).
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
use nqp;
my str @s;
nqp::push_s(@s, 'b'); nqp::unshift_s(@s, 'a');
check 'strings', (nqp::shift_s(@s), nqp::pop_s(@s)), ('a', 'b');
my num @n;
nqp::push_n(@n, 2e0); nqp::unshift_n(@n, 1e0);
check 'numbers', nqp::shift_n(@n), 1e0;
my $l := nqp::list(1, 2);
nqp::unshift($l, 0);
check 'a list', nqp::elems($l), 3;

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
