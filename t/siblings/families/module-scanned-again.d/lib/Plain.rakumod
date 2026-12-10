unit module Plain;
sub plain is export { my $s = 'abc'; $s ~~ tr/a/x/; join ' ', $s, 7 div 2, q{a b}, Q[c] }
