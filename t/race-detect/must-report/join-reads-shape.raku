# race-detect: report
# location: array shape @a
#
# One worker pushes onto an array of strings while another joins it.
# `.join($sep)` of plain strings is answered by a shortcut ahead of the method
# chain. It walked the array without telling the detector, so this race was
# reported for `.join(1)`, which the shortcut declines, and not for
# `.join(",")`.
my @a = "a" xx 4;
await (start { @a.push("b") for ^2_000 }), (start { my $s = @a.join(",") for ^2_000 });
say @a.elems;
