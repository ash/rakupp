# Lookbehind, an uncovered alternation in a rule with parameters, and a rule
# measured by a probe whose node is kept by a rule that can reach code.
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

# lookbehind: a literal, a class, a subrule, negated, wider than one character
grammar B1 { token TOP { [ a | <?after a> b | <!after b> c ]+ } }
grammar B2 { token TOP { <w>+ }; token w { <?after <.alpha>> \d | <.alpha> | <!after \d ** 2> '-' } }
grammar B3 { token TOP { <k> ':' .* }; token sp { ' ' }; token pf { \w }
    regex k { $<value>=[ <.pf> : [ <-[\n:#]> | <!after <.sp>> '#' ]* <!after <.sp>> : ] <.sp>* } }
grammar B4 { token TOP { <word>+ % ' ' }; token word { <!after \w> \w+ <?after <[aeiou]>> | <?after ' ' | ^> x+ } }
grammar B5 { token TOP { [ <?after ab | xyz> '!' | . ]+ } }
grammar B6 { token TOP { <item>+ }; token item { <?after $<p>=[ab] > c | <!after é> é | \w } }
# a lookbehind that calls a rule with an action, and one inside a `regex` that gives back
grammar B7 { token TOP { <a>+ <?after <d>> '.' }; token a { \w }; token d { \d } }
grammar B8 { regex TOP { <w>+ <?after o> ' ' <w>+ }; regex w { \w+? } }
# a rule with parameters whose alternation the automaton does not cover
grammar B9 {
    token TOP { <entry('')>+ % \n }
    token entry($ind) { $ind [ <key> ':' ' '* <val> | '-' ' '* <val> | <key> ':' \n <entry($ind ~ '  ')>+ % \n ] }
    token key { <!after \w> <[a..z]>+ }
    token val { \d+ { @log.push: "val<$/>" } | <key> }
}
# a rule a probe measured, captured by a rule that can reach code (the method
# makes the alternation one the automaton does not cover)
grammar B10 {
    token TOP { [ <.m> <pair> | <lone> ]+ % ',' }
    method m { self }
    token pair { <name> '=' <num> { @log.push: "pair<$<name>={$<num>}>" } }
    token lone { <name> { @log.push: "lone<$<name>>" } }
    token name { <part>+ % '.' }
    token part { <[a..z]>+ }
    token num { \d+ }
}

for (B1) => ['abc', 'abbc', 'cab', 'acb'], (B2) => ['a1b2', 'a1-', 'a12-', '1'], (B3) => ['ab: 1', 'a b : 2', 'a #b: 3', 'a#b:'],
    (B4) => ['area idea', 'x area', 'tr', 'area x'], (B5) => ['ab!', 'xyz!!', 'a!', '!'], (B6) => ['abc', 'cé', 'éé', 'bc'],
    (B7) => ['ab1.', 'ab.', '1.'], (B8) => ['foo bar', 'fo o', 'fa b'],
    (B9) => ["a: 1\nb: c", "a:\n  b: 2\n  - 3\nc: 4", "- 5", "a:\n b: 1", "a:"],
    (B10) => ['a=1,b', 'a.b=2,c.d,e=3', 'a.b', 'a=,b', '=1'] -> $p {
    my $g = $p.key;
    for $p.value.kv -> $i, $t { run "{$g.^name}.$i", $g, $t }
}
# again: the image is kept between parses
run "B9 again", B9, "x:\n  y:\n    - 7";
run "B10 again", B10, 'q.r=9';
show "B3 sub", B3.subparse('k : v');
show "B9 rule", B9.parse('k', :rule<key>);
