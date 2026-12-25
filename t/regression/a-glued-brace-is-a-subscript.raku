# `get-t{$k}` subscripts what the routine answers, wherever it is declared; and
# what does Callable, a Format or an object, binds to a `&` parameter.

use v6.e.PREVIEW;
my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

class T {
    subset S of Str where { get-t{$_}:exists };
    method e($k) { get-t{$k}:exists }
    sub get-t(--> Hash) { { a => 1 } }
    method s($x) { $x ~~ S }
}
check T.e('a') ~ T.e('b') ~ T.s('a') ~ T.s('b'), 'TrueFalseTrueFalse', 'declared further down';
class Twice does Callable { method CALL-ME($x) { $x * 2 } }
sub call(&x) { x(16) }
check call(Twice.new), 32, 'an object that does Callable';
check call(Format.new('%x')), '10', 'a Format';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
