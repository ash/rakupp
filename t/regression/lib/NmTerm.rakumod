sub cinq() { 5 }
sub EXPORT() { Map.new( '&term:<cinq>' => &cinq, '&prefix:<§>' => sub ($a) { $a * 2 } ) }
