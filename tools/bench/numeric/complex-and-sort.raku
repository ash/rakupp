# Loops over Complex numbers, and sorts of numbers, in the forms a program may
# write them.
#
#   rakupp tools/bench/numeric/complex-and-sort.raku CASE [REPS]
#
# prints CASE, the best time in milliseconds and a checksum, as kernels.raku
# does; run.raku --script=complex-and-sort.raku runs them all.
my $case = @*ARGS[0]; my $reps = (@*ARGS[1] // 5).Int; my &body;
my $N = 200_000; my (@a, @c, @i, @r, @p);
sub fmtc($z) { $z.re.fmt('%.9g') ~ ',' ~ $z.im.fmt('%.9g') }
sub fill($n) { my $x = 12345; for ^$n { $x = ($x * 1103515245 + 12345) % 2147483648; @a.push: $x / 2147483648e0 } }
given $case {
  when 'add'      { &body = { my $z=0e0+0e0i; my $c=1e0+1e0i; for ^$N { $z = $z + $c }; fmtc $z } }
  when 'addto'    { &body = { my $z=0e0+0e0i; my $c=1e0+1e0i; for ^$N { $z += $c }; fmtc $z } }
  when 'mul'      { &body = { my $z=1e0+0e0i; my $c=0.6e0+0.8e0i; for ^$N { $z = $z * $c }; fmtc $z } }
  when 'div'      { &body = { my $z=1e0+0e0i; my $c=0.6e0+0.8e0i; for ^$N { $z = $z / $c }; fmtc $z } }
  when 'addnum'   { &body = { my $z=0e0+0e0i; for ^$N { $z = $z + 1e0 }; fmtc $z } }
  when 'new'      { &body = { my $z; for ^$N { $z = Complex.new(1e0,2e0) }; fmtc $z } }
  when 'newadd'   { &body = { my $z=0e0+0e0i; for ^$N -> $i { $z += Complex.new($i.Num, 1e0) }; fmtc $z } }
  when 'abs'      { &body = { my $z=3e0+4e0i; my $s=0e0; for ^$N { $s += $z.abs }; $s.fmt('%.9g') } }
  when 'reim'     { &body = { my $z=3e0+4e0i; my $s=0e0; for ^$N { $s += $z.re * $z.im }; $s.fmt('%.9g') } }
  when 'lit'      { &body = { my $z=0e0+0e0i; for ^$N -> $i { $z += $i + 2i }; fmtc $z } }
  when 'arr'      { @c = (^1000).map({ Complex.new($_*1e-3, 1e0) }); &body = { my $z=0e0+0e0i; for ^200 { for ^1000 -> $i { $z += @c[$i] * @c[999-$i] } }; fmtc $z } }
  when 'arrset'   { @c = (^1000).map({ Complex.new($_*1e-3, 1e0) }); &body = { my @d; for ^200 { for ^1000 -> $i { @d[$i] = @c[$i] * @c[$i] } }; fmtc @d[77] } }
  when 'mandel'   { &body = { my $t=0; for ^60 -> $py { for ^60 -> $px { my $c=Complex.new($px/30e0-1.5e0,$py/30e0-1e0); my $z=0e0+0e0i; my $k=0; while $k < 50 && $z.abs < 2e0 { $z=$z*$z+$c; $k++ }; $t+=$k } }; $t } }
  when 'sum'      { @c = (^$N).map({ Complex.new($_*1e-3, 1e0) }); &body = { fmtc @c.sum } }
  when 'cis'      { &body = { my $z=0e0+0e0i; for ^$N -> $i { $z += cis($i*1e-3) }; fmtc $z } }
  when 'fft'      { my $n = 4096; my @w = (^($n div 2)).map({ cis(-2 * pi * $_ / $n) });
                    &body = { my @x = (^$n).map({ Complex.new(sin($_ * 0.01e0), 0e0) }); my $len = $n;
                              while $len > 1 { my $half = $len div 2; my $step = $n div $len; my $at = 0;
                                while $at < $n { for ^$half -> $k { my $u = @x[$at + $k]; my $v = @x[$at + $k + $half];
                                    @x[$at + $k] = $u + $v; @x[$at + $k + $half] = ($u - $v) * @w[$k * $step] }; $at += $len }
                                $len = $half }; fmtc @x[1] } }
  when 'sortnum'  { fill(1_000_000); &body = { @r = @a.sort; @r[777].fmt('%.9f') } }
  when 'sortpush' { fill(300_000); @p.push($_) for @a; &body = { @r = @p.sort; @r[777].fmt('%.9f') } }
  when 'sortneg'  { fill(300_000); &body = { @r = @a.sort(-*); @r[777].fmt('%.9f') } }
  when 'sortby'   { fill(300_000); @p = @a.map({ [$_, 1] }); &body = { @r = @p.sort({ $_[0] }); @r[777][0].fmt('%.9f') } }
  when 'sortspc'  { fill(300_000); &body = { @r = @a.sort({ $^a <=> $^b }); @r[777].fmt('%.9f') } }
  when 'sortrev'  { fill(300_000); &body = { @r = @a.sort.reverse; @r[777].fmt('%.9f') } }
  when 'sortint'  { fill(1_000_000); @i = @a.map({ ($_*1e9).Int }); &body = { @r = @i.sort; @r[777].Str } }
  when 'sortintneg' { fill(300_000); @i = @a.map({ ($_*1e9).Int }); &body = { @r = @i.sort(-*); @r[777].Str } }
}
my $b = Inf; my $o; for ^$reps { my $t = now; $o = body(); my $d = (now - $t) * 1000; $b = $d if $d < $b }
say "$case\t{$b.fmt('%.3f')}\t$o";
