# A trailing |rest keeps each positional argument and each named option.
my @got;
sub destination($value, Bool :$compile = True, Int :$port = 8142) {
    @got.push($value.^name ~ ' ' ~ $value.elems ~ ' ' ~ $compile ~ ' ' ~ $port);
}
sub forward(Str $command, |rest) {
    destination(|rest);
}
forward('update', [2, 4], :!compile, :port(8210));
forward('update', [1, [2, 3]]);
forward('update', ('item' => 1), :port(8211));
forward('update', [1], :port(8212), :port(8213));

multi pass('update', |rest) { pass('upgrade', |rest) }
multi pass('upgrade', |rest) { destination(|rest) }
pass('update', [2, 4], :!compile, :port(8210));

my @want = q:to/END/.lines;
Array 2 False 8210
Array 2 True 8142
Pair 1 True 8211
Array 1 True 8213
Array 2 False 8210
END
die @got.raku unless @got eqv @want;
say 'PASS';
