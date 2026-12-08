# Issue #305: `my @a; @a[0,1]»++` left @a empty, and `%h<a b>»++` and
# `$sethash<a b>»++` changed nothing: the hyper stepped copies of a slice's
# elements whenever one was missing. The class: a write through a slice writes
# every element, making a missing one as `@a[0,1] = …` does — whether a hyper
# postfix or prefix writes it or a zip or cross of an assignment (`Z=`, `X+=`),
# which is a list infix and takes the whole comma list whatever its target.
# Each element steps as the scalar `++`/`--` would (.succ/.pred).
# Siblings: t/siblings/families/slice-write-vivifies.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

my @a; @a[0, 1]»++;
check @a, [1, 1], 'an empty array\'s slice';
my %h; %h<a b>»++;
check %h, {a => 1, b => 1}, 'an empty hash\'s slice';
my %m = a => 1; %m{'a', 'z'}»++;
check %m, {a => 2, z => 1}, 'a slice of present and missing keys';
my $s = SetHash.new; $s<a b>»++;
check $s.keys.sort.List, <a b>, 'a SetHash slice';
my %n; ++«%n<a b>;
check %n, {a => 1, b => 1}, 'the prefix form';
my @d; @d[0, 1]».++;
check @d, [1, 1], 'the method form';
my @g = 1, 2, 3; @g[0, 1] Z= 7, 8;
check @g, [7, 8, 3], 'Z= over a slice takes the whole list';
my @z; @z[0, 1] Z= (7, 8);
check @z, [7, 8], 'Z= makes the elements';
my @b = 1, 2; @b[0, 1] X+= 10, 20;
check @b, [31, 32], 'X+= applies every value';
my $x = 1; $x Z+= 3, 4;
check $x, 4, 'a scalar zip-assign pairs with the first value';
my ($p, $q); ($p, $q) Z= 1, 2;
check ($p, $q), (1, 2), 'a list of scalars';
my @f = False, True; @f»--;
check @f, [False, False], 'False-- stays False';
my @t = "a", "z"; @t»++;
check @t, ["b", "aa"], 'a Str steps as a string';
my %r; my @read = %r<a b>;
check %r.elems, 0, 'a read vivifies nothing';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
