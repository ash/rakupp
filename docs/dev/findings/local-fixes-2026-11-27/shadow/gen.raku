# Generates one probe per (built-in type, declarator, question).
my @types = <Int Str Num Rat Bool List Array Hash Map Set Bag Pair Range Buf Blob Date DateTime Duration Version IO::Path Complex Seq Any Mu Cool Exception Promise Supply Channel Match Regex Code Block Sub Method Junction Whatever Nil Instant>;
my %lit = Int => '5', Str => '"a"', Num => '1e0', Rat => '1.5', Bool => 'True', List => '(1,2)', Array => '[1,2]',
          Hash => '{a=>1}', Map => 'Map.new("a",1)', Set => 'set(1)', Bag => 'bag(1)', Pair => '(a=>1)', Range => '(1..3)',
          Complex => '1+2i', Seq => '(1,2).Seq', Version => 'v1.2', Code => '{ 1 }', Block => '{ 1 }', Sub => 'sub {}',
          Whatever => '*', Junction => 'any(1,2)', Regex => '/a/', Duration => '(now - now)', Instant => 'now';
my $n = 0;
sub emit($name, $code) { ("p{(++$n).fmt('%03d')}-$name.raku").IO.spurt($code ~ "\n") }
for @types -> $t {
    (my $safe = $t) ~~ s:g/'::'/-/;
    next if $t.contains('::');   # nested names declared separately below
    # 1. user class with the name: own method, own new, identity
    for 'class', 'my class' -> $d {
        (my $ds = $d) ~~ s:g/' '/-/;
        emit "{$safe}-{$ds}-method", "$d $t \{ method zork \{ 'mine' \} \}; say $t.zork; say $t.^name; say $t.new.zork;";
        emit "{$safe}-{$ds}-mro",    "$d $t \{ \}; say {$t}.^mro.map(*.^name).join(' ');";
        if %lit{$t} -> $l {
            emit "{$safe}-{$ds}-isa",   "$d $t \{ \}; say {$l}.isa($t); say $l ~~ $t; say {$l}.WHAT === $t;";
            emit "{$safe}-{$ds}-sig",   "$d $t \{ \}; sub f($t \$x) \{ 'bound' \}; say (try f($l)) // 'refused';";
            emit "{$safe}-{$ds}-multi", "$d $t \{ \}; multi g($t \$x) \{ 'user' \}; multi g(Any \$x) \{ 'any' \}; say g($l); say g($t.new);";
        }
    }
    # 2. constant alias to another type
    emit "{$safe}-constant", "my constant $t = Version; say $t.^name; say {$t}.new('1.2').raku;";
    # 3. subset / enum / role / package / module / sub with the name
    emit "{$safe}-subset",  "subset $t of Cool where \{ True \}; say $t.^name; say 'x' ~~ $t; say $t.HOW.^name;";
    emit "{$safe}-role",    "role $t \{ method zork \{ 'mine' \} \}; say $t.^name; say $t.HOW.^name; class C does $t \{ \}; say C.zork;";
    emit "{$safe}-package", "package $t \{ our sub zork \{ 'mine' \} \}; say {$t}::zork(); say $t.HOW.^name;";
    emit "{$safe}-lexsub",  "sub $t\(\$x\) \{ 'mine' \}; say {$t}(42);";
    emit "{$safe}-enum",    "enum Colour <Red $t Blue>; say $t.^name; say $t.value;";
    # 4. inner scope only: outside the block the built-in must be back
    if %lit{$t} -> $l {
        emit "{$safe}-scope", "\{ my class $t \{ \}; say {$l}.isa($t) \}; say {$l}.isa($t); say $l ~~ $t;";
    }
}
# 5. user methods on a class named like a built-in, for each built-in METHOD name the chain answers itself
my %m = Buf => <new allocate elems decode subbuf list push gist raku Str>, Blob => <new allocate elems decode>,
        Str => <new chars uc subst comb split Int gist>, Int => <new abs Str is-prime gist sqrt>,
        Array => <new elems push join map gist sort>, Hash => <new keys elems push gist>,
        Date => <new today year gist later>, Set => <new elems keys gist>, Range => <new min max elems list>,
        Pair => <new key value gist>, Rat => <new numerator Num gist>, Version => <new parts gist Str>,
        Promise => <new start in keep result>, Supply => <new from-list interval tap>;
for %m.sort -> (:key($t), :value(@ms)) {
    for @ms -> $m {
        for 'class', 'my class' -> $d {
            (my $ds = $d) ~~ s:g/' '/-/;
            emit "meth-{$t}-{$m}-{$ds}", "$d $t \{ method $m\(|\) \{ 'mine' \} \}; say $t.$m; say $t.$m\(1\); say $t.$m\('x', 2\);";
            emit "inst-{$t}-{$m}-{$ds}", "$d $t \{ method $m\(|\) \{ 'mine' \} \}; my \$o = $t.bless; say \$o.$m; say \$o.$m\(1\);" unless $m eq 'new';
        }
    }
}
say $n;
