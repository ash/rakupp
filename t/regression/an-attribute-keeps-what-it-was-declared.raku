# The container of `has Int $.a where … is default(…)` keeps its type, `where`
# and default by whatever name it is reached.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

class A { has $.u is rw }
class C {
    has Int $.i = 1;
    has $.d is default(9) = 2;
    has $.w where * > 2 = 3;
    has A $.a;
    method i-rw is rw { $!i }
    method d-rw is rw { $!d }
    method w-rw is rw { $!w }
    method a-rw is rw { $!a }
    method topic { given $!i { $_ = 's' } }
    method nested { given $!i { given $_ { $_ = 6 } }; $!i }
    method seen { my $x := $!a; with $!a { 'with' } else { 'none' } }
}
my $c = C.new;
$c.i-rw = Nil;
check $c.i.raku, 'Int', 'Nil through an rw method';
$c.i-rw = 5;
check $c.i, 5, 'a store through it';
try $c.i-rw = 's';
check $!.^name, 'X::TypeCheck::Assignment', 'and a store of the wrong type';
$c.d-rw = Nil;
check $c.d, 9, 'Nil is the default';
try $c.w-rw = 1;
check $!.^name, 'X::TypeCheck::Assignment', 'the where is asked';
try $c.topic;
check $!.^name, 'X::TypeCheck::Assignment', 'the topic of a given';
check $c.nested, 6, 'a given in a given';
check $c.seen, 'none', 'an undefined attribute with an alias';
role R[$min] { has $.n is rw where * > $min }
class D does R[3] { }
my $d = D.new(n => 5);
try $d.n = 1;
check $!.^name, 'X::TypeCheck::Assignment', 'a where that names a role parameter';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
