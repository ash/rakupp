# Regression: a list assigned to an array of unsigned natives.
#
# `my uint64 @a = 2**64 - 1` died with "Cannot unbox 65 bit wide bigint into
# native integer", though the number has 64 bits and fits. The list assignment
# refused every Int past 2**63 - 1 whatever the array holds, where a store to one
# element (`@a[0] = 2**64 - 1`) and `array[uint64].new` had the right rule. A
# narrower unsigned array wraps such a number: 2**64 - 1 is 255 in a uint8.
#
# What does not fit is still refused, now in Rakudo's words: the width is the
# number's own (it said one bit more), and a negative one is named as that.
#
# Everything here holds on Rakudo, too.
# Contract: exit 0 + last line PASS.
my @fail;
sub ok($desc, $got, $want) { @fail.push("$desc: got {$got.raku}, want {$want.raku}") unless $got eqv $want }
sub message(&code) { my $r = try { code(); 'it lives' }; $r // $!.message.lines[0] }
my $most = 2**64 - 1;

{ my uint64 @a = 1, $most;  ok 'uint64', @a.List, (1, $most) }
{ my uint64 @a = $most;     ok 'uint64, one number', @a.List, ($most,) }
{ my uint64 @a = 2**63, 2;  ok 'uint64, 2**63', @a.List, (2**63, 2) }
{ my uint @a = 1, $most;    ok 'uint', @a.List, (1, $most) }
{ my uint32 @a = 1, $most;  ok 'uint32 wraps', @a.List, (1, 2**32 - 1) }
{ my uint8 @a = 1, $most, 2**63; ok 'uint8 wraps', @a.List, (1, 255, 0) }
{ my byte @a = 1, $most;    ok 'byte wraps', @a.List, (1, 255) }
{
    my uint64 @a = 1, 2, 3;
    @a = $most, 3;
    ok 'assigned again', @a.List, ($most, 3);
    my uint64 @b = @a;
    ok 'from another one', @b.List, ($most, 3);
    ok 'the sum is an Int', @b.sum, 2**64 + 2;
    @a[0]++;
    ok 'and it still wraps', @a.List, (0, 3);
}

sub wide($bits) { "Cannot unbox $bits bit wide bigint into native integer. Did you mix int and Int or literals?" }
my $negative = 'Cannot unbox negative bigint into native unsigned integer';
ok 'uint64, 2**64', message({ my uint64 @a = 1, 2**64 }), wide(65);
ok 'uint8, 2**64', message({ my uint8 @a = 1, 2**64 }), wide(65);
ok 'uint64, -2**70', message({ my uint64 @a = 1, -2**70 }), $negative;
ok 'uint8, -2**70', message({ my uint8 @a = 1, -2**70 }), $negative;
ok 'int64, 2**63', message({ my int64 @a = 1, 2**63 }), wide(64);
ok 'int, 2**64 - 1', message({ my int @a = 1, $most }), wide(64);
ok 'int8, 2**70', message({ my int8 @a = 1, 2**70 }), wide(71);

.say for @fail;
say @fail ?? "FAIL ({+@fail})" !! 'PASS';
exit @fail ?? 1 !! 0;
