# Writes the handle-reader-is-lazy family: a reader of a handle takes from the
# handle what its own reader asks it for, and leaves the rest there.
#
#   rakupp t/siblings/gen/handle-readers.raku    # rewrites ../families/handle-reader-is-lazy.txt
#
# After changing it, regenerate the references:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo handle-reader-is-lazy
#
# One probe per reader (the rows). Its lines are the ways of reading what the
# reader answers. Each line is what was read, then ` | `, then what the handle
# hands out next: the next line (`.get`), `EOF`, or `closed`.

my $setup = '"ten.txt".IO.spurt: (1..10).map({ "$_ a$_\n" }).join;'
          ~ ' sub t(&c) { my $h = open "ten.txt"; my $r = try c($h);'
          ~ ' say ($! ?? "died: $!.^name()" !! $r.gist) ~ " | " ~ ($h.opened ?? ($h.get // "EOF") !! "closed"); try $h.close };';

# In a way of reading, R is the reader, over the handle $h.
my @ways =
    't -> $h { my @x; for R { @x.push: $_; last }; @x }',
    't -> $h { my @x; for R { @x.push: $_; last if ++$ == 3 }; @x }',
    't -> $h { R.head(2).List }',
    't -> $h { R[1] }',
    't -> $h { R.first({ ++$ == 3 }) }',
    't -> $h { my $s = R; "held" }',
    't -> $h { my $i = R.iterator; $i.pull-one; $i.pull-one }',
    't -> $h { R.map({ $_ }).head(1).List }',
    't -> $h { R.skip(2).head(1).List }',
    't -> $h { R.kv.head(4).List }',
    't -> $h { (R Z (7, 8)).List }',
    't -> $h { R.elems }';

my @readers =
    # lines
    'lines'                => '$h.lines',
    'lines-sub'            => 'lines($h)',
    'lines-limit'          => '$h.lines(5)',
    'lines-not-chomped'    => '$h.lines(:!chomp)',
    'lines-close'          => '$h.lines(:close)',
    'lines-map'            => '$h.lines.map(*.uc)',
    'lines-grep'           => '$h.lines.grep(*.chars)',
    'lines-unique'         => '$h.lines.unique',
    'lines-squish'         => '$h.lines.squish',
    'lines-pairs'          => '$h.lines.pairs',
    'lines-flat'           => '$h.lines.flat',
    'lines-rotor'          => '$h.lines.rotor(2)',
    'lines-batch'          => '$h.lines.batch(2)',
    'lines-head'           => '$h.lines.head(6)',
    'lines-skip'           => '$h.lines.skip(1)',
    'lines-toggle'         => '$h.lines.toggle(* ne "8 a8")',
    'lines-Seq'            => '$h.lines.Seq',
    'lines-cache'          => '$h.lines.cache',
    'lines-list'           => '$h.lines.list',
    'lines-lazy'           => '$h.lines.lazy',
    # words
    'words'                => '$h.words',
    'words-sub'            => 'words($h)',
    'words-limit'          => '$h.words(5)',
    'words-close'          => '$h.words(:close)',
    'words-map'            => '$h.words.map(*.uc)',
    # comb and split
    'comb'                 => '$h.comb',
    'comb-size'            => '$h.comb(3)',
    'comb-regex'           => '$h.comb(/\d+/)',
    'comb-string'          => '$h.comb("a")',
    'split-string'         => '$h.split("\n")',
    'split-regex'          => '$h.split(/\n/)',
    'split-limit'          => '$h.split("\n", 4)',
    'split-skip-empty'     => '$h.split(" ", :skip-empty)',
    # one at a time
    'get'                  => '(gather { while $h.get -> $l { take $l } })',
    'getc'                 => '(gather { while $h.getc -> $c { take $c } })',
    'readchars'            => '(gather { while $h.readchars(4) -> $c { take $c } })',
    # the readers that take all of it, and say so
    'slurp-lines'          => '$h.slurp.lines',
    'lines-eager'          => '$h.lines.eager',
    'lines-sort'           => '$h.lines.sort',
    'lines-reverse'        => '$h.lines.reverse',
    'lines-List'           => '$h.lines.List',
    'lines-Array'          => '$h.lines.Array',
    'lines-tail'           => '$h.lines.tail(3)',
    # other handles
    'pipe-lines'           => '(run "cat", "ten.txt", :out).out.lines',
    'pipe-words'           => '(run "cat", "ten.txt", :out).out.words',
    'cat-handle-lines'     => 'IO::CatHandle.new("ten.txt", "ten.txt").lines',
    'path-lines'           => '"ten.txt".IO.lines',
    'path-words'           => '"ten.txt".IO.words',
    'path-comb'            => '"ten.txt".IO.comb(3)',
    'path-split'           => '"ten.txt".IO.split("\n")',
    'binary-read'          => '(gather { my $b = open "ten.txt", :bin; while $b.read(4) -> $c { take $c.decode } })';

my $out = q:to/HEAD/;
    # A reader of a handle takes from the handle what its own reader asks it
    # for, and leaves the rest there: `for $fh.lines { last }` reads one line,
    # and `$fh.get` after it is the second. One probe a reader; its lines
    # are the ways of reading what the reader answers, in the order
    #   a `for` that stops at once    a `for` that stops at the third
    #   .head(2)    [1]    .first (the third)    held in a variable, unread
    #   an iterator pulled twice    .map(…).head(1)    .skip(2).head(1)
    #   .kv.head(4)    Z a two-element list    .elems
    # each as what was read, then what the handle hands out next (`.get`):
    # the next line, `EOF`, or `closed`. The file is ten lines, `1 a1` to
    # `10 a10`.
    # GENERALISE-PLAN phase 4, the opt-out list. Generated by
    # t/siblings/gen/handle-readers.raku; edit that, not this file.
    HEAD
for @readers -> (:key($name), :value($reader)) {
    $out ~= "=== $name\n$setup" ~ @ways.map({ ' ' ~ .subst('R', $reader, :g) ~ ';' }).join ~ "\n";
}
$*PROGRAM.parent.parent.add('families/handle-reader-is-lazy.txt').spurt: $out;
say "handle-reader-is-lazy  {+@readers}";
