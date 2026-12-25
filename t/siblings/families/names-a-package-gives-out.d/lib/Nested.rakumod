unit module Nested;
our class Font { ... }
our role Rl { ... }
class Ctx { method s(Nested::Font $f) { $f.n }; method r(Nested::Rl $f) { 'rl' }; method t(Font $f) { 't' }; method o(--> Nested::Font) { Nested::Font.new }; has Nested::Font $.att; }
sub q(Nested::Font $x) is export { $x.n }
our sub oq(Nested::Font() $x) { 'oq' }
class Font { has $.n = 4 }
role Rl { }
module In { our class Deep { ... }; class Use { method d(Nested::In::Deep $x) { 'd' }; method e(In::Deep $x) { 'e' }; method f(Deep $x) { 'f' } }; class Deep { } }
