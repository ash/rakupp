#!/usr/bin/perl
# usage: runexe.pl PROBEFILE : three-way compare (rakupp --exe binary, rakupp interpreter, Rakudo), stdout only + stderr-presence
use strict; use warnings;
my $pf = shift;
my $S = $ENV{SCRATCH} // "/tmp/local-fixes-scratch";  # where probe files and binaries are written
my $RP = ($ENV{RAKUPP} // "build/rakupp"); my $RK = ($ENV{RAKUDO} // "rakudo");
my $MAXL = $ENV{MAXL} // 8;
(my $base = $pf) =~ s{.*/}{}; $base =~ s/\.txt$//; my $dir = "$S/$base.d"; mkdir $dir;
open my $in, '<', $pf or die; my (@names, %src); my $cur;
while (<$in>) { if (/^### (.*)$/) { $cur = $1; push @names, $cur; $src{$cur} = ''; next } $src{$cur} .= $_ if defined $cur }
sub slurp { open my $h, '<', $_[0] or return ''; local $/; my $x = <$h>; $x //= ''; $x =~ s/\e\[[0-9;]*m//g; $x }
sub run1 { my ($cmd) = @_; system("cd $dir && perl -e 'alarm 60; exec \@ARGV' $cmd >$dir/out.txt 2>$dir/err.txt </dev/null"); my $rc = $?;
  my $out = slurp("$dir/out.txt"); my $err = slurp("$dir/err.txt"); $out .= "[TIMEOUT]\n" if ($rc & 127) == 14; $out .= "[SIGNAL ".($rc&127)."]\n" if ($rc & 127) && ($rc & 127) != 14;
  my ($e1) = grep { /\S/ } split /\n/, $err; $e1 //= ''; $e1 =~ s{\Q$dir\E/}{}g; return ($out, substr($e1, 0, 140)) }
my $i = 0;
for my $n (@names) { $i++; my $f = sprintf("p%02d.raku", $i); my $bin = sprintf("p%02d.bin", $i);
  open my $o, '>', "$dir/$f" or die; print $o $src{$n}; close $o; unlink "$dir/$bin";
  my ($co, $ce) = run1("$RP --exe $f -o $bin"); my $mode = ($co . $ce) =~ /\(native\)/ ? 'native' : (($co . $ce) =~ /Compiled \(([^)]*)\)/ ? $1 : 'compile-failed: ' . substr($co . $ce, 0, 160));
  my ($x, $xe) = -x "$dir/$bin" ? run1("./$bin") : ("[no binary]\n", '');
  my ($a, $ae) = run1("$RP $f"); my ($b, $be) = run1("$RK $f");
  my $trim = sub { my @l = split /\n/, $_[0]; @l = @l[0..$MAXL-1] if @l > $MAXL; join("\n      ", @l) };
  my $xv = ($x eq $b && (($xe ne '') == ($be ne ''))) ? 'exe=rakudo' : 'exe!=rakudo'; my $av = ($a eq $b && (($ae ne '') == ($be ne ''))) ? 'interp=rakudo' : 'interp!=rakudo';
  print "[$i] $n  <$mode>  $xv  $av\n";
  if ($xv =~ /!=/ || $av =~ /!=/) { print "  exe:\n      ", $trim->($x), ($xe ne '' ? "\n      !! $xe" : ''), "\n  interp:\n      ", $trim->($a), ($ae ne '' ? "\n      !! $ae" : ''), "\n  rakudo:\n      ", $trim->($b), ($be ne '' ? "\n      !! $be" : ''), "\n" }
  else { print "      ", $trim->($b), "\n" } }
