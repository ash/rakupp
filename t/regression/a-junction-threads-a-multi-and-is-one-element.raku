# `f(1|2)` beside `multi f(@n)` and `multi f(Int $n)` died, and `*@a`, `flat` and
# `(1, 2|3).flat` took a junction apart. It is one value: a call threads over it,
# each part picking its candidate, and a list holds it as one element.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
multi a(@n) { 'arr' }
multi a(Int $n) { "int$n" }
multi a(Str $s) { "str$s" }
my $j = 1|2;
check 'beside an array', a($j).raku, 'any("int1", "int2")';
check 'its own candidate', a((1, 'x', [1,]).all).raku, 'all("int1", "strx", "arr")';
multi one(Int $n) { $n * 10 }
check 'a lone candidate', one($j).raku, 'any(10, 20)';
check 'in a map', so((1..5).all.map({ one($_) == $_ * 10 })), True;
sub slurpy(*@a) { @a.elems }
check 'a slurpy', slurpy(1|2, 3), 2;
sub lone(+@a) { @a.elems }
check 'a lone one', lone(1|2), 1;
sub implicit { @_.elems }
check 'the implicit one', implicit(1|2), 1;
check 'flat', flat(1|2, 3).elems, 2;
check '.flat', (1, (2, 3|4)).flat.raku, '(1, 2, any(3, 4)).Seq';
my @v = 1|2;
check 'an array', @v.raku, '[any(1, 2)]';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
