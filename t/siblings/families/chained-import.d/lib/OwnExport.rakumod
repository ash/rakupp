use Base;
sub EXPORT { Map.new('&hello' => sub { 'hello ' ~ tr('h') }) }
