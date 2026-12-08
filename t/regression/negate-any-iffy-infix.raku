# Issue #294: `say 1 !∈ (^4)` was a parse error, "unexpected operator in term
# position". The class: `!` takes every iffy infix — any comparison whatever its
# spelling (`!∈`, `!⊆`, `!(<)`, `!≡`, `!≠`), `&&`/`||`/`^^` and the junction
# constructors `&`/`|`/`^` — and refuses every other infix with
# X::Syntax::CannotMeta, as `!%` already did. Raylib::Bindings needs `!∈`.
# Siblings: t/siblings/families/negate-any-infix.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

check (1 !∈ (^4)), False, 'the issue: !∈';
check (5 !∈ (^4)), True, '!∈ on a non-member';
check ((^4) !∋ 5), True, '!∋';
check ((1,) !⊆ (1, 2)), False, '!⊆';
check (1 !(<) (^4)), False, '!(<) — a parenthesized set op';
check (1 !(==) 2), True, '!(==)';
check (1 !≡ 1), False, '!≡';
check (1 !≠ 1), True, '!≠ is ==';
check (5 !∈ (^4) !∈ (^3)), True, 'a negated comparison chains';
check (so 1 !& 2), False, '!& negates the junction';

for '1 !∪ 2', '2 !** 3', '1 !cmp 2', '2 !max 3', '1 !x 2' -> $code {
    try EVAL $code;
    check $!.^name, 'X::Syntax::CannotMeta', "$code is refused";
}

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
