# `with $!tee { $!tee := $_ }` (the module Trap): the topic is the attribute's
# container, and the bind hands it back to the attribute. A topic that read the
# attribute by its name read itself from then on.
sub check($got, $want, $what) { unless $got eqv $want { say "FAIL: $what: got {$got.raku}, want {$want.raku}"; exit 1 } }

class T {
    has $.tee is rw;
    has Int $.n is rw = 3;
    submethod TWEAK { with $!tee { $!tee := $_ } }
    method given-store { given $!tee { $!tee := $_; $_ = 5 }; $!tee }
    method loop        { for $!tee { $!tee := $_ }; $!tee }
    method loop-rw     { for $!tee -> $x is rw { $!tee := $x; $x = 6 }; $!tee }
    method take($v is raw) { $!tee := $v }
    method passed      { given $!tee { self.take($_) }; $!tee }
    method elsewhere   { given $!tee { my $q = 9; $!tee := $q; $_ = 7; ($_, $!tee) } }
    method typed       { given $!n { $!n := $_; try $_ = 'x' }; $!n }
}
check T.new(tee => 4).tee, 4, 'with, in TWEAK';
my $handle = 4;
my $t = T.new(tee => $handle);
check $t.given-store, 5, 'a store after the bind';
check $handle, 4, 'the caller keeps its own';
check $t.loop, 5, 'for';
check $t.loop-rw, 6, 'for with an rw variable';
check $t.passed, 6, 'through a raw parameter';
$t.tee = 8;
check $t.tee, 8, 'the attribute is still a container';
check $t.elsewhere, (7, 9), 'the topic stays what it was';
check $t.typed, 3, 'a typed attribute keeps its type';
say 'PASS';
