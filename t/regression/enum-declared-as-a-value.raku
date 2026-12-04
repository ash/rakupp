# An enum declared where a value is wanted declares its members for the code
# that follows, as a statement-level one does. `my %h = enum :: <x1 x2 x3>;
# say x2.value` was refused before it ran: "Undeclared routines: x2".
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

my %h = enum :: <x1 x2 x3>;
ck %h.sort.raku, '(:x1(0), :x2(1), :x3(2)).Seq', 'the value is the Map of the members';
ck x2.value, 1, 'a member, afterwards';
ck x3.raku, '::x3', 'it has no enum name';

my %p = enum <p1 p2>;
ck %p.elems, 2, 'without the colons';
ck p2.value, 1, 'its member';

my $m = enum :: <u1 u2>;
ck $m.^name, 'Map', 'in a scalar';
ck u2.value, 1, 'its member';

my %f = enum F <m1 m2>;
ck %f.sort.raku, '(:m1(0), :m2(1)).Seq', 'a named one';
ck m2.raku, 'F::m2', 'its member';
ck F.keys.sort.raku, '("m1", "m2").Seq', 'and its type';

ck (enum :: <i1 i2>).elems, 2, 'in parentheses';
ck i2.value, 1, 'its member';

my %q = enum :: (one1 => 1, two2 => 2, three3 => 4);
ck two2 + three3, 6, 'a list of pairs';

sub show(%m) { %m.elems }
ck show(enum :: <arg1 arg2 arg3>), 3, 'as an argument';
ck arg3.value, 2, 'its member';

{
    my %b = enum :: <blk1 blk2>;
    ck blk2.value, 1, 'in a block';
}

ck x2 ~~ Int, True, 'a member is an Int';
ck x2.key, 'x2', 'with its key';
ck x1.succ.raku, '::x2', 'and its neighbours';

say "PASS";
