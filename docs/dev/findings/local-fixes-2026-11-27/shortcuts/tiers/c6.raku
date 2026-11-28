class MyArr is Array { method elems { 42 } }
my @a is MyArr = 1,2,3; my $n = 0; my $i = 0;
while $i < 300 { $n = @a.elems; $i = $i + 1 }
say $n;
my @b = 1,2,3; @b does role { method elems { 99 } };
$i = 0; while $i < 300 { $n = @b.elems; $i = $i + 1 }
say $n;
