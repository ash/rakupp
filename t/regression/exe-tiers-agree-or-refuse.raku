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

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
