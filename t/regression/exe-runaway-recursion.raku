# A recursion that never ends is refused with X::Recursion in a compiled
# program, as it is interpreted. The interpreter tests the stack on every
# guarded frame; a routine compiled by `--exe` runs in no frame of the
# interpreter's and tested nothing, so `sub f($n) { 1e0 + f($n + 1) }; f(0)`
# compiled ran off the end of the stack: SIGBUS, exit 138, nothing printed.
# Every shape whose calls are direct C++ calls did: a sub, a sub that leaves
# its integer kernel, a multi, two subs calling each other, a native-typed sub
# and, with -O, a sub declared inside a routine. A compiled routine now tests
# the stack on entry (rtStackGuard).
#
# Each recursion runs on a worker, whose stack is a quarter of the program's,
# and the last lines check that a recursion with an end still runs after the
# refusals, on the program's stack and on a gather's.
#
# Rakudo has no answer to compare with: it runs such a program until memory
# is gone. On Rakudo this passes without running anything.
#
# Contract: exit 0 + last line PASS.
unless $*RAKU.compiler.name eq 'Raku++' { say "PASS"; exit }
my @fail;
my $bin = $*EXECUTABLE.absolute;
my $dir = $*TMPDIR.add("rakupp-runaway-{$*PID}");
$dir.mkdir;
LEAVE { try { .unlink for $dir.dir; $dir.rmdir } }

my $src = q:to/END/;
    sub boxed($n) { 1e0 + boxed($n + 1) }
    sub ints($n) { 1 + ints($n + 1) }
    multi mu(Num $n) { 1e0 + mu($n + 1e0) }
    multi mu(Str $s) { 0 }
    sub ma($n) { 1e0 + mb($n + 1) }
    sub mb($n) { 1e0 + ma($n + 1) }
    sub nat(num $n --> num) { 1e0 + nat($n + 1e0) }
    sub outer() { sub inner($n) { 1e0 + inner($n + 1) }; inner(0) }
    sub ends($n) { $n == 0 ?? 0e0 !! 1e0 + ends($n - 1) }
    say 'a sub: ',            await start { try boxed(0);  $!.^name };
    say 'integers: ',         await start { try ints(0);   $!.^name };
    say 'a multi: ',          await start { try mu(0e0);   $!.^name };
    say 'two subs: ',         await start { try ma(0);     $!.^name };
    say 'a native sub: ',     await start { try nat(0e0);  $!.^name };
    say 'a sub in a routine: ', await start { try outer(); $!.^name };
    say ends(20000);
    my @g = gather { take (try { boxed(0) } // $!.^name); take ends(2000) };
    say @g;
    say ends(20000);
    END
my $want = q:to/END/.trim;
    a sub: X::Recursion
    integers: X::Recursion
    a multi: X::Recursion
    two subs: X::Recursion
    a native sub: X::Recursion
    a sub in a routine: X::Recursion
    20000
    [X::Recursion 2000]
    20000
    END

my $f = $dir.add("runaway.raku");
$f.spurt($src);
# (the two binaries at once: each takes some seconds to use up six stacks)
my @runs = ('-O', '').map: -> $opt {
    start {
        my @bad;
        my $exe = $dir.add("runaway{$opt}.bin");
        my @cmd = $bin, '--exe', |($opt ?? $opt !! ()), $f.absolute, '-o', $exe.absolute;
        my $c = run(|@cmd, :out, :err);
        my $msg = $c.out.slurp(:close) ~ $c.err.slurp(:close);
        if !$exe.e { @bad.push("--exe $opt: did not compile") }
        else {
            # (a bundled interpreter would refuse them all, and prove nothing)
            @bad.push("--exe $opt: not compiled natively: {$msg.trim.raku}") unless $msg.contains('natively') || $msg.contains('(native)');
            my $r = run($exe.absolute, :out, :err);
            my $cout = $r.out.slurp(:close).trim; $r.err.slurp(:close);
            @bad.push("--exe $opt (exit {$r.exitcode}): {$cout.raku}") unless $cout eq $want;
        }
        @bad
    }
}
@fail.append: await(@runs).map(*.Slip);

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
