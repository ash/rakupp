# `:my` and dynamic variables under the compiled grammar matcher: scopes that
# roll back, rules that are not memoised, and the dynamics an action sees.
# Run by t/regression/grammar-fast.raku (flag off and on).
my @log;
grammar D {
    token TOP    { :my $*DEPTH = 0; <block>+ }
    token block  { '{' :my $*DEPTH = $*DEPTH + 1; { @log.push("in $*DEPTH") } [ <block> | <leaf> ]* '}' { @log.push("out $*DEPTH") } }
    token leaf   { <[a..z]>+ <?{ $*DEPTH < 3 }> }
    token ind    { :my $*IND = 0; <line>+ }
    token line   { (' '*) <?{ $0.chars >= $*IND }> { $*IND = $0.chars } <w> \n }
    token w      { \w+ }
    token d1     { :my $x = 5; (\d) <?{ $0 < $x }> { $x = +$0 } (\d) <?{ $1 > $x }> }
    token d2     { :my @*SEEN; [ <w> { @*SEEN.push(~$<w>) } ]+ % ',' <?{ @*SEEN.elems == @*SEEN.unique.elems }> }
    token d3     { :my $*Q = 'x'; <inner> | <inner2> }
    token inner  { a <?{ $*Q eq 'y' }> }
    token inner2 { :my $*Q = 'y'; <inner> }
    token d4     { <cnt>+ }
    token cnt    { :my $*N = ($*N // 0) + 1; . { @log.push("N=$*N") } }
    regex d5     { :my $*R = 'r'; <w> { @log.push("w=$<w> R=$*R") } '!' }
}
class A {
    method block($/) { @log.push("A.block depth={$*DEPTH // 'none'}"); make ($*DEPTH // -1) }
    method leaf($/)  { @log.push("A.leaf $/ depth={$*DEPTH // 'none'}") }
    method cnt($/)   { @log.push("A.cnt N={$*N // 'none'}") }
    method inner($/) { @log.push("A.inner Q={$*Q // 'none'}") }
}
my %t = TOP => <{a{b}} {{{c}}} {a}{b} {a>, ind => ("a\n b\n  c\n", "a\n b\na\n", " a\nb\n"), d1 => <34 32 61 39>,
        d2 => <a,b,c a,b,a>, d3 => <a b>, d4 => <abc>, d5 => <ab! ab>;
for %t.keys.sort -> $r {
    for |%t{$r} -> $text {
        for (False, True) -> $act {
            for <parse subparse> -> $how {
                @log = ();
                my $m = $act ?? D."$how"($text, :rule($r), :actions(A)) !! D."$how"($text, :rule($r));
                say "$r [{$text.subst("\n", '\\n', :g)}] $how {$act ?? 'act' !! 'raw'}: ", $m.gist.subst("\n", ' ¶ ', :g), ' made=', ($m ?? ($m.made // '').gist !! ''), ' blockmade=', ($m && $m<block> ?? $m<block>.map({ .made // '-' }).join(',') !! ''), " log=", @log.join(' | ');
            }
        }
    }
}
