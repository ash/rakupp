sub definite(Int:D $n) { "defined $n" }
sub indefinite(Int:U $n) { "undefined " ~ $n.^name }
sub required-default(Int:D $n = 7, Int:D :$attempts = 32) { "$n $attempts" }
sub named-definite(Int:D :$n) { "named $n" }
sub optional-definite(Int:D $n?) { 'unexpected' }
sub path-default(IO::Path:D $path = $*CWD) { $path.^name }

sub check(&call, $expected) {
    my $value = try call();
    return if $expected eq 'type check' && $! ~~ X::TypeCheck;
    my $actual = $! ?? $!.^name !! $value;
    die "got $actual, expected $expected" unless $actual eq $expected;
}

check { definite(4) }, 'defined 4';
check { definite(Int) }, 'X::Parameter::InvalidConcreteness';
check { definite('4') }, 'type check';
check { indefinite(Int) }, 'undefined Int';
check { indefinite(4) }, 'X::Parameter::InvalidConcreteness';
check { optional-definite() }, 'X::Parameter::InvalidConcreteness';
check { named-definite() }, 'X::Parameter::InvalidConcreteness';
check { named-definite(n => 9) }, 'named 9';
check { required-default() }, '7 32';
check { required-default(2, attempts => 9) }, '2 9';
check { path-default() }, 'IO::Path';
check { path-default(IO::Path) }, 'X::Parameter::InvalidConcreteness';
say 'PASS';
