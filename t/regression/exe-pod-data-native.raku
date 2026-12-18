=begin pod :numbered

A B<bold> paragraph.

=end pod

my $doc = $=pod[0];
say $doc.name;
say $doc.contents[0].contents[1].type;
say $doc.config<numbered>;
say 'PASS' if $=pod.elems == 1
    && $doc.name eq 'pod'
    && $doc.contents[0].contents[1].type eq 'B'
    && $doc.config<numbered>;
