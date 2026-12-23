# A loop --cnp has refused stops asking about it: the loop running it drops its
# guard once the site is settled (jit::LoopGuard::drop), and a later entry is
# handed no site at all (jit::siteFor). Dropping pops the loop stack in the
# middle of a loop, so what this checks is the stack around that: an eligible
# `while` still tiers up beneath a dropped outer loop, on its first entry and
# on a later one; a dropped loop re-entered from its own body; one left by
# `last` and one by a `die`; and each loop shape that ticks a site.
#
# The inner loop makes a method call so that it is --cnp's: plain arithmetic
# is taken by the interpreter's own loop kernel and never reaches a site.
class K { method m($x) { $x * 2 } }
sub rows($n) {
    gather for 1 .. $n -> $i {                      # refused: a call to take
        my $o = K.new;
        my $s = 0;
        my $j = 0;
        while $j < 50 { $s = $s + $o.m($j); $j++ }  # tiers up beneath it
        take $s * $i;
    }
}
say rows(4);
say rows(6);                                        # the same loop, entered again

sub deep($n) {
    gather for 1 .. 3 -> $i {
        take $n * 10 + $i;
        take |deep($n - 1) if $i == 2 && $n > 0;    # into itself, from its body
    }
}
say deep(3);

say (gather for 1 .. 10 -> $i { last if $i > 4; take $i }).List;
my @d;
try { @d = gather for 1 .. 10 -> $i { die "out at $i" if $i == 3; take $i } }
say $!.message, ' ', @d.elems;

my $k = 0;
my @w = gather while $k < 5 { take $k; $k++ };                  # a `while`
say @w;
say (gather loop (my $m = 0; $m < 5; $m++) { take $m * $m }).List;   # a C-style `loop`
say (gather for @w -> $x { take $x + 1 }).List;                 # a `for` over an Array
my num @p = 1e0, 2e0, 3e0;
say (gather for @p -> $x { take $x * 2 }).List;                 # …over a packed one
