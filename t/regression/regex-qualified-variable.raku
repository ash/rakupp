# Regression: a variable named with its package in a regex or a replacement.
#     module M { our @list = <m n>; our $s = "v" }
#     "n" ~~ /@M::list/;  "v" ~~ /$M::s/;    # both matched nothing
#     s/a/$M::s/                             # put "::s" in
# The interpolation passes read the name up to the `::` and looked the rest up
# as a lexical. They now read it as the lexer does and find it as code would.
# In a replacement an array also takes a `.method()`, and a bare `@b` is text.
# The neighbours are in t/siblings/families/a-qualified-variable-in-a-regex.txt.
# Contract: exit 0 + last line PASS.
my @fail;
module M {
    our @list = <m n>;
    our $s = "v";
    our $s-x = "w";
    module N { our $deep = "d" }
}

@fail.push('array')    unless "n" ~~ /@M::list/;
@fail.push('scalar')   unless "v" ~~ /$M::s/;
@fail.push('kebab')    unless "w" ~~ /$M::s-x/;
@fail.push('nested')   unless "d" ~~ /$M::N::deep/;
@fail.push('assert')   unless "mn" ~~ /^ <@M::list>+ $/;
@fail.push('quoted')   unless "av" ~~ /a "$M::s"/;
@fail.push('no-match') if "q" ~~ /^ $M::s $/;
grammar G { token TOP { $M::s @M::list } }
@fail.push('token')    unless G.parse("vm");

my $t = "a-a";
$t ~~ s/a/$M::s/;
@fail.push("replace: $t") unless $t eq "v-a";
$t = "a";
$t ~~ s/a/@M::list.join(",")/;
@fail.push("replace-method: $t") unless $t eq "m,n";
my @b = <x y>;
$t = "a";
$t ~~ s/a/@b/;
@fail.push("replace-bare: $t") unless $t eq '@b';

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
