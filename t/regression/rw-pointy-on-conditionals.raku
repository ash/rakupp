# `<-> $x` binds the container of what a statement was given, on every
# statement that takes a pointy block and not on `for` alone. A condition that
# has no container is refused, and it is evaluated once.
use Test;

{
    my $s = 5;
    if $s <-> $x { $x = 1 }
    is $s, 1, 'if';
    given $s <-> $x { $x = 2 }
    is $s, 2, 'given';
    with $s <-> $x { $x = 3 }
    is $s, 3, 'with';
    $s = 0;
    unless $s <-> $x { $x = 4 }
    is $s, 4, 'unless';
    my $u;
    without $u <-> $x { $x = 5 }
    is $u, 5, 'without';
}
{
    my ($f, $t, $u) = 0, 5, Any;
    if $f { } elsif $t <-> $x { $x = 6 }
    is $t, 6, 'elsif';
    if $f { } else <-> $x { $x = 7 }
    is $f, 7, 'else after if';
    with $u { } orwith $t <-> $x { $x = 8 }
    is $t, 8, 'orwith';
    with $u { } else <-> $x { $x = 9 }
    is $u, 9, 'else after with';
}
{
    my $s = 3;
    while $s <-> $x { $x-- }
    is $s, 0, 'while';
    until $s <-> $x { $x++ }
    is $s, 1, 'until';
}
{
    class C { has Int $.n is rw = 5 }
    my $o = C.new;
    my @a = 1, 2;
    my %h;
    if @a[1] <-> $x { $x = 7 }
    is-deeply @a, [1, 7], 'an element';
    given %h<k> <-> $x { $x = 7 }
    is-deeply %h, {k => 7}, 'a key made by the store';
    if $o.n <-> $x { $x++ }
    is $o.n, 6, 'an attribute';
    dies-ok { given $o.n <-> $x { $x = 'a' } }, "...which keeps its type";
    is $o.n, 6, '...and its value';
}
{
    my $calls = 0;
    my $v = 5;
    sub place is rw { $calls++; $v }
    if place() <-> $x { $x = 2 }
    is "$calls $v", '1 2', 'the condition is evaluated once';
    my @a = 5, 6, 7;
    my $i = 0;
    if @a[$i++] -> $x is rw { $x = 0 }
    is "@a[] $i", '0 6 7 1', '...and so is a subscript, with `is rw`';
    if $calls && @a[$i++] <-> $x { $x = 1 }
    is "@a[] $i", '0 1 7 2', '...and the right side of `&&`';
    if ($v += 1) <-> $x { $x *= 10 }
    is $v, 30, 'an assignment gives its variable';
}
{
    my $s = 5;
    if $s <-> Int $x where * > 3 { $x = 1 }
    is $s, 1, 'a typed parameter';
    if $s <-> \x { x = 2 }
    is $s, 2, 'a sigilless one';
    if $s <-> $x is copy { $x = 3 }
    is $s, 3, 'there is no copy to make';
}
{
    my sub refused(&c) { throws-like &c, X::Parameter::RW, "refused: " ~ ++$ }
    refused { if 5 <-> $x { } }
    refused { given 5 <-> $x { } }
    refused { my @a = 1, 2; if @a <-> $x { } }
    refused { my $s = 1; if $s + 1 <-> $x { } }
    refused { if 5 -> $x is rw { } }
    refused { my $s = 5; -> $p { if $p <-> $x { } }($s) }
}

done-testing;
