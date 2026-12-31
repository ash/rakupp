# Whole-array numeric work, one form a process: the matrix of
# docs/dev/plans/NUMERIC-PARALLEL-PLAN.md. numeric-ceiling.c does the same
# work in C, sweep.raku --set=numeric runs the forms in turns, and
# numeric-census.raku says which of them unpack an array, and their memory.
#
#     rakupp tools/bench/parallel/numeric.raku FORM [N]     # N: 10_000_000
#     rakupp tools/bench/parallel/numeric.raku              # the forms
#
# The arrays: @a and @b are `num`, @i and @j `int`, @p and @q untyped, all of
# N elements and made before the clock starts. Every form prints a checksum,
# so an engine that answers something else shows. The `-after` forms work on
# arrays that `.head` was asked of first; `fill-sum` times the sum of an array
# just filled by index.
#
# NUMERIC_RSS=1 adds the resident memory before and after the form.

my $form = @*ARGS[0] // '';
my $N    = (@*ARGS[1] // 10_000_000).Int;
unless $form {
    say $*PROGRAM.lines.map({ $_ ~~ /^ \s* "when '" (<-[']>+) "'"/ ?? ~$0 !! Empty }).join(' ');
    exit;
}

sub f($x) { ($x + 3e0).sqrt }
sub rss() { qqx{ps -o rss= -p $*PID}.trim.Int div 1024 }

my num @a = (^$N) »*» 1e-7;
my num @b = (^$N) »*» -1e-7;
my int (@i, @j);
my (@p, @q);
if $form.starts-with('int-') { @i = ^$N; @j = (^$N) »-» 7 }
if $form.contains('plain')   { @p = (^$N) »*» 1e-7; @q = (^$N) »*» -1e-7 }
# (an array that something unpacked, before the clock starts)
if $form.ends-with('-after') { @a.head; @b.head }
my num @c;
my int @k;

my $before = %*ENV<NUMERIC_RSS> ?? rss() !! 0;
my $chk;
my $t0 = now;
given $form {
    # nothing: what making the arrays costs the census
    when 'none'         { $chk = 0 }

    # P1: a kernel's answer into an array, and reductions of one array
    when 'mul-untyped'  { my @r = @a »*« @b; $chk = @r[$N div 2] }
    when 'mul-num'      { my num @r = @a »*« @b; $chk = @r[$N div 2] }
    when 'mul-into'     { @c = @a »*« @b; $chk = @c[$N div 2] }
    when 'int-mul-into' { @k = @i »*« @j; $chk = @k[$N div 2] }
    when 'plain-mul'    { my @r = @p »*« @q; $chk = @r[$N div 2] }
    when 'sum'          { $chk = @a.sum }
    when 'reduce-sum'   { $chk = [+] @a }
    when 'max'          { $chk = @a.max }
    when 'reduce-max'   { $chk = [max] @a }
    when 'minmax'       { $chk = @a.minmax.gist }
    when 'int-sum'      { $chk = @i.sum }
    when 'int-max'      { $chk = @i.max }
    when 'plain-sum'    { $chk = @p.sum }
    when 'mul-num-after' { my num @r = @a »*« @b; $chk = @r[$N div 2] }
    when 'sum-after'    { $chk = @a.sum }
    when 'dot-after'    { $chk = [+] (@a »*« @b) }
    when 'loop-after'   { my num $s = 0e0; for ^$N -> int $i { $s += @a[$i] * @b[$i] }; $chk = $s }
    when 'fill-index'   { @c[$_] = $_ * 1e-7 for ^$N; $chk = @c[$N div 2] }

    when 'fill-minus'   { @c[$_] = $_ * -1e-7 for ^$N; $chk = @c[$N div 2] }
    when 'fill-sum'     { @c[$_] = $_ * -1e-7 for ^$N; $t0 = now; $chk = @c.sum }

    # P2: more than one operator in the expression
    when 'axpy'         { my num @r = @a »*» 2e0 »+« @b; $chk = @r[$N div 2] }
    when 'sqrt-chain'   { my num @r = (@a »+» 3e0)».sqrt; $chk = @r[$N div 2] }
    when 'poly'         { my num @r = @a »*« @a »*» 2e0 »+« (@a »*» 3e0) »+» 1e0; $chk = @r[$N div 2] }
    when 'dot-hyper'    { $chk = [+] (@a »*« @b) }
    when 'dot-sum'      { $chk = (@a »*« @b).sum }
    when 'dist'         { $chk = [+] (@a »-« @b)».abs }
    when 'int-dot'      { $chk = [+] (@i »*« @j »%» 1000) }
    when 'plain-dot'    { $chk = [+] (@p »*« @q) }

    # P3 and P4: `race` and `hyper` around a reduction
    when 'race-sum'     { $chk = @a.race.sum }
    when 'race-map-sum' { $chk = @a.race.map(* * 2e0).sum.round(1e-3) }
    when 'hyper-map-max' { $chk = (^$N).hyper.map(* * 2e0).max }
    when 'race-for-sum' { $chk = ([+] race for ^$N -> $i { $i * 2 }) }

    # P5: a closure an element
    when 'map'          { my @r = @a.map({ ($_ + 3e0).sqrt }); $chk = @r[$N div 2] }
    when 'hyper-map'    { my @r = @a.hyper.map({ ($_ + 3e0).sqrt }); $chk = @r[$N div 2] }
    when 'hyper-map3'   { my @r = @a.hyper(:degree(3)).map({ ($_ + 3e0).sqrt }); $chk = @r[$N div 2] }
    when 'hyper-for'    { my @r = hyper for @a { ($_ + 3e0).sqrt }; $chk = @r[$N div 2] }
    when 'short-map'    { my @s = @a[^640]; my $e = 0; for ^1000 { $e += @s.map({ ($_ + 3e0).sqrt }).elems }; $chk = $e }
    when 'short-hyper'  { my @s = @a[^640]; my $e = 0; for ^1000 { $e += @s.hyper.map({ ($_ + 3e0).sqrt }).elems }; $chk = $e }

    # P6: loops over native arrays, here and on workers
    when 'dot-loop'     { my num $s = 0e0; for ^$N -> int $i { $s += @a[$i] * @b[$i] }; $chk = $s }
    when 'store-loop'   { @c = @a; for ^$N -> $i { @c[$i] = @a[$i] * 2e0 }; $chk = @c[$N div 2] }
    when 'store-hyper'  { @c = @a; hyper for ^$N -> $i { @c[$i] = @a[$i] * 2e0 }; $chk = @c[$N div 2] }
    when 'call-loop'    { @c = @a; for ^$N -> $i { @c[$i] = f(@a[$i]) }; $chk = @c[$N div 2] }
    when 'call-hyper'   { @c = @a; hyper for ^$N -> $i { @c[$i] = f(@a[$i]) }; $chk = @c[$N div 2] }
    when 'dot-start4'   { $chk = dot-start(4).round(1e-3) }
    when 'dot-start10'  { $chk = dot-start(10).round(1e-3) }

    # P8: operators and forms that have no kernel yet
    when 'dot-Z'        { $chk = [+] (@a Z* @b) }
    when 'hyper-min'    { my num @r = @a »min« @b; $chk = @r[$N div 2] }
    when 'hyper-pow'    { my num @r = @a »**» 2e0; $chk = @r[$N div 2] }
    when 'hyper-neg'    { my num @r = -« @a; $chk = @r[$N div 2] }
    when 'hyper-log'    { my num @r = (@a »+» 3e0)».log; $chk = @r[$N div 2] }
    when 'hyper-floor'  { my @r = @a».floor; $chk = @r[$N div 2] }
    when 'int-mod'      { my int @r = @i »%» 1000; $chk = @r[$N div 2] }
    when 'scan'         { my @r = [\+] @a; $chk = @r[$N - 1] }
    default             { note "no such form: $form"; exit 2 }
}
my $t = now - $t0;
my $mem = $before ?? "  rss=$before>{rss()}" !! '';
say sprintf('%-13s %.6fs', $form, $t), "  chk=$chk$mem";

sub dot-start($W) {
    [+] await (^$W).map: -> $k {
        start {
            my int $lo = $k * $N div $W;
            my int $hi = ($k + 1) * $N div $W;
            my num $s = 0e0;
            loop (my int $i = $lo; $i < $hi; $i++) { $s += @a[$i] * @b[$i] }
            $s
        }
    }
}
