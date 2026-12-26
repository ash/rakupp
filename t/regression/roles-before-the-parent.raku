# `class C does R1 does R2 is P` composes both roles: the order in which a class
# names its roles and its parent changes nothing.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

role R1 { method a { 'a' } }
role R2 { method b { self.a ~ 'b' } }
class P { method p { 'p' } }
class C does R1 does R2 is P { }
class D does R1 is P does R2 { }
check C.new.a ~ C.new.b ~ C.new.p, 'aabp', 'roles, then the parent';
check D.new.a ~ D.new.b ~ D.new.p, 'aabp', 'the parent between them';
check C.^mro.map(*.^name).join(' '), 'C P Any Mu', 'the order of resolution';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
