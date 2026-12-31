# Regression: a Failure threw again at every use. In Rakudo the use that throws
# marks it handled, and a handled one is NaN to arithmetic, `(HANDLED) …` to text
# (src/InterpreterOperators.cpp failureDetonate, 2026-12-30):
#
#     my $f = +"x";
#     try { $f + 1 };
#     say $f.handled;          # was False
#     say $f + 1;              # was: died again; NaN
#
# A compiled `$f // 1`, `with $f` and `without $f` did not mark it at all, where
# interpreted ones did.
#
# Expectations checked against Rakudo 2026.12. The siblings are in
# t/siblings/families/a-failure-throws-once.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
sub f { fail 'boo' }
sub after(&c) {
    my $f = f();
    my $how = 'quiet';
    { my $x = c($f); CATCH { default { $how = 'died' } } };
    my $r = "$how $f.handled()";
    $f.so;                                     # (nothing left to go off)
    $r
}

ck after({ $_ + 1 }),       'died True', 'an operator';
ck after({ ~$_ }),          'died True', 'a prefix';
ck after({ "a$_" }),        'died True', 'interpolation';
ck after({ .Str }),         'died True', '.Str';
ck after({ .Int }),         'died True', '.Int';
ck after({ .gist }),        'died True', '.gist';
ck after({ .no-such }),     'died True', 'a method it has not';
ck after({ .throw }),       'died True', '.throw';
ck after({ .sink }),        'died True', '.sink';
ck after({ (1, $_).max }),  'died True', '.max of a list with it';
ck after({ $_ // 1 }),      'quiet True', '// marks it';
ck after({ with $_ { 1 } }),    'quiet True', 'with marks it';
ck after({ without $_ { 1 } }), 'quiet True', 'without marks it';
ck after({ $_ ~~ Failure }),    'quiet False', 'a type match does not';
ck after({ $_ === 1 }),         'quiet False', '=== does not';

my $f = f();
try { $f + 1 };
ck $f + 1, NaN, 'the second use is NaN';
ck $f.Num, NaN, '.Num is NaN';
ck $f.gist.lines[0], '(HANDLED) boo', '.gist says so';
ck (~$f).lines[0], '(HANDLED) boo', 'and so does its text';
sink $f; $f.sink;
ck 'here', 'here', 'sinking it does nothing';
ck (try { $f.throw; 1 }).defined, False, '.throw still throws';
$f.handled = False;
ck (try { $f + 1; 1 }).defined, False, 'and it can be armed again';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
