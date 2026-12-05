# `regex` rules under the compiled grammar matcher: called from regexes (the
# caller can ask for another answer) and from tokens (the first answer stands).
# Run by t/regression/grammar-fast.raku (flag off, on, check).
grammar X {
    regex r1  { \w+ 'x' }
    regex r2  { <w>+ '!' }
    regex r3  { (\d+) (\d) }
    token t4  { <r1> '.' }
    token t5  { <any> 'b' }
    regex any { .* }
    token t6  { <pre> <w> }
    regex pre { <[a..z]>* }
    regex r7  { <pre> ':' <pre> }
    regex r8  { [ a | ab ] c }
    token t9  { <ab> c }
    regex ab  { a | ab | abc }
    regex r10 { <ab> <ab> }
    token t11 { [ <any> ',' ]+ }
    regex r12 { $<a>=[\w+] $<b>=[\w+] }
    rule  u13 { <r1> <w> }
    regex r14 { <w>* % ',' ';' }
    regex r15 { \s* <w> \s* }
    token t16 { <r15>+ }
    token t17 { <?before <r1>> \w+ }
    regex r18 { <pre>? x }
    regex r19 { ( <pre> ) ( \d* ) 9 }
    regex TOP { <w>+ % ' ' }
    token w   { <[a..z]>+ }
    proto regex pr {*}
    regex pr:sym<a> { a+ }
}
class A { has @.log; method FALLBACK($n, $/) { @!log.push("$n\@{$/.from}-{$/.to}"); make $n ~ '(' ~ ~$/ ~ ')' } }
my %t =
  r1 => <abx xxx ab axbxc>, r2 => <ab! a! !>, r3 => <123 1 12>, t4 => <abx. axx.x x.>, t5 => <aab b abc>,
  t6 => <abc a>, r7 => <a:b : ab:>, r8 => <abc ac ab>, t9 => <abc ac abcc>, r10 => <aab abab aa abcab>,
  t11 => <a,b, a ,>, r12 => <abcd ab a>, u13 => ('abx cd', 'x y', 'abxcd'), r14 => <a,b; ; a,;>,
  r15 => (' a ', 'a'), t16 => ('a b c', ' a'), t17 => <abx ab>, r18 => <abx x ab>, r19 => <ab129 9 a99 ab>,
  TOP => ('ab cd', 'a', 'a  b'), pr => <aa b>;
for %t.keys.sort -> $r {
    for |%t{$r} -> $text {
        for (False, True) -> $act {
            for <parse subparse> -> $how {
                my $a = A.new;
                my $m = $act ?? X."$how"($text, :rule($r), :actions($a)) !! X."$how"($text, :rule($r));
                say "$r [$text] $how {$act ?? 'act' !! 'raw'}: ", $m.gist.subst("\n", ' ¶ ', :g), ' made=', ($m ?? $m.made // '' !! ''), ' log=', $a.log.join(' ');
            }
        }
    }
}
