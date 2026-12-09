# The whole job a grammar is written for: a JSON document parsed with a proto
# token per kind of value and an actions class that builds the data. Next to
# grammar-raw.raku, which only matches, the difference is the Match each action
# receives and the action calls themselves.
grammar JSONText {
    token TOP { \s* <value> \s* }
    proto token value {*}
    token value:sym<object> { '{' \s* [ <pair>* % [ \s* ',' \s* ] ] \s* '}' }
    token value:sym<array>  { '[' \s* [ <value>* % [ \s* ',' \s* ] ] \s* ']' }
    token value:sym<string> { <string> }
    token value:sym<number> { '-'? \d+ [ '.' \d+ ]? }
    token value:sym<true>   { <sym> }
    token value:sym<false>  { <sym> }
    token value:sym<null>   { <sym> }
    token pair   { <string> \s* ':' \s* <value> }
    token string { '"' <text> '"' }
    token text   { <-["]>* }
}

class JSONData {
    method TOP($/)               { make $<value>.made }
    method value:sym<object>($/) { make $<pair>.map(*.made).hash }
    method value:sym<array>($/)  { make $<value>.map(*.made).Array }
    method value:sym<string>($/) { make $<string>.made }
    method value:sym<number>($/) { make +$/ }
    method value:sym<true>($/)   { make True }
    method value:sym<false>($/)  { make False }
    method value:sym<null>($/)   { make Any }
    method pair($/)              { make $<string>.made => $<value>.made }
    method string($/)            { make ~$<text> }
}

my $json = '[' ~ (^400).map(-> $i {
    '{"id": ' ~ $i ~ ', "name": "user' ~ $i ~ '", "active": ' ~ ($i %% 2 ?? 'true' !! 'false')
    ~ ', "score": ' ~ ($i * 7 % 1000) ~ '.' ~ ($i % 100)
    ~ ', "tags": ["alpha", "beta", "gamma"], "nested": {"x": -' ~ $i ~ ', "y": null, "z": [1, 2, 3]}}'
}).join(",\n") ~ ']';

my $data;
for ^2 {
    $data = JSONText.parse($json, :actions(JSONData)).made;
}
say $data.elems, " ", $data.map(*<score>).sum, " ", $data.grep(*<active>).elems,
    " ", $data[399]<name>, " ", $data.map(*<nested><x>).sum;
