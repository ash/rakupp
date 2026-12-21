# A parent's `has $!x` and a child's are two attributes, and the methods of each
# class reach that class's own. The JavaScript target kept one property per name,
# so a parent's method read and wrote the child's.
my $bad = 0;
sub is($got, $want, $what) {
    return if $got eq $want;
    say "FAIL: $what: got '$got', want '$want'";
    $bad++;
}

class A {
    has $!x = "A"; has $.n = 1; has @!l = 1, 2;
    method ax { $!x }
    method set($v) { $!x = $v }
    method an { $!n }
    method al { @!l.push(3); @!l.join("-") }
    method !p { "pA" }
    method ap { self!p }
}
class B is A {
    has $!x = "B"; has $.n = 2; has @!l = 7, 8;
    method bx { $!x }
    method bn { $!n }
    method bl { @!l.join("-") }
    method !p { "pB" }
    method bp { self!p }
}
my $b = B.new;
is $b.ax ~ $b.bx, "AB", "each its own";
$b.set("a");
is $b.ax ~ $b.bx, "aB", "written in the parent";
is $b.an ~ $b.bn ~ $b.n, "122", "public ones";
is B.new(n => 5).an ~ B.new(n => 5).n, "55", "named, both filled";
is $b.al ~ " " ~ $b.bl, "1-2-3 7-8", "arrays";
is $b.ap ~ $b.bp, "pApB", "private methods";

# two sigils, one name
class Twins {
    has $!v = 1; has @!v = 2, 3; has %!v = a => 4;
    method all { @!v.push(5); $!v++; "$!v @!v[] %!v<a>" }
}
is Twins.new.all, "2 2 3 5 4", "two sigils, one name";

# two parents with an attribute of the same name, one of them from a role
role R { has $!x = "R"; method rx { $!x } }
class P { has $!x = "P"; method px { $!x } }
class Q does R { }
class C is P is Q { has $!x = "C"; method cx { $!x } }
given C.new { is .px ~ .rx ~ .cx, "PRC", "two parents and a role" }

# a parameter that is the attribute, in each class's own BUILD and TWEAK
class D { has $!k; submethod BUILD(:$!k = "d") { }; method dk { $!k } }
class E is D { has $!k; submethod TWEAK(:$!k = "e") { }; method ek { $!k } }
is E.new.dk ~ E.new.ek ~ E.new(k => 1).dk ~ E.new(k => 1).ek, "de11", "a parameter that is the attribute";

# a private method that awaits is awaited (JavaScript had the promise for a number)
class F { method !p { await start { 5 } }; method f { self!p + 1 } }
class G is F { method !p { await start { 50 } }; method g { self!p + 1 } }
class H { method !q { await start { 7 } }; method h { self!q + 1 } }
is G.new.f ~ " " ~ G.new.g ~ " " ~ H.new.h, "6 51 8", "awaited private methods";

say $bad ?? "FAIL" !! "PASS";
