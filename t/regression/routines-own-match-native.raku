# Regression (2026-12-15): a routine's `$/` and `$!` are its own, compiled too.
#
#   sub g { "g4" ~~ /(\d)/; 1 }
#   "b2" ~~ /(\d)/; g(); say ~$0, ~$/      # 22; an --exe binary said 44
#
# Compiled code kept one `$/` for the whole program. A routine that can touch
# either now has a scope for the two (RtMagicScope), and a block written in it
# goes back to that scope wherever it is called from (RtMagicIn).
my $fail = 0;
sub check($what, $got, $want) {
    return if $got eq $want;
    $fail++;
    note "$what: got '$got', wanted '$want'";
}

sub match-sub { "g4" ~~ /(\d)/; 1 }
"b2" ~~ /(\d)/;
match-sub();
check 'a sub', "$0$/", '22';

sub lexical { my sub in { try { die 'in' }; "n7" ~~ /\d/; 1 }; try { die 'out' }; "o8" ~~ /\d/; in(); "$!.message() $/" }
check 'a lexical sub', lexical(), 'out 8';

my &anon = sub { try { die 'in' }; "p1" ~~ /\d/; 1 };
try { die 'out' };
"b2" ~~ /\d/;
anon();
check 'an anonymous sub', "$!.message() $/", 'out 2';

class C { method m { "m9" ~~ /\d/; self!p; ~$/ }; method !p { "q8" ~~ /\d/; 1 } }
check 'a method', C.new.m ~ $/, '92';

sub recur($n) { "x$n" ~~ /(\d)/; recur($n - 1) if $n; ~$0 }
check 'recursion', recur(5), '5';

sub fresh { ($/, $!).map(*.defined).join(' ') }
check 'a fresh routine', fresh(), 'False False';

sub calls(&c) { "h5" ~~ /\d/; try { die 'h' }; c(); "$/$!.message()" }
sub owner { my &b = { "k6" ~~ /\d/; try { die 'k' }; 1 }; my $r = calls(&b); "$r $/$!.message()" }
check 'a block called elsewhere', owner(), '5h 6k';

sub later { -> $s { $s ~~ /\d/; ~$/ } }
my ($l1, $l2) = later(), later();
check 'a block that outlives its routine', $l1("x1") ~ $l2("x2") ~ $/, '122';

sub mapped { <a1 a2 a3>.map({ /\d/; ~$/ }).join ~ <b4 b5>.grep({ $_ ~~ /\d/ }).elems ~ $/ }
check 'map and grep', mapped() ~ $/, '123252';

sub gathers { gather { "g4" ~~ /\d/; take ~$/; take ~$/ } }
check 'gather', gathers().join ~ $/, '442';

sub dies { "d3" ~~ /\d/; die 'x' }
try dies();
check 'left by a die', ~$/, '2';

sub threaded { "g4" ~~ /\d/; my $r = await start { "s7" ~~ /\d/; ~$/ }; $r ~ $/ }
check 'a start in a sub', threaded() ~ $/, '742';

say $fail ?? "FAIL: $fail" !! 'PASS';
exit $fail ?? 1 !! 0;
