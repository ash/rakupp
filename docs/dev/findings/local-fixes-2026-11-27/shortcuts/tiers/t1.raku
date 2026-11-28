my $x = -5; my @a = 1,2,3; my %h = a => 1; my $p = (k => 7);
my $s = "abc";
say $x.abs; say abs($x); say $x.sign; say $p.key; say $p.value; say @a.elems; say $x.defined;
say $x + 1; say $x < 3; say $s eq "abc"; say $s ~ "d"; say floor(2.5); say $x.Int;
@a.push(4); say @a.elems; say $s.chars; say elems(@a); say $x == 3;
sub f($n) { $n * 2 }
say f(3);
