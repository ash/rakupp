# Two things the automaton that ranks `|` and proto candidates by their
# declarative prefix did not have as Rakudo has them.
#
# A Unicode property class (`<:L>`) ends the prefix. It was something the
# automaton could not model at all, so any alternation or proto that reached
# one was ranked by matching each branch in full instead: longest MATCH, not
# longest prefix.
#
# A call of `ws` ends the prefix. That was so for the built-in `ws` only: a
# grammar's own `token ws { … }` was read into the prefix like any other
# rule, and a branch got longer by the whitespace after it.
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

grammar P1 { token TOP { <:L> {} <:L>+ | <[a..z]> <[a..z]> } }
ck P1.subparse('abc').Str, 'ab', 'a property class ends the prefix: two characters of class outrank it';
grammar P2 { token TOP { <[a..z]> {} <[a..z]>+ | <:L> <:L> } }
ck P2.subparse('abc').Str, 'abc', '…and one character of class does too';
grammar P3 { token TOP { <:L> {} <:L>+ | <:L> <:L> } }
ck P3.subparse('abc').Str, 'abc', 'two prefixes that both end at once: the first branch';
grammar P4 { token TOP { 'a' {} .+ | <:L> 'b' } }
ck P4.subparse('abc').Str, 'abc', 'a literal after the property class is not in the prefix';
grammar P5 { token TOP { <w> | <n> }; token w { <:L>+ {} '!' }; token n { <id> }; token id { <[a..z]> <[a..z0..9]>* } }
ck P5.subparse('ab1').keys.join, 'n', 'through subrules';
grammar P6 { proto token t {*}; token t:sym<id> { <:L>+ }; token t:sym<kw> { 'if' } }
ck P6.subparse('iffy', :rule<t>).Str, 'if', 'a proto: the keyword outranks the candidate that opens with a property class';

grammar W1 { token ws { ' '* }; token TOP { 'ab' | 'a' <.ws> 'b ' } }
ck W1.subparse('ab ').Str, 'ab', "a grammar's own ws ends the prefix";
grammar W2 { token sp { ' '* }; token TOP { 'ab' | 'a' <.sp> 'b ' } }
ck W2.subparse('ab ').Str, 'ab ', '…and the same rule by another name does not';
grammar W3 {
    token ws { \s* }
    proto token s {*}
    token s:sym<c> { 'while' <!before \w> <.ws> x }
    token s:sym<e> { <id> <.ws> '+'? }
    token id { <[a..z]>+ }
}
ck W3.subparse('while x', :rule<s>).Str, 'while x', 'a keyword is not outranked by a name and the space after it';

say 'PASS';
