# Issue #298: `blob64.new(^10).subbuf(0, 3)` was three BYTES, `Blob[uint64]:0x<00 00 00>`.
# The class: a sized Blob (blob16/32/64, Blob[int32], utf16) is Positional over
# its ELEMENTS, and every Blob method counted bytes — subbuf, subbuf-rw (read and
# write), splice, reallocate and reverse. Any's list methods (max, sum, join,
# head(n)…) answered the Blob itself or its byte string, and `.head(n)` and
# `.tail(n)` ignored n on every Blob. Siblings: t/siblings/families/blob-elements.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

check blob64.new(^10).subbuf(0, 3).list, (0, 1, 2), 'the issue: subbuf of a blob64 counts elements';
my $b = blob16.new(1, 2, 300, 4);
check $b.subbuf(1, 2).list, (2, 300), 'subbuf(from, len)';
check $b.subbuf(*-2).list, (300, 4), 'subbuf(*-2)';
check $b.subbuf(1..2).list, (2, 300), 'subbuf(Range)';
check $b.subbuf(1).^name, 'Blob[uint16]', 'a Blob subbuf keeps its element type';
check (try blob32.new(1, 2, 3).subbuf(4)).defined, False, 'a start past .elems is out of range';
check $b.reverse.list, (4, 300, 2, 1), 'reverse moves whole elements';
check $b.reverse.^name, 'Blob[uint16]', 'reverse answers a Blob of the same type';

my $w = buf16.new(1, 2, 300);
check $w.subbuf-rw(1, 2).list, (2, 300), 'subbuf-rw reads elements';
$w.subbuf-rw(1, 1) = buf16.new(9, 9);
check $w.list, (1, 9, 9, 300), 'subbuf-rw writes elements';
my $s = buf16.new(1, 2, 300, 4);
check $s.splice(1, 2).list, (2, 300), 'splice removes elements';
$s.splice(1, 0, buf16.new(7, 8));
check $s.list, (1, 7, 8, 4), 'splice inserts elements';
my $r = buf16.new(1, 2, 3); $r.reallocate(5);
check $r.list, (1, 2, 3, 0, 0), 'reallocate grows by elements';

my $l = blob16.new(3, 1, 300);
check $l.max, 300, 'max reads elements';
check $l.minmax, 1..300, 'minmax';
check $l.sum, 304, 'sum';
check $l.join(","), '3,1,300', 'join';
check $l.head(2).List, (3, 1), 'head(n) takes n elements';
check Blob.new(5, 9, 2).tail(2).List, (9, 2), 'tail(n) on a plain Blob too';
check "héllo".encode("utf16").subbuf(1, 2).decode("utf16"), 'él', 'a utf16 subbuf decodes';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
