use Uses;
unit module UsesUses;
sub deep is export { my $s = 'abc'; $s ~~ tr/a/x/; uses() ~ ' ' ~ $s ~ q{ p q} ~ 7 div 2 }
