unit module DoubleOps;
sub prefix:<dbl>($x) is export { "prefix $x" }
sub dbl($x) is export { "sub $x" }
