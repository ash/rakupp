# Interpolated subrules through the compiled grammar matcher: `<{ code }>`,
# `<$var>`, `$var` and `@var` in a rule. The pattern is known only when it is
# called; it has a frame of its own, it can be backtracked into, and what it
# calls are the grammar's rules, with their actions.
sub show($tag, $m) { say "$tag: ", $m ?? $m.Str !! 'no match' }

# I1 a literal pattern from a block, with actions around it
grammar I1 { token TOP { <a> <{ '\d+' }> <b> }; token a { \w }; token b { \w } }
class A1 { method a($/) { say "  act a {$/}" }; method b($/) { say "  act b {$/}" }; method TOP($/) { say "  act TOP {$/}" } }
show 'I1', I1.parse('x123y', :actions(A1));
show 'I1 fail', I1.parse('x123', :actions(A1));

# I2 the pattern calls rules of the grammar, and their actions fire
grammar I2 {
    token TOP { <item>+ % ',' }
    token item { <{ q[<num> | <word>] }> }
    token num { \d+ }
    token word { <[a..z]>+ }
}
class A2 { method num($/) { say "  num {$/}" }; method word($/) { say "  word {$/}" }; method item($/) { say "  item {$/} keys={$/.keys.sort}" } }
show 'I2', I2.parse('12,ab,7', :actions(A2)) for ^2;

# I3 the pattern can be asked for another answer
grammar I3 { regex TOP { <{ '\w+' }> 'b' $ } }
show 'I3 token', (grammar { token TOP { <{ '\w+' }> 'b' $ } }).parse('aaab');
show 'I3', I3.parse('aaab');
grammar I3b { regex TOP { [ <{ 'a+' }> | x ]+ a } }
show 'I3b', I3b.parse('aaxaa');

# I4 the block sees the captures so far, and the rule's parameters
grammar I4 { token TOP { (\w) '-' <{ $0 }> '-' $<n>=[\d] <{ "x ** $<n>" }> } }
show 'I4', I4.parse('q-q-3xxx');
show 'I4 fail', I4.parse('q-r-3xxx');
grammar I4b { token TOP { <rep('ab')> ';' <rep('c')> }; token rep($s) { <{ "[$s]+" }> } }
show 'I4b', I4b.parse('abab;ccc');
say I4b.parse('abab;ccc')<rep>.map(~*).join('|');

# I5 a variable and an array of the program
my $word = 'he' ~ 'llo';
my @alts = <cat caterpillar dog>;
grammar I5 { token TOP { $word ' ' @alts } }
show 'I5', I5.parse('hello caterpillar');
show 'I5', I5.parse('hello dog');
show 'I5 fail', I5.parse('hello cow');
my $pat = rx/ \d+ '.' \d+ /;
grammar I5b { token TOP { <$pat> | <ident> }; token ident { \w+ } }
show 'I5b', I5b.parse('3.14');
show 'I5b', I5b.parse('pi');

# I6 under an alternation the automaton does not cover, and under a quantifier
grammar I6 {
    token TOP { [ <.m> <pair> | <lone> ]+ % ',' }
    method m { self.nothing }
    token nothing { <?> }
    token pair { <key> '=' <{ '<val>' }> }
    token lone { <{ '<key>' }> }
    token key { <[a..z]>+ }
    token val { \d+ }
}
class A6 { method pair($/) { say "  pair {$/}" }; method lone($/) { say "  lone {$/}" }; method key($/) { say "  key {$/}" }; method val($/) { say "  val {$/}" } }
show 'I6', I6.parse('a=1,b,c=22', :actions(A6));
show 'I6 fail', I6.parse('a=1,b,c=', :actions(A6));

# I7 a pattern this matcher does not lower itself
grammar I7 { token TOP { <{ '\w+ & a \w*' }> '!' <{ rx:P5/[0-9]{2}/ }> } }
show 'I7', I7.parse('abc!42');
show 'I7 fail', I7.parse('bbc!42');

# I8 in a lookahead, and made values
grammar I8 {
    token TOP { <stmt>+ }
    token stmt { <?before <{ '<[a..z]>' }>> <name> ';' }
    token name { <{ '\w+' }> }
}
class A8 { method name($/) { make $/.uc }; method stmt($/) { make $<name>.made }; method TOP($/) { make $<stmt>».made.join('+') } }
say 'I8: ', I8.parse('ab;cd;', :actions(A8)).made;
show 'I8 fail', I8.parse('ab;9;', :actions(A8));

# I9 the pattern calls a proto and a method of the grammar
grammar I9 {
    token TOP { <{ '<op>' }> <{ '<.here> <arg>' }> }
    proto token op {*}
    token op:sym<add> { '+' }
    token op:sym<sub> { '-' }
    method here { self.nothing }
    token nothing { <?> }
    token arg { \d+ }
}
class A9 { method op:sym<add>($/) { say "  add" }; method op:sym<sub>($/) { say "  sub" }; method arg($/) { say "  arg {$/}" } }
show 'I9', I9.parse('-5', :actions(A9));
show 'I9', I9.parse('+17', :actions(A9));

# I10 subparse, and a second grammar with the same pattern text
grammar I10a { token TOP { <{ '<w>' }> }; token w { a+ } }
grammar I10b { token TOP { <{ '<w>' }> }; token w { b+ } }
show 'I10a', I10a.subparse('aab');
show 'I10b', I10b.subparse('bba');
show 'I10a', I10a.parse('aa');
