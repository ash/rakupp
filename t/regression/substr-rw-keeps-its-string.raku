# `my $p := $s.substr-rw(1, 2)` splices the text it was made from, however $s
# has changed since; it spliced what $s held at the time.
use Test;
plan 13;
{ my $s = "abcdef"; my $p := $s.substr-rw(1, 2); $s = "XYZWVU";
  is $p, "YZ", 'it reads the variable as it is now'; $p = "--"; is $s, "a--def", '…and splices the text it was made from' }
{ my $s = "abcdef"; my $p := $s.substr-rw(1, 2); $p = "1"; $p = "22222"; is $s, "a22222def", 'assigned twice' }
{ my $s = "abcdef"; my $p := $s.substr-rw(1, 2); my $q := $s.substr-rw(3, 2); $p = "PPPP"; $q = "Q"; is $s, "abcQf", 'two over one string' }
{ my $s = "abcdef"; $s.substr-rw(0, 1) ~= "k"; is $s, "akbcdef", 'with an operator'; substr-rw($s, 0, 2) = "Z"; is $s, "Zbcdef", 'and with =' }
{ my $s = "abcdef"; sub f($x is rw) { $x = "-" }; f($s.substr-rw(2, 2)); is $s, "ab-ef", 'given to a routine' }
{ my $s = "abcdef"; my $p := $s.substr-rw(*-2); $p = "!"; is $s, "abcd!", 'a position counted from the end' }
{ my @a = "abc", "def"; my $p := @a[1].substr-rw(0, 1); $p = "D"; is @a, "abc Def", 'over an element' }
class T { has $.s = "abcdef"; method at($i) is raw { $!s.substr-rw($i, 1) }; method go { my $p := $!s.substr-rw(0, 1); $p = "YY"; $!s } }
is T.new.go, "YYbcdef", 'over an attribute';
{ my $t = T.new; $t.at(1) = "X"; is $t.s, "aXcdef", 'handed back by an is raw method' }
{ my $s = 12345; my $p := $s.substr-rw(1, 2); $p = "x"; is $s, "1x45", 'over a number' }
{ my $s = "abc"; my $r = "refused"; try { my $p := $s.substr-rw(9, 1); $p = "x"; $r = "taken" }; is $r, "refused", 'a start past the end is refused' }
