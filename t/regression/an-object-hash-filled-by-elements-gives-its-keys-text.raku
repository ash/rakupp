# `my %b = %a`, with `%a{Date}` filled an element at a time, had the keys the
# engine files the entries under ("Date|60785") for the text of each key.
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
my %a{Date};
%a{Date.new('2025-04-20')} = 1;
my %b = %a;
check 'an assignment', %b.keys.List, ('2025-04-20',);
check 'a composer', { %a }.keys.List, ('2025-04-20',);
check 'a Map', %a.Map.keys.List, ('2025-04-20',);
class P { has $.n; method Str { "P$!n" } }
my %p{P};
%p{P.new(n => 1)} = 1;
my %q = %p;
check 'an object', %q.keys.List, ('P1',);

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
