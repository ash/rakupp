unit module WithExportSub;
sub EXPORT() { Map.new('&from-export-sub' => sub { 'fes' }) }
sub plain() is export { 'plain' }
