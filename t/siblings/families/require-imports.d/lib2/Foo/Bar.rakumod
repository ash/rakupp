unit module Foo::Bar;
require Foo;
sub foo($d) is export { "Bar::foo($d)" }
