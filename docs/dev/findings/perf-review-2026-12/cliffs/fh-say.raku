# L10: 200,000 lines written to a file handle.
my $f = $*TMPDIR.add("perf-review-fh-$*PID.txt"); my $h = $f.open(:w);
$h.say("line $_") for ^200_000;
$h.close; my $n = $f.s; $f.unlink; say $n;
