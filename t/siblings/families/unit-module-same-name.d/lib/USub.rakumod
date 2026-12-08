unit module USub;
subset USub of Int where * > 0;
our sub ok($x) { $x ~~ USub }
