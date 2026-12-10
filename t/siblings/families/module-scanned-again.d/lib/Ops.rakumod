unit module Ops;
# sub q($x) is export { } -- a comment declares nothing
sub infix:<⊞>($a, $b) is export is tighter(&infix:<*>) { $a + $b }
sub infix:<joins>($a, $b) is export is looser(&infix:<~>) { "$a&$b" }
sub infix:<hidden>($a, $b) { "hidden" }
sub prefix:<√>($a) is export { $a.sqrt }
sub postfix:<‼>($a) is export { [*] $a, $a - 2 ... 1 }
sub circumfix:<⟦ ⟧>($a) is export { "<<$a>>" }
sub term:<ℵ₀> is export { 'aleph' }
constant SPACE is export = '_';
enum Piece is export <pawn rook>;
sub tr($x) is export { "my tr $x" }
sub div($x) is export { "my div $x" }
class Thing is export { method t { 'thing' } }
