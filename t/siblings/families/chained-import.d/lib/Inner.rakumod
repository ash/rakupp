unit module Inner;
sub inner is export { use Base; tr('i') }
sub outside is export { my $s = 'abc'; $s ~~ tr/a/x/; $s }
