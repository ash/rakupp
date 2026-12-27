# Regression: a compiled loop whose time goes to lanes on machine words keeps
# them. The bridge to the interpreter's loop kernels (src/codegen/KernelBridge.cpp)
# took every outer loop whole, so a Mandelbrot count ran 2-4x and a sieve under
# `-O` 2x slower than the native loops inside it (tools/optbench, 2026-12-24).
#
#   - an outer loop of plain arithmetic round a heavier unboxed inner loop has
#     no bridge;
#   - a loop of int lanes (`-O`) asks whether its scalars hold Ints, and goes
#     to the kernel when one does not (a Rat bound ran 7x slower without it);
#   - an outer loop that outweighs its inner one keeps its bridge;
#   - a number's own methods and `?? !!` are arithmetic too: `$py.Num` beside
#     the inner loop sent a Mandelbrot grid to the kernel, at 3.9x (2026-12-27).
#     Several such calls round a small inner loop outweigh it, and a method the
#     program declares is the kernel's to compile.
#
# The C++ `--cpp` writes must show each, and the compiled programs answer as
# the interpreter does. Contract: exit 0 + last line PASS. Rakudo has no
# `--cpp`: under it the test passes without running.
unless $*RAKU.compiler.name eq 'Raku++' { say 'PASS'; exit 0 }

# (t/jit runs this file with the kernels off, which --cpp and --exe would obey)
%*ENV<RAKUPP_NO_KERNELS>:delete;

my %prog =
    mandel => q:to/END/,
        my $count = 0; my $n = 0;
        while $n < 400 {
            my $cr = -2e0 + ($n div 20) * 0.1e0;
            my $zr = 0e0; my $zi = 0e0; my $i = 0;
            while $i < 30 && $zr * $zr + $zi * $zi <= 4e0 {
                my $t = $zr * $zr - $zi * $zi + $cr;
                $zi = 2e0 * $zr * $zi + 0.1e0; $zr = $t; $i = $i + 1;
            }
            $count = $count + $i; $n = $n + 1;
        }
        say $count;
        END
    sieve => q:to/END/,
        my $count = 0;
        for 2 .. 2000 -> $n {
            my $prime = True; my $d = 2;
            while $d * $d <= $n { if $n %% $d { $prime = False; last; }; $d++; }
            $count++ if $prime;
        }
        say $count;
        END
    ratbound => q:to/END/,
        my $x = 1000.5; my $hit = False; my $i = 0;
        while $i < $x { if $i > 999 { $hit = True }; $i++ }
        say $hit, $i;
        END
    busy => q:to/END/,
        my $t = 0; my $n = 0;
        while $n < 300 {
            my $j = 0; while $j < 2 { $j = $j + 1 }
            $t = $t + ($n * 3 + $j) % 7; $t = $t - $n div 5; $t = $t + $n * 2 - 1; $n++;
        }
        say $t;
        END
    grid => q:to/END/,
        my $total = 0;
        for ^40 -> $py {
            my $ci = $py.Num * 0.075e0 - 1.5e0;
            for ^40 -> $px {
                my $cr = $px.Num * 0.075e0 - 2.2e0;
                my $zr = 0e0; my $zi = 0e0; my $i = 0;
                while $zr * $zr + $zi * $zi <= 4e0 && $i < 50 {
                    my $t = $zr * $zr - $zi * $zi + $cr;
                    $zi = 2e0 * $zr * $zi + $ci; $zr = $t; $i = $i + 1;
                }
                $total = $total + $i;
            }
        }
        say $total;
        END
    choice => q:to/END/,
        my $t = 0e0;
        for ^60 -> $k {
            my $c = $k > 5 ?? $k.sqrt !! $k.abs; my $z = 0e0; my $j = 0;
            while $j < 40 { $z = $z * 0.5e0 + $c; $z = $z - $c * 0.25e0; $j = $j + 1 }
            $t = $t + $z;
        }
        say $t;
        END
    calls => q:to/END/,
        my $t = 0e0;
        for ^60 -> $k {
            my $c = $k.Num; my $d = $c.abs; my $e = $d.sqrt; my $z = 0e0; my $j = 0;
            while $j < 3 { $z = $z * 0.5e0 + $e; $j = $j + 1 }
            $t = $t + $z;
        }
        say $t;
        END
    own => q:to/END/,
        class P { has Int $.n; method half() { $!n * 0.5e0 } }
        my $p = P.new(n => 7); my $t = 0e0;
        for ^60 -> $k {
            my $c = $p.half; my $z = 0e0; my $j = 0;
            while $j < 40 { $z = $z * 0.5e0 + $c; $j = $j + 1 }
            $t = $t + $z;
        }
        say $t;
        END
    ;
# program, option, a variable only the outer loop's bridge hands over, whether
# that bridge is there, and how many bridges stand behind an Int test
my @want =
    ('mandel', '', '$count', False, 0), ('mandel', '-O', '$count', False, 0),
    ('sieve', '', '$count', True, 0),   ('sieve', '-O', '$count', False, 1),
    ('ratbound', '-O', '$x', True, 1),  ('busy', '', '$t', True, 0),
    ('grid', '', '$total', False, 0),   ('grid', '-O', '$total', False, 0),
    ('choice', '', '$t', False, 0),     ('calls', '', '$t', True, 0),
    ('own', '', '$t', True, 0);

my @fail;
my $dir = $*TMPDIR.add("rakupp-fast-lanes-$*PID");
$dir.mkdir;
LEAVE { .unlink for $dir.dir; $dir.rmdir }
for %prog.kv -> $name, $src { $dir.add("$name.raku").spurt($src) }

for @want -> ($name, $opt, $var, $bridged, $tested) {
    my $file = $dir.add("$name.raku").Str;
    my @opt = $opt ?? ($opt,) !! ();
    my $cpp = run($*EXECUTABLE, '--cpp', |@opt, $file, :out, :err).out.slurp(:close);
    my @lines = $cpp.lines.grep(*.contains('return rtKernelLoop('));
    my $has = ?@lines.grep(*.contains("\"$var\", "));
    @fail.push("$name $opt: the outer loop is {$has ?? '' !! 'not '}bridged") unless $has eqv $bridged;
    my $n = +@lines.grep(*.trim.starts-with('if ((rtIntBox('));
    @fail.push("$name $opt: $n of them test for Ints, not $tested") unless $n == $tested;

    my $bin = $dir.add('prog').Str;
    run($*EXECUTABLE, '--exe', |@opt, $file, '-o', $bin, :out, :err).out.slurp(:close);
    my $got  = run($bin, :out, :err).out.slurp(:close);
    my $want = run($*EXECUTABLE, $file, :out, :err).out.slurp(:close);
    @fail.push("$name $opt: compiled {$got.raku}, interpreted {$want.raku}") unless $got && $got eq $want;
}
.say for @fail;
say @fail ?? 'FAIL' !! 'PASS';
exit @fail ?? 1 !! 0;
