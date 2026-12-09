# Regression (issue #311): a binary that embeds a module which registers a
# slang printed "===WARNING=== Module X EXPORT failed: Dynamic variable
# $*LANG not found" every time it loaded that module. Text::CSV and IO::String
# both `use Slang::Tuxic`, so a program using Text::CSV warned twice.
#
# A slang's EXPORT talks to the compile-time language object, which only the
# parse has. The disk loader knows a slang module by its source and keeps
# quiet about the expected failure; the embedded loader read only the stored
# tree and reported it. The slang below registers itself the way Slangify
# does, so the test needs nothing installed.

sub ck($got, $want, $desc) {
    return if $got eqv $want;
    say "FAIL: $desc — got {$got.raku}, want {$want.raku}";
    exit 1;
}

unless $*RAKU.compiler.name eq 'Raku++' {
    note 'issue-311: not rakupp, nothing to compile';
    say 'PASS';
    exit 0;
}

my $work = $*TMPDIR.add("rakupp-issue-311-$*PID");
mkdir $work.add('lib');
LEAVE {
    if $work.e {
        .unlink for $work.add('lib').dir; $work.add('lib').rmdir;
        .unlink for $work.dir; $work.rmdir;
    }
}

$work.add('lib/SpacedSlang.rakumod').spurt: q:to/END/;
    my role SpacedCalls {
        token methodop { <longname> \s* <args>? }
    }
    sub EXPORT(|) {
        $*LANG.define_slang('MAIN', $*LANG.slang_grammar('MAIN').^mixin(SpacedCalls), $*LANG.actions);
        Map.new
    }
    END
$work.add('lib/UsesSpacedSlang.rakumod').spurt: q:to/END/;
    use SpacedSlang;
    unit module UsesSpacedSlang;
    sub hello() is export { 'hello' }
    END
$work.add('prog.raku').spurt: q:to/END/;
    use lib $?FILE.IO.parent.add('lib').Str;
    use UsesSpacedSlang;
    say hello();
    END

for <bundle exe> -> $mode {
    my $bin = $work.add("p-$mode");
    my $b = run $*EXECUTABLE, "--$mode", '-q', $work.add('prog.raku').Str, '-o', $bin.Str, :out, :err;
    $b.out.slurp(:close); $b.err.slurp(:close);
    ck $b.exitcode, 0, "--$mode builds";
    my $r = run $bin.Str, :out, :err;
    ck $r.out.slurp(:close), "hello\n", "--$mode: the program runs";
    ck $r.err.slurp(:close), '', "--$mode: loading the slang module warns about nothing";
}

say 'PASS';
