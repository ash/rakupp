# `<(` and `)>`: the span a rule reports is not where it began and ended.
sub show($label, $m) {
    say "$label: ", $m.defined && $m ?? "{$m.from}..{$m.to} " ~ $m.gist.subst(/\n/, ' / ', :g) !! 'no';
}
class Log {
    has @.seen;
    method FALLBACK($name, $/) { @!seen.push: "$name<" ~ $/ ~ ">{$/.from}"; make "$name:" ~ $/ }
}
sub acts($label, $g, $text, *%o) {
    my $a = Log.new;
    my $m = $g.parse($text, :actions($a), |%o);
    say "$label: ", ($m ?? ~$m !! 'no'), " | ", $a.seen.join(' ');
    say "$label made: ", $m.made // 'none' if $m;
}
grammar T1 { token TOP { <q>+ }; token q { '"' <( <-["]>* )> '"' \s* } }
grammar T2 { token TOP { 'key=' <( \w+ )> ';' } }
grammar T3 { token TOP { <a> <b> }; token a { \d+ <( }; token b { )> \w+ } }
grammar T4 { token TOP { foo <( 123 [ <( xyz ]? } }
grammar T5 { token TOP { [ a <( b || <( a c ]+ )> $ } }
grammar T6 { regex TOP { <w>+ '!' }; regex w { \s* <( \w+? )> \s* } }
grammar T7 { token TOP { <item>+ % ',' }; token item { \s* <( <name> '=' <val> )> \s* }; token name { \w+ }; token val { <( \d+ )> 'u'? } }
grammar T8 { rule TOP { <kw> <( <id> )> }; token kw { let | var }; token id { \w+ } }
grammar T9 { token TOP { <x>* }; token x { <?before a <( b > . | <( c )> d } }
grammar T10 { token TOP { $<all>=[ x <( y )> z ] ( a <( b ) } }
grammar T11 { token TOP { [ <p> | <q> ]+ }; token p { '(' <( \d+ )> ')' }; token q { '[' <( <p> ']' } }
grammar T12 { token TOP { <t> <?{ $<t>.Str eq 'b' }> <u> }; token t { a <( b )> c }; token u { <( \w* } }
grammar T13 { token TOP { [ <s> <:Lu> | <s> '?' | <c> ]+ }; token s { '<' <( \w+ )> '>' }; token c { . } }
grammar T14 { token TOP { ( a <( b )> c ) $0 } }
for (T1) => ['"ab" "cd"', '""', '"a'], (T2) => ['key=val;', 'key=;'], (T3) => ['12ab', '1'], (T4) => ['foo123xyz', 'foo123'],
    (T5) => ['abac', 'acab', 'ab'], (T6) => ['ab cd !', ' a!', '!'], (T7) => ['a=1, b=22u ,c=3', 'a=u'], (T8) => ['let x', 'var  yy ', 'let'],
    (T9) => ['abcd', 'cdab', 'ac'], (T10) => ['xyzab', 'xyza'], (T11) => ['(12)[(3)]', '[(1)', '()'], (T12) => ['abcxyz', 'abc', 'abd'],
    (T13) => ['<ab>X<cd>?z', '<a>', '<'], (T14) => ['abcabc', 'abcb', 'abc'] -> $p {
    my $g = $p.key;
    for $p.value.list -> $t {
        show "{$g.^name} '$t'", $g.parse($t);
        acts "{$g.^name}a '$t'", $g, $t;
        show "{$g.^name}s '$t'", $g.subparse($t);
    }
}
show "rule q", T1.parse('"zz" ', :rule<q>);
show "rule val", T7.parse('42u', :rule<val>);
say T7.parse('a=1,b=2')<item>.map({ .from ~ '-' ~ .to ~ ':' ~ .<val> }).join(' ');
