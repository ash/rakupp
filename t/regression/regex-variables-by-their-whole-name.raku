# A variable in a regex is read by its whole name, twigil and hyphens too; a
# `:my` runs to its own `;`; and `<<$x>>` is the variable between two word
# boundaries, not a call.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

grammar H {
    token e { :my @*c-l; { @*c-l = ')', ','; } [ <!before @*c-l> . ]* }
    token f { :my @c-m = <x yy>; @c-m+ }
    token a { <[ab]> }
    token g { <-a -[\x[00]..\x[1F]] -[z]>+ }
}
check ~H.subparse('ab,c', :rule<e>), 'ab', 'a dynamic array in a lookahead';
check ~H.parse('xyyx', :rule<f>), 'xyyx', 'an array declared with words';
check ~H.subparse('xyza', :rule<g>), 'xy', 'a negated rule composed with brackets';
my $e = 'A + AB + B';
for 'A', 1, 'B', 2 -> $name, $value { $e ~~ s:g/<<$name>>/$value/ }
check $e, '1 + AB + 2', 'a variable between word boundaries';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
