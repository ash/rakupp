# `has int $!n; $!n = Int` stored the type object and `$!n /= 2` a Rat: a native
# attribute takes, refuses and wraps what a native variable does.
use Test;
plan 33;
sub v(\x) { x }   # (a value the compiler cannot see)
class C {
    has int $.n = 7; has str $.s = "q"; has num $.f = 1e0; has atomicint $.a = 1; has uint $.u = 1;
    method set($to) { my $r = 'refused'; try { $!n = $to; $r = 'taken' }; "$r $!n.raku()" }
    method str($to) { my $r = 'refused'; try { $!s = $to; $r = 'taken' }; "$r $!s.raku()" }
    method num($to) { my $r = 'refused'; try { $!f = $to; $r = 'taken' }; "$r $!f.raku()" }
    method atom($to) { my $r = 'refused'; try { $!a = $to; $r = 'taken' }; "$r $!a.raku()" }
    method half { my $r = 'refused'; try { $!n /= 2; $r = 'taken' }; "$r $!n.raku()" }
    method glue { my $r = 'refused'; try { $!n ~= 1; $r = 'taken' }; "$r $!n.raku()" }
    method up { $!n = 2**63 - 1; $!n++; $!n }
    method add { $!n = 2**63 - 1; $!n += 1; $!n }
    method tail { $!s ~= 5; $!s }
    method both { my $r = 'refused'; try { ($!n, $!s) = v("a"), v("b"); $r = 'taken' }; "$r $!n.raku()" }
    method next { $!a = 2**63 - 1; $!a⚛++; $!a }
}
for "a", 2.5, Int, 2**70 -> \w { is C.new.set(v(w)), 'refused 7', "an int refuses {w.raku}" }
is C.new.set(v(True)), 'taken 1', 'a Bool is stored as its number'; is C.new.set(v(<5>)), 'taken 5', '…and an allomorph too';
is C.new.str(v(5)), 'refused "q"', 'a str refuses an Int'; is C.new.str(v("z")), 'taken "z"', '…and takes a Str';
is C.new.num(v("2")), 'refused 1e0', 'a num refuses a Str';
is C.new.atom(v("a")), 'refused 1', 'an atomicint refuses a Str'; is C.new.atom(v(4)), 'taken 4', '…and takes an Int';
is C.new.half, 'refused 7', '/= leaves no Rat in it'; is C.new.glue, 'refused 7', '~= leaves no Str';
is C.new.up, -(2**63), '++ wraps'; is C.new.add, -(2**63), '+= wraps'; is C.new.next, -(2**63), 'an atomic ++ wraps';
is C.new.tail, "q5", '~= on a str'; is C.new.both, 'refused 7', 'a list assignment checks each';
is (try C.new(n => v("a"))) // 'refused', 'refused', '.new refuses a Str'; is C.new(n => v(8)).n, 8, '…and takes an Int';
is (try C.new(s => v(3))) // 'refused', 'refused', '…for a str too';
class S { has int8 $.n = 127; method up { $!n++; $!n } }
is S.new.up, -128, 'a sized one wraps at its width'; is C.new(u => v(5)).u, 5, 'an unsigned one';
class A { has int $.n is rw = 9223372036854775807; has str $.s is rw = "a" }
my $a = A.new; $a.n++; is $a.n, -9223372036854775808, 'an increment through an accessor wraps';
$a.n = 5; try { $a.n /= 2 }; is $a.n, 5, '…and a division is refused there';
try { $a.n &&= v("x") }; is $a.n, 5, '…and what `&&=` would store';
$a.s ~= 5; try { $a.s &&= v(7) }; is $a.s, 'a5', '…in a str as well';
class U { has uint64 $.n is rw = 0; has uint $!p; method p($v) { $!p = $v; "$!p" }; method up { $!p++; "$!p" } }
my $u = U.new(n => 2**64 - 1); is $u.n, 18446744073709551615, 'an unsigned one holds its largest value';
$u.n = 2**63; is $u.n, 9223372036854775808, '…and 2**63'; $u.n = -1; is $u.n, 18446744073709551615, '…and -1 is its largest';
$u.n++; is $u.n, 0, '…which wraps to 0'; $u.n--; is $u.n, 18446744073709551615, '…and back';
is ($u.p(2**64 - 1), $u.up).join(' '), '18446744073709551615 0', '…in a method as well';
