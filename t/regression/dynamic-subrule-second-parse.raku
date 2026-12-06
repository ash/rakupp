# A `<{ code }>` pattern that calls a rule of its grammar parses a second
# time: its compiled regex is kept for the interpreter's life, and the
# `<foo>` in it remembered where the FIRST parse's matcher had found foo —
# a matcher that parse had since destroyed — so the second `G.parse` read
# freed storage and the process died with a segfault. The node's cache now
# says which matcher it belongs to. Found by the review of src/
# (docs/dev/findings/src-review-2026-11-09.md, F2). Every line answers the
# same under Rakudo 2026.09.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

grammar G { token TOP { <{ q[<foo>] }> }; token foo { a } }
grammar H { token TOP { <{ q[<foo>] }> }; token foo { b } }
ck ~G.parse("a"), 'a', 'the first parse';
ck ~G.parse("a"), 'a', 'the second';
ck ~H.parse("b"), 'b', "the same pattern text in another grammar finds that grammar's rule";
ck ~G.parse("a"), 'a', '…and the first grammar still finds its own';
ck H.parse("a"), Nil, '…which the other does not match';

grammar L { token TOP { <x>+ }; token x { <{ q[<y>] }> }; token y { \d } }
ck ~L.parse("123"), '123', "a dynamic subrule under a quantifier, parse $_" for ^3;

# The same store had a second tenant: the automaton that ranks a `|` in such
# a pattern was built over the first matcher's rules and kept on the node,
# so from the second parse on the alternation matched nothing. It is the
# calling matcher's now.
grammar A { token TOP { <item>+ % ',' }; token item { <{ q[<num> | <word>] }> }; token num { \d+ }; token word { <[a..z]>+ } }
ck ~A.parse("12,ab,7"), '12,ab,7', "an alternation in a dynamic pattern, parse $_" for ^3;
grammar B { token TOP { <{ q[<num> | <word>] }> }; token num { <[a..z]>+ }; token word { \d+ } }
ck ~B.parse("ab"), 'ab', "the same alternation in another grammar ranks by that grammar's rules";
ck ~A.parse("ab"), 'ab', '…and the first by its own';

# An action of a rule such a pattern calls fires once, in its place: under an
# alternation that is ranked by trying its branches it fired while the branch
# was only being measured, ahead of the rules before it.
my @fired;
grammar P {
    token TOP { [ <.m> <pair> | <lone> ]+ % ',' }
    method m { self.nothing }
    token nothing { <?> }
    token pair { <key> '=' <{ '<val>' }> }
    token lone { <{ '<key>' }> }
    token key { <[a..z]>+ }
    token val { \d+ }
}
class PA { method key($/) { @fired.push: "key $/" }; method val($/) { @fired.push: "val $/" }; method pair($/) { @fired.push: "pair $/" } }
P.parse("a=1,b", :actions(PA));
# (Rakudo fires `key b` for the branch that then fails as well: squished)
ck @fired.squish.join('; '), 'key a; val 1; pair a=1; key b', 'actions under a dynamic pattern fire in order';

# In a `token` the call commits to the pattern's first match, as a call of a
# named rule does; in a `regex` it can be asked for another.
grammar T { token TOP { <{ '\d+' }> \d } }
ck T.parse("123"), Nil, 'a token does not give back into a dynamic pattern';
grammar R { regex TOP { <{ '\d+' }> \d } }
ck ~R.parse("123"), '123', '…a regex does';

say 'PASS';
