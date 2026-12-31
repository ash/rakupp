# Positional captures under the compiled grammar matcher: twenty shapes of
# `( )`, nested, quantified, scoping names, with and without actions.
# Run by t/regression/grammar-fast.raku (flag off, on, check).
grammar P {
    token p1  { (\d+) '-' (\w+) }
    token p2  { (\d)+ }
    token p3  { ( (a) (b)+ )+ c }
    token p4  { $<x>=( <w> '=' (\d+) ) }
    token p5  { [ (a) | (b) ]+ }
    token p6  { ( <w> ) ** 2 % ',' }
    token p7  { (a) [ (b) (c) | (d) ] (e)? }
    token p8  { <w> (\d) <w> }
    token p9  { ( <w>+ % '.' ) ':' ( (\d) (\d)? ) }
    token p10 { <?before (a)> (\w) (\w)* }
    token p11 { $<n>=(\d+) $<n>=(\d*) ['.' $<f>=(\d+)]? }
    token p12 { ( ( (x) y ) z )+ }
    token p13 { (a)* (b)* % ',' }
    token p14 { [ (\d) ',' ]* (\d) }
    token p15 { ( <w> | (\d) )+ }
    token p16 { (<[a..c]>+) ** 1..3 %% '/' }
    rule  p17 { (\w+) '=' (\w+) [ ';' (\w+) ]* }
    token p18 { $<k>=[ (a) (b) ] $<v>=( c ) }
    token p19 { ( $<in>=[x+] (y)? )+ }
    token p20 { (.) (.)* }
    token w   { <[a..z]>+ }
    token TOP { <p1> | <q> }
    token q   { 'q' (\d) <q>? }
}
class A { method FALLBACK($n, $/) { make $n ~ ':' ~ $/.list.map({ $_ ~~ Positional ?? '[' ~ .join('|') ~ ']' !! ~($_ // '-') }).join(',') ~ ':' ~ $/.hash.keys.sort.join(',') } }
my %t =
  p1 => <12-ab 1-b x 12->, p2 => <123 1 a>, p3 => <abc abbabc ac abbb>, p4 => <ab=12 a=1 a=>,
  p5 => <a b abba c>, p6 => <ab,cd ab a,b,c>, p7 => <abce ad ade abc a>, p8 => <a1b ab 1>,
  p9 => <a.b:12 a:1 a.:1>, p10 => <abc a b>, p11 => <12.5 1 1.>, p12 => <xyz xyzxyz xy>,
  p13 => <aab,b,b aa b b,b>, p14 => <1,2,3 1 1,>, p15 => <ab1cd 1 a>, p16 => <a/b/c a/ abc/ab>,
  p17 => ('a = b', 'a=b ; c;d', 'a ='), p18 => <abc ab>, p19 => <xxyx x y>, p20 => <abc a>,
  TOP => <1-a q1q2q3 q>;
for %t.keys.sort({ .substr(1).Int // 99 }) -> $r {
    for |%t{$r} -> $text {
        for (Nil, A) -> $act {
            for <parse subparse> -> $how {
                my $m = $act === Nil ?? P."$how"($text, :rule($r)) !! P."$how"($text, :rule($r), :actions($act));
                say "$r [$text] $how {$act === Nil ?? 'raw' !! 'act'}: ", $m.gist.subst("\n", ' ¶ ', :g), ' made=', ($m ?? $m.made // '' !! '');
                if $m { say '   raku ', $m.list.raku.subst("\n", ' ', :g), ' caps ', $m.caps.map({ .key ~ '=' ~ .value }).join(' ') }
            }
        }
    }
}
