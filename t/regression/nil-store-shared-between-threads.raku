# Every store to a slot that threads share takes the slot's lock. The ones
# below did not, so two threads storing at once both released the value the
# slot held, and the process crashed. The first was the store of Nil, which
# resets a container to its default (#394: DBIish resets its driver's last
# error after every query).
use Test;
plan 13;

class LongClassNameForTheType { }
class P { has LongClassNameForTheType $!e; method pset($e) { $!e = $e } }
class C is P {
    has LongClassNameForTheType $!e;          # (both classes have a private $!e)
    has LongClassNameForTheType @.t;
    has LongClassNameForTheType %.u;
    method set($e) { $!e = $e }
    method get     { $!e }
    method elems-reset { @!t[0] = Nil; %!u<k> = Nil }
}

sub hammer(&body) { await (^8).map: { start { body($_) for ^4000 } }; True }

my LongClassNameForTheType @a;
my LongClassNameForTheType %h;
my $o = C.new;
hammer { @a[0] = Nil };
is-deeply @a[0], LongClassNameForTheType, 'an array element reset from many threads';
hammer { %h<k> = Nil };
is-deeply %h<k>, LongClassNameForTheType, 'a hash element';
hammer { $o.set(Nil); $o.pset(Nil) };
is-deeply $o.get, LongClassNameForTheType, 'an attribute whose name the parent class has too';
hammer { $o.elems-reset };
is-deeply $o.t[0], LongClassNameForTheType, 'an element of an array attribute';
is-deeply $o.u<k>, LongClassNameForTheType, 'an element of a hash attribute';
my $x = '';
hammer { $x = "a string long enough to have a body"; $x [~]= $_ };
ok $x.starts-with('a string long'), 'a bracketed compound assignment';

my $long = 'a string long enough to have a body';
my ($y, $z);
hammer { ($y, $z) = "$long $_", "$long $_" };
ok $y.starts-with($long) && $z.starts-with($long), 'a list assignment';
my @s = $long, $long;
hammer { @s[0, 1] = "$long $_", "$long $_" };
ok @s.elems == 2 && @s[1].starts-with($long), 'an array slice';
my %s = a => $long, b => $long;
hammer { %s<a b> = "$long $_", "$long $_" };
ok %s.elems == 2 && %s<b>.starts-with($long), 'a hash slice';
hammer { $y = "$long $_"; $y .= uc };
ok $y.lc.starts-with($long), 'a method call that assigns, .=';
hammer { $y = "$long $_"; $y ~~ s/long/short/ };
ok $y.starts-with('a string'), 'a substitution';
hammer { $y = 'a' x 30; $y++ };
is $y.chars, 30, 'an increment of a string';
hammer { $y = "$long $_"; undefine $y };
pass 'undefine';
