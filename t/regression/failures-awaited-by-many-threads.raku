# Regression: threads that awaited a failure at the same time crashed rakupp.
#
# `await`, `react` and `hyper`/`race` mark the error they pass on (it does
# X::Await::Died and so on) with a class made for it, and every marking put that
# class in the shared class table, over the one of the same name already there,
# while other threads read the table. Twice the first loop here crashed 9 runs in 20
# on 6.0.0. A mark's class now stays with its exception until the program asks
# for its type (Interpreter::listMark).

class X::Mine is Exception { has $.n; method message { "mine $!n" } }
my $bad = 0;
sub check($what, $got, $want) { return if $got eqv $want; $bad++; say "FAIL $what: {$got.raku}, not {$want.raku}" }

for ^150 {
    my @all = (^100).map: -> $i { start { await start { sleep .001; die 'B' } } };
    await Promise.allof(@all);
    check 'nested promises', +@all.grep(*.status === Broken), 100;
}
for ^50 {
    my @all = (^50).map: -> $i { start { await supply { whenever Promise.in(.001) { X::Mine.new(n => $i).throw } } } };
    await Promise.allof(@all);
    check 'supplies', @all.map(*.cause.message).list, (^50).map({ "mine $_" }).list;
}
for ^50 {
    my @all = (^50).map: -> $i { start { react { whenever Promise.in(.001) { die "R$i" } } } };
    await Promise.allof(@all);
    check 'reacts', @all.map(*.cause.message).list, (^50).map({ "R$_" }).list;
}

# …and such an exception still knows its type, in the thread and out of it
my @types = (await (^20).map: -> $i { start {
    my $r;
    { await start { X::Mine.new(n => $i).throw }; CATCH { default { $r = (.^name, .WHAT ~~ X::Mine, .WHAT ~~ X::Await::Died, .^mro[1].^name, .n) } } }
    $r
} });
check 'types', @types.List, (^20).map({ ('X::Mine+{X::Await::Died}', True, True, 'X::Mine', $_) }).list;
exit 1 if $bad;
say 'PASS';
