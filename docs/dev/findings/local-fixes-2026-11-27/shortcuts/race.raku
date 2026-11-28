my @a = "a" xx 4;
await (start { for ^3000 { @a.push("b") } }), (start { for ^3000 { my $s = @a[0] } });
say "done";
