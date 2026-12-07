# Code in a rule under the compiled grammar matcher: blocks, assertions and
# `{ make }`, with what they push interleaved with what the actions push.
# The order and the number of runs must be parse()s. Run by
# t/regression/grammar-fast.raku (flag off and on; check mode declines code,
# since it cannot run the program twice).
my @log;
my $n = 0;
grammar C {
    token TOP   { <item>+ % ',' }
    token item  { <num> | <word> | <pair> }
    token num   { \d+ { @log.push("num-block@{$/.from}") } <?{ $/.Str < 500 }> }
    token word  { <[a..z]>+ <!{ ~$/ eq 'no' }> { $n++ } }
    token pair  { '(' <item> ':' <item> ')' { @log.push("pair:" ~ $<item>.elems ~ ':' ~ $<item>.map(~*).join('/')) } }
    token c1    { a { @log.push('c1-a') } b | a { @log.push('c1-ac') } c }
    token c2    { [ <x> '!' || <x> '?' ] }
    token x     { \w+ { @log.push("x@{$/.from}:" ~ $/) } }
    token c3    { (\d) { @log.push('cap ' ~ $0) } (\w)+ { @log.push('caps ' ~ $1.elems ~ ' ' ~ $1.join) } }
    token c4    { <num> { make 2 * $<num> } }
    token c5    { <c4>+ % '+' { make [+] $<c4>».made } }
    regex c6    { \w+ { @log.push("try " ~ $/) } '.' }
    token c7    { <w2>* 'z' }
    token w2    { . { @log.push('w2') } <?{ $/ ne 'q' }> }
    rule  c8    { <word> { @log.push('after word') } '=' <num> }
    token c9    { [ <num> { @log.push('alt1') } ';' | <num> { @log.push('alt2') } '.' ] }
    token c10   { <?{ @log.push('gate'); True }> x+ }
    token c11   { <word> <?{ $<word>.made eq 'W' }> }
    token c12   { <c1> | <x> }
}
class A {
    method num($/)  { @log.push("A.num $/"); make +$/ }
    method word($/) { @log.push("A.word $/"); make 'W' }
    method item($/) { @log.push("A.item $/") }
    method x($/)    { @log.push("A.x $/") }
}
my %t = TOP => <12,ab 12,(a:7),no 999 (a:(b:1))>, c1 => <ab ac ad>, c2 => <ab! ab? ab>, c3 => <1ab 12 a>,
        c4 => <21 x>, c5 => <1+2+3 1+>, c6 => <ab.c abc .>, c7 => <abz aqz z>, c8 => ('ab = 12', 'ab=', 'no = 1'),
        c9 => <1; 1. 1>, c10 => <xx y>, c11 => <ab no>, c12 => <ab ac zz>;
for %t.keys.sort -> $r {
    for |%t{$r} -> $text {
        for (False, True) -> $act {
            for <parse subparse> -> $how {
                @log = (); $n = 0;
                my $m = $act ?? C."$how"($text, :rule($r), :actions(A)) !! C."$how"($text, :rule($r));
                say "$r [$text] $how {$act ?? 'act' !! 'raw'}: ", $m.gist.subst("\n", ' ¶ ', :g), ' made=', ($m ?? ($m.made // '').gist !! ''), " n=$n log=", @log.join(' | ');
            }
        }
    }
}
