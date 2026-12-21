# A subclass declares the attribute its parent declares too: each class's native
# bodies reach their own, a closure's too, wherever it is called.
unit module Shadow;
class Parent is export {
    has $!x = "P";
    has @!l = 1, 2;
    method px { $!x }                       #aot: native
    method set-p($v) { $!x = $v; self }     #aot: native
    method kept { -> { $!x } }              #aot: native
    method writer { -> $v { $!x = $v } }    #aot: native
    method push($v) { @!l.push($v); @!l.join(",") }   #aot: native
}
class Child is Parent is export {
    has $!x = "C";
    has @!l = 7;
    method cx { $!x }                       #aot: native
    method cl { @!l.join(",") }             #aot: native
    method through { my &c = self.kept; c() ~ $!x }   #aot: native
}
