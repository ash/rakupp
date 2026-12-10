# Read a Match from a parse WITHOUT actions in many orders. From the compiled
# matcher (the default; RAKUPP_GRAMMAR_FAST=0 is the other) such a Match builds
# its captures when they are first read (matchForce,
# src/InterpreterRegex.cpp), so every way in has to give what the eager build
# gives. Run by t/regression/grammar-fast.raku with the matcher off and on.
grammar KV {
    token TOP   { <pair>+ %% ';' }
    token pair  { <key> '=' <value> }
    token key   { <[a..z]>+ }
    proto token value {*}
    token value:sym<num>  { \d+ }
    token value:sym<list> { '[' ~ ']' [ <value>* % ',' ] }
    token value:sym<word> { $<first>=<[a..z]> $<rest>=<[a..z]>* }
}
my $text = 'a=1;bc=[2,[3,x],yz];d=[];e=word';

sub fresh { KV.parse($text) }

say '1 ', fresh().Str;
say '2 ', fresh().from, ' ', fresh().to, ' ', fresh().chars, ' ', ?fresh();
say '3 ', fresh().^name, ' ', fresh() ~~ KV, ' ', fresh() ~~ Match;
say '4 ', fresh()<pair>.elems, ' ', fresh()<pair>[1]<key>.Str;
say '5 ', fresh()<pair>[1]<value><value>[1]<value>[1]<first>.Str;
say '6 ', fresh().keys.sort.join(','), ' | ', fresh().hash.keys.sort.join(',');
say '7 ', fresh().list.elems, ' ', fresh().elems, ' ', fresh().pairs.elems;
say '8 ', fresh().caps.map({ .key ~ ':' ~ .value.Str }).join(' ');
say '9 ', fresh().chunks.map({ .key ~ ':' ~ .value.Str }).join(' ');
say '10 ', fresh()<pair>[3]<value>.caps.map({ .key ~ ':' ~ .value.Str }).join(' ');
say '11 ', fresh()<pair>[2]<value><value>.raku, ' ', fresh()<pair>[2]<value><value>.elems;
say '12 ', fresh()<nope>.raku, ' ', fresh()[0].raku, ' ', (fresh()<pair>:exists), ' ', (fresh()<nope>:exists);
say '13 ', fresh().made.raku, ' ', fresh()<pair>[0].made.raku;
say '14 ', fresh().orig eq $text, ' ', fresh()<pair>[1].prematch, ' ', fresh()<pair>[1].postmatch;
say '15 ', fresh()<pair>[1]<value>.^name, ' ', fresh()<pair>[1]<value> ~~ KV, ' ', fresh()<pair>[3]<value><first>.^name;
say '16 ', fresh()<pair>».<key>».Str.join('+');
say '17 ', fresh().values.map(*.elems).join(',');
say '18 ', fresh().kv.map({ $_ ~~ Str ?? $_ !! .elems }).join(',');

# one Match, read twice and through a copy
my $m = fresh();
my $c = $m;
say '19 ', $c<pair>[0]<key>.Str, ' ', $m<pair>[0]<key>.Str, ' ', $m<pair>[0] === $c<pair>[0];
say '20 ', $m.gist eq fresh().gist, ' ', $m.raku eq fresh().raku, ' ', $m.gist.chars;

# a child kept after the parent is gone
my $kid = do { my $p = fresh(); $p<pair>[1]<value> };
say '21 ', $kid.Str, ' ', $kid<value>.elems, ' ', $kid<value>[1]<value>[0].Str, ' ', $kid.from;

# make on a Match nobody has read yet, and on a child
my $w = fresh();
$w.make(42);
say '22 ', $w.made, ' ', $w<pair>.elems;
my $w2 = fresh();
my $k2 = $w2<pair>[0];
$k2.make('kid');
say '23 ', $k2.made, ' ', $w2.made.raku, ' ', $k2<key>.Str;

# $/ and the variables it feeds
KV.parse($text);
say '24 ', $<pair>[3]<key>.Str, ' ', $/<pair>.elems, ' ', ~$<pair>[0];
if KV.parse('q=7') { say '25 ', ~$<pair>[0]<value>, ' ', $<pair>[0]<value>.^name }

# subparse, a rule of one's own, and a failed parse
say '26 ', KV.subparse('a=1;;;').Str, ' ', KV.subparse('a=1;;;')<pair>.elems;
say '27 ', KV.parse('[1,[2]]', :rule<value>)<value>[1]<value>[0].Str;
say '28 ', KV.parse('=').raku;

# the tree as data
sub walk($m, $d = 0) {
    my @o;
    for $m.hash.sort(*.key) -> $p {
        for ($p.value ~~ Match ?? ($p.value,) !! $p.value.list) -> $v { @o.push: '  ' x $d ~ $p.key ~ '=' ~ $v.Str; @o.append: walk($v, $d + 1) }
    }
    @o
}
say '29';
.say for walk(fresh());

# several threads asking one unread Match
my $shared = fresh();
my @got = await (^8).map: { start { $shared<pair>.map({ .<key>.Str ~ '=' ~ .<value>.Str }).join(';') } };
say '30 ', @got.unique.elems, ' ', @got[0];

# many parses, each read a little
my $sum = 0;
for ^200 { $sum += KV.parse("k=$_;z=[{$_},x]")<pair>[1]<value><value>[0].Str }
say '31 ', $sum;
say '32 ', fresh().gist;
