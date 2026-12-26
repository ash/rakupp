# Regression: a compiled statement throws its value away as the interpreter
# does, whatever expression made the value. Only calls with parentheses,
# methods, infixes and `gather` did: what came out of `try`, `do`, another
# prefix, a block or a sub named without parentheses was dropped unseen, so a
# failed process or a Failure in it was lost. t/exe/run.raku compiles this file
# and compares it with the interpreter.
#
# Every expectation below was checked against Rakudo 2026.11.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

my @log;
class L { has $.n; method sink { @log.push($!n) } }
sub l($n) { L.new(:$n) }
sub z { L.new(:n(0)) }

z; for ^2 { z }
ck(@log.join(' '), '0 0 0', 'a sub named without parentheses');
@log = ();
try l(1); try { l(2) }; for ^2 { try l(3) }
ck(@log.join(' '), '1 2 3 3', 'try, with an expression and with a block');
@log = ();
do l(4); do { l(5) }; do if 1 { l(6) }
ck(@log.join(' '), '4 5 6', 'do, with an expression, a block and a statement');
@log = ();
my $kept; try $kept = l(7); do { $kept }; $kept;
my $k = l(8); sub rwk is rw { $k }
rwk; rwk();
ck(@log.join(' '), '', 'a value still in its container is left alone');

sub g { fail "boo" }
sub t1 { g; 5 }
sub t2 { do g(); 5 }
sub t3 { +"zz"; 5 }
sub t4 { my $s = "abc"; $s<k>; 5 }
ck((try t1) // 'died', 'died', 'a Failure from a bare name');
ck((try t2) // 'died', 'died', 'a Failure out of do');
ck((try t3) // 'died', 'died', 'a Failure out of a prefix operator');
ck((try t4) // 'died', 'died', 'a subscript that refused');

my $n = 0;
sub m1 { (1, 2).map({ $n += $_ }) }
m1; try m1;
ck($n, 6, 'a lazy map out of a sub runs');

say $fails ?? "FAIL ($fails)" !! "PASS";
exit $fails ?? 1 !! 0;
