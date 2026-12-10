# Regression (#320): a routine's name followed by a spaced prefix operator.
# Math::Matrix's t/040-derived.rakutest says
#     ok - $matrix ~~ Math::Matrix.new([[-1,-2],[-3,-4]]), 'negation';
# and `ok` was called with no argument, the rest subtracted from its answer:
# only a sub declared in the same file (and say, put, print, note, dd) took the
# `-` as a prefix on its argument. A routine wants a term, so what follows its
# name is a prefix, whichever routine it is: one of the setting, one of Test's,
# one a `&name` holds. A TERM named like a routine still takes the infix.
# The neighbours (a used module's subs among them) are in
# t/siblings/families/routine-then-spaced-prefix.txt.
# Contract: exit 0 + last line PASS.
my @fail;
my $v = 5;

# the reported shape: Test's routines, with an object that negates and matches
{
    use Test;
    my class M {
        has $.v;
        method ACCEPTS(M:D: $o) { $o.v == $!v }
    }
    multi prefix:<->(M $m) { M.new(v => -$m.v) }
    my $m = M.new(v => 3);
    # (the three lines of TAP are printed; what the routines answer is judged)
    my @ok = (ok - $m ~~ M.new(v => -3), 'negation'), (is - $v, -5, 'is'), (nok - 0, 'nok');
    @fail.push("reported: @ok[]") unless @ok eqv [True, True, True];
}

# the setting's routines
@fail.push('abs-minus')   unless (abs - $v) == 5;
@fail.push('sqrt-plus')   unless (sqrt + '16') == 4;
@fail.push('so-question') unless (so ? 5) === True;
@fail.push('not-minus')   unless (not - $v) === False;
@fail.push('elems')       unless (elems - (1, 2, 3)) == 1;
@fail.push('max')         unless (max - 1, 2) == 2;
@fail.push('in-expr')     unless (10 * abs - $v) == 50;
@fail.push('nested')      unless (abs - abs - $v) == 5;
@fail.push('tight')       unless abs(-$v) - 1 == 4;

# a routine a `&name` holds, and one declared further down
my &f = { $_ * 2 };
@fail.push('code-variable')  unless (f - 3) == -6;
sub takes(&cb) { cb - 3 }
@fail.push('code-parameter') unless takes({ $_ * 2 }) == -6;
@fail.push('declared-later') unless (later - $v) eq 'later(-5)';
sub later($x) { "later($x)" }

# terms take the infix: the setting's, and a routine's name declared as one
@fail.push('pi')   unless (pi - 3) < 1;
@fail.push('rand') unless (rand - 5) < 0;
@fail.push('now')  unless (now - now) < 1;
@fail.push('time') unless time - time == 0;
{
    my constant max = 5;
    @fail.push('own-constant') unless max - 1 == 4;
    my enum S <ok fail first>;
    @fail.push('own-enum') unless first - 1 == 1;
    my \abs = 7;
    @fail.push('own-sigilless') unless abs - 1 == 6;
    my sub term:<elems> { 3 }
    @fail.push('own-term') unless elems - 1 == 2;
}

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
