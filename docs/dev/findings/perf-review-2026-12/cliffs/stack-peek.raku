# L2: looking at the top of a stack.
my @a = ^16_000; my $t = 0;
$t += @a.tail for ^16_000;
say $t;
