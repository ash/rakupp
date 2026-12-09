use ReExp;
unit module ReUser;
sub re-closure() is export { -> $s { shout($s) } }
