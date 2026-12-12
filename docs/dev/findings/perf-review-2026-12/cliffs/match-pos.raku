# R2: .match with :pos finds every later match before it keeps one.
my $s = "ab 12 " x 5_000; my $p = 3; my $t = 0;
while $p < $s.chars { $t += $s.match(/\d+/, :pos($p)).to; $p += 6 }
say $t;
