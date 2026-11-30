# Regression (GENERALISE-PLAN phase 4, the opt-out list: "trait arguments").
# A trait's argument is the circumfix glued to its name, read as the term it
# is, whatever is being declared:
#
#     is tag<x>        "x"                 is tag("p", 2)   ("p", 2)
#     is tag<x y>      ("x", "y")          is tag()         ()
#     is tag<1>        <1> (an IntStr)     is tag["q", 1]   ["q", 1]
#     is tag<=s>       "=s"                is tag{ 1 }      a Block
#     is tag«c d»      ("c", "d")          is tag{ a => 1 } a Hash
#
# Each declarator read it itself. A parameter took all but `<<…>>` and `«…»`;
# a routine took `(…)` and `<…>` (as plain strings, so `<1>` was "1" and `<=s>`
# was True); a variable `(…)` only, so `my $a is tag<x>` handed the trait True;
# an attribute and a class all but `[…]`; a subset `(…)`; a module, a package
# and an enum none, and a capture or a method's parameter ran no trait at all.
#
# Runs clean under Rakudo too. The family
# t/siblings/families/trait-argument-on-every-declarator.txt holds the full table.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

my @got;
sub note-trait(Mu $d, $tag) {
    @got.push: ($d.DEFINITE ?? $d.^name !! 'type') => ($tag ~~ Callable ?? 'Block ' ~ $tag() !! $tag)
}
multi trait_mod:<is>(Parameter $d, :$tag!) { note-trait($d, $tag) }
multi trait_mod:<is>(Routine $d,   :$tag!) { note-trait($d, $tag) }
multi trait_mod:<is>(Variable $d,  :$tag!) { note-trait($d, $tag) }
multi trait_mod:<is>(Attribute $d, :$tag!) { note-trait($d, $tag) }
multi trait_mod:<is>(Mu:U $d,      :$tag!) { note-trait($d, $tag) }

# what the trait of one declaration was handed
sub handed($code) { @got = (); EVAL $code; @got.map(*.value).List }

my @forms =
    'is tag'            => (True,),
    'is tag<x>'         => ('x',),
    'is tag<x y>'       => (('x', 'y'),),
    'is tag<1>'         => (<1>,),
    'is tag< sp >'      => ('sp',),
    'is tag<=s>'        => ('=s',),
    'is tag<!>'         => ('!',),
    'is tag<a|b>'       => ('a|b',),
    'is tag<<a "b c">>' => (('a', 'b c'),),
    'is tag«c d»'       => (('c', 'd'),),
    'is tag("p")'       => ('p',),
    'is tag("p", 2)'    => (('p', 2),),
    'is tag(:k)'        => ((k => True),),
    'is tag()'          => ((),),
    'is tag(1 + 2)'     => (3,),
    'is tag["q", 1]'    => (['q', 1],),
    'is tag{ 1 }'       => ('Block 1',),
    'is tag{ a => 1 }'  => ({ a => 1 },),
    'is tag<x> is tag<y>' => ('x', 'y');

my @declarators =
    'a named parameter'      => 'sub f(:$v TR) { }',
    'a positional parameter' => 'sub f($x TR) { }',
    'a typed one, defaulted' => 'sub f(Int $y TR = 3) { }',
    'a slurpy'               => 'sub f(*@r TR) { }',
    'a capture'              => 'sub f(|c TR) { }',
    'a method\'s parameter'  => 'my class K { method m($s: $t TR) { } }',
    'a pointy block\'s'      => 'my &b = -> $q TR { }',
    'a parameter, then `is copy`' => 'sub f($x TR is copy) { }',
    'a sub'                  => 'sub f() TR { }',
    'a multi'                => 'multi g() TR { }',
    'a method'               => 'my class K { method m() TR { } }',
    'an anonymous sub'       => 'my &a = sub () TR { }',
    'a variable'             => 'my $a TR',
    'a variable, initialized' => 'my $a TR = 1',
    'an array'               => 'my @a TR',
    'a hash'                 => 'my %h TR',
    'an `our` variable'      => 'our $g TR',
    'a `state` variable'     => 'state $s TR',
    'an attribute'           => 'my class K { has $.a TR }',
    'a private attribute'    => 'my class K { has $!a TR }',
    'an attribute, then `is rw`' => 'my class K { has $.a TR is rw }',
    'a class'                => 'my class K TR { }',
    'a role'                 => 'my role R TR { }',
    'a grammar'              => 'my grammar G TR { }',
    'a module'               => 'my module M TR { }',
    'a package'              => 'my package P TR { }',
    'a subset'               => 'my subset S of Int TR',
    'a subset with a `where`' => 'my subset S of Int TR where * > 0',
    'an enum'                => 'my enum E TR <ea eb>';

for @declarators -> (:key($what), :value($decl)) {
    my @bad;
    for @forms -> (:key($form), :value($want)) {
        my $got = try handed($decl.subst('TR', $form));
        @bad.push: "$form: " ~ ($! ?? "died {$!.^name}" !! $got.raku) unless !$! && $got eqv $want;
    }
    if @bad { $fails++; say "FAIL: $what — {@bad.join('; ')}" }
    else    { say "ok - $what takes every form of argument" }
}

# ---- the kind of thing the trait is called with
ck handed('sub f(|c is tag<x>) { }'),                  ('x',),        'a capture parameter\'s trait runs';
@got = (); EVAL 'my class K { method m($s: $t is tag<8>) { } }';
ck @got.map(*.key).List,                               ('Parameter',), 'a method\'s parameter is a Parameter';
@got = (); EVAL 'my module M is tag { }';
ck @got.map(*.key).List,                               ('type',),      'a bare trait on a module is a trait, not a parent';
ck (try { EVAL 'my module M2 is NoSuchParent { }'; 'lived' }) // $!.^name, 'X::Inheritance::UnknownParent',
   '…and a name no trait takes is still an unknown parent';

# ---- a value list after a trait's argument is still the enum's
{
    my enum Col is tag<x> <red green>;
    ck Col.enums.keys.sort.List, <green red>, 'enum Col is tag<x> <red green> has its two members';
}

# ---- a subset's, a module's and a package's type object is of no type it is not
{
    my subset Small of Int where * < 10;
    my module Mod { }
    multi kind(Mu:U $) { 'a type' }
    multi kind(Routine $) { 'a routine' }
    multi kind(Int $)     { 'an Int' }
    ck kind(Small), 'an Int',  'a subset\'s type object dispatches as the type it refines';
    ck kind(Mod),   'a type',  'a module\'s type object is no Routine';
}

# ---- a built-in trait reads its argument the same way
for 'is DEPRECATED<new-one>', 'is DEPRECATED("new-two")', 'is DEPRECATED()', 'is DEPRECATED' -> $tr {
    ck (try EVAL "sub old() $tr \{ 1 \}; 1") // "died {$!.^name}", 1, "sub old() $tr";
}

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
