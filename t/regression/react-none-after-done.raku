# Regression: a `whenever` body ran after its react had ended.
#
# Two channels' readers could each take a value at once. One ran its body and
# said `done`; the other, waiting its turn, then ran its own all the same, with
# the react over and the next one begun. Two bodies at a time in `@r[$_]++` lost
# a count (CI, on and off) and now and then crashed. A reader now takes a value
# only in its turn and while the react is open, so a value no body saw is still
# in the channel. Timers and intervals wait their turn too, and a react inside a
# timer's body, which hung, ends.
#
# t/siblings/families/react-bodies-in-turn.txt holds the pairs of sources against
# Rakudo, which loses channel values here: this file is what Raku++ promises.
# Contract: exit 0 + last line PASS.
my @fail;
sub within(Str $what, &code, $want) {
    my $p = start { code() };
    await Promise.anyof($p, Promise.in(20));
    if $p.status ~~ Planned   { @fail.push("$what: still running after 20 s") }
    elsif $p.status ~~ Broken { @fail.push("$what: died: {$p.cause.message}") }
    elsif $p.result !eqv $want { @fail.push("$what: got {$p.result.raku}, want {$want.raku}") }
}

# One value per react: every value reaches exactly one body, and no body runs
# beside another or after its react.
within 'one value per react, many times', {
    my ($lost, $beside, $late) = 0, 0, 0;
    for ^150 {
        my @c = Channel.new xx 2;
        .send(1) for flat @c xx 5;
        my @r = 0, 0; my $in = 0; my $pass = 0;
        for ^10 {
            my $mine = $pass;
            react {
                for @c.kv -> $i, $ch {
                    whenever $ch {
                        $beside++ if $in++;
                        $late++ if $pass != $mine;
                        @r[$i]++;
                        $in--;
                        done
                    }
                }
            }
            $pass++;
        }
        $lost++ if @r.sum != 10 || @c.first(*.poll.defined);
    }
    ($lost, $beside, $late)
}, (0, 0, 0);

# The value a reader was waiting to deliver when the react ended
within 'an undelivered value stays in the channel', {
    my $a = Channel.new; my $b = Channel.new;
    $a.send('a'); $b.send('b');
    my $seen;
    react { for $a, $b -> $ch { whenever $ch { $seen = $_; sleep 0.1; done } } }
    sleep 0.05;
    my @left = ($a.poll, $b.poll).grep(*.defined);
    (@left.elems, ($seen, |@left).sort.join)
}, (1, 'ab');

within 'a react inside a timer body', {
    my @l;
    react {
        whenever Promise.in(0.02) {
            react { whenever Promise.in(0.02) { @l.push('inner'); done } }
            @l.push('outer');
        }
    }
    @l.join(' ')
}, 'inner outer';

if @fail {
    note "FAILED:\n" ~ @fail.map({ "  - $_" }).join("\n");
    exit 1;
}
say "PASS";
