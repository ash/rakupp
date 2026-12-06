# Rules with parameters under the compiled grammar matcher: arguments,
# defaults, named arguments, multi candidates on literals, `** { $n }`,
# `$param` and backreferences in the pattern, code in a lookahead.
# Run by t/regression/grammar-fast.raku (flag off and on).
my @log;
grammar P {
    token TOP          { <quoted('"')> | <quoted("'")> | <list(',')> }
    token quoted($q)   { $q <body($q)> $q }
    token body($q)     { [ <!before $q> . ]* }
    token list($sep)   { <w>+ % $sep }
    token w            { <[a..z]>+ }
    token a1           { <rep(3)> | <rep(2)> }
    token rep($n)      { x ** {$n} y }
    token a2           { <tag('b')> <tag('i')>? }
    token tag($t)      { '<' $t '>' <w> '</' $t '>' { @log.push("tag $t") } }
    token a3           { <w> <same(~$<w>)> }
    token same($s)     { '=' $s }
    token a4           { <opt> <opt('!')> }
    token opt($c = '?') { \w $c }
    multi token m(0)   { zero }
    multi token m(1)   { one }
    multi token m($n)  { many { @log.push("m $n") } }
    token a5           { <m(0)> <m(1)> <m(7)> }
    token a6           { <nest(2)> }
    token nest($d)     { '(' [ <?{ $d > 0 }> <nest($d - 1)> ]? ')' }
    token a7           { <kw(:word<if>)> ' ' <kw(word => 'then')> }
    token kw(:$word)   { $word }
    regex a8           { <run('a')> <run('a')> }
    regex run($c)      { $c+ }
    token a9           { <dyn> }
    token dyn          { :my $*STOP = '!'; <until> '!' }
    token until        { [ <!before $*STOP> . ]+ }
    token b1           { (\w) $0 }
    token b2           { $<q>=<['"]> \w+ $<q> }
    token b3           { (\w)+ '=' $0 }
    token b4           { <?before \w { @log.push('look') }> \w+ }
    token b5           { :i (\w) $0 }
}
class A {
    method quoted($/) { @log.push("A.quoted $/") }
    method body($/)   { @log.push("A.body $/"); make ~$/ }
    method tag($/)    { @log.push("A.tag $<w>") }
    method nest($/)   { @log.push("A.nest $/") }
    method w($/)      { @log.push("A.w $/") }
}
my %t = TOP => ('"ab"', "'c'", 'a,b', '"ab\''), a1 => <xxxy xxy xy>, a2 => ('<b>x</b>', '<b>x</b><i>y</i>', '<b>x</i>'),
        a3 => <ab=ab ab=cd>, a4 => <a?b! a?b?>, a5 => <zeroonemany zeroone>, a6 => <(()) ((())) ()>,
        a7 => ('if then', 'if else'), a8 => <aaaa a>, a9 => <abc! !>,
        b1 => <aa ab>, b2 => ('"ab"', "'ab\""), b3 => <ab=ab ab=b a=a>, b4 => <ab 1>, b5 => <aA ab>;
for %t.keys.sort -> $r {
    for |%t{$r} -> $text {
        for (False, True) -> $act {
            for <parse subparse> -> $how {
                @log = ();
                my $m = $act ?? P."$how"($text, :rule($r), :actions(A)) !! P."$how"($text, :rule($r));
                say "$r [$text] $how {$act ?? 'act' !! 'raw'}: ", $m.gist.subst("\n", ' ¶ ', :g), " log=", @log.join(' | ');
            }
        }
    }
}
