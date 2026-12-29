my $N=1000000; my @a; my @b; my $x=12345;
for ^$N { $x = ($x * 1103515245 + 12345) % 2147483648; @a.push: $x / 2147483648e0; @b.push: 1e0 - $x / 2147483648e0 }
my $r; my $best;
$best=1e9; for ^5 { my $t=now; my $s=0e0; for ^$N -> $i { $s += @a[$i]*@b[$i] }; $r=$s; my $d=((now - $t)*1000).Num; $best=$d if $d < $best }; say "dotloop\t$best\t$r";
my $n=120; my @p; my @q; my @c; for ^($n*$n) -> $i { @p.push: (($i div $n) * ($i % $n) % 7).Num+0.5e0; @q.push: (($i div $n)+($i % $n)).Num; @c.push: 0e0 }
$best=1e9; for ^5 { my $t=now; for ^$n -> $i { for ^$n -> $j { my $s=0e0; for ^$n -> $k { $s += @p[$i*$n+$k]*@q[$k*$n+$j] }; @c[$i*$n+$j]=$s } }; my $d=((now - $t)*1000).Num; $best=$d if $d < $best }; say "matmul-flat\t$best\t@c[607]";
$best=1e9; for ^5 { my $t=now; my $x=1e0; my $y=0e0; my $vx=0e0; my $vy=1e0; for ^300000 { my $r2=$x*$x+$y*$y; my $r3=$r2*$r2.sqrt; $vx -= $x/$r3*1e-3; $vy -= $y/$r3*1e-3; $x += $vx*1e-3; $y += $vy*1e-3 }; $r=$x; my $d=((now - $t)*1000).Num; $best=$d if $d < $best }; say "nbody\t$best\t$r";
$best=1e9; for ^3 { my $t=now; my $z=0; for 1..20000 { $z += expmod($_, 1000003, 2305843009213693951) }; $r=$z; my $d=((now - $t)*1000).Num; $best=$d if $d < $best }; say "expmod61\t$best\t$r";
