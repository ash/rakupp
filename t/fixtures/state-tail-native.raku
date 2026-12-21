# Checked against Rakudo. The interpreter currently retries a failed
# initializer, so the native suite runs this fixture as a binary.
my $calls = 0;
sub initial($number) { ++$calls; $number }
sub remembered($number) {
    state $value = initial($number);
    $value
}
sub remembered-list($number) {
    state @values = initial($number), $number + 1;
    @values
}
sub throwing() {
    ++$calls;
    die 'initializer failed';
}
sub failed() {
    state $value = throwing();
    $value
}
sub recursive($reenter) {
    state $value = $reenter ?? (recursive(False) // 9) !! 8;
    $value
}

die 'scalar ran twice' unless remembered(3) == 3 && remembered(5) == 3;
die 'array ran twice' unless remembered-list(7).join(',') eq '7,8' && remembered-list(9).join(',') eq '7,8';
try failed();
die 'initializer failure lost' unless $!.message eq 'initializer failed';
die 'failed initializer retried' if failed().defined || $calls != 3;
die 'reentry did not read the default' unless recursive(True) == 9 && recursive(False) == 9;
say 'PASS';
