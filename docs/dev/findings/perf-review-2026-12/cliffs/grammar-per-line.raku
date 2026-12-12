# R9: a small grammar applied to 30,000 short lines.
grammar KV { token TOP { <key> "=" <val> }; token key { \w+ }; token val { \d+ } }
my $n = 0; for ^30_000 { $n++ if KV.parse("k$_=$_") }
say $n;
