# Regression (2026-12-21): compiled code runs operands and arguments left to
# right, whatever C++ compiler builds it.
#
#   my @q = 10, 3, 2;
#   say @q.shift - @q.shift * @q.shift    # 4; an --exe binary built by GCC on x86-64 said -28
#
# C++ leaves the order of a call's arguments open, and GCC on x86-64 runs them
# from the last to the first. Where the order can show, generated code puts them
# in a braced list, which has one (Codegen's inOrder, RtInOrder). Clang and
# arm64 GCC passed before the fix, so only an x86-64 GCC run proves this file.
my $fail = 0;
my $o = '';
sub t($n, $v) { $o ~= $n; $v }
sub check($what, $got, $want, $order = 'ab') {
    if $got ne $want || $o ne $order {
        $fail++;
        note "$what: got '$got' in order '$o', wanted '$want' in order '$order'";
    }
    $o = '';
}

my @q = 10, 3, 2;
check 'three shifts', @q.shift - @q.shift * @q.shift, '4', '';
@q = <a b c d>;
check 'shifts in a string', @q.shift ~ '-' ~ @q.shift ~ "{@q.shift}{@q.shift}", 'a-bcd', '';
my $i = 1;
check 'steps', $i++ ~ $i ~ ++$i, '123', '';

# operators
check '+', t('a', 8) + t('b', 2), '10';
check '-', t('a', 8) - t('b', 2), '6';
check '/', t('a', 8) / t('b', 2), '4';
check '**', t('a', 8) ** t('b', 2), '64';
check '%%', t('a', 8) %% t('b', 2), 'True';
check '~', t('a', 8) ~ t('b', 2), '82';
check 'x', t('a', 8) x t('b', 2), '88';
check 'cmp', t('a', 8) cmp t('b', 2), 'More';
check 'min', t('a', 8) min t('b', 2), '2';
check 'eqv', t('a', 8) eqv t('b', 8), 'True';
check '+<', t('a', 8) +< t('b', 2), '32';
check '~~', t('a', 8) ~~ t('b', 8), 'True';
check 'a range', t('a', 2) .. t('b', 8), '2 3 4 5 6 7 8';
check 'a sequence', (t('a', 1) ... t('b', 3)), '1 2 3';
check 'a pair', (t('a', 8) => t('b', 2)).value, '2';
check 'zip', (t('a', 8) Z+ t('b', 2)), '10';
check 'four operands', t('a', 1) + t('b', 2) * t('c', 3) - t('d', 4), '3', 'abcd';

# conditions
check 'if <', do { my $r = 'n'; if t('a', 1) < t('b', 2) { $r = 'y' }; $r }, 'y';
check 'if eq', do { my $r = 'n'; if t('a', 'q') eq t('b', 'q') { $r = 'y' }; $r }, 'y';
check 'while', do { my $n = 0; while t('a', $n) < t('b', 2) { $n++ }; $n }, '2', 'ababab';

# an invocant, then the arguments
class C {
    has $.v is rw = 7;
    method two($a, $b) { "$a$b" }
    method named(:$a, :$b) { "$a$b" }
}
check 'a built-in method', t('a', 'abcdef').substr(t('b', 1), t('c', 2)), 'bc', 'abc';
check 'a method', t('a', C.new).two(t('b', 1), t('c', 2)), '12', 'abc';
check 'named arguments', t('a', C.new).named(a => t('b', 1), b => t('c', 2)), '12', 'abc';
check 'a hyper method', (t('a', <ab cd>)>>.substr(t('b', 1))).join, 'bd';

# subs
sub two($a, $b) { "$a$b" }
sub nat(int $a, int $b) { $a * 10 + $b }
sub infix:<zog>($a, $b) { "$a!$b" }
check 'a sub', two(t('a', 1), t('b', 2)), '12';
check 'native parameters', nat(t('a', 1), t('b', 2)), '12';
check 'an operator of its own', t('a', 1) zog t('b', 2), '1!2';

# subscripts
my @a = 10, 20, 30;
my %h = a => 1, b => 2;
sub arr($n) { $o ~= $n; @a }
sub hsh($n) { $o ~= $n; %h }
check 'an element', arr('a')[t('b', 1)], '20';
check 'a value', hsh('a'){t('b', 'b')}, '2';
my @m = [1, 2], [3, 4];
check 'two subscripts', @m[t('a', 1)][t('b', 0)], '3';
check 'push', arr('a').push(t('b', 1), t('c', 2)).elems, '5', 'abc';

# native routines, which compile to plain C++ arithmetic
my int $c = 0;
sub ni(int $n --> int) { $c = $c * 10 + $n; $n }
my int $r = ni(1) + ni(2) * ni(3);
check 'native routines', "$r $c", '7 123', '';

# what a match leaves in $/ is read after it
sub mm { ('g4' ~~ /\d/) ~ $/ ~ ('h7' ~~ /\d/) ~ $/ }
check 'a match and its $/', mm(), '4477', '';

say $fail ?? "FAIL: $fail" !! 'PASS';
exit $fail ?? 1 !! 0;
