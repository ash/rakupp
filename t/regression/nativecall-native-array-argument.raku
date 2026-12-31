# Regression: a native array given to C, `array[num64]` and the like.
#
# A native sub with a parameter of the type `array[T]` ended the process with
# signal 11. The marshaller had no arm for an Array, so the integer one took it
# and passed the NUMBER OF ELEMENTS as the address: `memcmp(@a, @a, 2)` read
# from address 2. A list given to a `CArray`, `Blob` or `Pointer` parameter went
# the same way. Rakudo hands C the array's own memory, and refuses the lists.
#
# What C writes has to be in the array afterwards, for every variable that holds
# it. A full-width `int` / `num` array is packed and C gets its words; any other
# goes there as a copy at its width, and what C changed is stored back. Both are
# checked here, and an array that a callback unpacks while C has its words.
#
# Everything here holds on Rakudo, too.
# Contract: exit 0 + last line PASS.
use NativeCall;
my @fail;
sub ok($desc, $got, $want = True) { @fail.push("$desc: got {$got.raku}, want {$want.raku}") unless $got eqv $want }
sub message(&code) { my $r = try { code(); 'it lives' }; $r // $!.message.lines[0] }

sub cpy-int8(array[int8], array[int8], size_t)       is native is symbol('memcpy') {*}
sub cpy-uint8(array[uint8], array[uint8], size_t)    is native is symbol('memcpy') {*}
sub cpy-int16(array[int16], array[int16], size_t)    is native is symbol('memcpy') {*}
sub cpy-uint16(array[uint16], array[uint16], size_t) is native is symbol('memcpy') {*}
sub cpy-int32(array[int32], array[int32], size_t)    is native is symbol('memcpy') {*}
sub cpy-uint32(array[uint32], array[uint32], size_t) is native is symbol('memcpy') {*}
sub cpy-int64(array[int64], array[int64], size_t)    is native is symbol('memcpy') {*}
sub cpy-uint64(array[uint64], array[uint64], size_t) is native is symbol('memcpy') {*}
sub cpy-int(array[int], array[int], size_t)          is native is symbol('memcpy') {*}
sub cpy-uint(array[uint], array[uint], size_t)       is native is symbol('memcpy') {*}
sub cpy-num32(array[num32], array[num32], size_t)    is native is symbol('memcpy') {*}
sub cpy-num64(array[num64], array[num64], size_t)    is native is symbol('memcpy') {*}
sub cpy-num(array[num], array[num], size_t)          is native is symbol('memcpy') {*}
sub cmp(array[uint8], array[uint8], size_t --> int32) is native is symbol('memcmp') {*}

# ---- every element type, there and back
{ my int8   @a = 1, -2, 127;        my int8   @b = 0, 0, 0; cpy-int8(@b, @a, 3);    ok 'int8',   @b.List, @a.List }
{ my uint8  @a = 1, 2, 255;         my uint8  @b = 0, 0, 0; cpy-uint8(@b, @a, 3);   ok 'uint8',  @b.List, @a.List }
{ my int16  @a = 1, -300, 32767;    my int16  @b = 0, 0, 0; cpy-int16(@b, @a, 6);   ok 'int16',  @b.List, @a.List }
{ my uint16 @a = 1, 300, 65535;     my uint16 @b = 0, 0, 0; cpy-uint16(@b, @a, 6);  ok 'uint16', @b.List, @a.List }
{ my int32  @a = 1, -70000, 2**31 - 1; my int32 @b = 0, 0, 0; cpy-int32(@b, @a, 12);   ok 'int32',  @b.List, @a.List }
{ my uint32 @a = 1, 70000, 2**32 - 1; my uint32 @b = 0, 0, 0; cpy-uint32(@b, @a, 12);  ok 'uint32', @b.List, @a.List }
{ my int64  @a = 1, -2, 2**63 - 1;  my int64  @b = 0, 0, 0; cpy-int64(@b, @a, 24);  ok 'int64',  @b.List, @a.List }
{ my $a = array[uint64].new(1, 2, 2**64 - 1); my uint64 @b = 0, 0, 0; cpy-uint64(@b, $a, 24); ok 'uint64', @b.List, (1, 2, 2**64 - 1) }
{ my int    @a = 1, -2, 2**62;      my int    @b = 0, 0, 0; cpy-int(@b, @a, 24);    ok 'int',    @b.List, @a.List }
{ my uint   @a = 1, 2, 3;           my uint   @b = 0, 0, 0; cpy-uint(@b, @a, 24);   ok 'uint',   @b.List, @a.List }
{ my num32  @a = 1.5e0, -2.25e0;    my num32  @b = 0e0, 0e0; cpy-num32(@b, @a, 8);  ok 'num32',  @b.List, (1.5e0, -2.25e0) }
{ my num64  @a = 1.5e0, -2.1e0;     my num64  @b = 0e0, 0e0; cpy-num64(@b, @a, 16); ok 'num64',  @b.List, (1.5e0, -2.1e0) }
{ my num    @a = 1.5e0, -2.1e0;     my num    @b = 0e0, 0e0; cpy-num(@b, @a, 16);   ok 'num',    @b.List, (1.5e0, -2.1e0) }

# ---- it is the array C writes into, whatever holds it
for 'packed', 'narrow' -> $kind {
    my $wide = $kind eq 'packed';
    my &cpy  = $wide ?? &cpy-num64 !! &cpy-uint8;
    my \type = $wide ?? array[num64] !! array[uint8];
    my $size = $wide ?? 8 !! 1;
    sub n(*@v) { $wide ?? @v.map(*.Num).List !! @v.map(*.Int).List }

    my $a = type.new(n 1, 2, 3);
    my $b = type.new(n 7, 7, 7);
    my @alias := $b;
    my %in = :$b;
    cpy($b, $a, 2 * $size);
    ok "$kind: only what C wrote", $b.List, n(1, 2, 7);
    ok "$kind: another name for it", @alias.List, n(1, 2, 7);
    ok "$kind: one in a Hash", %in<b>.List, n(1, 2, 7);
    ok "$kind: the source stays", $a.List, n(1, 2, 3);
    cpy(|($b, type.new(n 9)), $size);
    ok "$kind: through a slip", $b.List, n(9, 2, 7);
    $b.push(n(5)[0]);
    ok "$kind: a push afterwards", $b.List, n(9, 2, 7, 5);
    $b.shift;
    cpy($b, $a, $size);
    ok "$kind: after a shift", $b.List, n(1, 7, 5);
    my $same = type.new(n 1, 2, 3, 4);
    cpy($same, $same, 4 * $size);
    ok "$kind: the same one twice", $same.List, n(1, 2, 3, 4);
}
{ my num64 @a = 1e0, 2e0; my num64 @b; @b[1] = 0e0; cpy-num64(@b, @a, 16); ok 'grown by index', @b.List, (1e0, 2e0) }
{   # an array whose elements something has asked for as values
    my num64 @a = 1e0, 2e0; my num64 @b = 0e0, 0e0;
    for @b { $_ = 5e0 }
    @b.sort; @b.map(* + 1).eager;
    cpy-num64(@b, @a, 8);
    ok 'num64, used before', @b.List, (1e0, 5e0);
}

# ---- with a callback that reads the array while C sorts it
sub sort-int(array[int64], size_t, size_t, &compare (Pointer[int64], Pointer[int64] --> int32)) is native is symbol('qsort') {*}
sub sort-i32(array[int32], size_t, size_t, &compare (Pointer[int32], Pointer[int32] --> int32)) is native is symbol('qsort') {*}
{
    my int64 @n = 5, 3, 9, 1;
    sort-int(@n, 4, 8, -> $x, $y { ($x.deref <=> $y.deref).Int });
    ok 'qsort of int64', @n.List, (1, 3, 5, 9);
    my int32 @m = 5, -3, 9, 1;
    sort-i32(@m, 4, 4, -> $x, $y { ($x.deref <=> $y.deref).Int });
    ok 'qsort of int32', @m.List, (-3, 1, 5, 9);
    my int64 @o = 5, 3, 9, 1;
    my $seen = 0;
    sort-int(@o, 4, 8, -> $x, $y { $seen = @o.map({ $_ }).elems; ($x.deref <=> $y.deref).Int });
    ok 'qsort, read meanwhile', (@o.List, $seen), ((1, 3, 5, 9), 4);
}

# ---- what else an array parameter takes
ok 'a Blob', cmp(Blob.new(1, 2), Blob.new(1, 3), 2) < 0;
{ my uint8 @a = 1, 2; ok 'a Blob beside an array', cmp(@a, Blob.new(1, 2), 2), 0 }
{ my uint8 @none; ok 'an empty one', cmp(@none, @none, 0), 0 }
ok 'a type object is NULL', cmp(array[uint8], array[uint8], 0), 0;
{
    my constant Bytes = array[uint8];
    sub by-alias(Bytes, Bytes, size_t --> int32) is native is symbol('memcmp') {*}
    my uint8 @a = 1, 2; my uint8 @b = 1, 3;
    ok 'a constant that names the type', by-alias(@a, @b, 2) < 0;
    ok '…refuses, too', message({ my $x = [1, 2]; by-alias($x, $x, 2) }),
        'Native call expected argument 1 with VMArray representation, but got a P6opaque (Array)';
}

# ---- what is no buffer is refused and not taken for an address
sub cmp-c(CArray[uint8], CArray[uint8], size_t --> int32) is native is symbol('memcmp') {*}
my uint8 @bytes = 1, 2;
for ([1, 2], 'P6opaque (Array)'), ((1, 2), 'P6opaque (List)'), (5, 'P6opaque (Int)'),
    (CArray[uint8].new(1, 2), 'CArray (NativeCall::Types::CArray[uint8])') -> ($x, $what) {
    ok "array given $what", message({ cmp($x, $x, 2) }),
        "Native call expected argument 1 with VMArray representation, but got a $what";
}
ok 'the second one', message({ my $x = [1, 2]; cmp(@bytes, $x, 2) }),
    'Native call expected argument 2 with VMArray representation, but got a P6opaque (Array)';
{
    my num64 @shaped[2] = 1e0, 2e0; my $x = @shaped;
    ok 'a shaped one', message({ cpy-num64($x, $x, 16) }),
        'Native call expected argument 1 with VMArray representation, but got a MultiDimArray (array[num64])';
}
ok 'CArray given an Array', message({ my $x = [1, 2]; cmp-c($x, $x, 2) }),
    'Native call expected argument 1 with CArray representation, but got a P6opaque (Array)';
ok 'CArray given a List', message({ my $x = (1, 2); cmp-c($x, $x, 2) }),
    'Native call expected argument 1 with CArray representation, but got a P6opaque (List)';
ok 'CArray given a native array', message({ my $x = @bytes; cmp-c($x, $x, 2) }),
    'Native call expected argument 1 with CArray representation, but got a VMArray (array[uint8])';

.say for @fail;
say @fail ?? "FAIL ({+@fail})" !! 'PASS';
exit @fail ?? 1 !! 0;
