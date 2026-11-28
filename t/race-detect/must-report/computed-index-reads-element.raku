# race-detect: report
# location: array element @a[0]
#
# One worker stores into an element while another reads it through a computed
# subscript. `@a[$i]` and `@a[$i + 0]` take different lanes in evalIndex, and
# only the first reported its read.
my @a = 0 xx 4;
my $i = 0;
await (start { @a[0] = $_ for ^2_000 }), (start { my $v = @a[$i + 0] for ^2_000 });
say @a[0] ~~ Int;
