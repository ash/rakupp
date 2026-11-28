class A { method Str { "S" }; method Numeric { 3 }; method Real { 3 }; method Bridge { 3e0 }; method Int { 3 } }
my $o = A.new; my $p = A.new; my $i = 0;
my ($a,$b,$c,$d,$e,$f,$g,$h,$j,$k,$l,$m,$n,$q,$r,$s,$t,$u);
while $i < 300 {
  $a = $o eq "S"; $b = $o ne "S"; $c = $o lt "T"; $d = "S" eq $o; $e = $o leg "S"; $f = $o cmp $p;
  $g = $o == 3; $h = $o < 4; $j = $o <=> 3; $k = $o + 1; $l = $o ~ "x"; $m = $o x 2; $n = $o min 1; $q = $o max 5;
  $r = $o %% 3; $s = "$o"; $t = $o eq $p; $u = ($o eq "S") ?? 1 !! 2;
  $i = $i + 1 }
say ($a,$b,$c,$d,$e,$f,$g,$h,$j,$k,$l,$m,$n,$q,$r,$s,$t,$u).join("|").subst(/'<'\d+'>'/, '<addr>', :g);
my $z = 0; $i = 0; while $i < 300 { if $o eq "S" { $z = $z + 1 }; $i = $i + 1 }; say $z;
