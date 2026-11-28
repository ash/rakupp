class A { method Str { "custom" }; method Numeric { 7 }; method Bool { False }; method Int { 9 } }
my $o = A.new; my ($s, $n, $m, $b, $c, $t, $i) = "", 0, 0, True, True, 0, 0;
while $i < 300 { $s = ~$o; $n = +$o; $m = -$o; $b = !$o; $c = ?$o; $t = $o + 1; $i = $i + 1 }
say $s; say $n; say $m; say $b; say $c; say $t;
