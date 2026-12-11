# A class written in the slang, with `self` read where a scope of its own is
# entered: a branch, a loop body, a `given`, a block called later. `.strict` is
# Text::CSV's accessor: a private method called from a branch of a private
# method, reached through `.can`.
use Slang::Wink;
unit class Winked;

has $.n = 3;
has $!strict = True;
method odd?()        { $!n % 2 == 1 }
method !inner()      { "inner $!n" }
method in-branch($x) { if $x { self!inner } else { 'no' } }
method in-loop()     { my @r; for 1, 2 { @r.push: self.n * $_ }; @r }
method in-given($x)  { given $x { when 1 { self.n + 1 }; default { $!n } } }
method in-while()    { my $i = 0; my $s = 0; while $i < 2 { $s += $!n; $i++ }; $s }
method in-block()    { my &b = { self.^name ~ ' ' ~ $!n }; b() }
method early($x)     { if $x { return 'early' }; 'late' }
method topic()       { my @r; for 5, 6 { if $_ > 5 { @r.push: $_ + $!n } }; @r }
method !a-bool($attr is rw, *@s) { if @s.elems == 1 { $attr = ?@s[0]; self!inner }; $attr }
method strict(*@s)   { self!a-bool($!strict, @s) }
method set(%init)    { for keys %init -> $attr { .(self, %init{$attr}) for self.can($attr) }; self.strict }
