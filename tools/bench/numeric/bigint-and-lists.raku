sub t($l,&f){ my $b=Inf; for ^3 { my $t=now; f(); $b min= (now - $t)*1000 }; say "$l\t{$b.fmt('%.3f')}" }
for 2000,4000,8000,16000,32000,64000 -> $n { my $a=7**($n*2*1.1833).Int; my $b=3**($n*2.0959).Int; t "div {2*$n}/$n", { $a div $b } }
for 2000,8000,32000 -> $n { my $a=7**($n*1.1833).Int; my $b=3**($n*2.0959).Int; t "mul $n", { $a*$b }; t "gcd $n", { $a gcd $b }; t "add $n x100", { my $x=$a; for ^100 { $x=$x+$b } } }
my $big=3**80000; t 'base16 38k digits', { $big.base(16).chars }; t 'base7 38k', { $big.base(7).chars };
t 'parse-base hex 32k', { ('f' x 32000).parse-base(16) };
t 'polymod', { $big.polymod(10 xx 2000) };
t '[*] of 5000 list', { my @l=(1..5000).map(*+1000000); [*] @l };
t '[lcm] 1..5000', { [lcm] 1..5000 };
t '[gcd] list 100k', { [gcd] (1..100000).map(* * 6) };
t 'Rat .Str long', { (1/3**400).FatRat.Str.chars };
t 'FatRat pi mach', { my $s=FatRat.new(0,1); for ^150 -> $k { $s += FatRat.new(((-1)**$k)*16, (2*$k+1)*5**(2*$k+1)) }; $s.numerator.chars };
t 'binom loop', { my $c=1; for 1..3000 -> $k { $c = $c*(6001-$k) div $k }; $c.chars };
t 'sum 1..10^9 range', { (1..10**9).sum }; t 'sum of squares map 1M', { (1..1000000).map(* ** 2).sum }; t '[+] 1..1M X** 2', { [+] ((1..1000000) »**» 2) };
t 'array ** hyper 300k', { my @a=(1..300000); @a »**» 2 };
t 'floor hyper 300k', { my @a=(1..300000).map(*.Num/3e0); @a».floor }; t 'sqrt hyper 300k', { my @a=(1..300000).map(*.Num); @a».sqrt };
t 'minmax', { my @a=(1..1000000).map({($_*7919)%1000003}); @a.minmax };
t 'Bag of ints 300k', { my @a=(1..300000).map(* % 1000); @a.Bag.elems }; t 'pick/roll 1M', { (^1000).roll(1000000).sum };
t 'Complex sum 200k', { my $z=0+0i; for 1..200000 { $z += Complex.new($_, 1) }; $z };
t 'X* outer 1000x1000', { ((1..1000) X* (1..1000)).sum }; t '[Z+] rows 300x300', { my @r=(^300).map({ [^300] }); [Z+] @r };
