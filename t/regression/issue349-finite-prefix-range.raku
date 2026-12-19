# A saturated machine field does not make an exact Int endpoint infinite.
for 2**62, 2**63 - 1, 2**63, 2**64 -> $bound {
    my $range = ^$bound;
    die "lost the upper bound: {$range.raku}" unless $range.max == $bound;
    die "wrong range notation: {$range.raku}" unless $range.raku eq "^$bound" && $range.gist eq "^$bound";
    die "finite range marked infinite" if $range.infinite || $range.is-lazy;
    die "wrong range size" unless $range.elems == $bound;
    my $sample = $range.rand;
    die "sample outside range" unless 0 <= $sample < $bound;
}

my $infinite = ^Inf;
die "infinite range changed" unless $infinite.raku eq '0..^Inf' && $infinite.infinite && $infinite.is-lazy;
die "rand accepted infinity" if (try $infinite.rand).defined;

say 'PASS';
