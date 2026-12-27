# rakupp#342: a regular method returns the object whose @ or % attribute
# is assigned. The method is called once, before evaluating the right side.
class Graph {
    has @.curves is rw = ({ errorbars => 'on' },);
    has %.options is rw;
}

class Plot {
    has $!graph = Graph.new;
    has @.events;
    method graph() { @!events.push('receiver'); $!graph }
    method curve() { @!events.push('value'); ({ errorbars => 'off' },) }
    method curves() { $!graph.curves }
    method options() { $!graph.options }
}

my $plot = Plot.new;
$plot.graph.curves = $plot.curve;
die "wrong array contents: {$plot.curves.raku}" unless $plot.curves eqv [{ errorbars => 'off' },];
die "wrong evaluation order: {$plot.events.raku}" unless $plot.events eqv ['receiver', 'value'];

$plot.graph.options = (format => 'pdf', colors => 'on');
die "wrong hash contents: {$plot.options.raku}" unless $plot.options eqv { format => 'pdf', colors => 'on' };

my %source = a => 1;
my $calls = 0;
class PairHolder {
    method pair() { $calls++; %source.pairs[0] }
}
my $holder = PairHolder.new;
$holder.pair.value = 2;
die "wrong Pair store: $calls calls, value {%source<a>}" unless $calls == 1 && %source<a> == 2;

say 'PASS';
