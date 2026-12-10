unit module OwnOps;
sub infix:<⊞>($a, $b) is export is looser(&infix:<+>) { "($a:$b)" }
sub own is export { 1 + 2 ⊞ 3 + 4 }
