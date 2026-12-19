unit module RakuppScopedRequire;

say 'loaded';

sub abs($value) is export { 100 + $value }
sub scoped-required-answer() is export { 42 }
