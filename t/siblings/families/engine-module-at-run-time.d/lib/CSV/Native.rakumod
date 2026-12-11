# A stand-in for CSV::Native, for Rakudo only (see Data/Native.rakumod).
module CSV::Native { }
sub from-csv($s)  is export { $s.lines.map(*.split(',').Array).Array }
sub to-csv(@rows) is export { @rows.map(*.join(',') ~ "\n").join }
sub csv-backend() is export { 'core' }
