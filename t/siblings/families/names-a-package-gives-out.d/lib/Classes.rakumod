unit module Classes;
class Foo { method hi { 'foo' } }
my module EXPORT::subs { for Classes::.kv -> $n, $c { next unless $n eq 'Foo'; OUR::{'&foo'} := sub (|c) { $c.new(|c) } } }
