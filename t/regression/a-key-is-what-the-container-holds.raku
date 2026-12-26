# An item of `($n, $s)` is the variable's container. A sort, a classify, a Bag or
# an object hash that is given one goes by the value in it: `.sort(*[0])` had put
# 100 before 20.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

my @l;
for 100, 20, 9, 20 { my $n = $_; my $s = "s$_"; @l.push: ($n, $s) }
check @l.sort(*[0]).map(*[0]).join(' '), '9 20 20 100', 'sort by a key';
check @l.sort.map(*[0]).join(' '), '9 20 20 100', 'sort the lists themselves';
check @l.max(*[0])[1], 's100', 'max by a key';
check @l.classify(*[0]){20}.elems, 2, 'classify keys by the value';
check @l.map(*[0]).Bag{20}, 2, 'so does a Bag';
check (20 (elem) @l.map(*[0])), True, 'and a set operator';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
