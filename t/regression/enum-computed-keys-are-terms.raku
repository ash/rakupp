# Issue #297: `enum Square (1..8 X[R~] "a".."h"); for a1, e1 { .say }` died
# "Function 'e1' needs parens to avoid gobbling block": the parser learned enum
# members only from a literal list. Rakudo evaluates the value list at compile
# time, so the members are terms from the declaration on, whatever computes
# them — and so are the members of an enum a used module exports.
# Siblings: t/siblings/families/enum-computed-keys.txt.
#
# Contract: exit 0 + last line PASS.
use MONKEY-SEE-NO-EVAL;
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

check (EVAL 'enum Square (1..8 X[R~] "a".."h"); my @s; for a1, e1 { @s.push: ~$_ }; @s'), ['a1', 'e1'],
      'a metaop-computed list, before a block';
check (EVAL 'enum E1 (<lo hi>.map: { $_ => $++ }); if hi { "t" }'), 't', 'a .map list, before a block';
check (EVAL 'enum E2 (<lo2 hi2>.map: { $_ => $++ }); hi2 ~ "x"'), 'hi2x', 'a member before an infix';
check (EVAL 'constant K = <m n>; enum E3 (K); n.value'), 1, 'a list from a constant';

my $dir = $*TMPDIR.add("enum-keys-{$*PID}");
mkdir $dir;
$dir.add('ChessEnum.rakumod').spurt: "unit module ChessEnum;\nenum Square is export (1..8 X[R~] \"a\"..\"h\");\n";
my $p = run($*EXECUTABLE, '-I', ~$dir, '-e', 'use ChessEnum; for a1, e1 { .say }', :out, :err);
check ($p.out.slurp(:close) ~ $p.err.slurp(:close)).trim, "a1\ne1", 'an exported computed enum';
sub rmtree(IO() $p) { if $p.d { rmtree($_) for $p.dir; $p.rmdir } else { $p.unlink } }
rmtree $dir;   # (Rakudo leaves a .precomp there)

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
