unit module EvOps;
sub infix:<⊞>($a, $b) is export is tighter(&infix:<*>) { $a + $b }
our sub plain { 'plain' }
