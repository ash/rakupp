unit module Harnesses;
class Registry is export { method name { 'the harness registry' } }
sub default-registry is export { Registry.new }
