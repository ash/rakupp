# `$obj<k>++` answers what the element held before the step, also when AT-KEY
# gives a Proxy, which by then holds the new value.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

my %s = a => 1;
class K {
    method AT-KEY($k) is raw { Proxy.new(FETCH => { %s{$k} }, STORE => -> $, $v { %s{$k} = $v }) }
    method ASSIGN-KEY($k, $v) { %s{$k} = $v }
}
my $o = K.new;
check $o<a>++, 1, 'the postfix answers what was there';
check $o<a>, 2, 'and steps it';
check $o<a>--, 2, 'down as well';
check ++$o<a>, 2, 'the prefix answers what is there now';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
