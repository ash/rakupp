# A Regex value keeps the read-only scalar from its own loop iteration.
# Also check that a dot interpolates literally and that the capture survives.
my @lines = '# fit if x', '# plot if y', '# fitX if z', '# fit. if w';
my @patterns;
for ('fit', 'x'), ('plot', 'y'), ('fit.', 'w') -> ($keyword, $expected) {
    my $pattern = /^ \s* '#' \s* $keyword \s+ if \s+ (\w+) $/;
    my @hits = @lines.grep($pattern);
    die 'wrong match count' unless @hits.elems == 1;
    my $match = @hits[0].match($pattern);
    die 'wrong capture' unless $match[0].Str eq $expected;
    @patterns.push($pattern);
}
die 'lost first loop binding' unless '# fit if x' ~~ @patterns[0];
die 'reused last loop binding' if '# fit. if w' ~~ @patterns[0];
die 'interpolated dot as regex syntax' if '# fitX if z' ~~ @patterns[2];
die 'grep lost the captured scope' unless @lines.grep(@patterns[1]).head eq '# plot if y';
say 'PASS';
