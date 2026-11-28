use MONKEY-TYPING; my $n = 0; my $k = 0;
augment class Int { method abs { $n }; method sign { $k = $k + 1000; 1 } }
my $t = 0; my $i = 0; my $u = 0;
while $i < 300 { $n = $i; $t = (-1).abs; $k = $k + 1; $u = 5.sign; $i = $i + 1 }
say $t; say $k;
