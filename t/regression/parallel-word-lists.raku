# A word quote (including a hash slice's keys) must not send .race.map
# down the serial path. Let workers overlap and check their actual IDs.
my @jobs = 1..4;

my @words = @jobs.race(:batch(1), :degree(4)).map: -> $i {
    my @value = <alpha beta>;
    die "wrong words" unless @value.join(',') eq 'alpha,beta';
    sleep 0.1;
    $*THREAD.id
};
die "word list serialized the map" unless @words.elems == 4 && @words.unique.elems > 1;

my @slices = @jobs.race(:batch(1), :degree(4)).map: -> $i {
    my %values;
    %values<alpha beta> = $i, $i + 1;
    die "wrong slice" unless %values<alpha> == $i && %values<beta> == $i + 1;
    sleep 0.1;
    $*THREAD.id
};
die "hash slice serialized the map" unless @slices.elems == 4 && @slices.unique.elems > 1;

say 'PASS';
