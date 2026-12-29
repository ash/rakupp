# The numeric kernels of docs/dev/plans/NUMERIC-KERNELS-PLAN.md, one a process.
#
#   rakupp tools/bench/numeric/kernels.raku CASE [REPS]
#
# prints CASE, the best time in milliseconds, and a checksum of the answer,
# separated by tabs. run.raku runs them on several engines and compares both.
my $case = @*ARGS[0]; my $reps = (@*ARGS[1] // 3).Int;
my &setup; my &body;
sub digs($seed, $n) { my $x = $seed; my $s = ''; while $s.chars < $n { $x = ($x * 6364136223846793005 + 1442695040888963407) % (2**64); $s ~= $x.Str }; $s.substr(0,$n).Int }
sub sig($v) { my $s = $v.Str; $s.chars > 40 ?? $s.substr(0,12) ~ '..' ~ $s.substr(*-12) ~ '#' ~ $s.chars !! $s }
my ($a,$b,$m,$e,@a,@b,@c); my num @na; my num @nb; my num @nc; my int @ia;
my $N = 1_000_000;
sub fill { my $x = 12345; for ^$N { $x = ($x * 1103515245 + 12345) % 2147483648; @a.push: $x / 2147483648e0; @b.push: 1e0 - $x / 2147483648e0 } }
given $case {
  when 'mul100k'   { $a = digs(1,100000); $b = digs(2,100000); &body = { sig($a*$b % 1000000007) } }
  when 'mul-only'  { $a = digs(1,100000); $b = digs(2,100000); &body = { ($a*$b +& 65535).Str } }
  when 'div200k'   { $a = digs(1,40000); $b = digs(2,20000); &body = { (($a div $b) +& 65535).Str } }
  when 'str40k'    { &body = { my $x = 3**80000 + $++; $x.Str.chars.Str } }
  when 'parse100k' { $a = digs(1,100000).Str; &body = { ($a.Int +& 65535).Str } }
  when 'pow1M'     { &body = { sig(2**1000000 +& 1) } }
  when 'expmod2048' { $m = digs(3,617) +| 1; $a = digs(4,617); $e = digs(5,617); &body = { sig(expmod($a,$e,$m)) } }
  when 'expmod512' { $m = digs(3,154) +| 1; $a = digs(4,154); $e = digs(5,154); &body = { my $s=0; for ^10 { $s += expmod($a+$_,$e,$m) }; sig($s) } }
  when 'prime1279' { $a = 2**1279-1; &body = { $a.is-prime.Str } }
  when 'gcd40k'    { $a = digs(1,40000); $b = digs(2,40000); &body = { ($a gcd $b).Str } }
  when 'fact20k'   { &body = { sig([*] 1..20000) } }
  when 'fib20k'    { &body = { my $x=0; my $y=1; for ^20000 { my $t=$x+$y; $x=$y; $y=$t }; sig($x) } }
  when 'rho'       { my $n = 1000000007*1000000009; &body = { my $x=2; my $y=2; my $d=1; my $k=0; while $d == 1 { $x=($x*$x+1)%$n; $y=($y*$y+1)%$n; $y=($y*$y+1)%$n; $d=abs($x-$y) gcd $n; $k++ }; "$d $k" } }
  when 'pi1000'    { &body = { my ($q,$r,$t,$k,$n,$l)=(1,0,1,1,3,3); my $s=''; while $s.chars < 600 { if 4*$q+$r-$t < $n*$t { $s ~= $n; my $nr=10*($r-$n*$t); $n=((10*(3*$q+$r)) div $t)-10*$n; $q*=10; $r=$nr } else { my $nr=(2*$q+$r)*$l; my $nn=($q*(7*$k)+2+($r*$l)) div ($t*$l); $q*=$k; $t*=$l; $l+=2; $k+=1; $n=$nn; $r=$nr } }; $s.substr(*-10) } }
  when 'primes200k' { &body = { (1..200000).grep(*.is-prime).elems.Str } }
  when 'prime64'   { &body = { my $c=0; for 10**18 .. 10**18+4000 { $c++ if .is-prime }; $c.Str } }
  when 'expmod61'  { &body = { my $s=0; for 1..20000 { $s += expmod($_, 1000003, 2305843009213693951) }; $s.Str } }
  when 'sieve1M'   { &body = { my @s = True xx 1000001; my $i=2; while $i*$i <= 1000000 { if @s[$i] { my $j=$i*$i; while $j <= 1000000 { @s[$j]=False; $j+=$i } }; $i++ }; my $c=0; for 2..1000000 { $c++ if @s[$_] }; $c.Str } }
  when 'base16'    { $a = 3**80000; &body = { sig($a.base(16)) } }
  when 'base7'     { $a = 3**80000; &body = { sig($a.base(7)) } }
  when 'parse16'   { my $h = '7f' x 16000; &body = { ($h.parse-base(16) +& 65535).Str } }   # printing it would time .Str
  when 'base16s'   { &body = { my $c=0; for 1..100000 { $c += .base(16).chars }; $c.Str } }
  when 'primeloop' { &body = { my $c=0; for 1..200000 { $c++ if .is-prime }; $c.Str } }
  when 'binom'     { &body = { my $c=1; for 1..3000 -> $k { $c = $c*(6001-$k) div $k }; sig($c) } }
  when 'csum'      { &body = { my $z=0+0i; for 1..200000 { $z += Complex.new($_, 1) }; $z.Str } }
  when 'collatz'   { &body = { my $best=0; for 1..30000 -> $i { my $n=$i; my $k=0; while $n != 1 { $n = $n %% 2 ?? $n div 2 !! 3*$n+1; $k++ }; $best=$k if $k > $best }; $best.Str } }
  when 'sum'       { fill; &body = { @a.sum.fmt('%.6f') } }
  when 'redsum'    { fill; &body = { ([+] @a).fmt('%.6f') } }
  when 'max'       { fill; &body = { @a.max.fmt('%.9f') } }
  when 'dothyper'  { fill; &body = { ([+] (@a »*« @b)).fmt('%.6f') } }
  when 'dotzip'    { fill; &body = { ([+] (@a Z* @b)).fmt('%.6f') } }
  when 'dotloop'   { fill; &body = { my $s=0e0; for ^$N -> $i { $s += @a[$i]*@b[$i] }; $s.fmt('%.6f') } }
  when 'ndot'      { fill; @na=@a; @nb=@b; &body = { my num $s=0e0; loop (my int $i=0; $i < 1000000; $i++) { $s = $s + @na[$i]*@nb[$i] }; $s.fmt('%.6f') } }
  when 'naxpy'     { fill; @na=@a; @nb=@b; &body = { @nc = @na »*» 2e0 »+« @nb; @nc[777].fmt('%.9f') } }
  when 'hsin'      { fill; &body = { @c = @a».sin; @c[777].fmt('%.9f') } }
  when 'hlog'      { fill; &body = { @c = @a».log; @c[777].fmt('%.9f') } }
  when 'var'       { fill; &body = { my $mu=@a.sum/@a.elems; (@a.map({ ($_-$mu)**2 }).sum/@a.elems).fmt('%.9f') } }
  when 'scan'      { fill; &body = { @c = [\+] @a; @c[*-1].fmt('%.6f') } }
  when 'sortnum'   { fill; &body = { @c = @a.sort; @c[777].fmt('%.9f') } }
  when 'sortint'   { fill; @a = @a.map({ ($_*1e9).Int }); &body = { @c = @a.sort; @c[777].Str } }
  when 'rand1M'    { &body = { my $s=0e0; for ^1000000 { $s += rand }; ($s/1e6).fmt('%.1f') } }
  when 'matmul'    { my $n=120; for ^$n -> $i { my @p; my @q; for ^$n -> $j { @p.push: ($i * $j % 7).Num + 0.5e0; @q.push: ($i + $j).Num }; @a.push: @p; @b.push: @q };
                     &body = { my @r; for ^$n -> $i { my @row; for ^$n -> $j { my $s=0e0; for ^$n -> $k { $s += @a[$i][$k]*@b[$k][$j] }; @row[$j]=$s }; @r[$i]=@row }; @r[5][7].Str } }
  when 'matmulsh'  { my $n=120; my num @x[120;120]; my num @y[120;120]; my num @z[120;120]; for ^$n -> $i { for ^$n -> $j { @x[$i;$j]=($i * $j % 7).Num+0.5e0; @y[$i;$j]=($i+$j).Num } };
                     &body = { for ^$n -> $i { for ^$n -> $j { my num $s=0e0; for ^$n -> $k { $s = $s+@x[$i;$k]*@y[$k;$j] }; @z[$i;$j]=$s } }; @z[5;7].Str } }
  when 'nbody'     { &body = { my ($x,$y,$vx,$vy)=(1e0,0e0,0e0,1e0); for ^300000 { my $r2=$x*$x+$y*$y; my $r3=$r2*$r2.sqrt; $vx -= $x/$r3*1e-3; $vy -= $y/$r3*1e-3; $x += $vx*1e-3; $y += $vy*1e-3 }; $x.fmt('%.9f') } }
  when 'mandel'    { &body = { my $t=0; for ^100 -> $py { for ^100 -> $px { my $cr=$px/50e0-1.5e0; my $ci=$py/50e0-1e0; my $zr=0e0; my $zi=0e0; my $k=0; while $k < 100 && $zr*$zr+$zi*$zi < 4e0 { my $w=$zr*$zr-$zi*$zi+$cr; $zi=2e0*$zr*$zi+$ci; $zr=$w; $k++ }; $t+=$k } }; $t.Str } }
  when 'cmandel'   { &body = { my $t=0; for ^60 -> $py { for ^60 -> $px { my $c=Complex.new($px/30e0-1.5e0,$py/30e0-1e0); my $z=0e0+0e0i; my $k=0; while $k < 50 && $z.abs < 2e0 { $z=$z*$z+$c; $k++ }; $t+=$k } }; $t.Str } }
  when 'cfft'      { my $n=8192; @a=(^$n).map({ Complex.new(sin($_*0.01e0),0e0) }); sub fft(@x) { my $n=@x.elems; return @x if $n==1; my @e=fft(@x[0,2...^$n]); my @o=fft(@x[1,3...^$n]); my @r; for ^($n div 2) -> $k { my $w=cis(-2e0*pi*$k/$n)*@o[$k]; @r[$k]=@e[$k]+$w; @r[$k+$n div 2]=@e[$k]-$w }; @r }; &body = { my @f=fft(@a); @f[13].abs.fmt('%.6f') } }
  when 'ratsum'    { &body = { my $s=0; for 1..200000 { $s += 1/4 + $_/8 }; $s.Str } }
  when 'harmfat'   { &body = { my $s=FatRat.new(0,1); for 1..2000 { $s += FatRat.new(1,$_) }; $s.numerator.chars.Str } }
  when 'poly'      { my @p=(1..50).map(*.Num); &body = { my $t=0e0; for ^20000 -> $i { my $x=$i*1e-5; my $s=0e0; for @p { $s=$s*$x+$_ }; $t+=$s }; $t.fmt('%.4f') } }
  when 'racemap'   { &body = { (1..400000).race.map({ my $x=$_.sqrt; $x.sin*$x.cos }).sum.fmt('%.4f') } }
  when 'raceprime' { &body = { (10**15..10**15+60000).race.grep(*.is-prime).elems.Str } }
  default { die "no case" }
}
my $best=Inf; my $r;
for ^$reps { my $t0=now; $r=body(); my $d=(now - $t0)*1000; $best=$d if $d < $best }
say "$case\t{$best.fmt('%.2f')}\t$r";
