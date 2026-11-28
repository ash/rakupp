# Writes the shadow-* families: a user declaration that reuses a built-in
# type's name. One probe per (type, declarator, question).
#
#   rakupp t/siblings/gen/shadow.raku      # rewrites ../families/shadow-*.txt
#
# After changing it, regenerate the references for those families:
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo shadow-class …
#
# Adding a type is one word in @types (and a literal in %lit, for the probes
# that need a value of it); adding a built-in method to try is one word in %m.

my @types = <Int Str Num Rat Bool List Array Hash Map Set Bag Pair Range Buf Blob Date DateTime Duration Version
             Complex Seq Any Mu Cool Exception Promise Supply Channel Match Regex Code Block Sub Method Junction
             Whatever Nil Instant>;
my %lit = Int => '5', Str => '"a"', Num => '1e0', Rat => '1.5', Bool => 'True', List => '(1,2)', Array => '[1,2]',
          Hash => '{a=>1}', Map => 'Map.new("a",1)', Set => 'set(1)', Bag => 'bag(1)', Pair => '(a=>1)', Range => '(1..3)',
          Complex => '1+2i', Seq => '(1,2).Seq', Version => 'v1.2', Code => '{ 1 }', Block => '{ 1 }', Sub => 'sub {}',
          Whatever => '*', Junction => 'any(1,2)', Regex => '/a/', Duration => '(now - now)', Instant => 'now';
# built-in methods the chain answers itself, tried on a user class of the same name
my %m = Buf => <new allocate elems decode subbuf list push gist raku Str>, Blob => <new allocate elems decode>,
        Str => <new chars uc subst comb split Int gist>, Int => <new abs Str is-prime gist sqrt>,
        Array => <new elems push join map gist sort>, Hash => <new keys elems push gist>,
        Date => <new today year gist later>, Set => <new elems keys gist>, Range => <new min max elems list>,
        Pair => <new key value gist>, Rat => <new numerator Num gist>, Version => <new parts gist Str>,
        Promise => <new start in keep result>, Supply => <new from-list interval tap>;

my %header =
    'shadow-class'    => "A user class named like a built-in type is a type of its own: `.isa`, `~~`, `===`,\n# a parameter type and a multi candidate all tell it from the core type. `class` and `my class`.",
    'shadow-scope'    => "`my class Int` inside a block shadows the built-in in that block only.",
    'shadow-constant' => "`my constant Int = Version` makes the name mean the other type.",
    'shadow-subset'   => "`subset Int of Cool …` makes the name a subset.",
    'shadow-role'     => "`role Int …` makes the name a role.",
    'shadow-package'  => "`package Int …` makes the name a package.",
    'shadow-lexsub'   => "`sub Int(\$x)` does not capture `Int(42)`: a type name followed by `(` is a coercion.",
    'shadow-enum'     => "An enum value named like a built-in type is that enum value.",
    'shadow-type-methods'     => "A user class named like a built-in type answers its own methods on the TYPE OBJECT,\n# ahead of the built-in arm of the same name.",
    'shadow-instance-methods' => "A user class named like a built-in type answers its own methods on an INSTANCE,\n# ahead of the built-in arm of the same name.";

my %out;
sub emit($family, $name, $code) { %out{$family} ~= "=== $name\n$code\n" }

for @types -> $t {
    for 'class', 'my class' -> $d {
        my $ds = $d.subst(' ', '-');
        emit 'shadow-class', "{$t}-{$ds}-method", "$d $t \{ method zork \{ 'mine' \} \}; say $t.zork; say $t.^name; say $t.new.zork;";
        emit 'shadow-class', "{$t}-{$ds}-mro",    "$d $t \{ \}; say {$t}.^mro.map(*.^name).join(' ');";
        if %lit{$t} -> $l {
            emit 'shadow-class', "{$t}-{$ds}-isa",   "$d $t \{ \}; say {$l}.isa($t); say $l ~~ $t; say {$l}.WHAT === $t;";
            emit 'shadow-class', "{$t}-{$ds}-sig",   "$d $t \{ \}; sub f($t \$x) \{ 'bound' \}; say (try f($l)) // 'refused';";
            emit 'shadow-class', "{$t}-{$ds}-multi", "$d $t \{ \}; multi g($t \$x) \{ 'user' \}; multi g(Any \$x) \{ 'any' \}; say g($l); say g($t.new);";
        }
    }
    emit 'shadow-constant', $t, "my constant $t = Version; say $t.^name; say {$t}.new('1.2').raku;";
    emit 'shadow-subset',   $t, "subset $t of Cool where \{ True \}; say $t.^name; say 'x' ~~ $t; say $t.HOW.^name;";
    emit 'shadow-role',     $t, "role $t \{ method zork \{ 'mine' \} \}; say $t.^name; say $t.HOW.^name; class C does $t \{ \}; say C.zork;";
    emit 'shadow-package',  $t, "package $t \{ our sub zork \{ 'mine' \} \}; say {$t}::zork(); say $t.HOW.^name;";
    emit 'shadow-lexsub',   $t, "sub $t\(\$x\) \{ 'mine' \}; say {$t}(42);";
    emit 'shadow-enum',     $t, "enum Colour <Red $t Blue>; say $t.^name; say $t.value;";
    if %lit{$t} -> $l {
        emit 'shadow-scope', $t, "\{ my class $t \{ \}; say {$l}.isa($t) \}; say {$l}.isa($t); say $l ~~ $t;";
    }
}
for %m.sort -> (:key($t), :value(@ms)) {
    for @ms -> $m {
        for 'class', 'my class' -> $d {
            my $ds = $d.subst(' ', '-');
            emit 'shadow-type-methods', "{$t}-{$m}-{$ds}",
                 "$d $t \{ method $m\(|\) \{ 'mine' \} \}; say $t.$m; say $t.$m\(1\); say $t.$m\('x', 2\);";
            emit 'shadow-instance-methods', "{$t}-{$m}-{$ds}",
                 "$d $t \{ method $m\(|\) \{ 'mine' \} \}; my \$o = $t.bless; say \$o.$m; say \$o.$m\(1\);" unless $m eq 'new';
        }
    }
}

my $dir = $*PROGRAM.parent.parent.add('families');
$dir.mkdir;
my $total = 0;
for %out.sort -> (:key($family), :value($text)) {
    $dir.add("$family.txt").spurt: "# %header{$family}\n# Generated by t/siblings/gen/shadow.raku; edit that, not this file.\n$text";
    my $n = +$text.lines.grep(*.starts-with('=== '));
    $total += $n;
    say "$family  $n";
}
say "total  $total";
