sub f($x is copy) { $x += 1; $x }
sub g($x is copy) { my $i = 0; while $i < 3 { $x = $x + 1; $i = $i + 1 }; $x }
sub h($x is copy) { $x = 5; $x }
say f(<007>); say f(<007>).^name; say g(<007>); say g(<007>).^name; say h(<007>); say h(<007>).^name;
my @a = <007 008>; my $t = @a[0]; $t = 1; say $t; say $t.^name;
my %h = a => <007>; my $u = %h<a>; my $j = 0; while $j < 3 { $u = $u * 2; $j = $j + 1 }; say $u; say $u.^name;
