sub kind { my $f = shift; $f =~ s/^p\d+-//; $f =~ s/\.raku$//;
  return "$1 $2" if $f =~ /^(meth|inst)-.*?-((?:my-)?class)$/;
  return $1 if $f =~ /^[A-Za-z]+-((?:my-)?class-[a-z]+|constant|subset|role|package|lexsub|enum|scope)$/; return "?$f" }
my (%tot,%d,%r,%dt);
$tot{kind($_)}++ for glob("p*.raku");
open my $h,'<','diff.txt'; while(<$h>){ if (/^(p\S+)/) { $d{kind($1)}++; if ($1 =~ /^p\d+-(?:meth|inst)-([A-Za-z]+)-([A-Za-z-]+?)-((?:my-)?class)\.raku/) { $dt{"$1.$2"}++ } } }
open $h,'<','rakudo-dies.txt'; while(<$h>){ $r{kind($1)}++ if /^(p\S+)/ }
printf "%-22s %3d / %3d   rakudo-refuses %d\n", $_, $d{$_}//0, $tot{$_}, $r{$_}//0 for sort keys %tot;
print "\nuser method loses to the built-in arm (of 4 probes: class/my class x type/instance):\n";
my %by; for (sort keys %dt) { my ($t,$m)=split /\./; push @{$by{$t}}, "$m:$dt{$_}" } print "  $_: @{$by{$_}}\n" for sort keys %by;
