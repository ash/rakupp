# Issues #314 and #302: two scans read raw source before it is lexed, and both
# read text as code. `say "our sub term:<$kebab-case-name>"` declared a term,
# so `my $kebab-case-name` became "Malformed my" (#314). A used module's
# `has $.class is rw` declared a type named `is`, and the importer's
# `is value(), 'wanted', 'why'` became the call `is()` — a passing test (#302).
# The class: those scans count a byte only when it is code (not a comment, pod,
# a string or a heredoc), and a declarator keyword only where a word starts.
# Siblings: t/siblings/families/raw-source-scans.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

check (EVAL 'my $kebab-case-name = 1; my $s = "our sub term:<$kebab-case-name>"; $kebab-case-name + 1'), 2,
      'a term declaration in a string declares nothing';
check (EVAL "my \$x-y = 1;\n=begin pod\nour sub term:<\$x-y> \{ 42 }\n=end pod\n\$x-y + 1"), 2,
      'nor in pod';
check (EVAL "sub plus(*\@a) \{ [+] \@a }; my \$s = q\{sub infix:<plus>}; plus 1, 2"), 3,
      'an infix declaration in a q{} string declares nothing';
check (EVAL "#`( sub q(\$x) \{ } ) q\{hi}"), 'hi', 'a quote-word sub in an embedded comment declares nothing';

my $dir = $*TMPDIR.add("raw-scans-{$*PID}");
mkdir $dir;
$dir.add('RClass.rakumod').spurt: 'class RClass { has $.class is rw }';
$dir.add('RExp.rakumod').spurt: q:to/END/;
    sub t3($a, $b) is export { "T3: {$a} {$b}" }
    END
$dir.add('RPod.rakumod').spurt: "=begin pod\nA class t3 is only prose here.\n=end pod\n\nclass RPod \{ }\n";
sub run-with(Str $code) {
    my $p = run($*EXECUTABLE, '-I', ~$dir, '-e', $code, :out, :err);
    ($p.out.slurp(:close) ~ $p.err.slurp(:close)).trim
}
check run-with('sub is(*@a) { say +@a }; use RClass (); is 1, 2, 3'), '3',
      'a used module\'s `has $.class is rw` declares no type `is`';
check run-with('use RExp; use RPod (); say t3 1, 2'), 'T3: 1 2',
      'prose in a used module\'s pod declares no type';
sub rmtree(IO() $p) { if $p.d { rmtree($_) for $p.dir; $p.rmdir } else { $p.unlink } }
rmtree $dir;   # (Rakudo leaves a .precomp there)

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
