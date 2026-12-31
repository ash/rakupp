# Regression: a program that ended while a worker waited for a child process
# made up an exit code of -1 for it. The worker went on with that, and the sunk
# `run` reported it: "Unhandled exception in code scheduled on thread 2 / The
# spawned command 'sleep' exited unsuccessfully (exit code: -1, signal: 0)",
# with exit status 1 now and then. In Rakudo the program just ends. The worker
# is stopped now, as one inside a `sleep` is.
# Found by CI: whenever-nested-sub-and-react-teardown.raku, 2026-12-29.
#
# Expectations checked against Rakudo 2026.12. Green on both.
# Contract: exit 0 + last line PASS.
my @fail;
sub ends($what, $code, :$err = '', :$exit = 0) {
    my $p = run $*EXECUTABLE, '-e', $code, :out, :err;
    my $out = $p.out.slurp(:close); my $e = $p.err.slurp(:close);
    @fail.push("$what: said {$out.raku}") unless $out eq ($exit ?? '' !! "end\n");
    @fail.push("$what: complained {$e.raku}") unless $err ?? $e.contains($err) !! $e eq '';
    @fail.push("$what: exit {$p.exitcode}") unless $p.exitcode == $exit;
}

# (the child's own streams are closed to it, or :out and :err would wait for it)
my $long = q{'sh', '-c', 'exec >/dev/null 2>&1; sleep 1'};
ends 'run',           "start \{ run $long }; sleep 0.3; say 'end'";
ends 'shell',         q{start { shell 'exec >/dev/null 2>&1; sleep 1' }; sleep 0.3; say 'end'};
ends 'its exit code', "start \{ my \$p = run $long; note 'code ', \$p.exitcode }; sleep 0.3; say 'end'";
ends 'qx',            q{start { my $o = qx{exec 2>/dev/null; sleep 1}; note 'after' }; sleep 0.3; say 'end'};
ends 'a try',         "start \{ try run $long; note 'after' }; sleep 0.3; say 'end'";
ends 'Proc::Async',   "start \{ await Proc::Async.new($long).start; note 'after' }; sleep 0.3; say 'end'";
ends 'a start inside', "start \{ await start \{ run $long }; note 'after' }; sleep 0.3; say 'end'";

# a child that did fail is still reported
ends 'a real failure', q{start { run 'sh', '-c', 'exit 3' }; sleep 2; say 'end'},
     :err('exit code: 3'), :exit(1);

if @fail { note "FAILED: $_" for @fail; say 'FAIL' } else { say 'PASS' }
