# The program t/regression/grammar-fast.raku runs three ways: with the compiled
# grammar matcher off, on, and in check mode. Every line it prints must be the
# same each way. One grammar, eighteen rules chosen for what the two matchers
# could disagree on: alternations that share a first character, an alternation
# that is re-entered, completions that are fired and then left behind,
# lookaheads, rules that match nothing, aliases, named groups, `%`, `%%`,
# a rule's spaces, built-in classes, CRLF and non-ASCII text — each with no
# actions, a class that acts on some rules, and one whose FALLBACK acts on all.
my @log;
class Log {
    method FALLBACK($name, $/) { @log.push: "$name\@{$/.from}..{$/.to}"; make "$name:{~$/}" }
}
class Some {
    method a($/)     { @log.push: "a\@{$/.from}"; make 'A' }
    method e($/)     { @log.push: "e\@{$/.from}"; make 'E' }
    method q($/)     { @log.push: "q\@{$/.from}" }
    method ident($/) { @log.push: "ident\@{$/.from}" }
    method ws($/)    { @log.push: "ws\@{$/.from}" }
    method item($/)  { @log.push: "item\@{$/.from}"; make ~$/ }
    method TOP($/)   { @log.push: "TOP"; make 'top' }
}
grammar G {
    token TOP   { <thing>+ % ',' }
    proto token thing {*}
    token thing:sym<num>  { \d+ [ '.' \d+ ]? }
    token thing:sym<word> { <ident> }
    token thing:sym«str»  { '"' <-["]>* '"' }
    token thing:sym<kw>   { <sym> ':' <ident> }
    token t1 { [ 'ab' | 'a' ] 'bc' }
    token t2 { <a> 'x' | <a> 'y' | <a> <a> }
    token a  { 'a' <e> }
    token e  { '' }
    token q  { <[q]> }
    token t3 { <?before <a>> <a> <.q>? <q>* }
    token t4 { <e> <e> <k=ident> <j=.ident>? }
    token t5 { $<n>=[\d+] $<w>=\w+ $<i>=<ident>? }
    token t6 { <item>+ %% ';' }
    token item { \w+ }
    rule  r1 { <item>+ % ',' <item> }
    rule  r2 { 'let' <item> '=' <item>* ';' }
    token t7 { <alpha> <.alpha>* <digit>**2..3 <ws> <upper>? }
    token t8 { [ <?before <a>> 'q' | 'a' ] \w* }
    token t9 { <x=a>+ <a>? $ }
    token t10 { ^ [ <item> \h* ]+ $$ \n? }
    token t11 { [ <a> | <item> ] <q> }
    token t12 { <thing> [ ' ' <thing> ]* }
    token t13 { 'x' ** 2..4 <item>? }
    token t14 { [ \w | '-' ]+ <!before '!'> .* }
    token t15 { <item> ** 2 % '-' }
}
grammar W {
    token TOP { <w>+ }
    token w   { \S+ <.ws> }
    token ws  { \h* }
}
sub show($label, $m) {
    say "$label: ", ($m.defined ?? $m.gist.subst(/\s+/, ' ', :g) !! 'Nil'), ' made=', ($m.defined ?? ($m.made // 'none').raku !! '-'), ' log=', @log.join(' ');
    @log = ();
}
my @cases =
    TOP => ['12,ab,"x y",kw:z,3.5', '12,', ',', 'é,1', "12,ab\r\n", 'kw:,1', '1.,2'],
    t1  => ['abc', 'abbc', 'ac'],
    t2  => ['ax', 'ay', 'aa', 'az', 'a'],
    t3  => ['a', 'aq', 'aqqq', 'q', 'b'],
    t4  => ['abc', 'a b', 'x_1y', '1'],
    t5  => ['12ab', '1a', '12', 'ab', '7x_y'],
    t6  => ['a;b;c', 'a;b;', 'a', ';', 'a;;b'],
    r1  => ['a, b, c', 'a,b c', 'a', 'a b', 'a ,b , c'],
    r2  => ['let x = y z;', 'let x=;', 'letx = y;', 'let x = y'],
    t7  => ['ab12 X', 'a123', 'a1', 'éb12 ', 'ab1234'],
    t8  => ['abc', 'qbc', 'aq', 'x'],
    t9  => ['aaa', 'a', '', 'aab'],
    t10 => ["a b  c\n", "a b", "a\nb", "a b\n\n"],
    t11 => ['aq', 'abq', 'a', 'q'],
    t12 => ['1 ab "s"', 'kw:a kw:b', '1  2'],
    t13 => ['xx', 'xxxxx', 'x', 'xxab'],
    t14 => ['a-b?', 'a-b!', '-', '!'],
    t15 => ['a-b', 'a', 'a-b-c'],
;
for @cases -> (:key($rule), :value(@texts)) {
    for @texts -> $t {
        for (Any, Some, Log) -> $act {
            my $name = $act.defined || $act === Any ?? ($act === Any ?? 'none' !! $act.^name) !! $act.^name;
            show "$rule {$t.raku} $name parse", ($act === Any ?? G.parse($t, :$rule) !! G.parse($t, :$rule, :actions($act)));
            show "$rule {$t.raku} $name subparse", ($act === Any ?? G.subparse($t, :$rule) !! G.subparse($t, :$rule, :actions($act)));
        }
    }
}
show "W $_.raku()", W.parse($_, :actions(Log)) for 'ab cd  ef', 'ab', " a", "a\tb\n";
show "thing {$_.raku}", G.parse($_, :rule<thing>, :actions(Log)) for '12', 'kw:a', 'x', '"s"', '?';
