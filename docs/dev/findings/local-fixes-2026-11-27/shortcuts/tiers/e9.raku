sub k($p) { $p.key }
sub i($x) { $x.Int }
sub a($x) { abs($x) }
sub s($x) { sign($x) }
sub fl($x) { floor($x) }
sub c($o) { "a" ~ $o }
sub ad($o) { $o + 1 }
my $p = (a => 1) but role { method key { "K" } };
my $x = -5 but role { method Int { 42 }; method abs { 43 }; method sign { 44 }; method floor { 45 }; method Str { "S" }; method Numeric { 100 } };
say k($p); say i($x); say a($x); say s($x); say fl($x); say c($x); say ad($x);
