# Regression (2026-12-15): each thread has its own `$!`, and its own `$/`
# whatever block it runs.
#
#   my @r = await (1..4).map: -> $k { start {
#       my $l = 0; for 1..200 -> $x { $l = $x };
#       try { die 'no' }; "$l $!.^name()" } };
#
# died one run in three of its --exe binary: compiled code kept `$!` in the
# program's outermost scope, and four threads assigned one Value. And a block
# a worker runs but that was written elsewhere (a tap's, a cue's, one a
# `start` calls) wrote the `$/` of the routine it was written in, beside that
# routine's own thread: those died interpreted too, every run. A worker's `$/`
# and `$!` now stop at the frames its own thread made (Interpreter::magicalTop).
#
# t/run.raku builds this file with --exe and requires PASS of the binary.
#
# Expected answers are Rakudo 2026.11's.

my $fails = 0;
sub check($got, $want, $what) {
    return if $got eqv $want;
    $fails++;
    say "not ok - $what\n  got:  {$got.raku}\n  want: {$want.raku}";
}

# four workers catch at once, and each reads its own error
{
    my @p = (1..4).map: -> $k { start {
        my $bad = 0;
        for ^500 { try { die "k$k" }; $bad++ if $!.message ne "k$k" }
        $bad
    } };
    check (await @p).List, (0, 0, 0, 0), "each start's \$! is its own error";
}

# a worker beside the main thread
{
    my $t = start { my $wb = 0; for ^500 { try { die 'w' }; $wb++ if $!.message ne 'w' }; $wb };
    my $mb = 0;
    for ^500 { try { die 'm' }; $mb++ if $!.message ne 'm' }
    check (await $t), 0, "a worker's \$! beside the main thread's";
    check $mb, 0, "...and the main thread's";
}

# a start begins with no error, and leaves none behind
{
    try { die 'outer' };
    check (await start { $!.defined }), False, 'a start begins with no error';
    await start { try { die 'inner' } };
    check $!.message, 'outer', "...and the spawner's is as it was";
}

# a nested start does not replace the outer one's
{
    my $s = start { try { die 'x' }; my $in = start { try { die 'y' }; $!.message }; (await $in) ~ $!.message };
    check (await $s), 'yx', 'a start in a start';
}

# the workers of a Thread, a hyper and a race
{
    my @t = (1..4).map: -> $k { Thread.start({ for ^300 { try { die "k$k" }; my $x = $!.message } }) };
    .finish for @t;
    my @h = (1..400).hyper(:batch(1), :degree(4)).map({ try { die "n$_" }; $!.message.chars > 1 });
    check @h.grep(?*).elems, 400, "a hyper's block and its \$!";
    my @m = (1..400).race(:batch(1), :degree(4)).map({ 'a1b' ~~ /\d/; ~$/ });
    check @m.unique.List, ('1',), "a race's block and its \$/";
}

# blocks written on the main thread and run on another, while it matches too
{
    my $ticked = Promise.new;
    my $tap = Supply.interval(0.001).tap(-> $n { for ^50 { 'a1' ~~ /\d/; my $x = ~$/ }; $ticked.keep(1) if $n == 5 });
    for ^20000 { 'b2' ~~ /\d/; my $y = ~$/ }
    await $ticked;
    $tap.close;

    my @done = Promise.new xx 4;
    for ^4 -> $k { $*SCHEDULER.cue({ for ^300 { 'a1' ~~ /\d/; my $x = ~$/ }; @done[$k].keep(1) }) }
    for ^20000 { 'b2' ~~ /\d/ }
    await @done;

    my &m = { for ^20 { 'a1' ~~ /\d/ } };
    my $p = start { m() for ^500 };
    for ^20000 { 'b2' ~~ /\d/ }
    await $p;
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
