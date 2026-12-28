# What an operator leaves in a typed attribute, or `.=` in any typed scalar, is
# checked as `=` checks it, and a refusal keeps the old value: `$!n /= 2` put 2.5 in an Int.
use Test;
plan 26;
sub v(\x) { x }
class C {
    has Int $.n is rw = 5; has Str $.s is rw = "a"; has Int $.e is rw; has $.u is rw = 5;
    method div { $!n /= 2 }; method cat { $!n ~= v("x") }; method inc { $!n++ }; method add { $!n += self.ten }; method ten { $!n = 10; 1 }
}
my $o = C.new;
throws-like { $o.n /= 2 }, X::TypeCheck::Assignment, 'an Int attribute refuses a Rat', message => /'$!n; expected Int but got Rat'/;
is $o.n, 5, '…and keeps its value';
throws-like { $o.div }, X::TypeCheck::Assignment, 'in a method too'; try { $o.cat }; is $o.n, 5, '…and for a Str';
$o.inc; $o.n += 2; is $o.n, 8, 'an Int is taken'; is $o.n++, 8, '…a step answers the old one';
try { $o.n &&= v("q") }; is $o.n, 9, '&&= checks'; try { $o.e //= v("q") }; ok !$o.e.defined, '//= checks'; $o.e //= 3; is $o.e, 3, '…and stores an Int';
$o.n = 1; $o.add; is $o.n, 11, 'the right side runs first';
$o.s ~= 5; is $o.s, 'a5', 'a Str takes what is appended'; $o.s = "4"; try { $o.s += 1 }; is $o.s.raku, '"4"', '…but no sum';
$o.u /= 2; is $o.u, 2.5, 'an untyped one takes anything'; try { $o."n"() ~= "x" }; is $o.n, 11, 'a computed name';
$o.n &&= Nil; is $o.n.raku, 'Int', 'a Nil is the default';

subset Small of Int where * < 10;
class W { has $.w is rw where * < 10 = 9; has Small $.m is rw = 9; has Int:D $.d is rw = 5; has Int() $.c is rw = 5 }
my $w = W.new;
try { $w.w++ }; is $w.w, 9, 'a `where`'; try { $w.m += 1 }; is $w.m, 9, 'a subset';
try { $w.d &&= v(Int) }; is $w.d, 5, 'a :D'; $w.c /= 2; is $w.c.raku, '2', 'a coercion converts';

my Int $x = 5; try { $x .= Str }; is $x.raku, '5', '.= into a typed variable'; $x .= succ; is $x, 6, '…takes an Int';
try { $o.n = 7; $o.n .= Str }; is $o.n.raku, '7', '.= into a typed attribute'; $o.s .= uc; is $o.s, '4', '…takes its type';
my Str $t = "ab"; try { $t .= chars }; is $t, 'ab', 'a Str variable'; $w.c .= Str; is $w.c.raku, '2', '.= into a coercion';
my int $i = 5; try { $i .= Str }; is $i, 5, 'a native one';
