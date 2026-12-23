my @cleanup;
sub work($mode) {
    return 'early' if $mode == 0;
    my $first = 'ready';
    my $second = do { die 'init' if $mode == 1; 'later' };
    LEAVE { @cleanup.push($first.defined ?? $first !! 'first unset') }
    LEAVE { @cleanup.push($second.defined ?? $second !! 'second unset') }
    return 'done';
}

die 'early return' unless work(0) eq 'early';
try work(1);
die 'initializer error' unless $!.message eq 'init';
die 'normal return' unless work(2) eq 'done';
die 'cleanup values or order' unless @cleanup.join('|') eq
    'second unset|first unset|second unset|ready|later|ready';
say 'PASS';
