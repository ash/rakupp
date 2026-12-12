# A grammar with actions over a 60,000-line INI file: rules, alternation,
# captures, an action class building a hash of hashes.
grammar INI {
    token TOP     { [ <section> | <blank> ]* }
    token blank   { \h* [ ';' \N* ]? \n }
    token section { <header> [ <pair> | <blank> ]* }
    token header  { '[' <name> ']' \h* \n }
    token pair    { <key> \h* '=' \h* <value> \h* \n }
    token name    { <[\w.-]>+ }
    token key     { <[\w.-]>+ }
    token value   { <-[\n;]>* }
}
class Build {
    method TOP($/)     { make %( $<section>.map(*.made) ) }
    method section($/) { make ~$<header><name> => %( $<pair>.map(*.made) ) }
    method pair($/)    { make ~$<key> => (~$<value>).trim }
}
my $text = (1 .. 10_000).map({
    "[section.$_]\n; a comment\nname = item $_\nsize = {$_ * 3}\npath = /var/lib/x$_\n\n"
}).join;
my %cfg = INI.parse($text, actions => Build).made;
say %cfg.elems, ' ', %cfg<section.5000><size>, ' ', %cfg<section.9999><path>;
