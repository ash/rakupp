unit module RP::Subs;
sub twice($x) is export { $x * 2 }
multi sub thrice(Int $x) is export { $x * 3 }
our sub quad($x) is export(:extra) { $x * 4 }
