my $w = <007>; my $i = 0;
while $i < 300 { if $i == 299 { $w = $w + 1 }; $i = $i + 1 }
say $w; say $w.^name;
my $v = <007>; $i = 0;
while $i < 300 { if $i == 299 { $v = 5 }; $i = $i + 1 }
say $v; say $v.^name;
