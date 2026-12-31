# Regression, compiled only: `@e[$j]` with a list in `$j` was a slice. A list
# a `$` holds is one key, how many it has (src/InterpreterBinding.cpp
# rtIndexGet, 2026-12-30). And `@d[ix()] .= m`, where ix() answers a list, put
# the whole answer into one element (rtSliceTake).
#
# Every line here compiles natively, so the binary runs the fixed code.
# Expectations checked against Rakudo 2026.12.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
my @e = 1, 2, 3, 4;
my $j = (0, 1);
my $r = 0..1;
my %h = a => 1, 'a b' => 3;
my $k = <a b>;
ck @e[$j].join(' '), '3', 'a list in a scalar';
ck @e[$r].join(' '), '3', 'a range in a scalar';
ck %h{$k}.join(' '), '3', 'a list in a scalar, as a hash key';
ck @e[$j.list].join(' '), '1 2', 'its .list is a slice';
ck @e[@$j].join(' '), '1 2', 'so is @$j';

my $n = 0;
sub ix { $n++; (0, 1) }
sub one { $n++; 2 }
@e[ix()] .= reverse;
ck "$n @e[]", '1 2 1 3 4', 'a call that answers a list is a slice to .=';
@e[one()] .= succ;
ck "$n @e[]", '2 2 1 4 4', 'and one that answers a number is an element';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
