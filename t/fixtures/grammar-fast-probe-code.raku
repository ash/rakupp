# Code and methods under an alternation the LTM automaton does not cover: the
# branches are ranked by a probe, and what the program's code does under one.
my @log;
sub show($label, $m) {
    say "$label: ", $m.defined && $m ?? "{$m.from}..{$m.to} " ~ $m.gist.subst(/\n/, ' / ', :g) !! 'no';
}
class Log {
    method FALLBACK($name, $/) { @log.push: "act:{$name}<" ~ $/ ~ ">"; make "$name:" ~ $/ }
}
sub run($label, $g, $text, *%o) {
    @log = ();
    my $m = try $g.parse($text, :actions(Log), |%o);
    my $err = $! ?? $!.message !! '';
    show $label, $m;
    say "$label died: $err" if $err;
    say "$label log: ", @log.join(' ') if @log;
    say "$label made: ", $m.made // 'none' if $m;
}

# a method in the declarative prefix: a gap, ranked past without running it
grammar P1 {
    token TOP { [ <a> | <b> | <c> ]+ }
    token a { 'x' <.loud('a')> 'q' }
    token b { 'xy' }
    token c { 'x' <.loud('c')> }
    method loud($w) { @log.push: "loud:$w/{self.pos}"; self }
}
# the roast case: a branch that is only a method
grammar P2 {
    rule TOP { 'lorem' | <.panic> }
    method panic { @log.push: 'panic'; die "The sky is falling!" }
}
# a block in the rule whose alternation is ranked is passed over; one in a rule below it runs
grammar P3 {
    token TOP { [ <w> { @log.push: "top-block/{$/.to}" } <.m> | <n> { @log.push: 'n-block' } ]+ }
    token w { <[a..z]>+ { @log.push: "w-block<$/>" } }
    token n { \d+ { @log.push: "n-inner<$/>" } }
    method m { @log.push: "m/{self.pos}"; self }
}
# an assertion decides under the probe too; a rule it measured is not run again
grammar P4 {
    token TOP { [ <num> <.stop> | <word> | <num> '!' ]+ }
    token num { \d+ <?{ @log.push: "num?<$/>"; $/.Str.chars < 3 }> }
    token word { \w+ { @log.push: "word<$/>" } }
    method stop { @log.push: "stop/{self.pos}"; self.pos %% 2 ?? self !! Nil }
}
# an assertion that reads what an action made stands in under a probe
grammar P5 {
    token TOP { [ <tag> <?{ $<tag>.tail.made.ends-with('b') }> <.mark> 'x' | <tag> 'y' | <tag> ]+ }
    token tag { <[a..c]> }
    method mark { @log.push: "mark/{self.pos}"; self }
}
# a branch that fails after the method ranks by where it met it
grammar P6 {
    token TOP { [ 'ab' <.m> 'zz' | 'a' <.m> 'b' | 'abc' ] .* }
    method m { @log.push: "m/{self.pos}"; self }
}
# nested: an uncovered alternation inside a rule under another
grammar P7 {
    token TOP { [ <group> | <atom> <.m> ]+ }
    token group { '(' [ <atom> <.m> | <group> ]* ')' { @log.push: "group<$/>" } }
    token atom { <[a..z]> { @log.push: "atom<$/>" } }
    method m { @log.push: "m/{self.pos}"; self }
}
# a dynamic variable set by code under the probe is taken back
grammar P8 {
    token TOP { :my $*N = 0; [ <one> <.m> | <two> ]+ { @log.push: "N=$*N" } }
    token one { 'a' { $*N++ } }
    token two { 'b' { $*N += 10 } }
    method m { @log.push: "m/{self.pos} N=$*N"; self }
}
# a `regex` and a quantifier that give back across the method
grammar P9 {
    regex TOP { [ <w> <.m> ';' | <w> ]+ }
    regex w { \w+? }
    method m { @log.push: "m/{self.pos}"; self }
}
# in a proto's candidate, under an uncovered alternation of protos
grammar P10 {
    token TOP { [ <stmt> <.m> | <expr> ]+ % ';' }
    proto token stmt {*}
    token stmt:sym<let> { <sym> ' ' <id> { @log.push: "let<$<id>>" } }
    token stmt:sym<go>  { <sym> }
    token expr { <id> '+' <id> { @log.push: "expr<$/>" } }
    token id { <[a..z]>+ }
    method m { @log.push: "m/{self.pos}"; self }
}

for (P1) => ['xy', 'xqxy', 'xxy', 'xyx', 'xz'], (P2) => ['lorem', 'lorem ', 'unrelated'],
    (P3) => ['ab12cd', '7', 'ab!'], (P4) => ['12ab', '1ab', '123', '12!ab', '1!'],
    (P5) => ['bx', 'ay', 'abc', 'bxbyb', 'ax'], (P6) => ['abzz', 'abc', 'abq', 'ac'],
    (P7) => ['a(b(c))d', '(ab)', '(a', 'x'], (P8) => ['ab', 'aab', 'ba', 'c'],
    (P9) => ['ab;cd', 'ab', ';'], (P10) => ['let a;go;b+c', 'go;let x', 'a+b;a+', 'stop'] -> $p {
    my $g = $p.key;
    for $p.value.kv -> $i, $t { run "{$g.^name}.$i", $g, $t }
}
# again: the image is kept between parses
run "P3 again", P3, 'x1y2';
run "P7 again", P7, '((a)b)';
show "P1 sub", P1.subparse('xyxq!!');
show "P10 rule", P10.parse('let q', :rule<stmt>);
