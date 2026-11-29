# Regression (GENERALISE-PLAN phase 4, "a term or an operator"): three
# questions the parser answered from lists.
#
#   · An adverb after a term no operator made modifies nothing: Rakudo's
#     "You can't adverb 42". Three lists of literal kinds asked, so `"a":foo`,
#     `<a b> :foo`, `$x :foo` and `(1, 2):foo` were another error or none.
#   · A type's name is a term: `Int 5`, `Int $x` and `Int :foo` were read as
#     the coercion `Int(…)` and ran.
#   · A word infix where a term belongs is a name: `say eq 3` was a
#     comparison, `cmp(1, 2)` ran, and a term declared `and` was refused
#     after a comma.
#
# Runs clean under Rakudo too. The families t/siblings/families/
# adverb-on-a-term.txt, type-name-is-a-term.txt and
# word-infix-in-term-position.txt hold the full tables.
use MONKEY-SEE-NO-EVAL;

my $fails = 0;
sub refused($code) { try EVAL $code; $! ?? $!.^name.split('+')[0] !! 'ok' }
sub check($code, $want) {
    my $got = refused($code);
    if $got ne $want { say "FAIL: $code: got $got, want $want"; $fails++ }
    else { say "ok - $code" }
}

# ---- an adverb needs an operator
check $_, 'X::Syntax::Adverb' for
    '42:foo', '42 :foo', '42:!foo', '1.5:foo(1)', '"abc":foo', "'abc' :foo", '<a b>:foo', 'True :foo',
    '(1, 2):foo', '[1, 2] :foo', 'my $x = 1; $x :foo', 'my @a; @a :foo', 'v1.2:foo', '* :foo',
    '(3 :foo)', 'my $v = 1; 42:$v', 'Int :foo', 'my class C { }; C :foo';
check '42:foo:bar', 'X::Comp::Group';
check 'Int:foo', 'X::InvalidTypeSmiley';
check '1 ?? 3 :foo !! 2', 'X::Syntax::ConditionalOperator::PrecedenceTooLoose';
check $_, 'ok' for
    'my %h = a => 1; %h<a>:exists', 'my @a = 1, 2; @a[0]:exists', 'sub f(|) { 1 }; f():foo',
    'sub f(|) { 1 }; my $v = 1; f():$v', 'sub f(|) { 1 }; f(1) :foo', 'my $s = 3; $s.abs:foo',
    'my @l = :a :b :c', 'sub f(|) { 1 }; f(:a:b)', 'my $t = Int:D';

# ---- a type's name is a term
check $_, 'X::Syntax::Confused' for
    'Int 5', 'Str "a"', 'my $s = 3; Int $s', 'my class C { }; C 5', 'my enum E <ea eb>; E 1', 'Int 1, 2';
check $_, 'ok' for
    'my $v = Int(5)', 'my $v = quietly Int ~ "x"', 'my $v = quietly Int ~"x"', 'my @l = Int, 5', 'my $v = Int.new',
    'my $v = Int eqv Int', 'sub Foo(|) { 1 }; my $v = Foo 5', 'sub foo(|) { 1 }; my $v = foo 5';
check 'my class C { }; C .= new', 'X::Assignment::RO';

# ---- a word infix where a term belongs is a name
check $_, 'X::Undeclared::Symbols' for
    'my @a = 1, 2, and 3', 'my @a = 1, x 3', 'my $v = 1 + eq 3', 'say eq 3', 'say and 3',
    'sub f(|) { }; f and 3', 'sub f(|) { }; f div 3', 'cmp(1, 2)', 'my $v = leg 1, 2', 'before';
check $_, 'ok' for
    'my $v = 3 cmp 4', 'my $v = 3 and 4', 'my $v = min 1, 2', 'my @a = 1, max 2, 3',
    'my \and = 5; my @a = 1, and', 'my \x = 5; my $v = x', 'sub div($a) { $a }; my @a = 1, div 3',
    'sub x($a) { $a }; my $v = x 3', 'my %h = and => 1', 'my class C { method eq { 1 } }; C.eq';

# ---- every pseudo-package answers :exists
{
    my $*B = 1;
    sub g { DYNAMIC::<$*B>:exists }
    sub h { DYNAMIC::<$*NOPE>:exists }
    sub k { DYNAMIC::<$*NOPE>:!exists }
    if g() === True && h() === False && k() === True { say 'ok - DYNAMIC::<…>:exists' }
    else { $fails++; say "FAIL: DYNAMIC::<…>:exists: {g().raku} {h().raku} {k().raku}" }
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
