#!/usr/bin/perl
# usage: run.pl PROBEFILE [--exe]
use strict; use warnings;
my ($pf, $exe) = @ARGV;
my $S = $ENV{SCRATCH} // "/tmp/local-fixes-scratch";  # where probe files and binaries are written
my $RPP = ($ENV{RAKUPP} // "build/rakupp");
my $RKD = ($ENV{RAKUDO} // "rakudo");
open my $fh, '<', $pf or die; my (@p, $cur);
while (<$fh>) { if (/^=== (\S+)/) { $cur = {name=>$1, code=>''}; push @p, $cur } elsif ($cur) { $cur->{code} .= $_ } }
(my $base = $pf) =~ s{.*/}{}; $base =~ s/\..*//;
mkdir "$S/w"; 
sub run { my @c = @_; my $pid = open(my $o, '-|'); if (!$pid) { open STDERR, '>&', \*STDOUT; chdir "$S/w"; alarm 25; exec @c; exit 127 } local $/; my $out = <$o>; close $o; my $st = $?; $out //= ''; $out .= "[signal ".($st&127)."]\n" if $st & 127; $out .= "[exit ".($st>>8)."]\n" if ($st>>8); $out }
sub norm { my $s = shift; $s =~ s/\e\[[0-9;]*m//g; $s =~ s/\s+$//mg; $s }
sub head { my ($s,$n) = @_; my @l = split /\n/, $s; @l = grep { /\S/ } @l; my $r = join("\n      ", @l[0..($#l < $n-1 ? $#l : $n-1)]); $r }
for my $p (@p) {
  my $f = "$S/w/$base-$p->{name}.raku"; open my $o, '>', $f or die; print $o $p->{code}; close $o;
  my $a = norm(run($RPP, $f)); my $b = norm(run($RKD, $f));
  my $same = $a eq $b ? "SAME" : "DIFF";
  print "[$same] $p->{name}\n";
  if ($same eq 'SAME') { print "   both: ", head($a, 2), "\n" }
  else { print "   rpp: ", head($a, 4), "\n   rkd: ", head($b, 4), "\n" }
  if ($exe) { my $bin = "$S/w/$base-$p->{name}.bin"; unlink $bin; my $c = norm(run($RPP, '--exe', '-o', $bin, $f)); my $x = -x $bin ? norm(run($bin)) : "[no binary] $c"; print "   exe: ", ($x eq $a ? "same as interp" : head($x, 4)), "\n"; }
}
