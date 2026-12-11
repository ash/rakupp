unit module PrefixPrec;
sub prefix:<√>($x) is tighter(&infix:<**>) is export { sqrt $x }
sub prefix:<∛>($x) is looser(&infix:<+>) is export { $x ** (1/3) }
