# Regression: `.=` on a slice put everything the method answered into one
# element, the one numbered by how many keys there are, or nowhere for a hash
# (src/InterpreterOperators.cpp slicePlace and sliceTake, 2026-12-30):
#
#     my @d = 1..5; @d[0, 1] .= reverse;
#     say @d;                          # [2 1 3 4 5], was [1 2 (2 1) 4 5]
#
# So did `@d[0, 1]».=succ`, and `@d[…] .= a .= b` ran the first call twice.
# Compiled, `@e[$j]` with a list in `$j` was a slice, where it is one element
# (rtIndexGet).
#
# Expectations checked against Rakudo 2026.12. The siblings are in
# t/siblings/families/dot-assign-stores-into-a-slice.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
my @d = 1..5;
@d[0, 1] .= reverse;
ck @d.join(' '), '2 1 3 4 5', 'a list of keys';
@d = 1..5; @d[^(*-1)] .= reverse;
ck @d.join(' '), '4 3 2 1 5', 'a slice with a star';
@d = 1..5; @d[*] .= sort(-*);
ck @d.join(' '), '5 4 3 2 1', 'every element';
@d = 1..5; @d[0, 1, 2] .= grep(* > 1);
ck @d.map({ $_ // '-' }).join(' '), '2 3 - 4 5', 'fewer values leave undefined ones';
my %h = a => 1, b => 2;
%h<a b> .= reverse;
ck %h<a b>.join(' '), '2 1', 'a slice of a hash';
%h{*} .= map(* + 1);
ck %h<a b>.join(' '), '3 2', 'every value of a hash';
@d = 1..5; @d[0, 1]».=succ;
ck @d.join(' '), '2 3 3 4 5', 'the hyper form';
my $n = 0;
@d = 1..3; @d[0, 1] .= map({ $n++; $_ * 2 }) .= reverse;
ck "$n @d[]", '2 4 2 3', 'a chain runs each call once';
@d = 1..3; @d[1] .= succ; @d[*-1] .= succ;
ck @d.join(' '), '1 3 4', 'one element is still one';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
