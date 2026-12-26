sub five { 5 }
sub EXPORT { Map.new( '&term:<cinq>' => &five, '&infix:<plusplus>' => -> $a, $b { $a + $b }, "&prefix:<§>" => sub ($a) { $a * 2 }, '&term:<∞∞>' => { 9 } ) }
