# Regression: a slice written with `^` or a star was one element, or none, to
# the places that decide by how the index is written (src/InterpreterParts.h
# writtenSlice, Interpreter::evalIndex, 2026-12-30):
#
#     my @c = 1..5;
#     say @c[^(*-1)]:v;               # (1 2 3 4), was 1
#     say @c[0..*-2]:k;               # (0 1 2 3), was 0
#     @c[^2] »+=» 1;                  # changed nothing
#     (@c[^(*-3)], my $x) = 7, 8, 9;  # stored 7 at 0 and gave $x the 8
#
# Expectations checked against Rakudo 2026.12. The siblings are in
# t/siblings/families/a-prefix-on-a-star-curries.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — $got vs $want" }
}
my @c = 1..5;
ck (@c[^(*-1)]:v).join, '1234', ':v';
ck (@c[0..*-2]:k).join, '0123', ':k of a range';
ck (@c[^(*-1)]:exists).elems, 4, ':exists';
ck (@c[^(*-1)]:kv).elems, 8, ':kv';
ck (@c[*-1]:k), 4, ':k of one element is still one';

my @d = 1..5;
ck (@d[^(*-3)]:delete).join, '12', ':delete answers what it removed';
ck @d.map({ $_ // '-' }).join, '--345', 'and removes them all';

@d = 1..5; @d[^2] »+=» 1;
ck @d.join, '23345', '»+=» into ^2';
@d = 1..5; @d[*] »+=» 1;
ck @d.join, '23456', '»+=» into *';
my %h = a => 1, b => 2; %h{*} »+=» 1;
ck %h<a b>.join, '23', '»+=» into every value of a hash';

my $x;
@d = 1..5; (@d[^(*-3)], $x) = 7, 8, 9;
ck "@d[] $x", '7 8 3 4 5 9', 'a star slice among the targets of a list assignment';

say $fails ?? "FAILED $fails" !! "PASS";
exit $fails ?? 1 !! 0;
