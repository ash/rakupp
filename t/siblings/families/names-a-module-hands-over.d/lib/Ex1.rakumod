unit module Ex1;
class X::Ex1::Invalid is Exception { method message { 'm' } }
sub t is export { X::Ex1::Invalid.new.throw }
