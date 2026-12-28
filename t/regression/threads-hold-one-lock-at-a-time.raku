# Containers that threads use share a pool of 256 locks, so two hashes with
# nothing in common can have the same one. A thread that waits for a second
# lock while it holds a first can wait for ever, and so can one that runs the
# program's own code under a lock.
use Test;
plan 16;

# a hang is what this looks for: fail instead of running for ever
start { sleep 100; note 'a thread is stuck'; exit 1 }

# Four threads, each with a hash of its own. `:delete` held the hash's lock
# while it waited for the element's.
for ^3 {
    my @p = (^4).map: -> $k { start {
        my %h;
        for ^3000 { %h{$_} = $k; %h{$_ - 10}:delete }
        (%h.elems, %h.values.sum)
    } }
    is-deeply (await @p), ((10, 0), (10, 10), (10, 20), (10, 30)), 'each thread deletes keys from its own hash';
}
is-deeply (await (^4).map: -> $k { start {
    my %h = (^50).map: { "$_" => $k };
    my $n = 0;
    for ^3000 { $n++ if %h{$_ % 60}:exists; $n += (%h{$_ % 50}:v) - $k }
    $n
} }), (2500, 2500, 2500, 2500), 'each thread asks its own hash :exists and :v';

# Below, a thread is inside the program's code that a container's operation
# runs, and that code waits for another thread to use the same container.
sub meets($what, &one, &other) {
    my $inside = Promise.new;
    my $done = Promise.new;
    my $first = start { one({ $inside.keep; await $done }) }
    await $inside;
    other();
    $done.keep;
    await $first;
    pass $what;
}

my &wait-once = -> { };
sub once(&w) { my $go = True; &wait-once = { if $go { $go = False; w() } } }
subset Checked of Int where { wait-once() if $_ == 1; True };

my Checked @t;
meets 'a where block, in push', { once($_); @t.push(1) }, { @t.push(2) };
is-deeply @t.List, (2, 1), '... both are there';
@t = 5, 6, 7;
meets 'a where block, in unshift', { once($_); @t.unshift(1) }, { @t.push(2) };
@t = 5, 6, 7;
meets 'a where block, in splice', { once($_); @t.splice(0, 1, 1) }, { @t.push(2) };

my @a = ^10;
meets 'the block given to grab', -> &w { @a.grab({ w(); 2 }) }, { @a.push(1) };
meets 'the block given to splice', -> &w { @a.splice({ w(); 0 }, 1) }, { @a.push(1) };
meets 'a lazy list, in append', -> &w { @a.append(gather { w(); take 1 }) }, { @a.push(1) };

my $held = 0;
my $wait = { };
sub put($x is rw, $v) { $x = $v }
my @b;
@b[0] := Proxy.new(FETCH => { $held }, STORE => -> $, $v { $wait() if $v == 1; $held = $v });
meets 'the STORE of a bound Proxy', { $wait = $_; put(@b[0], 1) }, { put(@b[0], 2) };

class Named { has $.n; method WHICH { wait-once() if $!n == 1; ObjAt.new("Named|$!n") } }
my $bag = BagHash.new;
meets 'a WHICH, in a store to a BagHash', { once($_); $bag{Named.new(n => 1)} = 3 }, { $bag<x> = 1 };

# cas looks for the object itself, as Rakudo's does, and asks no WHICH
class Asked { has $.n; method WHICH { flunk 'cas asks no WHICH'; ObjAt.new('Asked') } }
my $one = Asked.new(n => 1);
my $c = $one;
cas $c, Asked.new(n => 1), Asked.new(n => 2);
is $c.n, 1, 'cas takes another object with an equal WHICH for another';
cas $c, $one, Asked.new(n => 3);
is $c.n, 3, '... and swaps the one it is given';
cas $c, { Asked.new(n => .n + 1) };
is $c.n, 4, '... and its code form swaps the one it read';
