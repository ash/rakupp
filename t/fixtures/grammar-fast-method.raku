# A method of the grammar called as a subrule: `<.panic(…)>`, `<probe>`,
# and what the method's own `self.rule` matches in the running parse.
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

# the die-for-parse-errors idiom, with arguments and the cursor's accessors
grammar M1 {
    token TOP { <word>+ % ' ' [ $ || <.panic("junk", 3)> ] }
    token word { <[a..z]>+ }
    method panic($msg, $n) { @log.push: "panic/{self.pos}"; die "$msg/$n at {self.pos} of '{self.target}'" }
}
# a method that hands on to a rule: capturing, non-capturing, aliased
grammar M2 {
    token TOP { 'a' <probe> 'c' <.probe>? <x=probe>? }
    token b { 'b'+ }
    method probe { @log.push: "probe/{self.pos}"; self.b }
}
# zero-width pass, and a method that says no
grammar M3 {
    token TOP { <item>+ }
    token item { <.note> <[a..z]> <.even>? }
    method note { @log.push: "note/{self.pos}"; self }
    method even { self.pos %% 2 ?? self !! Nil }
}
# a rule with parameters called from the method, and a rule that calls a method in turn
grammar M4 {
    token TOP { <line>+ }
    token line { <open> <.body> <close> \n? }
    token open { <[(\[]> }
    token close { <[)\]]> }
    token inner { <[a..z]>+ <.seen>? }
    token rep($c) { $c+ }
    method body { @log.push: "body/{self.pos}"; my $i = self.inner; $i ?? $i.rep('!') !! $i }
    method seen { @log.push: "seen/{self.pos}"; self }
}
# under `|`: ranking runs no method, the longer branch wins. (The method comes after
# the declarative prefix here; inside it, see grammar-fast-probe-code.raku.)
grammar M5 {
    token TOP { [ <a> | <b> | <c> ]+ }
    token a { 'x' {} <.loud('a')> 'q' }
    token b { 'xy' }
    token c { 'x' {} <.loud('c')> }
    method loud($w) { @log.push: "loud:$w/{self.pos}"; self }
}
# in a quantifier, in a proto's candidate, inherited, and a `regex` that comes back to it
grammar Base6 { method tick { @log.push: "tick/{self.pos}"; self } }
grammar M6 is Base6 {
    token TOP { <stmt>+ % ';' }
    proto token stmt {*}
    token stmt:sym<let> { <sym> ' ' <id> {} [ <.tick> ',' <id> ]* }
    token stmt:sym<go>  { <sym> {} <.tick> }
    token id { <[a..z]>+ }
}
grammar M7 {
    regex TOP { <w>+ <.at-end> }
    regex w { \w+? }
    method at-end { @log.push: "end?/{self.pos}"; self.pos == self.target.chars ?? self !! Nil }
}
# a built-in shadowed by a method that steps over itself, and a method reading a dynamic
grammar M8 {
    token TOP { :my $*DEPTH = 0; <t>+ }
    token t { <.ws> <.deeper> \w+ }
    method ws { @log.push: "ws/{self.pos}"; callsame }
    method deeper { $*DEPTH++; @log.push: "depth$*DEPTH"; self }
}
# the method's rule has captures and an action of its own
grammar M9 {
    token TOP { <pair>+ % ',' }
    method pair { self.kv }
    token kv { <k> '=' <v> }
    token k { <[a..z]>+ }
    token v { \d+ }
}
# a method that calls a method, and one that returns something that is no Match
grammar M10 {
    token TOP { 'a' <.first> 'c' }
    token b { 'b' }
    method first { self.second }
    method second { self.b }
}
grammar M11 {
    token TOP { 'a' <.wrong> }
    method wrong { 42 }
}

for (M1) => ['ab cd', 'ab cd!', 'ab  cd'], (M2) => ['abc', 'abbcbb', 'abbcbbb', 'ac', 'abcb!'],
    (M3) => ['ab', 'abcd', 'a1'], (M4) => ["(ab!!)\n[c!]", "(ab)", "(ab!!]", "[x!["],
    (M5) => ['xy', 'xqxy', 'xxy', 'xyx', 'xz'], (M6) => ['let a,b;go', 'go;let x', 'let a,;go', 'stop'],
    (M7) => ['abc', 'ab c', ''], (M8) => ['ab cd', ' a', '!'], (M9) => ['a=1,bc=22', 'a=1,b', '=1'],
    (M10) => ['abc', 'ac'], (M11) => ['a'] -> $p {
    my $g = $p.key;
    for $p.value.kv -> $i, $t { run "{$g.^name}.$i", $g, $t }
}
# again, the same grammars a second time over: the image is kept between parses
run "M2 again", M2, 'abbbc';
run "M5 again", M5, 'xyxq';
run "M9 again", M9, 'zz=9';
# subparse, and a rule called as the entry point
show "M2 sub", M2.subparse('abbc!!');
show "M9 rule", M9.parse('k=5', :rule<pair>);
show "M6 rule", M6.parse('go', :rule<stmt>);
say "M9 keys: ", M9.parse('a=1,b=2')<pair>.map({ .<k> ~ '>' ~ .<v> }).join(' ');
