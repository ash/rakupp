# Regression: `%h<a b> = 1, 2` on a class's own Associative called ASSIGN-KEY
# once, with the list as the key (#420), and an assignment never asked the
# program's own `postcircumfix:<{ }>` (#421). Beside them, `$x := $h<k>` replaced
# the object with an empty Hash. The siblings are in a-name-bound-to-an-object-s-element,
# t/siblings/families/an-object-s-slice-is-stored-key-by-key.txt and
# a-program-s-own-subscript-takes-the-assignment.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

my @log;
class Slices does Associative {
    method AT-KEY($k)         { Nil }
    method EXISTS-KEY($k)     { False }
    method ASSIGN-KEY($k, $v) { @log.push: "$k=$v" }
}
my %s := Slices.new;
%s<a b> = 1, 2;
ck @log.join(' '), 'a=1 b=2', 'ASSIGN-KEY for each key';

# Rakudo 2026.12 refuses this one, having no candidate for three arguments;
# the releases before it assign to the Proxy, and so does Raku++
class Loud does Associative {
    has %.data;
    method AT-KEY($k) { %!data{$k} }
}
multi postcircumfix:<{ }>(Loud:D \h, \key, :$loud!) is raw {
    Proxy.new:
        FETCH => method { h.data{key} },
        STORE => method (\new) { h.data{key} = new.uc }
}
my $h = Loud.new;
$h<a>:loud = "hi";
ck $h<a>, 'HI', 'an adverbed assignment goes through the Proxy';
$h<a>:loud ~= " there";
ck $h<a>, 'HI THERE', 'and so does an op-assignment';
$h{"b"}:loud = "ho";
ck $h<b>, 'HO', 'with braces';

# …and a candidate with room for the value takes it
class Both does Associative { has %.data; method AT-KEY($k) { %!data{$k} } }
multi postcircumfix:<{ }>(Both:D \h, \key, *%a) is raw { h.data{key} }
multi postcircumfix:<{ }>(Both:D \h, \key, \value, *%a) is raw { h.data{key} = "three:{value}:{%a.keys}" }
my $b = Both.new;
$b<a>:new = 1;
ck $b.data<a>, 'three:1:new', 'three arguments';

# binding a name to an object's element leaves the object what it is
class Bound does Associative { has %.data; method AT-KEY($k) is raw { %!data{$k} } }
my $o = Bound.new(data => { k => 1 });
my $x := $o<k>;
$x = 7;
ck $o.^name, 'Bound', 'a bind does not replace the object';
ck $o.data<k>, 7, 'and the name is the element';

say $fails ?? "$fails FAILED" !! 'PASS';
exit $fails ?? 1 !! 0;
