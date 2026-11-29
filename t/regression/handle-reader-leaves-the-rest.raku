# Regression (GENERALISE-PLAN phase 4, the opt-out list: "handle readers").
# A reader of a handle takes from the handle what its own reader asks it for,
# and leaves the rest there. `for $fh.lines { last }` and `$fh.lines[1]` did;
# every other list method on `$fh.lines` read the handle to its end first,
# but for a named few (`.kv`, `.pairs`, a one-argument `.map` or `.grep`):
#
#     my $fh = open $file;
#     $fh.lines.head(2);        # two lines
#     say $fh.get;              # was Nil: the handle had been read out
#
# `.lines(5)` read its five lines at once, and `.tail(3)` read everything the
# moment it was called.
#
# Runs clean under Rakudo too. The family
# t/siblings/families/handle-reader-is-lazy.txt holds the full table.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}
my $file = $*TMPDIR.add("rakupp-handle-readers-$*PID.txt");
$file.spurt: (1..10).map({ "$_ a$_\n" }).join;
LEAVE $file.unlink;

# what the handle hands out next, after `&read` has read from it and what it
# answered has been looked at (a Seq nobody looks at reads nothing)
sub next-after(&read) {
    my $h = open $file;
    LEAVE $h.close;
    my $r = read($h);
    $r.gist if $r.defined;
    $h.get // 'EOF'
}

# ---- a view of the lines reads as many lines as it is asked for
ck next-after({ for .lines { last } }),                     '2 a2', 'a `for` that stops at once';
ck next-after({ .lines.head(2).List }),                     '3 a3', '.head(2)';
ck next-after({ .lines[1] }),                               '3 a3', '[1]';
ck next-after({ .lines.first({ ++$ == 3 }) }),              '4 a4', '.first';
ck next-after({ my $i = .lines.iterator; $i.pull-one; $i.pull-one }), '3 a3', 'an iterator pulled twice';
ck next-after({ .lines.map(*.uc).head(1).List }),           '2 a2', '.map(…).head(1)';
ck next-after({ .lines.grep(*.chars).head(2).List }),       '3 a3', '.grep(…).head(2)';
ck next-after({ .lines.skip(2).head(1).List }),             '4 a4', '.skip(2).head(1)';
ck next-after({ .lines.kv.head(4).List }),                  '3 a3', '.kv.head(4)';
ck next-after({ .lines.unique.head(2).List }),              '3 a3', '.unique.head(2)';
ck next-after({ .lines.squish.head(2).List }),              '3 a3', '.squish.head(2)';
ck next-after({ .lines.rotor(2).head(1).List }),            '3 a3', '.rotor(2).head(1)';
ck next-after({ .lines.toggle(* ne '3 a3').List }),         '4 a4', '.toggle stops where it says';
ck next-after({ (.lines Z (7, 8)).List }),                  '4 a4', 'Z a two-element list';
ck next-after({ lines($_).head(2).List }),                  '3 a3', 'lines($fh)';

# ---- held, nothing is read
ck next-after({ my $s = .lines; Nil }),                     '1 a1', '.lines, held';
ck next-after({ my $s = .lines.map(*.uc); Nil }),           '1 a1', '.lines.map, held';
ck next-after({ my $s = .lines.head(3); Nil }),             '1 a1', '.lines.head, held';
ck next-after({ my $s = .lines.tail(3); Nil }),             '1 a1', '.lines.tail, held: read when it is';
ck next-after({ my $s = .lines.skip(1); Nil }),             '2 a2', '.lines.skip(1) steps over one where it is called';

# ---- a limit is where it stops, not how much it reads at once
ck next-after({ for .lines(5) { last } }),                  '2 a2', '.lines(5), one read';
ck next-after({ .lines(5).head(2).List }),                  '3 a3', '.lines(5).head(2)';
ck next-after({ .lines(5).elems }),                         '6 a6', '.lines(5), all read';
{
    my $h = open $file;
    ck $h.lines(3).List, ('1 a1', '2 a2', '3 a3'), '.lines(3)';
    ck $h.lines(:!chomp).head(1).tail, "4 a4\n", '.lines(:!chomp) keeps the line ending';
    $h.close;
    $h = open $file, :!chomp;
    $h.get;   # (Rakudo applies the argument from the second line a fresh handle reads)
    ck $h.lines(:chomp).head(1).List, ('2 a2',), '.lines(:chomp) over a handle that keeps them';
    $h.close;
}

# ---- and the readers that need all of it take all of it
ck next-after({ .lines.elems }),                            'EOF', '.elems';
ck next-after({ .lines.sort.head(1).List }),                'EOF', '.sort';
ck next-after({ .lines.reverse.head(1).List }),             'EOF', '.reverse';
ck next-after({ .lines.tail(3).List }),                     'EOF', '.tail(3), read';
ck next-after({ my @a = .lines }),                          'EOF', 'list assignment';
ck next-after({ .lines.eager }),                            'EOF', '.eager';
{
    my $h = open $file;
    ck $h.lines.tail(2).List, ('9 a9', '10 a10'), 'the last two lines';
    $h.close;
    $h = open $file;
    ck $h.lines.grep(*.ends-with('0')).List, ('10 a10',), 'a grep of all of them';
    ck $h.lines.elems, 0, '…which leaves none';
    $h.close;
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
