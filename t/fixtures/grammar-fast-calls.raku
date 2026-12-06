# Three kinds of call through the compiled grammar matcher: arguments to a
# rule that declares no parameters, an entry rule with parameters, and a
# proto one of whose candidates is a `regex`.
sub show($tag, $m) { say "$tag: ", $m ?? $m.Str !! 'no match' }

# C1 arguments to a rule without parameters: evaluated, and in its %_
my @seen;
grammar C1 {
    token TOP  { <part(:adverb, :n(3))> '-' <part> '-' <part(:other)> }
    token part { <?{ @seen.push(%_.keys.sort.join(',')); 1 }> \w+ }
}
class A1 { method part($/) { say "  part {$/}" } }
show 'C1', C1.parse('ab-cd-ef', :actions(A1));
say 'C1 seen: ', @seen.map({ "[$_]" }).join(' ');

# C2 an entry rule with parameters: defaults bound, visible to its code and its calls
grammar C2 {
    token TOP { <plain> }
    token plain($p = 'ok', $q = 2) { <?{ $p eq 'ok' }> <rep($q)> }
    token rep($n) { \w ** {$n} }
    token dyn($*S = 'x') { <inner>+ }
    token inner { $*S }
}
class A2 { method rep($/) { say "  rep {$/}" }; method plain($/) { say "  plain {$/}" }; method inner($/) { say "  inner {$/}" } }
show 'C2 plain', C2.parse('ab', :rule<plain>, :actions(A2));
show 'C2 plain long', C2.parse('abc', :rule<plain>, :actions(A2));
show 'C2 TOP', C2.parse('ab', :actions(A2));
show 'C2 dyn', C2.parse('xxx', :rule<dyn>, :actions(A2));
show 'C2 sub', C2.subparse('abcd', :rule<plain>);
show 'C2 plain again', C2.parse('zz', :rule<plain>);

# C3 a proto with `regex` candidates
grammar C3 {
    token TOP   { <t> 'x' }
    regex RTOP  { <t> 'x' }
    regex items { <t>+ % ',' ';' }
    proto regex t {*}
    regex t:sym<ab> { a .*? b }
    regex t:sym<cd> { c \w*? d }
    token t:sym<n>  { \d+ }
}
class A3 { method t:sym<ab>($/) { say "  ab {$/}" }; method t:sym<cd>($/) { say "  cd {$/}" }; method t:sym<n>($/) { say "  n {$/}" } }
show 'C3 token', C3.parse('abbx', :actions(A3));
show 'C3 token ok', C3.parse('abx', :actions(A3));
show 'C3 regex', C3.parse('abbx', :rule<RTOP>, :actions(A3));
show 'C3 list', C3.parse('ab,cxdd,42,abb;', :rule<items>, :actions(A3));
show 'C3 list fail', C3.parse('ab,cxdd,4a;', :rule<items>, :actions(A3));
show 'C3 proto top', C3.parse('abxb', :rule<t>, :actions(A3));
show 'C3 proto sub', C3.subparse('abxb', :rule<t>);
show 'C3 proto n', C3.parse('123', :rule<t>, :actions(A3));
say C3.parse('cdd,7;', :rule<items>)<t>.map({ .Str }).join('|');

# C4 the first candidate that matches is the proto's answer: no moving on to the next
grammar C4 {
    regex TOP { <p> 'bc' }
    proto regex p {*}
    regex p:sym<long>  { ab }
    regex p:sym<short> { a }
    regex OTHER { [ <p> | zz ] '?' }
}
show 'C4', C4.parse('abbc');
show 'C4 no second candidate', C4.parse('abc');
show 'C4 short', C4.parse('a?', :rule<OTHER>);
