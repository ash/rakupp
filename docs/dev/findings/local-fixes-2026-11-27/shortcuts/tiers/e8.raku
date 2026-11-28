sub k($p) { $p.key }
sub v($p) { $p.value }
sub i($x) { $x.Int }
sub e($a) { $a.elems }
sub d($x) { $x.defined }
sub a($x) { abs($x) }
sub c($o) { "a" ~ $o }
sub lt($o) { $o < 3 }
sub eqs($o) { $o eq "S" }
sub pu($o) { $o.push(1) }
class A { method Str { "S" }; method Numeric { 1 }; method Real { 1 }; method defined { False }; method elems { 77 }; method push($x) { "pushed" }; method key { "K" }; method value { "V" }; method Int { 5 }; method abs { 42 } }
my $o = A.new;
say k($o); say v($o); say i($o); say e($o); say d($o); say a($o); say c($o); say eqs($o); say pu($o);
