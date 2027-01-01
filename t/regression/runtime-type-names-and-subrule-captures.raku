# Regression: two reports from nats.raku.
#   #413 two types made by `new_type` with one name were one type
#   #415 `<payload(+$<head><size>)>` passed a number made of Nil
# The siblings are in t/siblings/families
# (a-runtime-type-is-its-own-whatever-its-name, code-in-a-regex-reads-the-match-so-far).

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

sub new-type($value) {
    my $type := Metamodel::ClassHOW.new_type: :name<Same>;
    $type.^add_method: "value", method { $value };
    $type.^compose;
    $type
}
my $a := new-type "a";
my $b := new-type "b";
ck ($a.value, $b.value), ('a', 'b'), 'each type has its own method';
ck $a === $b, False, 'and is its own type';
ck ($b.^name, $b.new.^name, Array[$b].^name), ('Same', 'Same', 'Array[Same]'), 'under the name it was given';

grammar G {
    token TOP  { <head> ' ' {} <payload(+$<head><size>)> }
    token head { "MSG " <size> }
    token size { \d+ }
    token payload($n) { . ** {$n} }
}
ck so(G.parse: "MSG 3 abc"), True, 'a nested capture in an argument';
ck so(G.parse: "MSG 2 abc"), False, 'is read, not ignored';

grammar Counted is G { token TOP { <head> ' ' . ** { +$<head><size> } } }
ck so(Counted.parse: "MSG 3 abc"), True, 'and in a repeat count';
ck so("3 abc" ~~ /^ (\d) ' ' {} . ** { +$0 } $/), True, 'in a plain regex too';

say $fails ?? "FAIL ($fails)" !! "PASS";
exit $fails ?? 1 !! 0;
