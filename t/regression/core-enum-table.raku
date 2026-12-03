# A core enumeration answers Enumeration's methods from its table, as a
# declared enum does: `Bool.keys` was `()`, `Order.enums` no method at all,
# `Less.succ` the Int 0 and `Endian.pick(*)` the one type object.
# Every line answers the same under Rakudo 2026.11.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

ck Bool.keys.sort.raku, '("False", "True").Seq', 'Bool.keys';
ck Bool.values.sort.raku, '(0, 1).Seq', 'Bool.values';
ck Bool.pairs.sort.raku, '(:False(0), :True(1)).Seq', 'Bool.pairs';
ck Bool.kv.elems, 4, 'Bool.kv';
ck Bool.invert.sort.raku, '(0 => "False", 1 => "True").Seq', 'Bool.invert';
ck Bool.enums.sort.raku, '(:False(0), :True(1)).Seq', 'Bool.enums';
ck True.enums.^name, 'Map', 'True.enums';

ck Order.keys.sort.raku, '("Less", "More", "Same").Seq', 'Order.keys';
ck Order.values.sort.raku, '(-1, 0, 1).Seq', 'Order.values';
ck Order.enums.sort.raku, '(:Less(-1), :More(1), :Same(0)).Seq', 'Order.enums';
ck Order.antipairs.sort.raku, '(-1 => "Less", 0 => "Same", 1 => "More").Seq', 'Order.antipairs';
ck Less.enums.sort.raku, '(:Less(-1), :More(1), :Same(0)).Seq', 'a member reads its enum';
ck (1 <=> 2).enums.elems, 3, 'the Order of a comparison';

ck Endian.keys.sort.raku, '("BigEndian", "LittleEndian", "NativeEndian").Seq', 'Endian.keys';
ck Endian.enums.sort.raku, '(:BigEndian(2), :LittleEndian(1), :NativeEndian(0)).Seq', 'Endian.enums';
ck PromiseStatus.enums.sort.raku, '(:Broken(2), :Kept(1), :Planned(0)).Seq', 'PromiseStatus.enums';
ck SeekType.keys.sort.raku, '("SeekFromBeginning", "SeekFromCurrent", "SeekFromEnd").Seq', 'SeekType.keys';
ck FileChangeEvent.enums.sort.raku, '(:FileChanged(1), :FileRenamed(2)).Seq', 'FileChangeEvent is numbered from 1';
ck ProtocolType.enums.sort.raku, '(:PROTO_TCP(6), :PROTO_UDP(17)).Seq', 'ProtocolType.enums';
ck Signal.keys.elems > 5, True, 'Signal.keys';
ck Signal.enums<SIGINT>, 2, 'Signal.enums';
ck SIGINT.enums.elems, Signal.keys.elems, 'a signal reads its enum';

# a member steps through its enum's members, and stops at either end
ck Less.succ.raku, 'Order::Same', 'Less.succ';
ck More.succ.raku, 'Order::More', 'More.succ stays';
ck More.pred.raku, 'Order::Same', 'More.pred';
ck Less.pred.raku, 'Order::Less', 'Less.pred stays';
ck NativeEndian.succ.raku, 'Endian::LittleEndian', 'Endian';
ck Planned.succ.raku, 'PromiseStatus::Kept', 'PromiseStatus';
ck SeekFromEnd.pred.raku, 'SeekType::SeekFromCurrent', 'SeekType';

# the meta methods
ck Order.^enum_value_list.raku, '(Order::Less, Order::Same, Order::More)', '^enum_value_list';
ck Bool.^enum_values.sort.raku, '(:False(0), :True(1)).Seq', '^enum_values';
ck Bool.^enum_from_value(1), True, 'Bool.^enum_from_value';
ck Endian.^enum_from_value(2).raku, 'Endian::BigEndian', 'Endian.^enum_from_value';
ck Signal.^enum_value_list.elems > 5, True, 'Signal.^enum_value_list';

# picking is from the members
ck Endian.pick(*).elems, 3, 'Endian.pick(*)';
ck Order.pick(*).sort.raku, '(Order::Less, Order::Same, Order::More).Seq', 'Order.pick(*)';
ck Endian.pick.^name, 'Endian', 'Endian.pick';

# a program's own type of such a name is its own
{
    my enum Endian <Little Big Middle>;
    ck Endian.keys.sort.raku, '("Big", "Little", "Middle").Seq', 'a declared enum named Endian';
    ck Big.succ.raku, 'Endian::Middle', 'its member';
}
{
    my class Order { method keys { "mine" } }
    ck Order.keys, 'mine', 'a class named Order';
}
ck Int.keys.raku, '()', 'a type that is no enum';

say "PASS";
