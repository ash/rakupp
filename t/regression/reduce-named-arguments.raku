# Regression (#320): a named argument after a reduce is no operand.
# Math::Matrix's `new-diagonal` writes
#     self.bless( rows => …, determinant => $det, trace => [+] (@diag.flat),
#                 is-zero => False, is-square => True, … );
# and the reduce, a list operator, takes everything after it. Rakudo reads that
# as a call's argument list, where `is-zero => False` is a named argument the
# reduce has no use for; rakupp added the Pair and died "Cannot resolve caller
# Numeric(Pair:D: )". The neighbours are in
# t/siblings/families/reduce-named-arguments.txt.
# Contract: exit 0 + last line PASS.
my @fail;
my @d = 1, 2, 3;

@fail.push('fat-arrow')    unless ([+] 1, 2, a => 5) == 3;
@fail.push('colonpair')    unless ([+] 1, 2, :a) == 3 && ([+] 1, 2, :a(5)) == 3 && ([+] 1, 2, :!a) == 3;
@fail.push('middle')       unless ([~] 'x', :y, 'z') eq 'xz';
@fail.push('only-named')   unless ([+] :a) == 0;
@fail.push('times')        unless ([*] 2, 3, x => 1) == 6;
@fail.push('max')          unless ([max] 2, 3, x => 9) == 3;
@fail.push('comma')        unless ([,] 1, 2, x => 9) eqv (1, 2);
@fail.push('triangle')     unless ([\+] 1, 2, x => 9) eqv (1, 3).Seq;
@fail.push('short-circuit') unless ([&&] 1, 2, :x) == 2 && ([||] 0, 2, :x) == 2;
@fail.push('zip')          unless ([Z+] (1, 2), (3, 4), x => 0) eqv (4, 6).Seq;
@fail.push('slipped-hash') unless ([+] 1, 2, |%(a => 5)) == 3;

# the reported shape: the reduce inside a call's named arguments
sub f(*%h) { %h }
my %got = f(x => 1, trace => [+] (@d.flat), z => False, w => True);
@fail.push('in-a-call')    unless %got.keys.sort eqv <trace x>.Seq && %got<trace> == 3;

# the named argument's value is still evaluated
my $n = 0;
my $sum = [+] 1, 2, a => $n++;
@fail.push('evaluated')    unless $sum == 3 && $n == 1;

# a Pair that a call takes positionally is an operand, as before
@fail.push('quoted-key')   unless ([,] 1, 'a' => 5) eqv (1, 'a' => 5);
@fail.push('parenthesised') unless ([,] 1, (a => 5)) eqv (1, a => 5);
my $p = a => 5;
@fail.push('in-a-variable') unless ([,] 1, $p) eqv (1, a => 5);

# and nothing changes without one
@fail.push('plain')        unless ([+] @d) == 6 && ([+] @d, @d) == 6 && ([+] 1, 2, 3) == 6;

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
