use MONKEY-TYPING;
class P { method a { 1 } }
augment class P { method b { 2 } }
say P.new.b;
augment class Int { method foo { "X" } }
say 5.foo;
say Int.^name; say 5.WHAT; say 5 ~~ Int;
