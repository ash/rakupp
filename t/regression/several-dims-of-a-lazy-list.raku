# `@l.map({ … })[1;*]` reads the Seq as far as each dimension asks. It answered
# an empty list.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

my @l = (1, 2), (3, 4), (5, 6);
sub rows { @l.map({ .map({ $_ }) }) }
check rows()[1;*].gist, '(3 4)', 'one row';
check rows()[*;1].gist, '(2 4 6)', 'one column';
check rows()[1;0].gist, '3', 'one element';
check (0, 1, 2 ... *).map({ $_, $_ * 2 })[3;1].gist, '6', 'an endless list';
my @a = [1, 2], [3, 4];
check @a[*-1;0].gist, '(3)', 'counted from the end';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
