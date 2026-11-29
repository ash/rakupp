# Writes the undeclared-routine-anywhere family: a call to a routine nothing
# declares is refused when the unit is COMPILED, wherever the call stands, in
# code that would never run as in code that would. And a name something does
# declare is fine, however it was declared.
#
#   rakupp t/siblings/gen/undeclared-routine.raku    # rewrites ../families/undeclared-routine-anywhere.txt
#
# After changing it, regenerate the references:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo undeclared-routine-anywhere
#
# The `in-…` probes are places: their lines are the call written four ways,
#   nope()   nope 1   nope   &nope
# The `declared-…` and `not-declared-…` probes are one line each. Every line
# is the class of the exception compiling and running the code raises, or
# `ok`. No probe would reach the call if it ran.

my @forms = 'nope()', 'nope 1', 'nope', '&nope';
my @places =
    'in-a-later-statement'    => 'my $v = 1; exit if 0; return-early(); sub return-early { }; if 0 { P }',
    'in-an-if-block'          => 'if 0 { P }',
    'in-an-else-block'        => 'if 1 { } else { P }',
    'in-an-elsif-condition'   => 'if 1 { } elsif (P) { }',
    'in-an-unless-block'      => 'unless 1 { P }',
    'in-a-with-block'         => 'with Nil { P }',
    'in-a-while-body'         => 'while 0 { P }',
    'in-an-until-body'        => 'until 1 { P }',
    'in-a-loop-body'          => 'loop (my $i = 0; $i < 0; $i++) { P }',
    'in-a-repeat-body'        => 'if 0 { repeat { P } while 0 }',
    'in-a-for-body'           => 'for () { P }',
    'in-a-for-list'           => 'if 0 { for (P) { } }',
    'in-a-given-block'        => 'if 0 { given 1 { P } }',
    'in-a-when-block'         => 'given 1 { when 2 { P } }',
    'in-a-default-block'      => 'given 1 { when 1 { } default { P } }',
    'in-a-sub-body'           => 'sub f { P }',
    'in-a-my-sub-body'        => 'my sub f { P }',
    'in-a-multi-body'         => 'multi f(Int $x) { P }',
    'in-a-method-body'        => 'my class C { method m { P } }',
    'in-a-submethod-body'     => 'my class C { submethod BUILD { P } }',
    'in-a-role-method'        => 'my role R { method m { P } }',
    'in-a-nested-sub'         => 'sub f { sub g { P } }',
    'in-a-pointy-block'       => 'my &b = -> { P }',
    'in-an-anonymous-sub'     => 'my $s = sub { P }',
    'in-a-block-value'        => 'my $s = { P }',
    'in-a-map-block'          => '().map({ P })',
    'in-a-grep-block'         => '().grep({ P })',
    'in-a-parameter-default'  => 'sub f($x = (P)) { }',
    'in-a-where-clause'       => 'sub f($x where { P }) { }',
    'in-a-ternary-branch'     => 'my $v = 1 ?? 2 !! (P)',
    'in-a-short-circuit'      => 'my $v = 1 || (P)',
    'in-a-try-block'          => 'if 0 { try { P } }',
    'in-a-do-block'           => 'my $v = do { 1 } if 0; if 0 { do { P } }',
    'in-a-gather-block'       => 'my $g = gather { P }',
    'in-a-catch-block'        => 'try { 1; CATCH { default { P } } }',
    'in-a-leave-phaser'       => 'sub f { LEAVE { P } }',
    'in-a-module-block'       => 'my module M { sub g { P } }',
    'in-a-package-block'      => 'my package K { sub g { P } }',
    'in-a-statement-modifier' => 'my $v; $v = (P) if 0',
    'in-a-hash-literal'       => 'my %h = (a => (P)) if 0',
    'in-an-array-literal'     => 'my @a = [1, (P)] if 0',
    'in-an-argument'          => 'sub f(|) { }; f((P)) if 0',
    'in-a-method-argument'    => '1.Str((P)) if 0',
    'in-an-interpolation'     => 'my $s = "a{ P }b" if 0',
    'in-a-subscript'          => 'my @a; my $v = @a[(P)] if 0',
    'after-use-test'          => 'use Test; if 0 { P }',
    'after-a-pragma'          => 'use strict; if 0 { P }',
    'in-a-once-block'         => 'if 0 { once { P } }',
    'in-a-start-block'        => 'if 0 { start { P } }',
    'in-a-return'             => 'sub f { return (P) }',
    'in-a-class-attribute-default' => 'my class C { has $.a = (P) }';
my @single =
    # a name something declares
    'declared-sub-before'           => 'sub nope(|) { }; if 0 { nope() }',
    'declared-sub-after'            => 'if 0 { nope() }; sub nope(|) { }',
    'declared-my-sub'               => 'my sub nope(|) { }; if 0 { nope() }',
    'declared-our-sub'              => 'our sub nope(|) { }; if 0 { nope() }',
    'declared-multi'                => 'multi nope(Int $x) { }; if 0 { nope(1) }',
    'declared-proto'                => 'proto nope(|) {*}; multi nope($x) { }; if 0 { nope(1) }',
    'declared-code-variable'        => 'my &nope = { 1 }; if 0 { nope() }',
    'declared-code-constant'        => 'my constant &nope = { 1 }; if 0 { nope() }',
    'declared-code-parameter'       => 'sub f(&nope) { nope() }',
    'declared-pointy-parameter'     => 'my &b = -> &nope { nope() }',
    'declared-for-parameter'        => 'for () -> &nope { nope() }',
    'declared-constant'             => 'my constant nope = 5; if 0 { my $v = nope }',
    'declared-sigilless'            => 'my \nope = 5; if 0 { my $v = nope }',
    'declared-sigilless-parameter'  => 'sub f(\nope) { my $v = nope }',
    'declared-enum-value'           => 'my enum E <nope yep>; if 0 { my $v = nope }',
    'declared-term'                 => 'sub term:<nope> { 1 }; if 0 { my $v = nope }',
    'declared-class'                => 'my class nope { }; if 0 { my $v = nope.new }',
    'declared-in-an-inner-scope-used-there' => 'sub f { sub nope(|) { }; nope() }',
    'declared-exported-and-imported' => 'my module M { sub nope(|) is export { } }; import M; if 0 { nope() }',
    'declared-recursive'            => 'sub nope($n) { nope($n - 1) if $n }',
    'declared-mutually-recursive'   => 'sub a($n) { b($n) if 0 }; sub b($n) { a($n) if 0 }',
    'declared-in-a-class'           => 'my class C { sub nope(|) { }; method m { nope() } }',
    'declared-method-is-no-sub'     => 'my class C { method nope { }; method m { self.nope } }',
    'declared-core-routine'         => 'if 0 { say 1; put 2; my $v = elems (1, 2) }',
    'declared-core-term'            => 'if 0 { my $v = now; my $w = pi; my $x = rand }',
    'declared-test-routine'         => 'use Test; if 0 { ok 1; is 1, 1; done-testing }',
    'declared-with-a-dash'          => 'sub no-pe(|) { }; if 0 { no-pe() }',
    'declared-operator'             => 'sub infix:<nope>($a, $b) { 1 }; if 0 { my $v = 1 nope 2 }',
    # …and a name nothing does, though something nearby looks like it
    'not-declared-inner-scope-used-outside' => 'sub f { my sub nope(|) { } }; if 0 { nope() }',
    'not-declared-block-scope-used-outside' => '{ my sub nope(|) { } }; if 0 { nope() }',
    'not-declared-method-called-as-sub'     => 'my class C { method nope { } }; if 0 { nope() }',
    'not-declared-by-eval'                  => 'EVAL q[sub nope(|) { }]; if 0 { nope() }',
    'not-declared-variable-of-the-name'     => 'my $nope = 1; if 0 { nope() }',
    'not-declared-other-sigil'              => 'my @nope; if 0 { nope() }',
    'not-declared-two-names'                => 'if 0 { nope(); nada() }',
    'not-declared-misspelled-core'          => 'if 0 { sayy 1 }',
    'not-declared-perl-function'            => 'if 0 { my $v = length "abc" }',
    'not-declared-exported-not-imported'    => 'my module M { sub nope(|) is export { } }; if 0 { nope() }';

my $setup = 'use MONKEY-SEE-NO-EVAL; my class Quiet { method print(|) { }; method flush { } };'
          ~ ' sub r($c) { my $e; { my $*OUT = Quiet.new; my $*ERR = Quiet.new; try EVAL $c; $e = $! };'
          ~ ' say $e ?? $e.^name.split("+")[0] !! "ok" };';
my $out = q:to/HEAD/;
    # A call to a routine nothing declares is refused when the unit is
    # COMPILED, wherever the call stands: in a block that never runs, a sub
    # nobody calls, a method, a default, an interpolation. And a name
    # something declares is fine, however it was declared: a sub above or
    # below, a `&` variable or parameter, a constant, a term, an import.
    # The `in-…` probes are places; their lines are the call written
    #   nope()   nope 1   nope   &nope
    # The `declared-…` and `not-declared-…` probes are one line each. Every
    # line is the class of the exception raised, or `ok`. No probe would
    # reach the call if it ran.
    # GENERALISE-PLAN phase 4. Generated by t/siblings/gen/undeclared-routine.raku;
    # edit that, not this file.
    HEAD
for @places -> (:key($name), :value($code)) {
    $out ~= "=== $name\n$setup" ~ @forms.map(-> $f { ' r ' ~ $code.subst('P', $f).raku ~ ';' }).join ~ "\n";
}
for @single -> (:key($name), :value($code)) {
    $out ~= "=== $name\n$setup r {$code.raku};\n";
}
$*PROGRAM.parent.parent.add('families/undeclared-routine-anywhere.txt').spurt: $out;
say "undeclared-routine-anywhere  {@places + @single}";
