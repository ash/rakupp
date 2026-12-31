# Regression (GENERALISE-PLAN phase 5: the compiled tiers agree, or refuse).
# A program compiled with `--exe` answers what the interpreter answers, or the
# compiler refuses it and bundles the interpreter. It did neither for:
#
#   class A { method Str {"S"} }; say A.new eq "S"     # False compiled
#   sub f($x is copy) { $x += 1; $x }; say f(<007>)    # 007 under -O
#   augment class Int { method foo {"X"} }; say 5.foo  # No such method
#   &f."$m"(-> $x {42}) with "wrap" in $m; say f(3)    # 6: the wrap ignored
#   class Int { }; say 5 ~~ Int                        # True: the core Int
#
# The first two are fixed where compiled code and the interpreter share a
# routine. The other three are refused: native code calls a routine's body and
# a built-in's method directly, and reads a core type's name as the core type.
#
# And where compiled code had a copy of an interpreter routine, it calls the
# routine: `[f()]` was one element compiled and `[Nil]` kept its Nil (the array
# composer), `my @a = Nil, 1` kept it too and a copied hole stayed a hole
# (array assignment), `@($u)` was the Array `[Any]` and `%$u` died (the
# contextualizers), and `has $.s = []` was one Array for every object.
#
# Every case asserts INTERPRETED == COMPILED, under `--exe` and `--exe -O`,
# and that the compile was native or refused as the case says. The whole
# table is the tiers-agree family and the sibling gate's `--tier=exe`.
# Contract: exit 0 + last line PASS.

my $rakupp = $*RAKU.compiler.name eq 'Raku++';
unless $rakupp {
    note 'exe-tiers-agree-or-refuse: not rakupp, nothing to compile';
    say 'PASS';
    exit 0;
}

my $work = $*TMPDIR.add("exe-tiers-agree-$*PID");
mkdir $work;
LEAVE { run 'rm', '-rf', $work.Str }
my $fails = 0;

sub check(Str $desc, $got, $want) {
    if $got eq $want { say "ok - $desc" }
    else { $fails++; say "not ok - $desc"; note "GOT [{$got}] WANT [{$want}]" }
}

# Run CODE interpreted and as a binary built with each set of flags; check the
# interpreter against WANT, each binary against the interpreter, and how the
# compile went: native, or refused (the note names why).
sub agree(Str $name, Str $code, Str $want, Str :$refused) {
    my $src = $work.add($name ~ '.raku');
    $src.spurt($code);
    my $i = run($*EXECUTABLE, $src.Str, :out, :err);
    my $interp = $i.out.slurp(:close).lines.join('|');
    $i.err.slurp(:close);
    check("$name: interpreted", $interp, $want);
    for ('--exe',), ('--exe', '-O') -> @flags {
        my $how = @flags.join(' ');
        my $bin = $work.add($name ~ (@flags > 1 ?? '-O' !! ''));
        my $c = run($*EXECUTABLE, |@flags, '-o', $bin.Str, $src.Str, :out, :err);
        my $said = $c.out.slurp(:close) ~ $c.err.slurp(:close);
        if $c.exitcode != 0 { $fails++; note "$how of $name failed:\n$said"; next }
        if $refused.defined {
            check("$name: $how refuses it", $said.contains($refused) && !$said.contains('(native)') ?? 'refused' !! $said.lines.head // '', 'refused');
        }
        else {
            check("$name: $how compiles it", $said.contains('(native)') ?? 'native' !! $said.lines.head // '', 'native');
        }
        my $r = run($bin.Str, :out, :err);
        my $compiled = $r.out.slurp(:close).lines.join('|');
        $r.err.slurp(:close);
        check("$name: $how agrees", $compiled, $interp);
    }
}

# ---- fixed: an object with its own Str, under every string operator
agree('object-str-operators', q:to/END/, 'True|True|False|True|True|True|False|Same|Less|S!|SS|S,S');
    class A { method Str { "S" } }
    my $o = A.new;
    say $o eq "S"; say "S" eq $o; say $o ne "S"; say $o lt "T"; say $o gt "A"; say $o le "S"; say $o ge "T";
    say $o leg "S"; say "R" leg $o; say $o ~ "!"; say $o x 2; say ($o, $o).join(",");
    END

agree('object-str-in-a-loop', q:to/END/, '2|1');
    class A { has $.n; method Str { "s$!n" } }
    my @o = (1..3).map({ A.new(n => $_) });
    my $hits = 0;
    for @o -> $o { $hits++ if $o eq "s2" || $o eq "s3" }
    say $hits;
    say @o.grep(* eq "s3").elems;
    END

# ---- fixed: a tagged number in a lane that stores it
agree('allomorph-in-a-store', q:to/END/, '8|42|10|Int|8|Num|Duration 4');
    sub f($x is copy) { $x += 1; $x }
    say f(<007>);
    sub g($s is copy) { $s++; $s }
    say g(<041>);
    my $y = <007>; my $i = 0;
    while $i < 3 { $y += 1; $i++ }
    say $y; say $y.^name;
    my $n = <2e0>; my $k = 0;
    while $k < 2 { $n *= 2; $k++ }
    say $n; say $n.^name;
    my $d = Duration.new(2); my $j = 0;
    while $j < 2 { $d += 1; $j++ }
    say $d.^name, " ", $d;
    END

# ---- fixed: an array composer, an array assignment and a contextualizer are the
# interpreter's routines (the compiled copies of them had fallen behind)
agree('array-composer', q:to/END/, '2 2 2 2 2 1 1|[Any, 1] [Any]|2 3|2 1');
    my @g = 1, 2; my %h = a => 1, b => 2; my $a = [1, 2];
    sub fa { @g }
    say [fa()].elems, " ", [do @g].elems, " ", [(@g)].elems, " ", [True ?? @g !! 0].elems, " ", [%h.clone].elems,
        " ", [$a].elems, " ", [@g,].elems;
    say [Nil, 1].raku, " ", [Nil].raku;
    say [1..2].elems, " ", [0, |(1, 2)].elems;
    say [[1, 2]].elems, " ", [[1, 2],].elems;
    END

agree('stored-nil-and-holes', q:to/END/, '[Any, 1]|[Any]|{:k(Any)}|True True False|[Any, Any, 1]');
    my @a = Nil, 1; say @a.raku;
    my @f; @f[0] = Nil; say @f.raku;
    my %h; %h<k> = Nil; say %h.raku;
    my $u; my @s; @s.push: $u; my @w; @w[1] = 1;
    say (@s[0]:exists), " ", (@a[0]:exists), " ", (@w[0]:exists);
    my @c = 0, 1; my @d; @d[2] = 1; @c = @d; say @c.raku;
    END

agree('contextualizers', q:to/END/, '(Any,) 1|(Nil,)|{}|[1, 2]|1 1 1');
    my $u; say @($u).raku, " ", @$u.elems;
    say @(Nil).raku;
    say (%$u).raku;
    my $r = [1, 2]; say @($r).raku;
    my ($n, $m, $k) = 0, 0, 0;
    for Nil { $n++ }; for $u { $m++ }; for $r { $k++ }
    say "$n $m $k";
    END

agree('attribute-defaults', q:to/END/, '[] [] 1 2 [1, 2] lit');
    my @g = 1, 2; my $n = 0;
    sub next-id { ++$n }
    class C { has @.a = []; has $.s = []; has $.id = next-id(); has @.g = @g; has $.t = "lit" }
    my $x = C.new; my $y = C.new;
    $x.a.push(1); $x.s.push(7);
    say $y.a.raku, " ", $y.s.raku, " ", $x.id, " ", $y.id, " ", $x.g.raku, " ", $y.t;
    END

# ---- fixed in both tiers: a zero-arity matcher is called with nothing, a
# junction is one item of a cross, a regex operand is the Regex, and a hyper
# smartmatch matches against a WhateverCode (the interpreter was wrong on all
# but the regex, the binary on the cross and the regex)
agree('smartmatch-zero-arity', q:to/END/, 'True|hit|(True True)|True|(True)');
    say 1 ~~ -> { True };
    given 1 { when -> { True } { say "hit" } }
    say (1, 2) X~~ -> { True };
    sub z() { True }; say 1 ~~ &z; say (1,) X~~ &z;
    END

my $cross = '(any(True, False) any(False, False))|(True False)|(any(4, 5) any(5, 6))|((1 any(3, 4)))|(True False)';
agree('cross-over-a-junction', q:to/END/, $cross);
    say ((1, 2) X== (1|3));
    say (1, 2) X~~ (1|3);
    say [X+] (1, 2), (3|4);
    say [Z] (1, 2), (3|4);
    say (<a b> X~~ /a/).map(*.so);
    END

agree('hyper-smartmatch-over-code', q:to/END/, '(True True True)|(False True True)|True');
    my $so = *.so; my $big = * > 1;   # (written in place, a `*` curries the whole of it)
    say (1, 2, 3) »~~» $so;
    say (1, 2, 3) »~~» $big;
    say 1 »~~» $so;
    END

# ---- fixed: a class's own subst-mutate is its own (compiled code called the built-in)
agree('own-subst-mutate', q:to/END/, 'user|a-b');
    class A { method subst-mutate($x) { "user" } }
    my $a = A.new; say $a.subst-mutate(1);
    my $s = "aXb"; $s.subst-mutate("X", "-"); say $s;
    END

# ---- fixed: a pointy block's variable is the binder's (one item, read-only:
# a write to it is refused), and a map's result is read by every reader of it
agree('pointy-variable-is-bound', q:to/END/, '$[1, 2]|$[1, 2]|2|${:a(1)}|item|6|5|5');
    my $l = (1, 2); my @a = 1, 2; my %h = a => 1;
    if @a -> $t { say $t.raku }
    with @a -> $t { say $t.raku; say $t.elems }
    with %h -> $t { say $t.raku }
    given $l -> $t { for $t { say "item" } }
    if 5 -> $t { say $t + 1 }
    my $x = 5; with $x -> $t { say $t }; say $x;
    END

agree('pointy-variable-written', q:to/END/, 'died|5', :refused('a write to the read-only parameter $t'));
    my $x = 5;
    say (try { with $x -> $t { $t = 6 }; "no" }) // "died";
    say $x;
    END

my $readers = '3|[0 0 1 1 1 0 0 0]|(True True True)|5|(a)|List 3|List 2|(0, 4, 2, 3)|(0, 1, 2)|died|p b1 p b3 b6 ';
agree('map-result-readers', q:to/END/, $readers);
    my @a = 3, 1, 2;
    say @a.map(* + 1)[*-1];
    my @b = 0 xx 8; @b[@a.map(* + 1)] = 1 xx 3; say @b;
    my %e = 1..8 Z=> "a".."h"; say %e{@a.map(* + 1)}:exists; %e{@a.map(* + 1)}:delete; say %e.elems;
    say %e{(1, 2, 99).map(* + 0)}:v;
    sub f(@v) { @v.^name ~ " " ~ @v.elems }; say f(@a.map(* + 1)); say f((3, 1, 2).grep(* > 1));
    say (0, |@a.map(* + 1)).raku; say (0, |Buf.new(1, 2)).raku;
    say (try (|@a.map(* + 1) ... 9).elems) // "died";
    for (1..3).produce({ print "p "; $^a + $^b }) { print "b$_ " }; say "";
    END

# ---- refused: a user operator candidate that meets the built-in's own candidates
agree('user-infix-over-core-types', q:to/END/, 'user|3', :refused('a candidate over core types'));
    multi sub infix:<+>(Cool $a, Str $b) { "user" }
    say 1 + "2"; say 1 + 2;
    END

agree('user-infix-over-an-enum', q:to/END/, '2|minus|minus', :refused('a candidate over an enum'));
    enum Color <Red Green Blue>;
    multi infix:<+>(Color $a, $b) { "mix" }
    multi infix:<->(Color $a, Int $b) { "minus" }
    say Green + 1; say Green - 1; my $c = Green; $c -= 1; say $c;
    END

# ---- refused: a built-in type is added to
agree('augment-method', q:to/END/, 'X|A!', :refused('augment'));
    use MONKEY-TYPING;
    augment class Int { method foo { "X" } }
    augment class Str { method shout { self.uc ~ "!" } }
    say 5.foo;
    my $t; my $i = 0;
    while $i < 300 { $t = "a".shout; $i++ }
    say $t;
    END

# ---- refused: a wrap, however it is spelled
agree('wrap-a-sub', q:to/END/, '42', :refused('.wrap'));
    sub f($n) { $n * 2 }
    &f.wrap(-> $x { 42 });
    say f(3);
    END

agree('wrap-by-a-computed-name', q:to/END/, '42', :refused('a method called on a routine by a computed name'));
    sub f($n) { $n * 2 }
    my $m = "wr" ~ "ap";
    &f."$m"(-> $x { 42 });
    say f(3);
    END

# ---- refused: a core type's name is given another meaning
agree('a-class-named-Int', q:to/END/, 'False|mine', :refused('the core type name `Int`'));
    class Int { method hello { "mine" } }
    say 5 ~~ Int;
    say Int.hello;
    END

agree('a-sub-named-Int', q:to/END/, '42', :refused('a routine named like the type `Int`'));
    sub Int($x) { "mine" }
    say Int(42);
    END

agree('a-constant-named-Str', q:to/END/, 'Version', :refused('the core type name `Str`'));
    my constant Str = Version;
    say Str.^name;
    END

agree('a-sub-named-like-its-class', q:to/END/, 'refused', :refused('a routine named like the type `Foo`'));
    class Foo { }
    sub Foo($x) { "mine" }
    say (try Foo(1)) // "refused";
    END

# A scalar read positionally is a one-item list; an undefined one in a
# container is an empty container, bound (a parameter) the one-item list.
agree('scalar-is-a-one-item-list', q:to/END/, '5|ab|:a(1)|Int|Failure|Any|(Any,)|Failure|(3 4)|()|(1,)|Failure');
    say 5[0]; say "ab"[0]; my $p = a => 1; say $p[0].raku; say Int.[0].raku; say 5[1].^name;
    my Int $x; say $x[1].raku; say $x[0,].raku;
    sub f($v) { $v[1].^name }; say f(Any);
    my $l = (1, 2, 3).map(* + 1); say $l[1..*];
    my $u; say $u{*}.raku; say (a => 1){*}.raku; my @a = 1; say @a{0}.^name;
    END

agree('start-runs-a-sub', q:to/END/, '7|5');
    sub g { return 7 }; say await Promise.start(&g);
    say await Promise.start(sub { return 5 });
    END

agree('cstruct-size', q:to/END/, '16|CStruct|9');
    use NativeCall;
    class S is repr('CStruct') { has int64 $.n is rw; has int32 $.c }
    say nativesizeof(S); say S.REPR; my $s = S.new(n => 3, c => 2); $s.n = 7; say $s.n + $s.c;
    END

agree('cstruct-method', q:to/END/, '8', :refused('a method of a native-memory'));
    use NativeCall;
    class S is repr('CStruct') { has int32 $.a; method sum { $!a * 2 } }
    say S.new(a => 4).sum;
    END

# A subscript with adverbs is the interpreter's subscript on any base.
agree('adverb-subscript-any-base', q:to/END/, '1 => 11|1 => 2|0 => "x"|"z"|1|True');
    my @a = 10, 11, 12; say (@a[1]:p).raku; say ((1..3)[1]:p).raku; say ('x'[0]:p).raku;
    my %h = a => 1; say (%h<z>:!k).raku; say (*.[1]:k)(@a).raku; say @a[2]:exists;
    END

# A call checks its arguments against the callee's signature, and `».&code`
# descends as a hyper does.
agree('call-checks-arguments', q:to/END/, 'refused|refused|refused|refused|3|((1 2) (3 4))|(2 3)');
    say (try ({ $_ })(a => 1)) // 'refused'; say (try (-> $x { $x })(a => 1)) // 'refused';
    say (try (*.<a>)(a => 1)) // 'refused'; say (try (-> $x, $y { $x })(1)) // 'refused';
    say (-> :$x { $x })(x => 3); say ((1, 2), (3, 4))».&(*.[0]);
    sub e($x) is nodal { $x.elems }; say ((1, 2), (3, 4, 5))».&e;
    END

# A return type checks undefined values, Junctions and container
# parameterizations, and a constant naming a type is that type.
agree('return-type-checks', q:to/END/, 'refused|refused|refused|refused|4|Junction');
    sub g(--> Int) { Any }; say (try g()) // 'refused';
    sub j(Mu $v --> Any) { $v }; say (try j(1|2)) // 'refused';
    sub m(Mu $v --> Positional[Int]) { $v }; say (try m([1])) // 'refused';
    my constant N = Numeric; sub n(Mu $v --> N:D) { $v }; say (try n(Int)) // 'refused'; say n(4);
    sub k(Mu $v --> Mu) { $v }; say k(1|2).^name;
    END

# A lazy key is read as far as the array reaches.
agree('lazy-key-to-the-end', q:to/END/, '3|(1 3)|(2 4 6 8 10)');
    my @a = 1, 2, 3; say @a[0, 1 ... *].elems; say @a[0, 2 ... *];
    my @c = 1..10; say @c[1, 3 ... *];
    END

# A type's name is the type it resolves to where it is written: a constant
# naming one, a lowercase class (no native by its case), an attribute's in
# a method's store; and a qualified `&` name is what that package holds.
agree('type-name-resolves', q:to/END/, 'refused|refused|Int|refused|refused|refused|True|p');
    constant Al = Int; my $s = "s"; sub g(Al $x) { $x }; say (try g($s)) // 'refused';
    my Al $v = 3; say (try { $v = "s"; 1 }) // 'refused'; my Al $w; say $w.^name;
    class foo_t { }; my foo_t $f; say (try { $f = 5; 1 }) // 'refused';
    class C { has Int $.n; method s { $!n = "a" }; method !p { 'p' }; method q { self!p } };
    say (try C.new.s) // 'refused'; my $m = 'q'; say (try C.new.$m()) // 'refused';
    say !defined &GLOBAL::nope; say C.q;
    END

# A `try` block's subscript or prefix that hands back a Failure throws it, a
# condition tests it, a Failure indexed is the Failure, and `$.x` is `self.x`.
agree('fatal-subscript-and-accessor', q:to/END/, 'X::OutOfRange|X::Str::Numeric|False|1|Failure|3 X::OutOfRange|Bobby!');
    my @a = 1, 2; my $k = -1; say (try { my $x = @a[$k]; 'alive' }) // $!.^name;
    say (try { my $x = +"a"; 'alive' }) // $!.^name; say (try { defined @a[$k] }) // $!.^name;
    say (try { 1 if @a[$k]; 1 }) // $!.^name; my $f = @a[$k]; say $f[0].^name;
    my @g = [1, 2], [3, 4]; my $s = 0; try { for ^2 -> $i { $s += @g[1 - $i * 2][0] } }; say $s, " ", $!.^name;
    class A { has $.name = "Rex"; method d { $.name ~ "!" } }; class B is A { method name { "Bobby" } }; say B.new.d;
    END

# Phase 5, part 9: a bare proto is no candidate, `@a = …` keeps the Array, a Pair of a
# value is read-only, a Version or a Date read positionally is a one-item list
agree('proto-store-pair-scalar', q:to/END/, 'intstr|died X::Multi::NoMatch|[5 6]|{z => 0}|X::Assignment::RO|{c => 2}|v1.2|X::OutOfRange|2020-01-01');
    class C { proto method p(|) {*}; multi method p(Int $x) { "int" }; multi method p(Str $x) { "str" } };
    say C.new.p(1), C.new.p("a"); say (try C.new.p(1.5)) // "died {$!.^name}";
    sub f(@p) { @p = 5, 6 }; my @b = 1; f(@b); say @b; sub g(%p) { %p = z => 0 }; my %c = y => 1; g(%c); say %c;
    my $p = a => 1; say (try { $p.value = 5; 1 }) // $!.^name; my %h = c => 1; .value++ for %h.pairs; say %h;
    my $v = Version.new("1.2"); say $v[0]; say (try $v[1]) // $!.^name; say Date.new(2020, 1, 1)[0];
    END

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
