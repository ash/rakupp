# `$x but b` mixes an enum member in as a VALUE: it brings the one method a
# value brings, named after its type, so `.E` is b. The method per member
# (`.a`, `.b`, `.c`) comes with the enum mixed in as a ROLE, `$x but E(b)`.
# `5 but b` answered `.b` True and `.a` False, where there is no such method.
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

enum E <a b c>;
class Bar { }

my $x = 5 but b;
ck $x.E.raku, 'E::b', 'the member, by its type';
ck $x + 1, 6, 'still the Int';
ck (try $x.b) // 'none', 'none', 'no method per member';
ck (try $x.a) // 'none', 'none', 'nor for the others';

my $s = "s" but a;
ck $s.E.raku, 'E::a', 'on a Str';
ck (try $s.a) // 'none', 'none', 'no method per member';

my $o = Bar.new but c;
ck $o.E.raku, 'E::c', 'on an object';
ck (try $o.c) // 'none', 'none', 'no method per member';
ck $o ~~ Bar, True, 'still a Bar';

my $m = b;
my $v = 5 but $m;
ck $v.E.raku, 'E::b', 'a member held in a variable';
ck (try $v.b) // 'none', 'none', 'no method per member';

my $l = 5 but Less;
ck $l.Order.raku, 'Order::Less', 'a core member';
ck (try $l.Less) // 'none', 'none', 'no method per member';

# the enum as a role, with the member it is given
my $r = "T" but E(b);
ck $r.E.raku, 'E::b', 'the role keeps the member';
ck ($r.a, $r.b, $r.c), (False, True, False), 'and answers for each';
ck $r.^name, 'Str+{E}', 'named after the enum';

my $d = Bar.new does E(c);
ck ($d.a, $d.b, $d.c), (False, False, True), 'does';
ck $d.^name, 'Bar+{E}', 'named after the enum';

my $n = "T" but E(1);
ck $n.E.raku, 'E::b', 'given a number';
ck $n.b, True, 'its member';

enum Maybe <No Yes Dunno>;
class Foo does Maybe { }
my $f = Foo.new(Maybe => No);
ck ($f.No, $f.Yes, $f.Dunno), (True, False, False), 'a class that does the enum';

# other values mixed in
ck (5 but "five").Str, 'five', 'a Str';
ck ?(0 but True), True, 'a Bool';

say "PASS";
