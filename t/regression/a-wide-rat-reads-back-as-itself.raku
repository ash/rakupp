# `.raku` of a Rat whose denominator is past 64 bits is a decimal only when that
# decimal is the same Rat.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

check Rat.new(1, 10**20).raku, '<1/100000000000000000000>', 'a decimal that would not read back';
check Rat.new(1, 10**18).raku, '0.000000000000000001', 'one inside 64 bits';
check Rat.new(1, 2**70).raku.starts-with('0.000000000000000000000847'), True, 'one that does read back';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
