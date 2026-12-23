# Regression (issue #367): a routine made in a block and kept in a variable
# of that same block is a cycle, and what it holds on to goes with it: here
# the frame of the sub around it, 10,000 characters a call. The scope of a
# loop was offered to the collector only when the NEXT iteration took over
# from it, so a loop's last iteration, a bare block and a `given` never were,
# and 10,000 calls kept 120 MiB. One line a way of owning a block's scope.
#
# Runs clean under Rakudo too.
use Telemetry;

my $fails = 0;
sub held($desc, &call) {
    call($_) for 1 .. 500;
    my $before = T<max-rss>;   # (KiB)
    call($_) for 1 .. 10_000;
    my $grew = (T<max-rss> - $before) div 1024;
    if $grew < 60 { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc grew the peak by $grew MiB" }
}
sub counted($i)  { my $big = 'x' x 10_000; for 1 .. 1 -> $b { my $f = -> { $b }; $f() } }
sub listed($i)   { my $big = 'x' x 10_000; for 'a', 'b' -> $b { my $f = -> { $b }; $f() } }
sub paired($i)   { my $big = 'x' x 10_000; my %h = a => 1; for %h.kv -> $k, $v { my $f = -> { $k }; $f() } }
sub whiled($i)   { my $big = 'x' x 10_000; my $k = 0; while $k++ < 1 { my $f = -> { $k }; $f() } }
sub looped($i)   { my $big = 'x' x 10_000; loop (my $q = 0; $q < 1; $q++) { my $f = -> { $q }; $f() } }
sub repeated($i) { my $big = 'x' x 10_000; repeat { my $f = -> { $i }; $f() } while False }
sub bare($i)     { my $big = 'x' x 10_000; { my $f = -> { $big.chars }; $f() } }
sub givened($i)  { my $big = 'x' x 10_000; given $i { my $f = -> { $_ }; $f() } }
sub whened($i)   { my $big = 'x' x 10_000; given $i { when Int { my $f = -> { $i }; $f() } } }
sub iffed($i)    { my $big = 'x' x 10_000; if $i { my $f = -> { $i }; $f() } }
sub lasted($i)   { my $big = 'x' x 10_000; for 1 .. 2 { my $f = -> { $i }; $f(); last } }
sub returned($i) { my $big = 'x' x 10_000; for 1 .. 2 { my $f = -> { $i }; $f(); return } }
sub died($i)     { my $big = 'x' x 10_000; try { for 1 .. 2 { my $f = -> { $i }; $f(); die 'x' } } }
held 'a loop over a range',  &counted;
held 'a loop over a list',   &listed;
held 'a loop over .kv',      &paired;
held 'while',                &whiled;
held 'loop',                 &looped;
held 'repeat',               &repeated;
held 'a bare block',         &bare;
held 'given',                &givened;
held 'when',                 &whened;
held 'if',                   &iffed;
held 'a loop left by last',  &lasted;
held '…by return',           &returned;
held '…by an exception',     &died;

say $fails ?? "\n$fails FAILED" !! "\nPASS";
exit $fails ?? 1 !! 0;
