sub capture($line, &pattern) {
    my $m = $line.match(&pattern);
    $m.defined ?? $m[0].Str !! 'no match'
}

sub headers() {
    my regex data-header { ^ 'outer:' (\w+) $ }
    die 'outer match' unless capture('outer:first', &data-header) eq 'first';
    {
        my regex data-header { ^ 'inner:' (\w+) $ }
        die 'inner match' unless capture('inner:second', &data-header) eq 'second';
        die 'inner used outer scope' unless capture('outer:first', &data-header) eq 'no match';
    }
    die 'outer scope lost' unless capture('outer:third', &data-header) eq 'third';
    &data-header
}

my &returned = headers();
die 'wrong callable type' unless &returned.^name eq 'Regex';
die 'escaped callable lost scope' unless capture('outer:fourth', &returned) eq 'fourth';
sub fresh() { my regex local { 'q' }; &local }
die 'callable reused across activations' if fresh() === fresh();
say 'PASS';
