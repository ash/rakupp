sub hot() { my $s = 0; my $i = 300; while $i > 0 { $s = $s + 1; $i = $i - 1 }; $s }
say hot();
my &infix:<+> = sub ($a, $b) { 42 };
say hot();
