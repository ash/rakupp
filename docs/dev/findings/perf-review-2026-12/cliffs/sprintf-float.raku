# L9: 200,000 Nums formatted with two decimals.
my $t = 0; for ^200_000 { $t += sprintf("%.2f", $_ * 1.37e0).chars }
say $t;
