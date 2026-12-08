# Issue #303: `$t ~~ s/<$rx>/X/` on "a 12" gave "a X2". The substitution
# pattern spliced a Regex value as `[ … ]` right after the `<`, which made
# `<[ \d+ ]>`, a character class that matches ONE character. The class:
# `<$x>` and `<alias=$x>` CALL the value as a regex in every pattern form, as
# `~~ m//` already did, and a Str value compiles as a pattern there too.
# Siblings: t/siblings/families/regex-call-in-subst.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

my $rx = rx/\d+/;
my $t = "a 12 b 345"; $t ~~ s/<$rx>/X/;
check $t, "a X b 345", 's/<$rx>/ takes the whole match';
$t = "a 12 b 345"; $t ~~ s:g/<$rx>/X/;
check $t, "a X b X", 's:g/<$rx>/';
my $s = '\d+';
$t = "a 12 b 345"; $t ~~ s/<$s>/X/;
check $t, "a X b 345", 'a Str value compiles as a pattern';
$t = "a 12 b 345"; $t ~~ s/<n=$rx>/[$<n>]/;
check $t, "a [12] b 345", 'the aliased form captures';
$t = "a 12"; $t ~~ s/<$rx> $/E/;
check $t, "a E", 'a pattern continues after the call';
check (S/<$rx>/X/ given "q 77"), "q X", 'S///';
$t = "q 77 8"; $t ~~ s:g[<$rx>] = 'N';
check $t, "q N N", 'the assignment form';
my $w = rx/(\w)(\d)/;
$t = "ab3"; $t ~~ s/<$w>/X/;
check $/.list.elems, 0, 'the callee keeps its own captures';
$t = "a 12 b"; $t ~~ s/$rx/X/;
check $t, "a X b", 'a bare regex variable is still a sub-pattern';
$t = 'a \d+ 12'; $t ~~ s/$s/X/;
check $t, 'a X 12', 'a bare Str variable is still literal text';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
