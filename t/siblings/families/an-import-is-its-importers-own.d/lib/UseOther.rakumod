unit module UseOther;
use Other;
sub other-make(--> Item) is export { Item.new }
sub other-take(Item $i) is export { "other" ~ $i.n }
sub other-is($v) is export { $v ~~ Item }
sub other-var($v) is export { my Item $x = $v; $x.n }
multi other-multi(Item $i) is export { 'item' }
multi other-multi($i) is export { 'any' }
class OtherBox is export { has Item $.i; method put(Item $x --> Item) { $x } }
sub other-list(*@v) is export { my Item @a = @v; @a.elems }
