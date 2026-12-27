# A parallel for uses the source's :batch and :degree. Check simultaneous
# iterations, since the scheduler may reuse or change worker threads.
sub peak(Int $batch, Int $degree, Bool :$ordered = False) {
    my $lock = Lock.new;
    my $active = 0;
    my $peak = 0;
    my @seen;
    sub visit($item) {
        $lock.protect: {
            @seen.push($item);
            ++$active;
            $peak = $active if $active > $peak;
        }
        sleep 0.1;
        $lock.protect: { --$active }
    }

    if $ordered {
        hyper for (1..4).hyper(:$batch, :$degree) -> $item { visit($item) }
    } else {
        race for (1..4).race(:$batch, :$degree) -> $item { visit($item) }
    }
    die "lost or repeated iterations" unless @seen.sort.join(',') eq '1,2,3,4';
    $peak
}

for False, True -> $ordered {
    die "batch 1 degree 2 did not run two iterations at once" unless peak(1, 2, :$ordered) == 2;
    die "degree 1 ran multiple iterations at once" unless peak(1, 1, :$ordered) == 1;
    die "a single batch ran multiple iterations at once" unless peak(4, 4, :$ordered) == 1;
}

say 'PASS';
