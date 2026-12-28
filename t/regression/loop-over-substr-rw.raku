# `for $s.substr-rw(0, 1) { $_ = "!" }` left $s as it was, and `substr-rw` of a
# readonly parameter changed it.
use Test;
plan 19;
{ my $s = "abcdef"; for $s.substr-rw(0, 1) { $_ = "!" }; is $s, "!bcdef", 'a loop stores through $_';
  $_ = "?" for $s.substr-rw(1, 1); is $s, "!?cdef", '…as a modifier too'; for $s.substr-rw(2, 2) { .=uc }; is $s, "!?CDef", '…with .=';
  for $s.substr-rw(0, 2) { s/\?/-/ }; is $s, "!-CDef", '…with s///'; for substr-rw($s, 0, 2) { $_ = "" }; is $s, "CDef", '…from the sub' }
{ my $s = "abcdef"; for $s.substr-rw(0, 1) -> $x is rw { $x = "X" }; is $s, "Xbcdef", 'through an is rw variable'; for $s.substr-rw(0, 1) <-> $x { $x = "YY" }; is $s, "YYbcdef", '…and a <-> one' }
{ my $s = "abc"; my $t = "uvw"; for $s.substr-rw(0, 1), $t.substr-rw(0, 1) { $_ = "!" }; is "$s $t", "!bc !vw", 'one of several' }
{ my $s = "abcdef"; given $s.substr-rw(0, 1) { $_ = "G" }; is $s, "Gbcdef", 'given'; given $s.substr-rw(0, 1) -> $x is rw { $x = "H" }; is $s, "Hbcdef", '…with a variable';
  with $s.substr-rw(0, 1) { $_ = "W" }; is $s, "Wbcdef", 'with'; if $s.substr-rw(0, 1) -> $x is rw { $x = "I" }; is $s, "Ibcdef", 'if' }
{ my $s = "abc"; my $i = 0; for $s.substr-rw($i++, 1) { $_ = "!" }; is "$s $i", "!bc 1", 'its arguments run once' }
{ my @a = "abc", "def"; for @a[1].substr-rw(0, 1) { $_ = "D" }; is @a, "abc Def", 'over an element' }
class T { has $.s = "abc"; method go { for $!s.substr-rw(0, 1) { $_ = "Z" }; $!s } }
is T.new.go, "Zbc", 'over an attribute';
sub r($s) { my $r = 'taken'; try { $s.substr-rw(0, 1) = "!"; CATCH { default { $r = 'refused' } } }; "$r $s" }
is r("abc"), "refused abc", 'a readonly parameter is refused';
sub l($s) { my $r = 'taken'; try { for $s.substr-rw(0, 1) { $_ = "!" }; CATCH { default { $r = 'refused' } } }; "$r $s" }
is l("abc"), "refused abc", '…in a loop too';
sub c($s is copy) { $s.substr-rw(0, 1) = "!"; $s }
is c("abc"), "!bc", 'an is copy one is changed';
constant C = "abc"; my $r = 'taken'; try { C.substr-rw(0, 1) = "!"; CATCH { default { $r = 'refused' } } }; is "$r {C}", "refused abc", 'a constant is refused';
