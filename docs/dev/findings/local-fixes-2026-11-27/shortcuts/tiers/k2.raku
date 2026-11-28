use MONKEY-TYPING; augment class Int { method Str { "X" } }
my $s = ""; for 1..3 { $s ~= $_ }; say $s;
my $t = ""; for 1..3 { $t = $t ~ $_.Str }; say $t;
my $u = ""; my $i = 0; while $i < 300 { $u = "a" ~ $i; $i = $i + 1 }; say $u;
