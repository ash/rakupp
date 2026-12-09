unit module CopyBackLib;
# Compiled natively under --exe; the callers below stay interpreted (CATCH).
sub ident($b) { return $b }
sub ident-last($b) { $b }
sub poke($b) { $b[0] = 7; 1 }
sub grow($b) { $b.append(9); $b }
sub via-ident() is export {
    my $x = Buf.new(1, 2, 3); my $r;
    try { $r = ident($x); CATCH { default { } } }
    say $x; say $r; $x = Buf.new(4); say $x;
}
sub via-ident-last() is export {
    my $x = Buf.new(1, 2); my $r;
    try { $r = ident-last($x); CATCH { default { } } }
    say $x; $x = Buf.new(5); say $x;
}
sub via-poke() is export {
    my $x = Buf.new(1, 2); try { poke($x); CATCH { default { } } }
    say $x; $x = Buf.new(6); say $x;
}
sub via-grow() is export {
    my $x = Buf.new(1); my $r;
    try { $r = grow($x); CATCH { default { } } }
    say $x; say $r; $x = Buf.new(8); say $x;
}
