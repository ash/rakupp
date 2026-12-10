# Regression (#320): an object's list view is its own `.list`.
# Math::Matrix writes `method list` and its tests ask
#     ok |$matrix == (1,2,3,4), …;        ok %$matrix == { … }, …;
# Rakudo's Any writes its list methods over `self.list`, and `@$x`, `|$x`,
# `%$x` call `.cache`, `.Slip`, `.hash`; rakupp took the object for one item
# in each of them. The neighbours are in
# t/siblings/families/object-list-view.txt.
# Contract: exit 0 + last line PASS.
my @fail;

class M {
    has @.rows;
    method list { @!rows.map({ .flat }).flat.list }
}
my $m = M.new(rows => [[1, 2], [3, 4]]);

# the reported shape
@fail.push('slip-count')   unless |$m == (1, 2, 3, 4);
@fail.push('hash-context') unless (%$m) eqv %(1 => 2, 3 => 4);

# the contextualizers
@fail.push('at')           unless (@$m) eqv (1, 2, 3, 4);
@fail.push('slip')         unless (|$m).elems == 4 && (|$m) ~~ Slip;

# every place a slip is spread
@fail.push('in-list')      unless (0, |$m, 5) eqv (0, 1, 2, 3, 4, 5);
@fail.push('in-array')     unless [|$m] eqv [1, 2, 3, 4];
sub count(*@a) { @a.elems }
@fail.push('in-arguments') unless count(|$m) == 4 && count(@$m) == 4 && count($m) == 1;
my @x = @$m;
@fail.push('assigned')     unless @x eqv [1, 2, 3, 4];
@fail.push('for')          unless (gather for @$m { take $_ }) eqv (1, 2, 3, 4).Seq;

# Any's list methods
@fail.push('elems')        unless $m.elems == 4 && $m.end == 3;
@fail.push('coercers')     unless $m.List eqv (1, 2, 3, 4) && $m.Array eqv [1, 2, 3, 4];
@fail.push('sum-min-max')  unless $m.sum == 10 && $m.min == 1 && $m.max == 4;
@fail.push('join')         unless $m.join('-') eq '1-2-3-4';
@fail.push('map-grep')     unless $m.map(* * 2) eqv (2, 4, 6, 8).Seq && $m.grep(* > 2) eqv (3, 4).Seq;
@fail.push('head-tail')    unless $m.head == 1 && $m.tail == 4 && $m.reverse eqv (4, 3, 2, 1).Seq;
@fail.push('Set')          unless $m.Set eqv set(1, 2, 3, 4);

# the class's own method of the name is asked first
class Own {
    method list { (1, 2, 3) }
    method elems { 99 }
    method hash { %(a => 1) }
    method Slip { slip(5, 6) }
}
my $o = Own.new;
@fail.push('own-elems')    unless $o.elems == 99;
@fail.push('own-hash')     unless (%$o) eqv %(a => 1) && $o.Hash eqv %(a => 1);
@fail.push('own-slip')     unless (0, |$o) eqv (0, 5, 6);

# and what is not a list method is not touched
@fail.push('not-list')     unless ?$m && $m.defined && $m.item === $m;

# an object with no `list` is the one item it always was
class P { }
my $p = P.new;
@fail.push('plain')        unless $p.elems == 1 && (@$p).elems == 1 && (0, |$p).elems == 2;

# stored, pushed or passed, an object stays one item
my @t; @t.push($m);
@fail.push('one-item')     unless @t.elems == 1 && ($m,).elems == 1 && [$m, 1].elems == 2;

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
