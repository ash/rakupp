use DynExp <uc>;
unit module UcUser;
sub uc-closure() is export { -> $s { uc($s) } }
sub uc-plain($s) is export { uc($s) }
