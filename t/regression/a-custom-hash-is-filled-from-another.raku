# A hash of a class of its own, filled from another of them, stayed empty when the
# other's `.pairs` is a `.map`: nothing had read it yet (Hash::Ordered).
my $bad = 0;
sub check($what, $got, $want) {
    unless $got eqv $want { say "FAIL $what: got {$got.raku}, expected {$want.raku}"; $bad++ }
}
class Ordered does Associative does Iterable {
    has %!h; has @!k;
    method STORE(*@v, :$INITIALIZE) { %!h = (); @!k = (); for @v { @!k.push(.key); %!h{.key} = .value }; self }
    method keys { @!k }
    method AT-KEY($k) { %!h{$k} }
    method pairs { @!k.map({ $_ => %!h{$_} }) }
    method iterator { self.pairs.iterator }
}
my %a is Ordered = z => 1, a => 2;
my %b is Ordered = %a;
check 'the keys', %b.keys.join(' '), 'z a';
check 'a value', %b<a>, 2;
my %c is Ordered;
%c = %b;
check 'a later assignment', %c.keys.join(' '), 'z a';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit $bad ?? 1 !! 0;
