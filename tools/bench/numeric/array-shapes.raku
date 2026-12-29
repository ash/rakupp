my $N=1000000; my @p; for ^$N { @p.push: $_ * 1e-6 }; my @q=(^$N).map({ $_ * 1e-6 }); my num @n = @q;
sub t($l,&f){ my $b=Inf; for ^5 { my $t=now; f(); my $d=(now - $t)*1000; $b=$d if $d < $b }; say "$l\t{$b.fmt('%.2f')} ms" }
t 'loop over pushed', { my $s=0e0; for ^$N -> $i { $s += @p[$i]*@p[$i] }; $s };
t 'loop over assigned', { my $s=0e0; for ^$N -> $i { $s += @q[$i]*@q[$i] }; $s };
t 'loop over num @', { my $s=0e0; for ^$N -> $i { $s += @n[$i]*@n[$i] }; $s };
t 'sum pushed', { @p.sum }; t 'sum assigned', { @q.sum }; t '[+] assigned', { [+] @q }; t 'max assigned', { @q.max }; t 'max num @', { @n.max }; t '[+] >>*<< num', { [+] (@n »*« @n) };
my $n=120; my @x; my @y; for ^$n -> $i { @x[$i]=[(^$n).map({ $_+0.5e0 })]; @y[$i]=[(^$n).map({ $_+1e0 })] };
t 'matmul packed rows', { my @r; for ^$n -> $i { for ^$n -> $j { my $s=0e0; for ^$n -> $k { $s += @x[$i][$k]*@y[$k][$j] }; @r[$i*$n+$j]=$s } }; @r[7] };
my @w=(^14400).map({ $_ % 7 + 0.5e0 }); my @v=(^14400).map({ $_ % 5 + 0.5e0 }); my @c=(^14400).map({ 0e0 });
t 'matmul flat packed', { for ^$n -> $i { for ^$n -> $j { my $s=0e0; for ^$n -> $k { $s += @w[$i*$n+$k]*@v[$k*$n+$j] }; @c[$i*$n+$j]=$s } }; @c[7] };
my @b = True xx 1000001; my @z = 1 xx 1000001;
sub sv(@s,$f){ my $i=2; while $i*$i <= 1000000 { if @s[$i] { my $j=$i*$i; while $j <= 1000000 { @s[$j]=$f; $j+=$i } }; $i++ } }
t 'sieve Bool store', { sv(@b,False) }; t 'sieve Int store', { sv(@z,0) };
