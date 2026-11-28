use MONKEY-TYPING;
augment class Str { method chars { 42 } }
augment class Array { method elems { 43 } }
my $s = "abc"; my @a = 1,2,3; my ($c, $e, $i) = 0, 0, 0;
while $i < 300 { $c = $s.chars; $e = @a.elems; $i = $i + 1 }
say $c; say $e;
my $d = 0; for 1..300 { $d = $s.chars + @a.elems }; say $d;
