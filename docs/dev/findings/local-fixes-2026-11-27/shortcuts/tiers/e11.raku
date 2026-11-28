class A { method Str { "S" }; method Numeric { 3 }; method Real { 3 }; method Bridge { 3e0 }; method Int { 3 } }
my $o = A.new; my $p = A.new;
say $o eq "S"; say $o ne "S"; say $o lt "T"; say "S" eq $o; say $o leg "S"; say $o cmp $p;
say $o == 3; say $o != 3; say $o < 4; say $o <=> 3; say $o + 1; say $o * 2; say $o ~ "x"; say $o x 2; say $o % 2; say $o div 2; say $o ** 2;
say $o min 1; say $o max 5; say -$o; say +$o; say ~$o; say ?$o; say !$o; say $o +& 1; say $o %% 3; say $o gcd 6; say $o / 2;
