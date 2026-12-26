# A Proc::Async made with :w kept the input pipe open after its process had
# ended, unless the program said `.close-stdin`: one handle lost a process, and
# with the usual limit of 256 open files no process started after some 250.
# Also: a second `.close-stdin`, and a write after the first, threw.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
if $*DISTRO.is-win { say 'PASS'; exit }

sub fds { (try dir('/dev/fd').elems) // 0 }
await Proc::Async.new('true', :w).start;
my $before = fds;
for ^20 { await Proc::Async.new('true', :w).start }
for ^20 { my $p = Proc::Async.new('true', :w); react { whenever $p.start { done } } }
for ^20 { my $r = try await Proc::Async.new('/no/such/program', :w).start }
check 'no handle stays', fds() - $before < 10, True;

my $p = Proc::Async.new('true', :w);
await $p.start;
my $late = $p.print('x');
try await $late;
check 'a write after the end', $late.status.Str, 'Broken';
check 'and why', $late.cause.message, 'Cannot write to process that has already terminated';
check 'closing after the end', (try { $p.close-stdin; $p.close-stdin; 'fine' }), 'fine';

my $q = Proc::Async.new('cat', :w);
my $out = '';
$q.stdout.tap({ $out ~= $_ });
my $end = $q.start;
await $q.print('a');
$q.close-stdin;
$q.close-stdin;
my $shut = $q.print('b');
try await $shut;
check 'a write after the close', $shut.status.Str, 'Broken';
await $end;
check 'what was read', $out, 'a';

# a large write under way on another thread while the program closes the input
my $w = Proc::Async.new('sh', '-c', 'sleep 0.3; wc -c', :w);
my $n = '';
$w.stdout.tap({ $n ~= $_ });
my $done = $w.start;
my $writer = start { await $w.print('x' x 1_000_000) };
sleep 0.1;
$w.close-stdin;
await $writer;
await $done;
check 'a large write', $n.trim, '1000000';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
