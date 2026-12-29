my @p; my $x=0e0; my $N=300000;
sub t($l,&f){ my $b=Inf; for ^5 { my $t=now; f(); my $d=(now - $t)*1000; $b=$d if $d < $b }; say "$l\t{$b.fmt('%.2f')} ms" }
t 'add Complex', { my $z=0e0+0e0i; my $c=1e0+1e0i; for ^$N { $z = $z + $c }; $z };
t 'mul Complex', { my $z=1e0+0e0i; my $c=0.6e0+0.8e0i; for ^$N { $z = $z * $c }; $z };
t 'add Num', { my $z=0e0; my $c=1e0; for ^$N { $z = $z + $c }; $z };
t 'Complex.new', { for ^$N { Complex.new(1e0,2e0) } };
t 'rand only', { for ^$N { rand } };
t 'rand add', { my $s=0e0; for ^$N { $s += rand }; $s };
t 'is-prime small, grep', { (1..200000).grep(*.is-prime).elems };
t 'is-prime small, loop', { my $c=0; for 1..200000 { $c++ if .is-prime }; $c };
t 'fib big add 5000', { my $a=0; my $b=1; for ^5000 { ($a,$b)=($b,$a+$b) }; $a };
t 'push Num 300k', { my @q; for ^$N { @q.push: 1e0 }; @q.elems };
t 'pow 2**100000', { 2**100000 };
t '1 +< 100000', { 1 +< 100000 };
