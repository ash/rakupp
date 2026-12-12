# Word frequencies: a text of 400k words is lower-cased, split into words,
# counted in a hash, and the top of the table printed. Strings, a regex-free
# split, hash increments, a sort by value.
my @vocab = <the fog comes on little cat feet it sits looking over harbour and city
             silent haunches then moves grey soft everywhere looks of is gone>;
my @parts;
for ^40_000 -> $i {
    @parts.push: (^10).map({ @vocab[($i * 31 + $_ * 17) % @vocab.elems] }).join(' ').tc ~ '.';
}
my $text = @parts.join("\n");

my %count;
for $text.lines -> $line {
    for $line.lc.words -> $w {
        my $word = $w.subst('.', '');
        %count{$word}++;
    }
}
my $total = %count.values.sum;
say "words $total unique {%count.elems}";
for %count.sort({ $^b.value <=> $^a.value || $^a.key cmp $^b.key }).head(8) -> $p {
    say sprintf('%-10s %6d %5.2f%%', $p.key, $p.value, 100 * $p.value / $total);
}
