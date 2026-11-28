sub f($n) { $n * 2 }
sub g($n) { f($n) + 1 }
&f.wrap(-> $n { 42 });
say g(1); say f(1);
