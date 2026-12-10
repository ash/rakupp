# Regression (#320): a Range bound to an `@` name stays that Range.
# Math::Matrix's
#     multi method submatrix(:@rows = (^$!row-count).list, :@columns = …) {
#         my @r = @rows.max == Inf ?? (@rows.min .. $!row-count-1).list !! @rows.list;
# called with `rows => 1..*` died "Cannot max a lazy list": the NAMED `@`
# parameter coerced the Range into a lazy Array, where the positional one holds
# it. So did `my @r := 1..*`, and a positional given a Range held in a `$`.
# The neighbours are in t/siblings/families/range-bound-to-array-name.txt.
# Contract: exit 0 + last line PASS.
my @fail;

# the reported shape
sub sub-rows(:@rows = (^3).list) { @rows.max == Inf ?? "from {@rows.min}" !! @rows.list.raku }
@fail.push('reported')       unless sub-rows(rows => 1..*) eq 'from 1';
@fail.push('reported-list')  unless sub-rows(rows => (1, 2)) eq '(1, 2)' && sub-rows() eq '(0, 1, 2)';

sub named(:@a)      { @a }
sub positional(@a)  { @a }
class C { method m(:@a) { @a } }

@fail.push('named')          unless named(a => 3..*) ~~ Range && named(a => 3..*).max == Inf;
@fail.push('named-finite')   unless named(a => 3..7) ~~ Range && named(a => 3..7).max == 7;
@fail.push('method')         unless C.m(a => 3..*) ~~ Range;
@fail.push('block')          unless (-> :@a { @a })(a => 3..*) ~~ Range;
my $r = 3..*;
@fail.push('in-a-scalar')    unless positional($r) ~~ Range && named(a => $r) ~~ Range;

my @b := 3..7;
@fail.push('bind')           unless @b ~~ Range && @b.max == 7 && @b.elems == 5 && @b[1] == 4;
my @e := 3..*;
@fail.push('bind-endless')   unless @e ~~ Range && @e.max == Inf && @e.min == 3;

# a copy is an Array
sub copy(@a is copy) { @a.push(9); @a }
@fail.push('is-copy')        unless copy(3..5) eqv [3, 4, 5, 9];
my @a = 3..7;
@fail.push('assigned')       unless @a ~~ Array && @a.elems == 5;

# a named `@` parameter binds what a positional one does
my @x = 1, 2;
sub push-it(:@a) { @a.push(3) }
push-it(a => @x);
@fail.push('writes-through') unless @x eqv [1, 2, 3];
@fail.push('list-stays')     unless named(a => (1, 2)) ~~ List && named(a => (1, 2)) !~~ Array;
@fail.push('array-stays')    unless named(a => [1, 2]) ~~ Array;
@fail.push('refuses-scalar') unless (try named(a => 42)) === Nil && $! ~~ X::TypeCheck::Binding::Parameter;

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
