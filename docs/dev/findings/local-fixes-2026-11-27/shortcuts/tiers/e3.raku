use MONKEY-TYPING;
augment class Int { method foo { "X" }; method abs { 42 } }
my $x = -3;
say 5.foo; say abs($x); say $x.abs; say abs(-3);
