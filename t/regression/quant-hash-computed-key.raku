# `$b{"A".lc} = 0` left the element in a BagHash with a weight of 0: a key that
# is a call went the way of a slice, and past the store a BagHash has.
use Test;
plan 9;
sub key { "a" }
my $b = BagHash.new(<a b>);
$b{"A".lc} = 0;
is $b.keys, "b", 'a weight of 0 takes the element out (a method call as the key)';
$b = BagHash.new(<a b>); $b{key()} = 0;
is $b.elems, 1, '…and a routine call as the key';
$b{key()} = 3; is $b<a>, 3, 'a weight above 0 is stored';
my $s = SetHash.new(<a b>); $s{key()} = False;
is $s.keys, "b", 'False takes the element out of a SetHash';
$s{key()} = 5; ok $s<a> === True, 'a SetHash holds True, whatever was stored';
my $m = MixHash.new(<a b>); $m{key()} = 0;
is $m.elems, 1, 'and 0 out of a MixHash';
class K { has $.n; method WHICH { ValueObjAt.new("K|$!n") } }
my $k = BagHash.new(K.new(n => 1)); $k{K.new(n => 1)} = 0;
is $k.elems, 0, 'an object made in the subscript names the one with its WHICH';
sub two { <a b> }
$b = BagHash.new(<a b c>); $b{two()} = 0, 5;
is $b.pairs.sort.map(~*).join(','), "b\t5,c\t1", 'a call that answers a list is still a slice';
my $n = 0; sub counted { $n++; "a" }
$b{counted()} = 1; is $n, 1, 'the key is computed once';
