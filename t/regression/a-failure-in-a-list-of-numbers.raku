# Regression: `.min`, `.max`, `.minmax`, `.sort` and `[min]`/`[max]` stepped over
# a Failure in the list, or kept it in the answer, where comparing one throws
# what it carries (src/Value.cpp failureCmp, 2026-12-30):
#
#     my @o = 1e0, 2e0; my @z = 1e0, 0e0;
#     say [min] (@o »/« @z);          # was 1e0; dies: Attempt to divide 2 by zero using /
#
# The same mistake one layer down: `(-*)($f)`, `^$f` and `+^$f` counted the two
# slots of the hash a Failure is kept in, and a hyper operated on those slots
# (a DateTime's too: `(DateTime.new(0),) »eq» …` was a broken DateTime).
#
# Expectations checked against Rakudo 2026.12. The siblings are in
# t/siblings/families/a-failure-is-no-smaller-and-no-larger.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub said(&c) {
    my $r = c();
    return $r ~~ Failure ?? 'Failure' !! $r.gist;
    CATCH { default { return .^name } }
}
sub f { fail 'boo' }

my @o = 1e0, 2e0;
my @z = 1e0, 0e0;
my $zero = 'X::Numeric::DivideByZero';
ck said({ [min] (@o »/« @z) }), $zero, '[min]';
ck said({ [max] (@o »/« @z) }), $zero, '[max]';
ck said({ (@o »/« @z).min }), $zero, '.min';
ck said({ (@o »/« @z).max }), $zero, '.max';
ck said({ (@o »/« @z).minmax }), $zero, '.minmax';
ck said({ (@o »/« @z).sort.elems }), $zero, '.sort';
ck said({ min(@o »/« @z) }), $zero, 'min as a sub';
ck said({ [min] (@o »/« (0e0, 1e0)) }), $zero, '[min], the Failure first';
ck said({ (3, f(), 2).max(-*) }), 'X::AdHoc', '.max by a key';
ck said({ (3, f(), 2).min(:k) }), 'X::AdHoc', '.min(:k)';
ck said({ (3, 1, 2).sort({ $_ == 1 ?? f() !! $_ }).elems }), 'X::AdHoc', 'a key that is a Failure';
ck said({ (1, f(), 2) »min» 1 }), 'X::AdHoc', 'a hyper min';
ck said({ (NaN, f()).sort.elems }), 'X::AdHoc', 'a NaN is compared like any number';

# what is compared with nothing, or not used, does not throw
ck said({ (f(),).min }), 'Failure', 'a lone Failure is the answer';
ck said({ [min] (f(),) }), 'Failure', 'to a reduction too (it was Inf)';
ck said({ (f(),).minpairs.elems }), '1', 'and to .minpairs';
ck said({ (3, Nil, 2).min }), '2', 'an undefined value is passed over';
ck said({ [min] (3, Any, 2) }), '2', 'by a reduction too';
ck said({ (3, Failure, 2).min }), '2', 'and so is the type object';
ck said({ (Inf, f()).max }), 'Inf', 'nothing is past an infinity';
ck said({ Inf max f() }), 'Inf', 'to the operator too';
ck said({ (3, f(), 2).sort(*.defined).elems }), '3', 'a key that does not use it';
{
    my $f = f(); $f.so;
    ck said({ (3, $f, 2).max }), '3', 'a handled Failure sorts first';
    ck said({ (3, $f, -2).sort.tail }), '3', 'and does not stop a sort';
}

# one item, not the hash it is kept in
ck said({ (-*)(f()) }), 'X::AdHoc', '-* (it was -2)';
ck said({ +^f() }), 'X::AdHoc', '+^ (it was -3)';
ck said({ ^f() }), 'X::AdHoc', '^ (it was ^2)';
ck said({ (1, f(), 2) »//» 7 }), '(1 7 2)', 'a hyper //';
ck said({ (DateTime.new(0), DateTime.new(9)) »cmp» DateTime.new(5) }), '(Less More)', 'a hyper over DateTimes';
ck said({ ({ a => 1 }, { a => 2 }) »+» 1 }), '({a => 2} {a => 3})', 'a Hash is still walked';
ck said({ (-« (0e0, 1)).raku }), '(-0e0, -1)', 'a hyper minus keeps the sign of a zero';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
