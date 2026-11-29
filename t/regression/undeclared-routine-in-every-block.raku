# Regression (GENERALISE-PLAN phase 4, "the routine is declared"): a call to a
# routine nothing declares is refused when the unit is compiled, wherever the
# call stands. The check walked "plain statements only" and stood down for a
# unit with a declaration, a loop or an `if` in it, so
#
#     if 0 { nope() }
#     sub f { nope() }
#
# ran and said nothing, and `say 1; sub f {}; nope()` printed 1 before dying.
#
# Runs clean under Rakudo too. The family t/siblings/families/
# undeclared-routine-anywhere.txt holds the full table.
use MONKEY-SEE-NO-EVAL;

my $fails = 0;
sub refused($code) { try EVAL $code; $! ?? $!.^name.split('+')[0] !! 'ok' }
sub check($code, $want) {
    my $got = refused($code);
    if $got ne $want { say "FAIL: $code: got $got, want $want"; $fails++ }
    else { say "ok - $code" }
}

# ---- refused though the call would never run
check $_, 'X::Undeclared::Symbols' for
    'if 0 { nope() }', 'if 1 { } else { nope 1 }', 'unless 1 { nope }', 'while 0 { nope() }',
    'for () { nope() }', 'given 1 { when 2 { nope() } }', 'sub f { nope() }', 'my sub f { nope 1 }',
    'multi f(Int $x) { nope() }', 'my class C { method m { nope() } }', 'my role R { method m { nope() } }',
    'sub f { sub g { nope() } }', 'my &b = -> { nope() }', 'my $s = sub { nope() }',
    'sub f($x = nope()) { }', 'my $v = 1 ?? 2 !! nope()', 'my $v = 1 || nope()',
    'my $s = "a{ nope() }b" if 0', 'my @a; my $v = @a[nope()] if 0', 'use Test; if 0 { nope() }',
    'if 0 { my $r = &nope }', 'my class C { has $.a = nope() }', 'sub f { return nope() }',
    'if 0 { nope(); nada() }', 'if 0 { sayy 1 }',
    # declared, but not where the call can see it
    'sub f { my sub nope(|) { } }; if 0 { nope() }', '{ my sub nope(|) { } }; if 0 { nope() }',
    'my class C { method nope { } }; if 0 { nope() }', 'my $nope = 1; if 0 { nope() }';

# ---- a name something declares is fine, however it was declared
check $_, 'ok' for
    'sub nope(|) { }; if 0 { nope() }', 'if 0 { nope() }; sub nope(|) { }', 'my sub nope(|) { }; if 0 { nope() }',
    'multi nope(Int $x) { }; if 0 { nope(1) }', 'my &nope = { 1 }; if 0 { nope() }',
    'sub f(&nope) { nope() }', 'my &b = -> &nope { nope() }', 'for () -> &nope { nope() }',
    'my constant nope = 5; if 0 { my $v = nope }', 'my \nope = 5; if 0 { my $v = nope }',
    'my enum E <nope yep>; if 0 { my $v = nope }', 'sub term:<nope> { 1 }; if 0 { my $v = nope }',
    'my class nope { }; if 0 { my $v = nope.new }', 'sub f { sub nope(|) { }; nope() }',
    'sub nope($n) { nope($n - 1) if $n }', 'sub a($n) { b($n) if 0 }; sub b($n) { a($n) if 0 }',
    'my class C { sub nope(|) { }; method m { nope() } }', 'my class C { sub inner { 1 }; has $.a = inner() }',
    'my regex nope { a }; if 0 { my $r = &nope }', 'my role R[&how] { method m { how(1) } }',
    'for () -> ($a, \b) { my $v = b }', 'outer: for () { next outer }', 'my &up = sub k($c) { $c }; if 0 { k(1) }',
    'if 0 { say 1; put 2; my $v = elems (1, 2); my $t = now; my $p = pi }',
    'use Test; if 0 { ok 1; is 1, 1; done-testing }', 'if 0 { my $v = int; my @a := array[int].new }';

# ---- and nothing of the program runs first
{
    my $p = run $*EXECUTABLE, '-e', 'say "ran"; sub f { }; if 0 { nope() }', :out, :err;
    my ($out, $err) = $p.out.slurp(:close), $p.err.slurp(:close);
    if $out eq '' && $err.contains('Undeclared routine') && $err.contains('nope') && $p.exitcode != 0 { say 'ok - refused before the first statement' }
    else { $fails++; say "FAIL: refused before the first statement: out={$out.raku} exit={$p.exitcode} err={$err.raku}" }
    my $c = run $*EXECUTABLE, '-c', '-e', 'sub f { nope() }', :out, :err;
    my $cerr = $c.err.slurp(:close) ~ $c.out.slurp(:close);
    if $cerr.contains('Undeclared routine') && !$cerr.contains('Syntax OK') { say 'ok - and by -c' }
    else { $fails++; say "FAIL: -c: {$cerr.raku}" }
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
