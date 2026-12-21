# An object is built class by class from the root, and each class's turn is its
# BUILD (or its arguments), then the defaults of what has no value yet, then its
# TWEAK. Every default used to run before the first BUILD, so none saw what a
# BUILD or a parent's TWEAK did. And `clone(x => …)` changed the `x` of the most
# derived class alone.
my $bad = 0;
sub is($got, $want, $what) {
    return if $got eq $want;
    say "FAIL: $what: got '$got', want '$want'";
    $bad++;
}

my @o;
class A {
    has $.a = @o.push("Aa").elems;
    has $.x;
    has $.y = $!x + 1;
    submethod BUILD(:$!x = 3) { @o.push("Ab") }
    submethod TWEAK { @o.push("At"); $!x *= 10 }
}
class B is A {
    has $.b = @o.push("Ba").elems;
    has $.z = self.x + 1;
    submethod TWEAK { @o.push("Bt") }
}
my $b = B.new;
is @o.join(" "), "Ab Aa At Ba Bt", "the order";
is $b.y, "4", "a default after its own class's BUILD";
is $b.z, "31", "a default after the parent's BUILD and TWEAK";
is B.new(x => 5).z, "51", "with an argument";
is B.new(z => 7).z, "7", "an argument in the place of the default";

# what a BUILD wrote keeps its value, and its default does not run
my $n = 0;
class C {
    has $.x = ++$n; has @.l = 1, 2; has %.h = a => 1; has $.d = 5;
    submethod BUILD { $!x = 9; @!l.push(3); %!h<b> = 2 }
}
my $c = C.new;
is $c.x ~ $n, "90", "an attribute BUILD assigned";
is $c.l.join(","), "3", "an array BUILD pushed to";
is $c.h.keys.join(","), "b", "a hash BUILD stored into";
is $c.d, "5", "one it left alone";

# a parent's hook does not see the child's part yet
my $seen;
class D { submethod TWEAK { $seen = self.name // "none" } }
class E is D { has $.name = "e" }
is E.new.name ~ $seen, "enone", "a parent's TWEAK and the child's default";
is E.new(name => "f").name ~ $seen, "fnone", "a parent's TWEAK and the child's argument";

# the arguments of a class are stored before any of its defaults runs
class F { has $.y = $!x // "none"; has $.x }
is F.new(x => 1).y ~ F.new.y, "1none", "a default that reads a later attribute";
role R { has $.r = self.v }
class G does R { has $.v = 6 }
is G.new.r, "6", "a role's default reads the class's attribute";

class P { has $.x = 1; method px { $!x } }
class Q is P { has $.x = 2; method qx { $!x } }
my $q = Q.new;
my $k = $q.clone(x => 9);
is $k.x ~ $k.px ~ $k.qx, "999", "clone, in both classes";
is $q.px ~ $q.qx, "12", "the original";

say $bad ?? "FAIL" !! "PASS";
