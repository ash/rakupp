# L1: a hash whose keys come and go; ten are alive at any time.
my %h; for ^200_000 { %h{$_} = 1; %h{$_ - 10}:delete }
say %h.elems;
