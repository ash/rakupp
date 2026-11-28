sub fib($n) { $n < 2 ?? $n !! fib($n-1) + fib($n-2) }
say fib(15);
{ my &infix:<+> = -> $a, $b { 42 }; say fib(15); say 1 + 1 }
say fib(15);
my $w = "wr" ~ "ap"; my $h = &fib."$w"(-> $n { 7 }); say fib(15);
