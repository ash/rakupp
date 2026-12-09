# Regression (issue #310): a `require` inside a sub of a module that --exe
# or --bundle embeds ran when the program started. The module's stored AST
# lost the flag that makes a `require` one, and it read back as `use`, so
# an optional dependency loaded on every run. The interpreter's module cache
# stores the same AST.
#
# t/exe/parity.raku compiles this file and compares the binary with the
# interpreter. Contract: exit 0 + last line PASS. Runs unchanged under Rakudo.
use lib $?FILE.IO.parent.add('lib').Str;
use RakuppLazyRequire;

my @fail;
sub ck($got, $want, $what) { @fail.push("$what: got {$got.raku}") unless $got eqv $want }

ck marker-loaded(), False, 'the required module has not loaded yet';
ck load-marker(), 42, 'calling the sub loads it';
ck marker-loaded(), True, 'and now it has';

say @fail ?? "FAIL\n" ~ @fail.join("\n") !! 'PASS';
