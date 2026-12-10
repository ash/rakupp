unit module OwnPrec;
sub infix:<⊞>($a, $b) is looser(&infix:<+>) { "($a:$b)" }
sub prec is export { 1 * 2 ⊞ 3 * 4 }
