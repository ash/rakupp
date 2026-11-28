unit module Foo;
sub foo($d) is export { "Foo::foo($d)" }
sub tagged() is export(:extra) { "tagged" }
our sub oursub() { "oursub" }
our $ourvar = 'ourvar';
our $lex is export = 'exported-var';
constant KONST is export = 42;
class Klass is export { method hi { 'klass' } }
class Inner { method hi { 'inner' } }
enum Colour is export <red green>;
multi sub infix:<+++>($a, $b) is export { "$a+++$b" }
