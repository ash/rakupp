my @a = (^1000000).map({ ($_ * 7919 % 1000003) / 1000003e0 }); my @i=(^1000000).map({ $_ * 7919 % 1000003 });
sub t($l,&f){ my $b=Inf; for ^3 { my $t=now; f(); my $d=(now - $t)*1000; $b=$d if $d < $b }; say "$l\t{$b.fmt('%.2f')} ms" }
t '@a.sort Num', { my @s=@a.sort }; t '@i.sort Int', { my @s=@i.sort }; t 'sort -*', { my @s=@i.sort(-*) }; t '@a.max', { @a.max }; t '[max] @a',{ [max] @a }; t '[+] @a', { [+] @a }; t '[*] small', { [*] (1..20) };
t '@a.map(* ** 2).sum', { @a.map(* ** 2).sum }; t '@a.map(*.sqrt).sum', { @a.map(*.sqrt).sum }; t '@a.map({ $_ * 2e0 })', { @a.map({ $_ * 2e0 }).elems }; t '@a.grep(* > 0.5e0).elems', { @a.grep(* > 0.5e0).elems };
t '@a »+» 1e0', { my @c=@a »+» 1e0 }; t '@a »min» .5', { my @c=@a »min» 0.5e0 }; t '@a »**» 2', { my @c=@a »**» 2 }; t '-« @a', { my @c= -« @a }; t '@a».round', { my @c=@a».round }; t '@a».Int', { my @c=@a».Int }; t '@i »%» 7', { my @c=@i »%» 7 }; t '@i »+&» 255', { my @c=@i »+&» 255 };
t '@i.sum', { @i.sum }; t '@i.Bag', { @i.Bag.elems }; t '@a.reverse', { my @c=@a.reverse }; t '@a[^500000] slice', { my @c=@a[^500000] }; t '.rand x1M', { my @r = rand xx 1000000 }; t 'roll Range', { (0..1).roll(1000000).elems };
t 'Z+ 1M', { my @c=@a Z+ @i }; t '.produce', { my @c=@a.produce(&[+]) };
