enum E <A B C>;
my $a = <007>; my $e = B; my $n = <-1.50e0>; my $bo = True;
say $a ~ "x"; say "x" ~ $a; say $a eq "007"; say $a eq "7"; say $a.Int; say $a.Int.^name; say $a.abs.^name; say abs($a).^name;
say $a == 7; say $a.Str; say $a.chars; say chars($a); say floor($a).^name; say sign($a).^name; say $a + 0; say ($a + 0).^name; say $a * 1; say $a < 8; say $a cmp 7;
say $e + 1; say $e ~ "x"; say $e eq "B"; say $e.Int; say $e.Int.^name; say abs($e); say abs($e).^name; say $e.abs.^name; say $e.key; say $e.value; say $e.value.^name;
say floor($e).^name; say $e == 1; say sign($e).^name; say $e.defined; say round($e).^name; say truncate($e).^name; say ceiling($e).^name; say $e.elems;
say abs($n); say abs($n).^name; say floor($n); say $n ~ "x"; say $n.Int.^name; say sqrt(<4>); say uc(<abc>); say chars(<0012>); say flip(<0012>); say ord(<7>); say chr(<65>);
say abs($bo); say abs($bo).^name; say $bo.Int.^name; say floor($bo).^name; say sign($bo).^name; say $bo + 1; say $bo ~ "x"; say $bo eq "True";
say $e %% 1; say $e % 2; say ($e % 2).^name; say $e div 1; say ($e div 1).^name; say $e ** 1; say ($e ** 1).^name; say ($e +& 1).^name; say ($e - 0).^name; say ($e * 1).^name; say -$e; say (-$e).^name;
