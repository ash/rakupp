sub make-pattern($initial, $final) {
    my $needle = $initial;
    my $pattern = /^ ($needle) $/;
    die 'missed initial value' unless $initial ~~ $pattern;
    $needle = $final;
    die 'missed reassignment' unless $final ~~ /^ $needle $/;
    {
        my $needle = 'shadow';
        die 'wrong shadowed binding' unless 'shadow' ~~ /^ $needle $/;
    }
    return $pattern;
}

my $first = make-pattern('a', 'x.y');
my $second = make-pattern('b', 'z');
my $match = 'x.y'.match($first);
die 'lost the final capture' unless $match[0].Str eq 'x.y';
die 'lost the second activation' unless 'z' ~~ $second;
die 'mixed two activations' if 'z' ~~ $first;
die 'used stale value or regex punctuation' if 'a' ~~ $first || 'xey' ~~ $first;
die 'grep lost the captured cell' unless <xey z x.y>.grep($first).head eq 'x.y';
say 'PASS';
