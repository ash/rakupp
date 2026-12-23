say 'mainline';
INIT { say 'init before value' }
my $value = INIT { say 'init value'; 43 };
INIT { say 'init after value' }
say $value;
say 'PASS' if $value == 43;
