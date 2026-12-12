# F1: 300 round trips between two threads over two Channels.
my $a = Channel.new; my $b = Channel.new;
my $p = start { for ^300 { $b.send($a.receive + 1) } };
my $s = 0; for ^300 { $a.send($_); $s += $b.receive }
await $p; say $s;
