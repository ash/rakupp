#!/usr/bin/perl
# usage: run.pl PROBEFILE [extra args for both engines, e.g. -I dir]
# verdict: DIFF if stdout differs or exactly one side wrote to stderr; ERR~ if both wrote stderr with different first lines
use strict; use warnings;
my $pf = shift; my @extra = @ARGV;
my $S = $ENV{SCRATCH} // "/tmp/local-fixes-scratch";  # where probe files and binaries are written
my $RP = $ENV{RP} // ($ENV{RAKUPP} // "build/rakupp");
my $RK = ($ENV{RAKUDO} // "rakudo");
my $MAXL = $ENV{MAXL} // 8; my $ONLY = $ENV{ONLY};
(my $base = $pf) =~ s{.*/}{}; $base =~ s/\.txt$//;
my $dir = "$S/$base.d"; mkdir $dir;
open my $in, '<', $pf or die; my (@names, %src); my $cur;
while (<$in>) { if (/^### (.*)$/) { $cur = $1; push @names, $cur; $src{$cur} = ''; next } $src{$cur} .= $_ if defined $cur }
sub slurp { open my $h, '<', $_[0] or return ''; local $/; my $x = <$h>; $x //= ''; $x =~ s/\e\[[0-9;]*m//g; $x }
sub run1 { my ($eng, $f) = @_;
  system("cd $dir && perl -e 'alarm 20; exec \@ARGV' $eng @extra $f >$dir/out.txt 2>$dir/err.txt </dev/null"); my $rc = $?;
  my $out = slurp("$dir/out.txt"); my $err = slurp("$dir/err.txt");
  $out .= "[TIMEOUT]\n" if ($rc & 127) == 14;
  $out .= "[SIGNAL ".($rc & 127)."]\n" if ($rc & 127) && ($rc & 127) != 14;
  my ($e1) = grep { /\S/ } split /\n/, $err; $e1 //= '';
  $e1 = (split /\n/, $err)[1] // $e1 if $e1 =~ /===SORRY/; $e1 = "SORRY: $e1" if $err =~ /===SORRY/;
  $e1 =~ s{\Q$dir\E/}{}g;
  return ($out, $e1) }
my $i = 0; my ($same, $diff) = (0, 0);
for my $n (@names) { $i++; next if defined $ONLY && $i != $ONLY; my $f = sprintf("%s/p%02d.raku", $dir, $i);
  open my $o, '>', $f or die; print $o $src{$n}; close $o;
  my ($a, $ae) = run1($RP, $f); my ($b, $be) = run1($RK, $f);
  my $trim = sub { my @l = split /\n/, $_[0]; @l = @l[0..$MAXL-1] if @l > $MAXL; join("\n      ", @l) };
  my $v = ($a ne $b || (($ae ne '') != ($be ne ''))) ? 'DIFF' : ($ae ne $be ? 'ERR~' : 'SAME');
  $v eq 'DIFF' ? $diff++ : $same++;
  if ($v eq 'SAME') { print "SAME [$i] $n\n      ", $trim->($a), ($ae ne '' ? "\n      !! $ae" : ''), "\n" }
  else { print "$v [$i] $n\n  rakupp:\n      ", $trim->($a), ($ae ne '' ? "\n      !! $ae" : ''), "\n  rakudo:\n      ", $trim->($b), ($be ne '' ? "\n      !! $be" : ''), "\n" } }
print "---- same/errwording=$same diff=$diff\n";
