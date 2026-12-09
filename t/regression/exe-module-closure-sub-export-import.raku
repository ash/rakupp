# Regression (issue #307): under --exe, a closure made by a natively compiled
# module routine could not call a sub that the module imported through a
# `sub EXPORT`. The call died with X::Undeclared::Symbols, or, for a name a
# built-in also has, quietly called the built-in. The closure runs after its
# routine returns, where the module's imports are out of sight. App::Rak's
# --json-per-line printed nothing because of it.
#
# t/exe/parity.raku compiles this file and compares the binary with the
# interpreter. Contract: exit 0 + last line PASS. Runs unchanged under Rakudo.
use lib $?FILE.IO.parent.add('lib').Str;
use RakuppClosureImports;

my @fail;
sub ck($got, $want, $what) { @fail.push("$what: got {$got.raku}") unless $got eqv $want }

ck (try pointy()('x')), 'X!', 'a pointy block calls the imported sub';
ck (try in-map()), 'A!,B!', 'so does a block given to map';
ck (try operator-name()('abc')), 'after:abc/a', 'a name that is also an operator';
ck (try shadowed-builtin('t')), 'my-flip(t)', 'an import shadows a built-in in a routine';
ck (try shadowed-builtin-closure()('u')), 'my-flip(u)', 'and in a closure';

say @fail ?? "FAIL\n" ~ @fail.join("\n") !! 'PASS';
