# A term and an operator out of `sub EXPORT` (Today), and the members of an enum
# that stands in no package (Geo::Geometry).
use lib $?FILE.IO.parent.add('lib').Str;
use NmTerm;
use NmEnum;
sub check($got, $want, $what) { unless $got eqv $want { say "FAIL: $what: got {$got.raku}, want {$want.raku}"; exit 1 } }
check cinq + 1, 6, 'a term takes no argument';
check §4, 8, 'a prefix';
my @seen;
for 1, 2 {
    when nmOne { @seen.push: 'one' }
    when nmTwo { @seen.push: 'two' }
}
check @seen, ['one', 'two'], 'a member before a block';
say 'PASS';
