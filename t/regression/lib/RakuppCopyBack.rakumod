unit module RakuppCopyBack;
# Under --exe the first two compile natively; the caller keeps a CATCH, so it
# stays interpreted (the split issue #313 reported).
sub hand-back($b) { return $b }
sub grow($b) { $b.append(9); $b }
sub interpreted-caller() is export {
    my $x = Buf.new(1, 2, 3);
    my $r;
    try { $r = hand-back($x); CATCH { default { } } }
    my @seen = $x.list.join(','), $r.list.join(',');
    $x = Buf.new(4);
    @seen.push: $x.list.join(',');
    my $y = Buf.new(1);
    try { grow($y); CATCH { default { } } }
    @seen.push: $y.list.join(',');
    $y = Buf.new(5);
    @seen.push: $y.list.join(',');
    @seen
}
