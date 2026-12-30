# Regression: `C[k] op= EXPR` made the element and then ran EXPR, wherever the
# container was not plain enough for the element lane (a native array, a packed
# one after `.pop`, `is default`, a nested subscript, an object that is a Hash):
#
#     my num @a = 1e0, 2e0;
#     try { @a[5] += die 'x' };  say @a.elems;    # 2, was 6
#     @a[3] += @a.elems;         say @a[3];       # 2, was 4
#
# The second is a wrong number with nothing dying: EXPR saw the new element.
# `@g[1][2] = die` left a row behind in the same way.
#
# The element is made after EXPR now, with the keys as they were before it, and
# taken back when the operator itself then dies (src/HeldPlaces.cpp, LateElem).
# The sibling probes are in
# t/siblings/families/an-op-assignment-that-dies-leaves-the-container.txt.
#
# Contract: exit 0 + last line PASS. Passes under both engines (Rakudo 2026.12).

my $fails = 0;
sub check(Str $desc, $got, $want) {
    if $got.raku eq $want.raku { say "ok - $desc" }
    else { $fails++; say "not ok - $desc: got {$got.raku.substr(0, 90)}, want {$want.raku.substr(0, 90)}" }
}
sub infix:<fail-on>($a, $b) { die 'refused' }

{
    my num @n = 1e0, 2e0; my int @i = 1, 2; my str @s = 'a', 'b';
    try { @n[5] += die 'x' }; try { @i[5] -= die 'x' }; try { @s[5] ~= die 'x' };
    check 'native arrays keep their length', (@n.elems, @i.elems, @s.elems), (2, 2, 2);
    try { @n[4] fail-on= 1 };
    check '…when the operator dies too', @n.elems, 2;
}
{
    my @p = 1e0 xx 9; @p.pop;
    try { @p[8] += die 'x' }; try { @p[12] *= die 'x' };
    check 'a packed array after .pop', @p.elems, 8;
}
{
    my num @n = 1e0, 2e0;
    @n[3] += @n.elems;
    check 'the right side does not see the element', (@n[3], @n.elems), (2e0, 4);
    my $i = 2; @n[$i] += ++$i;
    check 'the key is the one before the right side ran', (@n[2], @n.elems), (3e0, 4);
}
{
    my (%h, @g);
    try { %h<a><b> += die 'x' }; try { %h<a><b> //= die 'x' }; try { %h<a><b> = die 'x' };
    try { %h<a><b> fail-on= 1 };
    try { @g[1][2] ~= die 'x' }; try { @g[1][2] = die 'x' }; try { @g[1;2] += die 'x' };
    check 'nothing on the way to a nested one', (%h.elems, @g.elems), (0, 0);
    %h<a><b> += 1; %h<a><b> += 2; @g[1][1] ||= 7; @g[1][1] ||= 8;
    check '…and it is made when there is a value', (%h<a><b>, @g[1][1], @g.elems), (3, 7, 2);
}
{
    my @c = 1, 2; @c[2] += do { @c.push(5); 1 };
    my @g = [1], [2]; my $i = 0; @g[$i][$i + 1] += do { $i = 1; 5 };
    check 'a right side that makes the element, or moves the index', (@c, @g), ([1, 2, 1], [[1, 5], [2]]);
}
{
    my $order = '';
    sub k($n) { $order ~= "k$n "; $n }
    sub v($n) { $order ~= 'v '; $n }
    my num @a; @a[k(2)] += v(1e0); my %h; %h{k(1)}{k(2)} += v(1); %h{k(1)}{k(2)} //= v(1);
    check 'keys first, once each, then the value', $order, 'k2 v k1 k2 v k1 k2 ';
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
