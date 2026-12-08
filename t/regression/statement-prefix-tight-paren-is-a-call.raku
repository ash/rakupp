# Issue #304 (part b): `say eager(1..3)` printed (1 2 3), where Rakudo says
# "Undeclared routine: eager". The class: a statement prefix's name glued to `(`
# is a routine CALL, and the setting has no `&eager`, `&try`, `&do`… — so with
# no such routine in the unit it is X::Undeclared::Symbols, as `FIRST(…)` already
# was. A routine declared above or below is called. Spaced, the word is still the
# prefix, even when the unit declares a routine of that name; and `eager` of one
# item is a one-element List. Siblings: t/siblings/families/prefix-word-call.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

for <eager lazy hyper race sink quietly once do try gather start react supply> -> $w {
    try EVAL "say $w\(1)";
    check $!.^name, 'X::Undeclared::Symbols', "$w\(1) is a call of an undeclared routine";
}
check (EVAL 'my $r = eager(5); sub eager($x) { "post $x" }; $r'), 'post 5', 'a routine declared below is called';
check (EVAL 'sub eager($x) { "mine $x" }; my @a = 1, 2; (eager @a).List'), (1, 2), 'spaced, the prefix wins over the routine';
check (eager (1..3)), (1, 2, 3), 'a spaced paren is the prefix over a list';
check (eager 5), (5,), 'eager of one item is a List';
check (do { 1 }), 1, 'the block forms are untouched';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
