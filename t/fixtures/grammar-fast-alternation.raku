# Alternations the LTM automaton does not cover (ranked by probing), and
# quantifiers that give back over an item with more than one answer, or are frugal.
my $n = 0;
sub show($label, $m) {
    say "$label: ", $m.defined && $m ?? $m.gist.subst(/\n/, ' / ', :g) !! 'no';
}
class Log {
    has @.seen;
    method FALLBACK($name, $/) { @!seen.push: "$name<" ~ $/ ~ ">"; make "$name:" ~ $/ }
}
sub acts($label, $g, $text, *%o) {
    my $a = Log.new;
    my $m = $g.parse($text, :actions($a), |%o);
    say "$label: ", ($m ?? ~$m !! 'no'), " | ", $a.seen.join(' ');
    say "$label made: ", $m.made // 'none' if $m;
}

# --- probe-ranked alternations ---------------------------------------------
grammar P1 { token TOP { [ <b> <:Lu> | <b> '?' | <c> ]+ }; token b { <a>+ }; token a { \d \d }; token c { \w } }
for '1234Xx3456?78', '12?', '12X34?z', '1', '' { show "p1 '$_'", P1.parse($_); acts "p1a '$_'", P1, $_ }

grammar P2 { token TOP { <item>+ % ',' }; token item { <:L>+ <num> | <word> | <num> }; token word { \w+ }; token num { \d+ } }
for 'ab12,abc,123,a1', 'ab,12', 'ab12x' { show "p2 '$_'", P2.parse($_); acts "p2a '$_'", P2, $_ }

# equal ends: the order written decides
grammar P3 { token TOP { [ <x> | <y> | <z> ]+ }; token x { <:Ll> }; token y { \w }; token z { <:Nd> \w? } }
for 'ab1c', 'a12', '9z9' { show "p3 '$_'", P3.parse($_); acts "p3a '$_'", P3, $_ }

# nested: a probe inside a probe, and recursion through one
grammar P4 {
    token TOP { <e> }
    token e { <t> [ '+' <t> ]* }
    token t { '(' <e> ')' | <:Nd>+ <unit> | <:Nd>+ | <id> }
    token unit { <:L>+ }
    token id { <:L> \w* }
}
for '1+2', '(1+2km)+x', '((((3m))))+((a1+(2)))', '(1+', '12km+(x+(y+(z+(1+(2+(3+(4+(5)))))))))' {
    show "p4 '$_'", P4.parse($_); acts "p4a '$_'", P4, $_
}
# deep nesting must stay quick
{
    my $deep = '(' x 40 ~ '7' ~ ')' x 40;
    my $t = now; my $m = P4.parse($deep); say "p4 deep: ", ?$m, " ", $m.chars;
    my $bad = '(' x 40 ~ '7' ~ ')' x 39;
    say "p4 deep bad: ", ?P4.parse($bad);
}

# a probe with a regex rule, a proto and a lookahead under it
grammar P5 {
    token TOP { [ <r> <:Lu> | <kw> | <w> ]+ }
    regex r { \d+? <?before <:Lu>> }
    proto token kw {*}
    token kw:sym<if> { <sym> }
    token kw:sym<in> { <sym> \d* }
    token w { \w }
}
for '12Xif', 'in42ifx', 'i', '1' { show "p5 '$_'", P5.parse($_); acts "p5a '$_'", P5, $_ }

# captures and a backreference inside the probed branch
grammar P6 { token TOP { [ $<q>=<[ ' " ]> $<body>=<:L>+ $<q> | <:L>+ | (<[ ' " ]>) ]+ } }
for q{'ab'"cd"xy}, q{'ab"}, q{"} { show "p6 '$_'", P6.parse($_) }

# subparse and a non-TOP rule
show "p7", P4.subparse('(1+2)]]');
show "p8", P4.parse('12km', :rule<t>);
acts "p8a", P4, '12km', :rule<t>;

# --- quantifiers that give back over an alternation --------------------------
grammar Q1 { regex TOP { [ a | ab ]+ b }  }
for 'aabb', 'ab', 'abab', 'aab', 'b' { show "q1 '$_'", Q1.parse($_) }
grammar Q2 { regex TOP { [ <x> | <y> ]* <x> $ }; token x { a }; token y { ab | a } }
for 'aaba', 'a', 'aba', 'abab' { show "q2 '$_'", Q2.parse($_); acts "q2a '$_'", Q2, $_ }
grammar Q3 { regex TOP { ( a || ab )+ % [ ',' | ', ' ] 'c' } }
for 'a,ab, ac', 'abc', 'a,c', 'a, ab,ac' { show "q3 '$_'", Q3.parse($_) }
grammar Q4 { regex TOP { [ <w> | <d> ]+ %% <sep> <w> }; token w { <[a..z]>+ }; token d { \d+ }; token sep { ',' | ';' } }
for 'a,1;b', 'a,1;', 'ab', 'a,b,c' { show "q4 '$_'", Q4.parse($_); acts "q4a '$_'", Q4, $_ }
grammar Q5 { regex TOP { [ a | aa ] ** 2..3 a }  }
for 'aaa', 'aaaa', 'aaaaaaa', 'aa' { show "q5 '$_'", Q5.parse($_) }
grammar Q6 { regex TOP { <p>+ '!' }; regex p { \w+ | \w+ '-' } }
for 'ab-cd!', 'ab-!', 'a!', '-!' { show "q6 '$_'", Q6.parse($_); acts "q6a '$_'", Q6, $_ }
grammar Q7 { rule TOP { [ <k> | <k> '=' <v> ]+ 'end' }; token k { \w+ }; token v { \d+ } }
for 'a b=1 end', 'a=1 b end', 'end', 'a end end' { show "q7 '$_'", Q7.parse($_) }
grammar Q8 { token TOP { [ a | ab ]+! b }  }
for 'aabb', 'abab', 'ab' { show "q8 '$_'", Q8.parse($_) }
grammar Q9 { regex TOP { [ '' | a ]* b }  }
for 'aab', 'b', 'c' { show "q9 '$_'", Q9.parse($_) }

# --- frugal quantifiers --------------------------------------------------------
grammar F1 { token TOP { '"' .*? '"' <rest> }; token rest { .* } }
for '"ab"cd"', '""', '"ab' { show "f1 '$_'", F1.parse($_); acts "f1a '$_'", F1, $_ }
grammar F2 { regex TOP { <w>+? ',' <w>*? $ }; token w { \w | ',' } }
for 'ab,cd', ',', 'a,b,c' { show "f2 '$_'", F2.parse($_); acts "f2a '$_'", F2, $_ }
grammar F3 { token TOP { [ <d> ]+? % ',' ';' .* }; token d { \d+ } }
for '1,2;3,4;', '1;', ';' { show "f3 '$_'", F3.parse($_) }
grammar F4 { regex TOP { (\w) ** 1..3? (\w+) }  }
for 'abcd', 'a', 'ab' { show "f4 '$_'", F4.parse($_) }
grammar F5 { token TOP { <line>+ }; token line { \N*? <end> \n? }; token end { ';' | <?before \n> | $ } }
for "a;b\nc;\n", "x" { show "f5", F5.parse($_); acts "f5a", F5, $_ }
grammar F6 { regex TOP { [ a | ab ]+? b+? $ } }
for 'aabb', 'abb', 'ab' { show "f6 '$_'", F6.parse($_) }
grammar F7 { token TOP { a ?? b | a+? } }
for 'ab', 'b', 'aa' { show "f7 '$_'", F7.parse($_) }
