# What `--exe` answered otherwise than the interpreter (t/siblings, tiers exe and
# exe-O). Interpreted and compiled, each line has one answer.
my @bad;
sub check($got, $want, $what) { @bad.push("$what: got {$got.raku}, want {$want.raku}") unless $got.raku eq $want.raku }
sub died(&c) { my $r = try c(); $! ?? $!.message !! "lived: $r" }

# named arguments
sub needs($x, :$by!) { $x }
sub renamed(:a(:$b)!) { $b }
my %zz = zz => 1;
my %none;
check died({ needs(1, |%none) }), "Required named parameter 'by' not passed", 'a missing one';
check died({ needs(1, |%zz, by => 2) }), "Unexpected named argument 'zz' passed", 'an unknown one';
check renamed(|%(a => 3)), 3, 'by its other name';
check died({ renamed(|%none) }), "Required named parameter 'a' not passed", 'the name a caller uses';
check died({ (sub { 1 })(foo => 1) }), "Unexpected named argument 'foo' passed", 'an anonymous sub';

# a slice in a slice
my @a = <a b c d>;
my $i = ((2, 3), 1);
check @a[$i.list], (('c', 'd'), 'b'), 'a list among the indexes';

# a start past int64
my $big = 100000000000000000000;
check ($big..Inf)[^2], ($big, $big + 1), 'a big start';
check (9223372036854775807 ^.. Inf)[1], 9223372036854775809, 'an excluded one at the edge';

# a Failure as a number
my $f = Failure.new('x');
$f.so;
check +$f, NaN, 'a handled one';
check died({ -Failure.new('y') }), 'y', 'an unhandled one';

# a class
class C {
    has Int %!h;
    has Regex $.r = /a/;
    has $.n is rw = 1;
    method set(%v) { %!h = %v; %!h.elems }
    method m { }
}
my $c = C.new;
check died({ $c.set({ k => 'x' }) }).contains('expected Int'), True, 'a typed hash';
check so('ba' ~~ $c.r), True, 'a regex as a default';
check C.can('m')[0].package.^name, 'C', 'the package of a method';
my $calls = 0;
sub it { $calls++; $c }
it().n += 2;
check "{$c.n} $calls", '3 1', 'the object of an op-assign, found once';

# what is called, and the right side of an R operator, come first
my $o = '';
sub t($n, $v) { $o ~= $n; $v }
sub g { $o ~= 'g'; -> $x { $x } }
g()(t('a', 1));
my $d = t('l', 1) R- t('r', 2);
check $o, 'garl', 'the order';

check { $_ // 7 }.assuming(4)(), 4, 'a primed block';
check died({ { $_ }.assuming(4)(5) }).starts-with('Too many positionals'), True, '…takes no more';
check (5 ~~ (*)), True, 'the star in parentheses';

.say for @bad;
exit 1 if @bad;
say 'PASS';
