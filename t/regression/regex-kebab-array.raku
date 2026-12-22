# Regression (#362): a kebab-case array in a regex. Cro::HTTP::Cookie says
#     token cookie-av:sym<samesite>  { :i 'SameSite=' @same-site-opts }
# and the module would not compile: "Unrecognized regex metacharacter -". The
# regex compiler, which the parser asks about unquoted symbols, read `@` and
# then letters, so the `-` of the name was a bare symbol. It now reads the name
# as the lexer does. An empty array, which stays in the pattern, matches
# nothing (it matched its own name as text).
# The neighbours are in t/siblings/families/an-array-in-a-regex-is-its-elements.txt.
# Contract: exit 0 + last line PASS.
my @fail;
my @same-site-opts = <Strict Lax None>;

# the reported shape: a proto candidate in a grammar
grammar Cookie {
    token TOP { <cookie-av> }
    proto token cookie-av {*}
    token cookie-av:sym<samesite> { :i 'SameSite=' @same-site-opts }
}
@fail.push('grammar') unless Cookie.parse('samesite=LAX');
@fail.push('grammar-no') if Cookie.parse('SameSite=Bogus');

# a regex literal, quantified, the assertion form
@fail.push('literal') unless 'SameSite=None' ~~ / 'SameSite=' @same-site-opts /;
@fail.push('quantified') unless ('LaxNone' ~~ /^ @same-site-opts+ $/) eq 'LaxNone';
@fail.push('assertion') unless 'Strict' ~~ / <@same-site-opts> /;

# an empty array matches nothing, kebab or not
my @no-opts;
my @e;
@fail.push('empty-kebab') if "x\@no-opts" ~~ / x @no-opts /;
@fail.push('empty') if "x\@e" ~~ / x @e /;
@fail.push('empty-optional') unless 'x' ~~ / x @no-opts? $/;

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
