my $w = <007>; enum E <A B>; my $e = B;
say floor($w).raku; say ceiling($w).raku; say round($w).raku; say floor($e).raku; say abs(<-7>).raku; say sign($w).raku;
my $p = (a => 1) but role { method key { "K" } }; say $p.key;
my @a = 1,2,3; @a does role { method elems { 42 } }; say @a.elems;
my $n = 2.5e0 but role { method Int { 99 } }; say $n.Int;
class MyArr is Array { method push(|) { "P" } }; my $m = MyArr.new(1); say $m.push(2); say $m.elems;
