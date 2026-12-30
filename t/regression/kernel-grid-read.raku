# A loop kernel reads `@g[ROW][COL]` (GGet): the row is checked at every read
# (a plain Array, itemized as `@g[i] = [...]` stores it, or Int words), and so
# is the element (a plain Int); anything else bails and the loop runs the
# generic way from the iteration that met it. A loop that reads a grid and
# stores into a container was not compiled until 2026-12-30, because a row is an
# Array a store could reach by another name. Now each read asks whether its row
# has been written: the loop at line 5 is compiled, and the one at line 6, whose
# store goes to a row it reads, still answers what the statements do. mutsu's benchmarks/bench-index-read.raku, whose grid
# loop was the one left interpreted, went from 10.4 to 3.1 ms (Rakudo 81.6).
#
# The answers are Rakudo 2026.11's, with the kernels on and off. The sibling
# probes are t/siblings/families/kernel-grid-read.txt.
#
# Contract: exit 0 + last line PASS.
unless $*RAKU.compiler.name eq 'Raku++' {
    note 'kernel-grid-read: not rakupp, no kernels to check';
    say 'PASS';
    exit 0;
}

my @fail;
my $bin = $*EXECUTABLE.absolute;
my $f = $*TMPDIR.add("rakupp-kernel-grid-{$*PID}.raku");
LEAVE { try $f.unlink }
$f.spurt: q:to/END/;
    my @g; @g[$_] = [($_ * 8) ..^ ($_ * 8 + 8)] for ^8;
    my $a = 0; loop (my $k = 0; $k < 3500; $k++) { $a = $a + @g[$k +& 7][($k +> 3) +& 7] }
    my @r = [1, 2, 3], [4], [5, 6];
    my $b = 0; for ^30 -> $i { $b += @r[$i % 3][$i % 2] }
    my @out; for ^4 -> $i { @out[$i] = @g[$i][$i] }
    my @row := @g[0]; my $c = 0; for ^8 -> $i { @row[$i +& 1] = $i * 100; $c += @g[0][0] + @g[0][1] }
    say "$a $b {@out} $c";
    END
my $want = '110132 90 0 9 18 27 4901';

my %env = %*ENV;
%env<RAKUPP_NO_KERNELS>:delete;
%env<RAKUPP_KERNEL_TRACE> = 1;
my $k = run($bin, $f.absolute, :out, :err, :%env);
my $kout = $k.out.slurp(:close).trim;
my $trace = $k.err.slurp(:close);
@fail.push("kernels on: {$kout.raku}") unless $kout eq $want;
@fail.push("the grid loop entered no kernel") unless $trace.contains("loop at line 2 compiled");
@fail.push("the ragged grid did not bail") unless $trace.contains("loop at line 4 bailed");
@fail.push("the loop that stores entered no kernel") unless $trace.contains("loop at line 5 compiled");

%env<RAKUPP_KERNEL_TRACE>:delete;
%env<RAKUPP_NO_KERNELS> = 1;
my $n = run($bin, $f.absolute, :out, :err, :%env);
my $nout = $n.out.slurp(:close).trim; $n.err.slurp(:close);
@fail.push("kernels off: {$nout.raku}") unless $nout eq $want;

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
