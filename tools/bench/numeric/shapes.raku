# Loops and lists of plain numbers, in the shapes a program may write them:
# an array filled by `.push` or assigned at once, of Nums, Ints or Bools, flat,
# in rows or shaped; `rand`; `[+]` against `.sum`; hyper methods. Each pair does
# the same work, so the two times say what the shape costs.
#
#   rakupp tools/bench/numeric/shapes.raku CASE [REPS]
#
# prints CASE, the best time in milliseconds and a checksum, as kernels.raku
# does; run.raku --script=shapes.raku runs them all. The three `rand-` answers
# are each engine's own.
my $case = @*ARGS[0]; my $reps = (@*ARGS[1] // 5).Int; my &body;
my $N = 300_000; my (@p, @q, @i, @g, @h, @b, @z); my num @n;
sub fillp { for ^$N { @p.push: $_ * 1e-3 } }
sub fillq { @q = (^$N).map({ $_ * 1e-3 }) }
given $case {
  when 'push-read' { fillp; &body = { my $s=0e0; for ^$N -> $i { $s += @p[$i]*@p[$i] }; $s } }
  when 'assigned-read' { fillq; &body = { my $s=0e0; for ^$N -> $i { $s += @q[$i]*@q[$i] }; $s } }
  when 'push-num' { &body = { my @a; for ^$N -> $i { @a.push: $i * 0.5e0 }; @a.elems ~ @a[*-1] } }
  when 'push-int' { &body = { my @a; for ^$N -> $i { @a.push: $i * 2 }; @a.elems ~ @a[*-1] } }
  when 'int-packed' { @i=(^$N).map({$_*3}); &body = { my $s=0; for ^$N -> $i { $s += @i[$i]+@i[$N-1-$i] }; $s } }
  when 'int-boxed' { for ^$N { @i.push: $_*3 }; &body = { my $s=0; for ^$N -> $i { $s += @i[$i]+@i[$N-1-$i] }; $s } }
  when 'int-hash' { my %h; %h{$_}=$_ for ^1000; &body = { my $s=0; for ^$N -> $i { $s += %h{$i % 1000} }; $s } }
  when 'int-store' { @i=(^$N).map({$_*3}); &body = { for ^$N -> $i { @i[$i] = $i; @i[$i]++ }; @i[5] } }
  when 'store-num' { fillp; &body = { for ^$N -> $i { @p[$i] = $i * 0.25e0 }; @p[7] } }
  when 'fill-num' { &body = { my @a; for ^$N -> $i { @a[$i] = $i * 0.5e0 }; @a[7] } }
  when 'add-num' { fillp; &body = { for ^$N -> $i { @p[$i] += 0.5e0 }; @p.elems } }
  when 'add-num-packed' { fillq; &body = { for ^$N -> $i { @q[$i] += 0.5e0 }; @q.elems } }
  when 'hash-num' { my %h; &body = { %h = (); for ^$N -> $i { %h{$i % 100} += 0.5e0 }; %h<7> } }
  when 'smooth' { fillp; &body = { my @o; for 1 ..^ $N-1 -> $i { @o[$i] = (@p[$i-1] + @p[$i] + @p[$i+1]) / 3e0 }; @o[5] } }
  when 'matmul-rows' { my $n=80; for ^$n -> $i { @g[$i]=[(^$n).map({$_+0.5e0})]; @h[$i]=[(^$n).map({$_+1e0})] }
      &body = { my @r; for ^$n -> $i { for ^$n -> $j { my $s=0e0; for ^$n -> $k { $s += @g[$i][$k]*@h[$k][$j] }; @r[$i*$n+$j]=$s } }; @r[7] } }
  when 'matmul-introws' { my $n=80; for ^$n -> $i { @g[$i]=[(^$n).map({$_+5})]; @h[$i]=[(^$n).map({$_+1})] }
      &body = { my @r; for ^$n -> $i { for ^$n -> $j { my $s=0; for ^$n -> $k { $s += @g[$i][$k]*@h[$k][$j] }; @r[$i*$n+$j]=$s } }; @r[7] } }
  when 'matmul-flat' { my $n=80; @q=(^6400).map({$_%80+0.5e0}); @z=(^6400).map({ ($_ div 80) + 1e0});
      &body = { my @r = (^6400).map({0e0}); for ^$n -> $i { for ^$n -> $j { my $s=0e0; for ^$n -> $k { $s += @q[$i*$n+$k]*@z[$k*$n+$j] }; @r[$i*$n+$j]=$s } }; @r[7] } }
  when 'sieve-bool' { &body = { my @s = True xx 300001; my $i=2; while $i*$i <= 300000 { if @s[$i] { my $j=$i*$i; while $j <= 300000 { @s[$j]=False; $j+=$i } }; $i++ }; @s.grep(?*).elems } }
  when 'sieve-int' { &body = { my @s = 1 xx 300001; my $i=2; while $i*$i <= 300000 { if @s[$i] { my $j=$i*$i; while $j <= 300000 { @s[$j]=0; $j+=$i } }; $i++ }; @s.grep(?*).elems } }
  when 'rand-add' { srand(1); &body = { srand(1); my $s=0e0; for ^$N { $s += rand }; $s } }
  when 'rand-pi' { &body = { srand(1); my $c=0; for ^$N { my $x=rand; my $y=rand; $c++ if $x*$x+$y*$y < 1 }; $c } }
  when 'rand-int' { &body = { srand(1); my $c=0; for ^$N { $c += 6.rand.Int }; $c } }
  when 'red-plus' { fillq; &body = { [+] @q } }
  when 'sum' { fillq; &body = { @q.sum } }
  when 'red-plus-pushed' { fillp; &body = { [+] @p } }
  when 'red-max' { fillq; &body = { [max] @q } }
  when 'max' { fillq; &body = { @q.max } }
  when 'max-pushed' { fillp; &body = { @p.max } }
  when 'min' { fillq; &body = { @q.min } }
  when 'max-int' { @i = (^$N).map({ ($_ * 7919) % 300007 }); &body = { @i.max } }
  when 'red-max-int' { @i = (^$N).map({ ($_ * 7919) % 300007 }); &body = { [max] @i } }
  when 'red-plus-int' { @i = (^$N).map({ ($_ * 7919) % 300007 }); &body = { [+] @i } }
  when 'hsin' { fillq; &body = { @q».sin[9] } }
  when 'hsqrt' { fillq; &body = { @q».sqrt[9] } }
  when 'hlog' { @q = (^$N).map({ $_*1e-3+1e0 }); &body = { @q».log[9] } }
  when 'hfloor' { fillq; &body = { @q».floor[9] } }
  when 'hround' { fillq; &body = { @q».round[9] } }
  when 'habs' { fillq; &body = { @q».abs[9] } }
  when 'shaped' { my num @m[50;50]; &body = { for ^50 -> $i { for ^50 -> $j { @m[$i;$j] = $i*1e0+$j } }; my $s=0e0; for ^50 -> $i { for ^50 -> $j { $s += @m[$i;$j] } }; $s } }
  when 'typed-decl' { &body = { my $s=0e0; for ^$N -> $i { my Num $x = $i*0.5e0; my num $y = $x*2e0; my Int $k = $i+1; $s += $x+$y+$k }; $s } }
}
if !&body { note "no $case"; exit 1 }
my $best = Inf; my $r;
for ^$reps { my $t = now; $r = body(); my $d = (now - $t)*1000; $best = $d if $d < $best }
say "$case\t{$best.fmt('%.3f')}\t$r";
