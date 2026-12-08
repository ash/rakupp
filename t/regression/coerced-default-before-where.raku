# Issue #296: `sub MAIN(IO() $inputfile where *.f = 'test.input')` printed its
# usage when run with no argument. The default stayed a Str, so `*.f` died on it
# and the candidate was dropped. The class: a parameter's DEFAULT is coerced by
# its coercion type as an argument is, before its `where` runs — when binding
# a positional (named defaults already were), in multi dispatch, and in MAIN.
# Siblings: t/siblings/families/coerced-default.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

sub a(IO() $f = '/') { $f.^name }
check a(), 'IO::Path', 'a positional default is coerced';
sub b(Int() $n = '7') { $n }
check b(), 7, 'Int() of a Str default';
sub f(IO() $d where *.d = '/') { $d.^name }
check f(), 'IO::Path', 'the where sees the coerced default';
multi m(IO() $d where *.d = '/') { 'dir' }
multi m(Int $n) { 'int' }
check m(), 'dir', 'multi dispatch coerces the default before its where';
multi n(IO() :$d where *.d = '/') { 'dir' }
check n(), 'dir', '…and a named default';
sub c(Int(Str) $n = 4.5) { $n }
check (try c()).defined, False, 'the source type is checked on a default too';

my $prog = $*TMPDIR.add("coerced-default-main-$*PID.raku");
$prog.spurt: q:to/END/;
    sub MAIN(IO() $d where *.d = '/') { say $d.^name }
    END
my $p = run $*EXECUTABLE, $prog, :out, :err;
check $p.out.slurp(:close).trim, 'IO::Path', 'the issue: MAIN uses the default';
$p.err.slurp(:close);
$prog.unlink;

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
