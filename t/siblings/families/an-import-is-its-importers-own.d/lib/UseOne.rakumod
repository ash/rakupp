unit module UseOne;
use One;
sub one-make(--> Item) is export { Item.new }
sub one-take(Item $i) is export { 'one' ~ $i.n }
sub one-is($v) is export { $v ~~ Item }
sub one-var($v) is export { my Item $x = $v; $x.n }
multi one-multi(Item $i) is export { 'item' }
multi one-multi($i) is export { 'any' }
class OneBox is export { has Item $.i; method put(Item $x --> Item) { $x } }
sub one-list(*@v) is export { my Item @a = @v; @a.elems }
