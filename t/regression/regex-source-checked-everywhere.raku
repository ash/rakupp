# Regression (GENERALISE-PLAN phase 4, "regex source"): a symbol that is no
# regex syntax must be quoted to match as itself, WHEREVER the regex is
# written. A scan of a `/…/` literal's text asked, so a token, a rule, the
# pattern of `s///`, an anonymous regex and the inside of `<?before …>` were
# not checked: `my token t { a,b }` matched "a,b". The regex compiler is asked
# now, and it reads them all.
#
# Runs clean under Rakudo too. The family t/siblings/families/
# regex-source-unquoted-symbol.txt holds the full table.
use MONKEY-SEE-NO-EVAL;

my $fails = 0;
sub refused($code) { try EVAL $code; $! ?? $!.^name.split('+')[0] !! 'ok' }
sub check($code, $want) {
    my $got = refused($code);
    if $got ne $want { say "FAIL: $code: got $got, want $want"; $fails++ }
    else { say "ok - $code" }
}

# ---- with more of the pattern after it: two complaints, one group
check $_, 'X::Comp::Group' for
    '"a,b" ~~ /a,b/', 'my $r = rx/a-b/', '"a=b" ~~ m:i/a=b/', '"a;b" ~~ /a;b/', '"a!b" ~~ /a!b/',
    'my $s = "a,b"; $s ~~ s/a,b/z/', 'my $s = S/a-b/z/ given "a-b"', 'my $s = "a,b"; $s ~~ s[a,b] = "z"',
    'my token t { a,b }', 'my rule t { a-b }', 'my regex t { a=b }',
    'my grammar G { token TOP { a,b } }', 'my grammar G { rule TOP { a€b } }',
    'my grammar G { proto token t {*}; token t:sym<q> { a,b } }',
    'my $r = token { a,b }', 'my $r = regex { a…b }',
    '"a,b" ~~ / [a,b] /', '"a,b" ~~ / (a,b) /', '"a,b" ~~ / z | a,b /', '"a,b" ~~ / $<n>=[a,b] /',
    '"a,b" ~~ / <?before a,b> a /', '"a,b" ~~ / <!before a,b> a /', '"a,b" ~~ / a <?after a,b>? /',
    '"a,b".subst(/a,b/, "z")', '"-b" ~~ /-b/';
# ---- alone or last: the one complaint
check $_, 'X::Syntax::Regex::UnrecognizedMetachar' for '"a," ~~ /a,/', '"," ~~ /,/', 'my token t { a- }';
# ---- quoted, escaped, or owned by something else: fine
check $_, 'ok' for
    '"a,b" ~~ / a "," b /', q["a-b" ~~ / a '-' b /], '"a,b" ~~ / a \, b /', '"a€b" ~~ / a \€ b /',
    '"a,b" ~~ / a <[,]> b /', '"ab" ~~ / a { my $v = "a,b" } b /', 'my token t { a "," b }',
    'my $p = "a,b"; "a,b" ~~ / $p /', 'my @l = <x y>; "ay" ~~ / a @l /', '"a1" ~~ / a @( 1, 2 ) /',
    '"a" ~~ / :my $x = 1; a /', 'my $a = 1; my regex t { :temp $a = 5; a }', '"foo" ~~ m:nth(1,2)/o/',
    'my $s = "aXb"; $s ~~ tr/a..b/A..B/', 'my $é-ü = "h"; "h" ~~ /$é-ü/', '"h" ~~ /<alpha>/',
    '"a" ~~ / a ** 1..2 /', '"a,a" ~~ / a+ % "," /', '"héllo" ~~ /héllo/';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
