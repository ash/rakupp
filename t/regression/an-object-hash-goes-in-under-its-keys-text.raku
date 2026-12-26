# `my %o{Any}` put into a Hash or a Map with Str keys: the keys become text,
# whichever way it goes in. Several ways kept the engine's own "Int|0".
my @bad;
sub check($got, $what) { @bad.push("$what: {$got.raku}") unless $got.keys.sort.raku eq '("0", "2").Seq' && $got<2> == 3 }
my %o{Any} = 0, 1, 2, 3;
my %m is Map = %o;
check %m, 'is Map';
check Map.new(%o), 'Map.new';
check Hash.new(%o), 'Hash.new';
check %o.Map, '.Map';
check (%o,).Hash, 'a list, .Hash';
check hash(%o), 'hash()';
check %o.pairs.Map, '.pairs.Map';
my %h = %o.pairs;
check %h, 'assigned pairs';
my %p;
%p.push: %o.pairs;
check %p, 'pushed';
my %q{Any} = %o;
@bad.push('an object hash keeps its keys') unless %q.keys.all ~~ Int;
.say for @bad;
exit 1 if @bad;
say 'PASS';
