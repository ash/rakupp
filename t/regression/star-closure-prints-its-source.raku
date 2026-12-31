# `say * + 1` prints `* + 1`: a WhateverCode's .gist and .raku are its source,
# the enclosing parentheses left out. It printed `WhateverCode.new`.
my $fails = 0;
sub ck($got, $want, $what) {
    return if $got eq $want;
    $fails++;
    say "FAIL $what: got {$got.raku}, wanted {$want.raku}";
}
my $w = * + 1;
ck $w.gist, '* + 1', '.gist';
ck $w.raku, '* + 1', '.raku';
ck [$w, 1].raku, '[* + 1, 1]', 'in an array';
my $tight = (*  ~  'x'  );
ck $tight.gist, "*  ~  'x'", 'the spaces inside are kept';
my $grown = 2 + (* * 3);
ck $grown.gist, '2 + (* * 3)', 'the whole closure, not the part it grew from';
my $m = *.uc.chars;
ck $m.gist, '*.uc.chars', 'methods';
my $c = 1 < * < 3;
ck $c.gist, '1 < * < 3', 'a chain';
my @list = * + 1, * - 1;
ck @list.map(*.gist).join('|'), '* + 1|* - 1', 'each its own in a list';
my $p = (* => 1);
ck $p.gist, '* => 1', 'a pair';
my $x = ((1, 2) X~~ *.so);
ck $x.gist, '(1, 2) X~~ *.so', 'under a metaoperator';
my $q = * ~ "é\t\"?";
ck $q.gist, '* ~ "é\t\"?"', 'quotes and escapes';
say *.a;
say *<a>;
say * + 2;
say $fails ?? "$fails failed" !! 'PASS';
exit $fails ?? 1 !! 0;
