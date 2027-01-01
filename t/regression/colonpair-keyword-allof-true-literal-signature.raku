# Regression: three reports from nats.raku.
#   #417 `f :token{ …; … }` read the block as a regex and died at parse time
#   #418 `await Promise.allof(…)` answered the Promise, not True
#   #419 `:("bla").raku` was `:($)`
# The siblings are in t/siblings/families (a-colon-pair-s-key-is-any-word,
# a-combined-promise-is-kept-with-true, a-literal-parameter-prints-its-literal).

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

my $c = 0;
sub f(:&token, :&rule, :&regex) { (&token, &rule, &regex).grep(*.defined).map({ $_() }).join(",") }
ck((f :token{ $c++; "s3cr3t" }), "s3cr3t", ':token{ … } passes a block');
ck(f(:rule{ $c++; "r" }, :regex{ $c++; "x" }), "r,x", ':rule{ … } and :regex{ … } too');
ck($c, 3, 'and each block ran');

ck((await Promise.allof: start { 1 }, start { 2 }), True, 'await allof is True');
ck((await Promise.anyof: start { 1 }, Promise.in(5)), True, 'await anyof is True');
ck((await Promise.allof: start { die "x" }), True, 'a broken member changes nothing');
my $w;
react { whenever Promise.allof(start { 1 }) { $w = $_ } }
ck($w, True, 'whenever over an allof gets True');

ck(:("bla").raku, ':("bla")', 'a string literal parameter');
ck(:(42, -1.5, $x).raku, ':(42, -1.5, $x)', 'number literals');
multi m("a") { 1 }
multi m(3) { 2 }
ck(&m.candidates.map(*.signature.raku).join("|"), ':("a")|:(3)', 'the candidates of a multi');

say $fails ?? "FAIL ($fails)" !! "PASS";
exit $fails ?? 1 !! 0;
