# C1: `next` in a block that .map runs.
my @r = (^20_000).map({ next if $_ %% 2; $_ });
say +@r;
