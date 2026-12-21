# What an attribute's default evaluates to is assigned to the attribute, so its
# type refuses it or coerces it, as with an argument. It used to be stored as it
# was: `has Int $.y = self.x` held a Str, `has Int() $.y = "5"` too.
my $bad = 0;
sub is($got, $want, $what) {
    return if $got eq $want;
    say "FAIL: $what: got '$got', want '$want'";
    $bad++;
}
sub outcome(&c) { my $r = try c(); $! ?? $!.^name !! $r.gist }
my $no = "X::TypeCheck::Assignment";

class A { has $.x; has Int $.y = $!x }
is outcome({ A.new(x => 3).y }), "3", "an Int in an Int";
is outcome({ A.new(x => "s") }), $no, "a Str in an Int";
is outcome({ A.new }), $no, "an Any in an Int";
is outcome({ A.new(x => Int).y }), "(Int)", "the type object";
is outcome({ A.new(x => "s", y => 4).y }), "4", "an argument in its place";
try A.new(x => "s");
is $!.message, 'Type check failed in assignment to $!y; expected Int but got Str ("s")', "the message";

class C { has $.x; has Int() $.y = $!x; has Str() $.s = 7 }
is C.new(x => "5").y.^name, "Int", "a coercion";
is C.new(x => "5").s.^name, "Str", "a coercion of a literal";

class D { has $.x; has Int:D $.y = $!x }
is outcome({ D.new(x => 1).y }), "1", "a defined value in a :D";
is outcome({ D.new(x => Int) }), $no, "an undefined one";

class N { has Int $.y = Nil; has &.c = Nil }
is N.new.y.gist, "(Int)", "Nil resets to the type";
is N.new.c.gist, "(Callable)", "…and to Callable";

class F { has $.x; has &.c = $!x }
is F.new(x => { 5 }).c.(), "5", "a block in a & attribute";
is outcome({ F.new(x => 1) }), $no, "an Int in it";
is outcome({ F.new(c => 1) }), $no, "…as an argument";

role R { has $.x; has Int $.y = $!x }
class G does R { }
is outcome({ G.new(x => "s") }), $no, "a role's default";
class H is A { has $.z = 1 }
is outcome({ H.new(x => "s") }), $no, "a parent's default";
class B { has $.x; has Int $.y = $!x; submethod BUILD(:$!x) { } }
is outcome({ B.new(x => "s") }), $no, "after a BUILD";

# a missing required argument is told before a default is computed from it
class Q { has $.x is required; has Int $.y = $!x }
is outcome({ Q.new }), "X::Attribute::Required", "a missing required attribute";
is outcome({ Q.new(x => 2).y }), "2", "…given";

say $bad ?? "FAIL" !! "PASS";
