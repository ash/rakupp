# Issue #304 (part a): with both `sub prefix:<double>` and `sub double`
# declared, `double(3)` called the prefix. A word with a `(` glued on that
# starts a term is a CALL of the routine of that name; `double 3` and
# `double (3)` are the prefix, and so is a glued word right after another
# prefix (`-double(3)`), as in Rakudo. A spaced `so 0` / `not 0` is the
# built-in prefix even when the unit declares `sub so` / `sub not`.
# Siblings: t/siblings/families/word-prefix-or-call.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

sub prefix:<double>($x) { 2 * $x }
sub double($x) { 10 * $x }
check double(3), 30, 'a glued paren calls the sub';
check (double 3), 6, 'a space makes it the prefix';
check (double (3)), 6, 'a spaced paren is the prefix';
check double(3) + 1, 31, 'the call takes an infix after it';
check [double(3)], [30], 'the call inside an array';
check -double(3), -6, 'right after a prefix it is the prefix';
check (double double(3)), 12, 'right after the same prefix';
check &double(4), 40, 'the & form calls the sub';

sub so($x) { "mine" }
check so(0), "mine", 'so(…) calls the user sub';
check (so 0), False, 'so with a space is the built-in prefix';
sub not($x) { "mine" }
check not(0), "mine", 'not(…) calls the user sub';
check (not 0), True, 'not with a space is the built-in prefix';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
