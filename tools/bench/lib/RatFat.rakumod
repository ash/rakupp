# Loaded with -M by tools/run-bench.raku to give Rakudo what `rakupp --rat=fat`
# gives a kernel: a Rat that outgrows its 64-bit denominator stays exact.
PROCESS::<$RAT-OVERFLOW> = FatRat;
