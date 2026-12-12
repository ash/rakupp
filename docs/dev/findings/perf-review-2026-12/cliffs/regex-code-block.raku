# F5: a regex with a code assertion.
my $n = 0; for ^20_000 { $n++ if "abc12" ~~ / (\d+) <?{ $0 > 5 }> / }
say $n;
