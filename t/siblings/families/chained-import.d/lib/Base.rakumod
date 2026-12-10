unit module Base;
sub tr($x) is export { "my tr $x" }
sub q($x) is export { "my q $x" }
sub s($x) is export { "my s $x" }
sub m($x) is export { "my m $x" }
sub div($x) is export { "my div $x" }
sub min($x) is export { "my min $x" }
sub infix:<⊞>($a, $b) is export is tighter(&infix:<*>) { $a + $b }
sub infix:<joins>($a, $b) is export { "$a&$b" }
sub prefix:<√>($a) is export { $a.sqrt }
sub postfix:<‼>($a) is export { $a * 100 }
sub circumfix:<⟦ ⟧>($a) is export { "<<$a>>" }
sub term:<ℵ₀> is export { 'aleph' }
constant SPACE is export = '_';
enum Piece is export <pawn rook>;
class BaseThing is export { method t { 'thing' } }
sub Cap($x) is export { "my Cap $x" }
