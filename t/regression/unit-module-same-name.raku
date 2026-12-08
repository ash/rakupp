# Issue #300: `unit module Sample; role Sample { … }` died "Redeclaration of
# symbol 'Sample'". `unit module M;` encloses every statement after it, so a
# role, class, grammar or subset named M declared there is M::M, inside it —
# as with a block `module M { class M {} }` — and two such inner declarations
# still redeclare each other.
# Siblings: t/siblings/families/unit-module-same-name.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

my $dir = $*TMPDIR.add("unit-same-name-{$*PID}");
mkdir $dir;
$dir.add('SRole.rakumod').spurt: q:to/END/;
    unit module SRole;
    role SRole { method hi { "hi from " ~ self.^name } }
    our sub make { (class :: does SRole {}).new }
    END
$dir.add('SClass.rakumod').spurt: "unit module SClass;\nclass SClass \{ has \$.n = 5 }\n";
$dir.add('SSub.rakumod').spurt: "unit module SSub;\nsubset SSub of Int where * > 0;\nour sub ok(\$x) \{ \$x ~~ SSub }\n";
$dir.add('STwice.rakumod').spurt: "unit module STwice;\nclass STwice \{ }\nclass STwice \{ }\n";
sub run-with(Str $code) {
    my $p = run($*EXECUTABLE, '-I', ~$dir, '-e', $code, :out, :err);
    ($p.out.slurp(:close) ~ $p.err.slurp(:close)).trim
}

check run-with('need SRole; class C does SRole::SRole {}; say C.new.hi; say SRole::SRole.^name'),
      "hi from C\nSRole::SRole", 'a role named like its unit module';
check run-with('need SClass; say SClass::SClass.new.n; say SClass::SClass.^name'),
      "5\nSClass::SClass", 'a class named like its unit module';
check run-with('need SSub; say SSub::ok(3), SSub::ok(-3)'), 'TrueFalse', 'a subset named like its unit module';
check run-with('need STwice; say "loaded"').contains('Redeclaration'), True, 'two inner classes still redeclare';

sub rmtree(IO() $p) { if $p.d { rmtree($_) for $p.dir; $p.rmdir } else { $p.unlink } }
rmtree $dir;   # (Rakudo leaves a .precomp there)

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
