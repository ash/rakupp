# Per-operation probes. One line a probe:
#
#     name @@ N @@ setup @@ body
#
# ops.zsh writes the program
#
#     SETUP
#     my $s = 0;
#     for ^N -> $i { BODY }
#     say $s;
#
# at N and at 2N, runs both, and reports (cost(2N) - cost(N)) / N: the cost of
# one iteration, with start-up, parsing and SETUP cancelled out. The `base` row
# is the loop with the cheapest body; a row's cost less `base` is its BODY.
# Every probe prints $s, and the lanes must agree on it.
#
# N is chosen so a rakupp run takes roughly 0.05-0.5 s.

# --- the loop itself, scalars, control flow ---------------------------------
base            @@ 2000000 @@ @@ $s += $i
arith           @@ 2000000 @@ @@ $s += $i * 3 + ($i % 7)
num             @@ 2000000 @@ @@ $s += $i * 0.5e0
rat             @@ 300000  @@ @@ $s += $i / 3
bigint          @@ 300000  @@ my $b = 2 ** 100; @@ $s += ($b + $i) % 1000
bool-chain      @@ 2000000 @@ @@ $s++ if $i > 3 && $i < 10 || $i == 20
if-else         @@ 2000000 @@ @@ if $i %% 3 { $s += 1 } else { $s += 2 }
given-when      @@ 1000000 @@ @@ given $i % 4 { when 0 { $s += 1 }; when 1 { $s += 2 }; default { $s += 3 } }
next-if         @@ 2000000 @@ @@ next if $i %% 2; $s += 1
inner-loop3     @@ 500000  @@ @@ loop (my $j = 0; $j < 3; $j++) { $s += $j }
inner-while3    @@ 500000  @@ @@ my $j = 0; while $j < 3 { $s += $j; $j++ }
my-decl         @@ 2000000 @@ @@ my $t = $i + 1; $s += $t
list-assign     @@ 500000  @@ @@ my ($a, $b) = $i, 2; $s += $a + $b
min-max         @@ 1000000 @@ @@ $s += max($i, 3)
junction        @@ 500000  @@ @@ $s++ if $i == 1|2|3
range-match     @@ 1000000 @@ @@ $s++ if $i ~~ 3..5
defined-or      @@ 2000000 @@ my $u; @@ $s += $u // 1
enum            @@ 1000000 @@ enum E <A B C>; @@ $s += B.value

# --- calls --------------------------------------------------------------------
sub-1           @@ 1000000 @@ sub f($a) { $a + 1 } @@ $s += f($i)
sub-return      @@ 1000000 @@ sub f($a) { return $a + 1 } @@ $s += f($i)
sub-typed       @@ 1000000 @@ sub f(Int $a, Int $b --> Int) { $a + $b } @@ $s += f($i, 2)
sub-default     @@ 1000000 @@ sub f($a, $b = 2) { $a + $b } @@ $s += f($i)
sub-named       @@ 500000  @@ sub f(:$a, :$b = 2) { $a + $b } @@ $s += f(a => $i)
sub-slurpy      @@ 500000  @@ sub f(*@a) { @a.elems } @@ $s += f($i, 1, 2)
sub-str         @@ 1000000 @@ sub f(Str $a) { $a.chars } @@ $s += f('hello')
sub-body        @@ 500000  @@ sub f($a) { my $b = $a + 1; if $b > 3 { $b } else { 0 } } @@ $s += f($i)
sub-array-arg   @@ 500000  @@ sub f(@a) { @a[1] }; my @x = 1, 2, 3; @@ $s += f(@x)
sub-ret-list    @@ 300000  @@ sub f($a) { $a, $a + 1 } @@ my ($x, $y) = f($i); $s += $y
multi           @@ 500000  @@ multi f(Int $a) { 1 }; multi f(Str $a) { 2 } @@ $s += f($i)
multi-where     @@ 300000  @@ multi f($a where * > 5) { 1 }; multi f($a) { 2 } @@ $s += f($i)
closure         @@ 1000000 @@ my $f = -> $a { $a + 1 }; @@ $s += $f($i)
closure-capture @@ 1000000 @@ my $k = 3; my $f = -> $a { $a + $k }; @@ $s += $f($i)
block-topic     @@ 1000000 @@ my $f = { $_ + 1 }; @@ $s += $f($i)
whatever-code   @@ 1000000 @@ my $f = * + 1; @@ $s += $f($i)
amp-sub         @@ 1000000 @@ my &f = sub ($a) { $a + 1 }; @@ $s += f($i)
state-var       @@ 500000  @@ sub f { state $n = 0; $n++ } @@ $s += f()
dynamic-var     @@ 500000  @@ my $*D = 1; sub f { $*D } @@ $s += f()
recurse-10      @@ 100000  @@ sub f($n) { $n == 0 ?? 0 !! 1 + f($n - 1) } @@ $s += f(10)

# --- objects ------------------------------------------------------------------
new-2           @@ 300000  @@ class P { has $.x; has $.y } @@ my $p = P.new(x => $i, y => 2); $s += 1
new-typed       @@ 300000  @@ class P { has Int $.x = 0; has Str $.name = 'a'; has @.list } @@ my $p = P.new(x => $i); $s += 1
new-build       @@ 200000  @@ class P { has $.x; has $.y; submethod TWEAK { $!y = $!x + 1 } } @@ my $p = P.new(x => $i); $s += 1
accessor        @@ 1000000 @@ class P { has $.x; has $.y }; my $p = P.new(x => 1, y => 2); @@ $s += $p.x
method          @@ 1000000 @@ class P { has $.x; has $.y; method sum { $!x + $!y } }; my $p = P.new(x => 1, y => 2); @@ $s += $p.sum
method-arg      @@ 1000000 @@ class P { has $.x; method add($d) { $!x + $d } }; my $p = P.new(x => 1); @@ $s += $p.add($i)
method-self     @@ 500000  @@ class P { has $.x; has $.y; method sum { self.x + self.y } }; my $p = P.new(x => 1, y => 2); @@ $s += $p.sum
method-dollar   @@ 500000  @@ class P { has $.x; has $.y; method sum { $.x + $.y } }; my $p = P.new(x => 1, y => 2); @@ $s += $p.sum
method-private  @@ 500000  @@ class P { has $.x; method !h { $!x }; method pub { self!h } }; my $p = P.new(x => 1); @@ $s += $p.pub
attr-incr       @@ 1000000 @@ class P { has $.x = 0; method bump { $!x++ } }; my $p = P.new; @@ $p.bump; $s += 1
attr-rw         @@ 500000  @@ class P { has $.x is rw }; my $p = P.new(x => 1); @@ $p.x = $i; $s += 1
inherit-3       @@ 500000  @@ class A { method m { 1 } }; class B is A {}; class C is B {}; my $c = C.new; @@ $s += $c.m
role-method     @@ 500000  @@ role R { method m { 1 } }; class C does R {}; my $c = C.new; @@ $s += $c.m
multi-method    @@ 300000  @@ class C { multi method m(Int $a) { 1 }; multi method m(Str $a) { 2 } }; my $c = C.new; @@ $s += $c.m($i)
class-method    @@ 500000  @@ class C { method k($a) { $a + 1 } } @@ $s += C.k($i)
type-Int        @@ 1000000 @@ @@ $s++ if $i ~~ Int
type-user       @@ 1000000 @@ class P {}; my $p = P.new; @@ $s++ if $p ~~ P
type-name       @@ 500000  @@ class P {}; my $p = P.new; @@ $s += $p.^name.chars
user-infix      @@ 300000  @@ class V { has $.n }; multi infix:<+>(V $a, V $b) { V.new(n => $a.n + $b.n) }; my $v = V.new(n => 1); @@ $s += ($v + $v).n
obj-gist        @@ 100000  @@ class P { has $.x; has $.y }; my $p = P.new(x => 1, y => 2); @@ $s += $p.gist.chars

# --- arrays and hashes --------------------------------------------------------
arr-read        @@ 1000000 @@ my @a = ^1000; @@ $s += @a[$i % 1000]
arr-write       @@ 1000000 @@ my @a = ^1000; @@ @a[$i % 1000] = $i; $s += 1
arr-incr        @@ 1000000 @@ my @a = 0 xx 1000; @@ @a[$i % 1000]++; $s += 1
arr-push        @@ 1000000 @@ my @b; @@ @b.push: $i; $s += 1
arr-push-pop    @@ 500000  @@ my @b = 1, 2, 3; @@ @b.push: $i; $s += @b.pop
arr-shift-push  @@ 500000  @@ my @b = ^100; @@ @b.push: @b.shift; $s += 1
arr-elems       @@ 1000000 @@ my @a = ^1000; @@ $s += @a.elems
arr-2d          @@ 500000  @@ my @m = [1, 2, 3], [4, 5, 6]; @@ $s += @m[$i % 2][1]
arr-slice       @@ 300000  @@ my @a = ^1000; @@ $s += @a[1 .. 3].elems
arr-new         @@ 300000  @@ @@ my @t = $i, 2, 3; $s += @t.elems
arr-native      @@ 1000000 @@ my int @a = ^1000; @@ $s += @a[$i % 1000]
for-array-100   @@ 20000   @@ my @a = ^100; @@ for @a { $s += $_ }
for-range-100   @@ 20000   @@ @@ for ^100 { $s += $_ }
hash-read       @@ 1000000 @@ my %h = (^1000).map: { "k$_" => $_ }; my @k = %h.keys; @@ $s += %h{@k[$i % 1000]}
hash-read-lit   @@ 1000000 @@ my %h = a => 1, b => 2, c => 3; @@ $s += %h<b>
hash-write      @@ 1000000 @@ my %h = (^1000).map: { "k$_" => $_ }; my @k = %h.keys; @@ %h{@k[$i % 1000]} = $i; $s += 1
hash-exists     @@ 1000000 @@ my %h = (^1000).map: { "k$_" => $_ }; my @k = %h.keys; @@ $s++ if %h{@k[$i % 1000]}:exists
hash-incr-int   @@ 1000000 @@ my %c; @@ %c{$i % 1000}++; $s += 1
hash-new        @@ 200000  @@ @@ my %t = a => $i, b => 2; $s += %t<a>
hash-kv-100     @@ 10000   @@ my %h = (^100).map: { "k$_" => $_ }; @@ for %h.kv -> $k, $v { $s += $v }
hash-keys-100   @@ 10000   @@ my %h = (^100).map: { "k$_" => $_ }; @@ for %h.keys { $s += 1 }
hash-pairs-100  @@ 10000   @@ my %h = (^100).map: { "k$_" => $_ }; @@ for %h { $s += .value }
hash-sort-100   @@ 5000    @@ my %h = (^100).map: { "k$_" => $_ }; @@ $s += %h.sort(*.value)[0].value
set-elem        @@ 500000  @@ my $set = set <a b c d>; @@ $s++ if 'c' ∈ $set
pair            @@ 500000  @@ @@ my $p = $i => 2; $s += $p.value

# --- list operations: one row is 100 elements --------------------------------
map-block-100   @@ 10000   @@ my @a = ^100; @@ $s += @a.map({ $_ * 2 }).sum
map-pointy-100  @@ 10000   @@ my @a = ^100; @@ $s += @a.map(-> $x { $x * 2 }).sum
map-whatever-100 @@ 10000  @@ my @a = ^100; @@ $s += @a.map(* * 2).sum
grep-block-100  @@ 10000   @@ my @a = ^100; @@ $s += @a.grep({ $_ %% 2 }).elems
grep-type-100   @@ 10000   @@ my @a = ^100; @@ $s += @a.grep(Int).elems
first-100       @@ 10000   @@ my @a = ^100; @@ $s += @a.first(* > 90)
sum-100         @@ 50000   @@ my @a = ^100; @@ $s += @a.sum
reduce-100      @@ 10000   @@ my @a = ^100; @@ $s += [+] @a
reduce-block-100 @@ 5000   @@ my @a = ^100; @@ $s += @a.reduce({ $^a + $^b })
sort-100        @@ 5000    @@ my @r = (^100).map: { ($_ * 37) % 101 }; @@ $s += @r.sort[0]
sort-by-100     @@ 5000    @@ my @r = (^100).map: { ($_ * 37) % 101 }; @@ $s += @r.sort({ -$_ })[0]
sort-cmp-100    @@ 2000    @@ my @r = (^100).map: { ($_ * 37) % 101 }; @@ $s += @r.sort({ $^b <=> $^a })[0]
join-100        @@ 10000   @@ my @a = ^100; @@ $s += @a.join(',').chars
reverse-100     @@ 10000   @@ my @a = ^100; @@ $s += @a.reverse[0]
unique-100      @@ 5000    @@ my @a = (^100).map: * % 10; @@ $s += @a.unique.elems
zip-100         @@ 5000    @@ my @a = ^100; @@ $s += (@a Z+ @a).sum
hyper-100       @@ 5000    @@ my @a = ^100; @@ $s += (@a »+» 1).sum
range-map-100   @@ 10000   @@ @@ $s += (1 .. 100).map(* + 1).sum
gather-10       @@ 30000   @@ @@ $s += (gather { take $_ for ^10 }).elems
seq-gen-10      @@ 30000   @@ @@ $s += (1, 2, 4 ... *)[10]
flat-100        @@ 5000    @@ my @a = ^50; @@ $s += (|@a, |@a).elems
classify-100    @@ 2000    @@ my @a = ^100; @@ $s += @a.classify(* % 3).elems
max-by-100      @@ 5000    @@ my @a = ^100; @@ $s += @a.max(-*)

# --- strings ------------------------------------------------------------------
str-concat      @@ 1000000 @@ @@ my $t = 'ab' ~ $i; $s += 1
str-append      @@ 1000000 @@ my $t = ''; @@ $t ~= 'ab'; $s += 1
str-interp      @@ 500000  @@ @@ $s += "x{$i}y$i".chars
str-chars       @@ 1000000 @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.chars
str-substr      @@ 1000000 @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.substr($i % 100, 3).chars
str-substr-uni  @@ 500000  @@ my $t = 'héllo wörld föo bär ' x 10; @@ $s += $t.substr($i % 100, 3).chars
str-index       @@ 1000000 @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.index('foo')
str-contains    @@ 1000000 @@ my $t = 'hello world foo bar ' x 10; @@ $s++ if $t.contains('bar')
str-eq          @@ 1000000 @@ my $t = 'hello world'; my $u = 'hello worle'; @@ $s++ if $t eq $u
str-cmp         @@ 1000000 @@ my $t = 'hello world'; my $u = 'hello worle'; @@ $s++ if $t lt $u
str-split       @@ 100000  @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.split(' ').elems
str-words       @@ 100000  @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.words.elems
str-comb        @@ 50000   @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.comb.elems
str-uc          @@ 300000  @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.uc.chars
str-trim-lc     @@ 300000  @@ my $t = '  Hello World  '; @@ $s += $t.trim.lc.chars
str-flip        @@ 300000  @@ my $t = 'hello world foo bar'; @@ $s += $t.flip.chars
str-x           @@ 500000  @@ @@ $s += ('ab' x 5).chars
str-ord-chr     @@ 1000000 @@ @@ $s += chr(65 + $i % 26).ord
int-to-str      @@ 1000000 @@ @@ $s += (~$i).chars
str-to-int      @@ 1000000 @@ my $t = '12345'; @@ $s += +$t
num-to-str      @@ 300000  @@ @@ $s += (~($i * 1.5e0)).chars
rat-to-str      @@ 200000  @@ @@ $s += (~($i / 7)).chars
sprintf         @@ 200000  @@ @@ $s += sprintf('%05d-%s', $i, 'x').chars
fmt             @@ 200000  @@ @@ $s += $i.fmt('%08.3f').chars
str-trans       @@ 100000  @@ my $t = 'hello world foo bar'; @@ $s += $t.trans('o' => '0').chars
str-subst-lit   @@ 100000  @@ my $t = 'hello world foo bar'; @@ $s += $t.subst('o', '0', :g).chars
str-lines       @@ 50000   @@ my $t = "one two\nthree four\nfive six\n" x 5; @@ $s += $t.lines.elems
str-starts      @@ 1000000 @@ my $t = 'hello world'; @@ $s++ if $t.starts-with('hell')

# --- regexes and grammars -----------------------------------------------------
re-literal      @@ 300000  @@ my $t = 'hello world foo bar'; @@ $s++ if $t ~~ /foo/
re-miss         @@ 300000  @@ my $t = 'hello world foo bar ' x 10; @@ $s++ if $t ~~ /xyz/
re-anchored     @@ 300000  @@ my $t = 'hello'; @@ $s++ if $t ~~ /^ <[a..z]>+ $/
re-capture      @@ 200000  @@ my $t = 'abc 123-xyz'; @@ if $t ~~ /(\d+) '-' (\w+)/ { $s += $0 }
re-named        @@ 200000  @@ my $t = 'abc 123-xyz'; @@ if $t ~~ / $<n>=(\d+) / { $s += $<n> }
re-alt          @@ 200000  @@ my $t = 'hello world 42'; @@ $s++ if $t ~~ / 'xyz' | 'abc' | \d+ /
re-var          @@ 200000  @@ my $t = 'hello world foo bar'; my $re = rx/ w \w+ /; @@ $s++ if $t ~~ $re
re-interp       @@ 200000  @@ my $t = 'hello world foo bar'; my $w = 'foo'; @@ $s++ if $t ~~ / $w /
re-subst-g      @@ 100000  @@ my $t = 'hello world foo bar'; @@ $s += $t.subst(/o/, '0', :g).chars
re-s-op         @@ 100000  @@ @@ my $t = 'hello world foo bar'; $t ~~ s:g/o/0/; $s += $t.chars
re-comb         @@ 50000   @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.comb(/\w+/).elems
re-match-g      @@ 50000   @@ my $t = 'hello world foo bar ' x 10; @@ $s += ($t ~~ m:g/\w+/).elems
re-split        @@ 50000   @@ my $t = 'hello world foo bar ' x 10; @@ $s += $t.split(/\s+/).elems
re-grep-100     @@ 5000    @@ my @w = (^100).map: { "w$_" }; @@ $s += @w.grep(/7/).elems
grammar-small   @@ 50000   @@ grammar G { token TOP { <num> '+' <num> }; token num { \d+ } } @@ $s++ if G.parse('12+34')
grammar-actions @@ 30000   @@ grammar G { token TOP { <num> '+' <num> }; token num { \d+ } }; class A { method TOP($/) { make $<num>[0].made + $<num>[1].made }; method num($/) { make +$/ } } @@ $s += G.parse('12+34', actions => A).made
grammar-rule    @@ 20000   @@ grammar G { rule TOP { <word>+ }; token word { \w+ } } @@ $s++ if G.parse('alpha beta gamma delta')

# --- exceptions, dynamic things, output ---------------------------------------
try-ok          @@ 1000000 @@ @@ try { $s += 1 }
try-die         @@ 100000  @@ @@ try { die 'x' }; $s += 1
catch-block     @@ 100000  @@ @@ { die 'x'; CATCH { default { $s += 1 } } }
fail-orelse     @@ 100000  @@ sub f { fail 'x' } @@ $s += (f() // 1)
eval-str        @@ 5000    @@ use MONKEY-SEE-NO-EVAL; @@ $s += EVAL '1 + 1'
say-int         @@ 500000  @@ @@ say $i; $s += 1
put-interp      @@ 300000  @@ @@ put "line $i of many"; $s += 1
date            @@ 20000   @@ @@ $s += Date.new(2026, 1, 1 + $i % 28).day-of-week
now             @@ 200000  @@ @@ $s += 1 if now.Num > 0

# --- shapes the code review pointed at ----------------------------------------
builtin-sub     @@ 1000000 @@ @@ $s += abs($i)
chain-compare   @@ 1000000 @@ @@ $s++ if 0 <= $i < 10
typed-store-str @@ 1000000 @@ my Str $t = 'a'; @@ $t = 'b'; $s += 1
sub-class-type  @@ 500000  @@ class P {}; my $p = P.new; sub f(P $a) { 1 } @@ $s += f($p)
sub-smiley      @@ 500000  @@ sub f(Int:D $a) { 1 } @@ $s += f($i)
sub-is-copy     @@ 500000  @@ sub f($a is copy) { $a++; $a } @@ $s += f($i)
method-named    @@ 500000  @@ class P { method n(:$v) { 1 } }; my $p = P.new; @@ $s += $p.n(:v)
method-override @@ 500000  @@ class A { method m { 1 } }; class D is A { method m { 2 } }; my $d = D.new; @@ $s += $d.m
method-ret-type @@ 500000  @@ class P { method m(--> Int) { 1 } }; my $p = P.new; @@ $s += $p.m
new-custom      @@ 200000  @@ class B { has $.x; method new($x) { self.bless(:$x) } } @@ my $b = B.new($i); $s += 1
multi-literal   @@ 300000  @@ multi f(0) { 0 }; multi f(Int $n) { 1 } @@ $s += f($i)
obj-isa         @@ 500000  @@ class P {}; my $p = P.new; @@ $s++ if $p.isa(P)
obj-defined     @@ 500000  @@ class P {}; my $p = P.new; @@ $s++ if $p.defined
obj-WHAT        @@ 500000  @@ class P {}; my $p = P.new; @@ $s++ if $p.WHAT === P
arr-end         @@ 1000000 @@ my @a = ^1000; @@ $s += @a.end
arr-tail        @@ 300000  @@ my @a = 1, 2, 3; @@ $s += @a.tail
hash-keys-small @@ 300000  @@ my %h = a => 1, b => 2; @@ $s += %h.keys.elems
str-contains-s  @@ 1000000 @@ my $t = 'hello world'; @@ $s++ if $t.contains('wor')
int-sqrt        @@ 1000000 @@ @@ $s += $i.sqrt.Int
map-next-100    @@ 2000    @@ my @a = ^100; @@ $s += @a.map({ next if $_ %% 2; $_ }).elems
reduce-op-100   @@ 10000   @@ my @a = ^100; @@ $s += @a.reduce(&[+])
eqv-int         @@ 500000  @@ @@ $s++ if $i eqv $i
re-code-assert  @@ 20000   @@ my $t = 'abc12'; @@ $s++ if $t ~~ / (\d+) <?{ $0 > 5 }> /
re-my-token     @@ 50000   @@ my token d { \d }; my $t = '1234567890'; @@ $s++ if $t ~~ / ^ <d>+ $ /
fh-say          @@ 100000  @@ my $h = $*TMPDIR.add("perf-ops-$*PID.txt").open(:w); END { $h.close; $h.path.unlink } @@ $h.say($i); $s += 1
arr-end-list    @@ 1000000 @@ my @a = 1, 2, 3; @@ $s += @a.end
