{ sub abs($x) { 42 }; say abs(-3) }
say abs(-3);
{ my &sign = -> $x { 99 }; say sign(-3) }
say sign(-3);
