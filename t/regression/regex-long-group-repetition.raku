# Regression: a quantified group the engine has no loop for — here
# `[.*? 'Hello' \s* '=' \s* $<result>=(\d+)] *` — spent C++ stack on every
# repetition, so 100,000 records overflowed even the main thread's 1 GiB
# and the process died (SIGSEGV on a Raspberry Pi, SIGBUS on macOS). Past
# the 256th repetition the search now goes on in a loop over an explicit
# stack of repetitions, in the recursion's order, so a run that has to give
# repetitions back no longer overflows either, and neither does a long
# frugal run (`.*?` with what follows 500,000 characters on, `[ab]*?`). The
# fixed 8M-step budget against catastrophic backtracking made 400,000
# records come back as no match; it grows with the subject (issue #250).
# Every line answers the same under Rakudo 2026.09.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) {
    @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want
}

my $n = 500_000;
my $str = 'a b c Hello=10 a b c' x $n;
my $m = $str ~~ m/[.*? 'Hello' \s* '=' \s* $<result>=(\d+)] */;
check so($m), True, 'the report\'s match, at 500,000 records';
check $m<result>.elems, $n, 'every record captured';
check $m<result>[*-1].from, 20 * ($n - 1) + 12, 'the last one where it is';
check ~$m<result>[$n div 2], '10', 'one in the middle';

# what follows the run needs the last record back: the search backtracks
# into a run 100,000 deep
$str = 'a b c Hello=10 a b c' x 100_000;
$m = $str ~~ m/^ [.*? 'Hello' \s* '=' \s* $<result>=(\d+)] * .* 'Hello=10 a b c' $/;
check ($m<result>.elems, $m<result>[*-1].from), (99_999, 1_999_972), 'a deep run gives a record back';
check (('a' x 5000) ~~ /^ (a)* aaa $/)[0].elems, 4997, 'and three of a long run';

# frugal: what follows first, then one more — as long as it takes
check (('x' x 500_000 ~ 'Hello') ~~ /^ .*? 'Hello'/).chars, 500_005, '.*? over 500,000 characters';
check (('ab' x 500_000 ~ 'c') ~~ /^ [ab]*? c/).chars, 1_000_001, 'a frugal group, 500,000 times';
check (('ab' x 100_000 ~ 'c') ~~ /^ (ab)*? c/)[0].elems, 100_000, 'capturing every time';
check (('a' x 1000) ~~ /^ (a)*? $/)[0].elems, 1000, 'up to the end';
$m = ('ab' x 1000 ~ 'c') ~~ /^ ( a | ab | b )*? c $/;
check ($m[0].elems, ~$m[0][0], ~$m[0][*-1]), (1000, 'ab', 'ab'), 'with an alternation';

# a block runs once a repetition, and one after the run once a give-back
my $runs = 0;
$m = ('a' x 400) ~~ /^ [ a { $runs++ } ]* aa $/;
check ($m.chars, $runs), (400, 400), 'a block in the group';
my @seen;
$m = ('a' x 300) ~~ /^ [ (a) { @seen.push: $/.from } ]* aa $/;
check ($m[0].elems, @seen.elems), (298, 300), 'with a capture';
my $tries = 0;
$m = ('a' x 400) ~~ /^ [ (a) ]* { $tries++ } aa $/;
check ($m[0].elems, $tries), (398, 3), 'a block after the run';

# the captures and the rest come back exactly where a run gives back
my $m2 = ('a' x 400) ~~ /^ ( a )* aa $/;
check ($m2[0].elems, $m2.chars), (398, 400), 'giving back two of a long run';
my $m3 = ('x,' x 500 ~ 'x') ~~ /^ (x)+ % ',' $/;
check $m3[0].elems, 501, 'with a separator';
check (('x,' x 1000 ~ 'x') ~~ /^ (x)+ % ',' ',x' $/)[0].elems, 1000, 'giving back over a separator';
$m3 = ('x,' x 1000) ~~ /^ (x)+ %% ',' $/;
check ($m3[0].elems, $m3.chars), (1000, 2000), 'a trailing separator';
my $m4 = ('kv;' x 500) ~~ /^ [ $<k>=(k) $<v>=(v) ';' ]* $/;
check ($m4<k>.elems, $m4<v>.elems), (500, 500), 'named captures';
$m4 = ('kv;' x 1001) ~~ /^ [ $<k>=(k) $<v>=(v) ';' ]* 'kv;' $/;
check ($m4<k>.elems, $m4<v>.elems), (1000, 1000), 'named captures given back';
my $m5 = ('ab' x 400 ~ 'c') ~~ /^ [ a | ab | b ]* c $/;
check $m5.chars, 801, 'alternation inside';
check (('ab' x 1000 ~ 'c') ~~ /^ [ a | ab | b ]* c $/).chars, 2001, 'and deeper';
my $m6 = ('ab' x 400) ~~ /^ [ (a) b ]* ab $/;
check ($m6[0].elems, $m6.chars), (399, 800), 'the last repetition given back';
$m6 = ('ab' x 1000) ~~ /^ [ a <( b )> ]* ab $/;
check ($m6.from, $m6.to), (1997, 1998), 'a <( )> given back';
$m6 = ('ab' x 1000 ~ 'b') ~~ /^ [ (a) (b)? ]* b $/;
check ($m6[0].elems, $m6[1].elems), (1000, 1000), 'an optional capture given back';
$m6 = ('a' x 1000 ~ 'b') ~~ /^ [ (a)* c || (a)* b ]/;
check ($m6[0].elems, $m6[1].defined), (1000, False), 'a failed branch leaves nothing behind';

if @fail {
    .say for @fail;
    say "FAIL";
    exit 1;
}
say "PASS";
