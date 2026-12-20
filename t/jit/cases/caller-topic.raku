# JIT: refused — a routine that reads its caller's frame would look for the
# loop variable there, and a kernel's is in no frame.
sub who { CALLER::<$_> }
sub where-am { my $s = 0; for ^20 { $s += who() }; $s }
say where-am();
