# Issue #301: sigils were not enforced. `has &.cb` answered to `$!cb`, and
# `my &f = 42` was accepted. The sigil is part of a name, so `$!x`, `@!x`,
# `%!x` and `&!x` are four attributes and naming an undeclared one is a
# compile-time error; and an `&` container holds a Callable, so a store of
# anything else fails its type check while Nil resets it to (Callable).
# Siblings: t/siblings/families/sigil-enforced.txt.
#
# Contract: exit 0 + last line PASS.
use MONKEY-SEE-NO-EVAL;
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }
sub dies-with(Str $code, Str $class, Str $what) {
    my $err = '';
    try { EVAL $code; CATCH { default { $err = .^name ~ ': ' ~ .message } } }
    check $err.starts-with($class), True, "$what ($err)";
}

dies-with 'class A1 { has &.cb; method go { $!cb() } }', 'X::Attribute::Undeclared', '$! on an & attribute';
dies-with 'class A2 { has @.x; method m { $!x } }', 'X::Attribute::Undeclared', '$! on an @ attribute';
dies-with 'class A3 { has $.s; method m { @!s } }', 'X::Attribute::Undeclared', '@! on a $ attribute';
check (EVAL 'class A4 { has @.a; has &.c; method m { @!a.elems ~ &!c() } }; A4.new(a => [1, 2], c => { 3 }).m'),
      '23', 'the right sigils still work';

dies-with 'my &f = 42', 'X::TypeCheck::Assignment', 'my &f = 42';
dies-with 'my &f; &f = "x"', 'X::TypeCheck::Assignment', 'a later store';
dies-with 'my &f := 42', 'X::TypeCheck::Binding', 'a binding';
dies-with 'my ($a, &b) = 1, 2', 'X::TypeCheck::Assignment', 'a list item';
dies-with 'my &f = Int', 'X::TypeCheck::Assignment', 'a type object that is no Callable';
my &k = -> { 1 };
try { &k = 42 }
check k(), 1, 'a refused store keeps the old value';
&k = Nil;
check &k.raku, 'Callable', 'Nil resets it to (Callable)';
my &w = *+1;
check w(2), 3, 'a WhateverCode is Callable';
class Cd does Callable { method CALL-ME { 5 } }
my &c = Cd.new;
check c(), 5, 'an object that does Callable';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
