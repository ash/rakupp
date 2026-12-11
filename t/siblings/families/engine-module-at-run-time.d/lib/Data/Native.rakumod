# A stand-in for Data::Native, for Rakudo only: the reference answers of the
# family are recorded with it (see the family's header). The names and tags
# are Data::Native's; the bodies are whatever makes the probes' output the
# engine's. No `unit module`: a `sub EXPORT` runs only at the file's own scope.
module Data::Native { }
sub to-json($d)   is export { ~$d }
sub from-json($s) is export { $s.comb(/\d+/).map(+*).Array }
sub from-csv($s)  is export { $s.lines.map(*.split(',').Array).Array }
sub to-csv(@rows) is export { @rows.map(*.join(',') ~ "\n").join }
sub csv-backend() is export { 'core' }
sub sha1-hex($s)  is export { 'a9993e364706816aba3e25717850c26c9cd0d89d' }
sub crc32($s)     is export { 891568578 }

my %TAGS = json => <to-json from-json>, csv => <from-csv to-csv csv-backend>,
           digest => <sha1-hex>, zlib => <crc32>, random => ();
my %IMPL = '&to-json' => &to-json, '&from-json' => &from-json, '&from-csv' => &from-csv,
           '&to-csv' => &to-csv, '&csv-backend' => &csv-backend, '&sha1-hex' => &sha1-hex,
           '&crc32' => &crc32;

sub EXPORT(*@tags) {
    die "Data::Native: no such tag <$_>" for @tags.grep({ %TAGS{$_}:!exists });
    my @names = (@tags ?? @tags !! %TAGS.keys).map({ |%TAGS{$_} });
    Map.new(@names.map({ "&$_" => %IMPL{"&$_"} }))
}
