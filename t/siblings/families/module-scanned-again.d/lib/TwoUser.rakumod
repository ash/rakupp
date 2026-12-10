use Ops;
use OneUser;
unit module TwoUser;
sub two is export { join ' ', one(), 2 ⊞ 3 * 4, (for pawn { .value }).join, div('b') }
