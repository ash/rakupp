# A kernel decides an `if`/`elsif`/`unless` whose condition is a constant —
# a literal, a top-level `constant` holding an Int or a Bool, `!` of one —
# when it compiles, and compiles only the branch the condition takes. Before,
# every branch had to be in the kernel's vocabulary, so the logging idiom
#     constant DEBUG = False;
#     sub step(Int $x) { if DEBUG { note "step($x)" }; … }
# kept `step` and every loop calling it interpreted: mutsu's
# benchmarks/debug-guard.raku ran 145 ms against Rakudo's 77, and 5 ms after.
#
# A statement modifier's body declares into the enclosing scope even when its
# condition is false (`my $v = 5 if DEBUG` leaves `$v` declared and undefined),
# so a modifier whose body may declare is not skipped: that loop stays
# interpreted, as before.
#
# The answers are Rakudo 2026.11's, with the kernels on and off; each loop and
# sub meant to run as a kernel must compile, and the declaring modifier's loop
# must not. The sibling probes are t/siblings/families/kernel-constant-conditions.txt.
#
# Contract: exit 0 + last line PASS.
unless $*RAKU.compiler.name eq 'Raku++' {
    note 'kernel-constant-conditions: not rakupp, no kernels to check';
    say 'PASS';
    exit 0;
}

my @fail;
my $bin = $*EXECUTABLE.absolute;
my $f = $*TMPDIR.add("rakupp-kernel-constcond-{$*PID}.raku");
LEAVE { try $f.unlink }
$f.spurt: q:to/END/;
    constant DEBUG = False;
    constant FAST = True;
    sub step(Int $x) { if DEBUG { note "step($x)" }; my $y = $x * 2 + 1; $y }
    sub fib($n) { if DEBUG { note "fib $n" }; return $n if $n < 2; fib($n - 1) + fib($n - 2) }
    my $a = 0; for ^1000 -> $i { $a += step($i) mod 1000 }
    my $b = 0; for 1 .. 1000 -> $i { note "i=$i" if DEBUG; $b += $i }
    my $c = 0; for 1 .. 1000 -> $i { if FAST { $c += $i } else { note "slow" } }
    my $d = 0; for 1 .. 1000 -> $i { if DEBUG { note "d" } elsif $i %% 2 { $d += 1 } else { $d += 2 } }
    my $e = 0; for 1 .. 5 { my $v = 5 if DEBUG; $e += $v.defined ?? 100 !! 1 }
    say "$a $b $c $d $e {fib(20)}";
    END
my $want = '500000 500500 500500 1500 5 6765';

# (the kernels on, whatever this run was given)
my %env = %*ENV;
%env<RAKUPP_NO_KERNELS>:delete;
%env<RAKUPP_KERNEL_TRACE> = 1;
my $k = run($bin, $f.absolute, :out, :err, :%env);
my $kout = $k.out.slurp(:close).trim;
my $trace = $k.err.slurp(:close);
@fail.push("kernels on: {$kout.raku}") unless $kout eq $want;
@fail.push("fib entered no kernel") unless $trace.contains("kernel: fib compiled");
for 5, 6, 7, 8 -> $line {
    @fail.push("the loop at line $line entered no kernel") unless $trace.contains("loop at line $line compiled");
}
@fail.push("the declaring modifier's loop entered a kernel") if $trace.contains("loop at line 9 compiled");

%env<RAKUPP_KERNEL_TRACE>:delete;
%env<RAKUPP_NO_KERNELS> = 1;
my $n = run($bin, $f.absolute, :out, :err, :%env);
my $nout = $n.out.slurp(:close).trim; $n.err.slurp(:close);
@fail.push("kernels off: {$nout.raku}") unless $nout eq $want;

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
