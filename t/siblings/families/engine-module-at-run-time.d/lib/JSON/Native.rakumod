# A stand-in for JSON::Native, for Rakudo only (see Data/Native.rakumod).
module JSON::Native { }
sub to-json($d)   is export { ~$d }
sub from-json($s) is export { $s.comb(/\d+/).map(+*).Array }
