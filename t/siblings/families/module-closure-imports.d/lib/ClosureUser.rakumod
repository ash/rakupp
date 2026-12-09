use DynExp <shout after>;
use StatExp;
unit module ClosureUser;
sub pointy() is export { -> $s { shout($s) } }
sub in-map() is export { <a b>.map({ shout($_) }).join(',') }
sub in-grep() is export { <a bb>.grep({ shout($_).chars > 2 }).join(',') }
sub in-sort() is export { <b a>.sort({ shout($^x) cmp shout($^y) }).join(',') }
sub nested() is export { -> $s { -> { shout($s) } } }
sub anon-sub() is export { sub ($s) { shout($s) } }
sub colliding() is export { -> $s { after($s, 'a') } }
sub no-parens() is export { -> $s { shout $s } }
sub static-import() is export { -> $s { whisper($s) } }
sub own-sub() is export { my sub helper($s) { "help($s)" }; -> $s { helper($s) } }
sub amp-ref() is export { -> $s { &shout($s) } }
class Holder is export { method make() { -> $s { shout($s) } } }
sub builtin-still() is export { -> $s { flip($s) } }
