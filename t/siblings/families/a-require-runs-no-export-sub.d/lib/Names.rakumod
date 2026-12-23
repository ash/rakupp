sub EXPORT(*@names) { say "EXPORT @names[]"; %( '&made' => sub { 'made for ' ~ @names.elems } ) }
unit module Names;
sub own is export { 'own' }
