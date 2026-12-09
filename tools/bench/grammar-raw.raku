# A JSON document parsed by a grammar with no actions, then three values read
# out of the tree: matching, and the Match nodes that are asked for. Nothing
# else in this directory runs a grammar; regex.raku matches one short pattern.
# Tokens, `|` alternations, `%` separators and recursion, on 62 KB, three times.
grammar JSONText {
    token TOP     { \s* <value> \s* }
    token value   { <object> | <array> | <string> | <number> | <literal> }
    token object  { '{' \s* [ <pair>* % [ \s* ',' \s* ] ] \s* '}' }
    token pair    { <string> \s* ':' \s* <value> }
    token array   { '[' \s* [ <value>* % [ \s* ',' \s* ] ] \s* ']' }
    token string  { '"' [ <-["\\]>+ | '\\' . ]* '"' }
    token number  { '-'? \d+ [ '.' \d+ ]? [ <[eE]> <[+-]>? \d+ ]? }
    token literal { 'true' | 'false' | 'null' }
}

my $json = '[' ~ (^400).map(-> $i {
    '{"id": ' ~ $i ~ ', "name": "user' ~ $i ~ '", "active": ' ~ ($i %% 2 ?? 'true' !! 'false')
    ~ ', "score": ' ~ ($i * 7 % 1000) ~ '.' ~ ($i % 100)
    ~ ', "tags": ["alpha", "be\\"ta", "gamma"], "nested": {"x": -' ~ $i ~ ', "y": null, "z": [1, 2e3, 3]}}'
}).join(",\n") ~ ']';

my $chars = 0;
my $last;
for ^3 {
    my $m = JSONText.parse($json) or die "no parse";
    $chars += $m.chars;
    $last = $m;
}
my @records = $last<value><array><value>.list;
say $chars, " ", @records.elems, " ", ~@records[399]<object><pair>[3]<value>;
