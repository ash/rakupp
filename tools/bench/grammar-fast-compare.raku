# Compare the two grammar matchers on every grammar we have: each program is
# run with RAKUPP_GRAMMAR_FAST=0 (the interpreter's matcher, the reference) and
# =1 (the compiled one), and the two runs must print the same and exit the same.
# One line per program: verdict, best time of each, and how many parses the
# compiled matcher took or declined.
#
#   rakupp tools/bench/grammar-fast-compare.raku                 # the showcases
#   rakupp tools/bench/grammar-fast-compare.raku --corpus        # + every grammar file under t/
#   rakupp tools/bench/grammar-fast-compare.raku --reps=5 js     # only programs whose line mentions "js"
#   rakupp tools/bench/grammar-fast-compare.raku --rakupp=build/rakupp --dir=~/roast/S05-grammar
#
# Run from the repository root. Exits 1 if any program differs.
#
# --corpus also runs each file in check mode (both matchers on every parse,
# their trees and action logs compared) and counts the MISMATCH lines. A few
# tests print a timing or a memory size; those show as DIFF with no mismatch
# and are listed apart at the end under "to look at".

sub MAIN(
    Str  $filter = '',              #= only programs whose command line contains this
    Int  :$reps = 3,                #= runs per matcher; the best time is reported
    Bool :$corpus = False,          #= add every file under t/ that declares a grammar
    Str  :$dir = '',                #= add every grammar file under this directory too
    Str  :$rakupp = $*EXECUTABLE.Str,  #= the binary to test
    Int  :$timeout = 120,           #= seconds a single run may take
) {
    my @cases;   # [label, args…]
    for <js python perl lisp> -> $lang {
        for "showcase/$lang/examples".IO.dir.sort -> $ex {
            @cases.push: ["$lang {$ex.basename}", "showcase/$lang/$lang.raku", $ex.Str];
            @cases.push: ["$lang --ast {$ex.basename}", "showcase/$lang/$lang.raku", '--ast', $ex.Str]
                if $lang ne 'lisp';
        }
    }
    for <js perl python lisp json markdown> -> $src {
        my $file = $src eq 'markdown' ?? 'showcase/markdown/md2html.raku' !! "showcase/$src/$src.raku";
        @cases.push: ["raku-grammar on {$file.IO.basename}", 'showcase/raku/raku-grammar.raku', $file];
    }
    @cases.push: ['json sample.json',      'showcase/json/json.raku', '--compact', 'showcase/json/sample.json'];
    @cases.push: ['markdown sample.md',    'showcase/markdown/md2html.raku', 'showcase/markdown/sample.md'];
    @cases.push: ['markdown LONGREAD.md',  'showcase/markdown/md2html.raku', 'LONGREAD.md'] if 'LONGREAD.md'.IO.e;
    @cases.push: ['ledger balance',        'showcase/ledger/ledger.raku', 'balance'];
    @cases.push: ['jg check',              'tools/bench/grammar-json/jg.raku', 'check'];
    @cases.push: ['jg parse sample.json',  'tools/bench/grammar-json/jg.raku', 'canon', 'showcase/json/sample.json'];

    my @corpus;
    if $corpus { @corpus.append: grammar-files($_) for <t/regression t/fixtures t/siblings> }
    if $dir    { @corpus.append: grammar-files($dir.subst(/^ '~'/, %*ENV<HOME>)) }
    @cases.push: [$_, $_] for @corpus.unique;

    @cases .= grep({ .join(' ').contains($filter) }) if $filter;
    die "nothing to run" unless @cases;

    my $tmp = $*TMPDIR.add("grammar-fast-compare-$*PID");
    $tmp.mkdir;
    my (@diff, @mismatch, @failed);
    my ($sum0, $sum1) = 0, 0;
    my $width = @cases.map(*[0].chars).max min 60;

    for @cases -> @c {
        my ($label, @args) = @c;
        my $in-corpus = @args.elems == 1 && @args[0] eq $label;
        my $cmd = (shq($rakupp), |@args.map(&shq)).join(' ');
        my %best;
        my %rc;
        for 1..$reps -> $i {
            for 0, 1 -> $mode {
                my ($ms, $rc) = timed($cmd, $mode.Str, "$tmp/o$mode", "$tmp/e$mode", $timeout);
                %best{$mode} = $ms if !%best{$mode}.defined || $ms < %best{$mode};
                %rc{$mode} = $rc;
            }
        }
        my $same = %rc<0> == %rc<1> && "$tmp/o0".IO.slurp(:bin) eqv "$tmp/o1".IO.slurp(:bin);

        # which parses the compiled matcher took
        timed($cmd, '1', "$tmp/ot", "$tmp/et", $timeout, :trace);
        my @tr = "$tmp/et".IO.lines.grep({ .starts-with('[grammar-fast]') && !.contains('parse()') });
        my $compiled = +@tr.grep(*.contains(': compiled'));
        my $nomatch  = +@tr.grep(*.contains('no match'));
        my $declined = @tr - $compiled - $nomatch;

        my $mism = 0;
        if $in-corpus {
            timed($cmd, 'check', "$tmp/oc", "$tmp/ec", $timeout);
            $mism = +"$tmp/ec".IO.lines.grep(*.contains('MISMATCH'));
            @mismatch.push: $label if $mism;
        }
        @diff.push: $label unless $same;
        @failed.push: "$label (exit {%rc<0>})" if %rc<0> != 0 && !$in-corpus;
        $sum0 += %best<0>; $sum1 += %best<1>;

        printf "%-{$width}s  %-4s  off %6d ms  on %6d ms  %5.2fx  compiled %d declined %d%s\n",
            $label.substr(0, $width), ($same ?? 'same' !! 'DIFF'), %best<0>, %best<1>,
            %best<0> / (%best<1> max 1), $compiled, $declined,
            ($mism ?? "  MISMATCH $mism" !! '');
    }

    .unlink for $tmp.dir;
    $tmp.rmdir;

    say '';
    printf "%d programs, %d ms off, %d ms on (%.2fx)\n", +@cases, $sum0, $sum1, $sum0 / ($sum1 max 1);
    say "exit code not 0 with the flag off: {+@failed}" if @failed;
    say "  $_" for @failed;
    if @diff || @mismatch {
        say "to look at ({+@diff} differ, {+@mismatch} with a check-mode mismatch):";
        say "  $_" for (|@diff, |@mismatch).unique;
        exit 1;
    }
    say "all the same";
}

# every .raku / .t / .rakumod file under $root that declares a grammar
sub grammar-files(Str $root) {
    my @found;
    my @todo = $root.IO;
    while @todo {
        my $d = @todo.shift;
        next unless $d.d;
        for $d.dir.sort -> $e {
            if $e.d { @todo.push: $e }
            elsif $e.extension eq 'raku' | 't' {
                my $text = try $e.slurp;
                @found.push: $e.Str if $text.defined && $text ~~ / ^^ \s* [ 'my' \s+ | 'our' \s+ | 'unit' \s+ ]? 'grammar' \s+ \w /;
            }
        }
    }
    @found
}

# One run of $cmd with the flag at $mode: milliseconds and exit code. stdout and
# stderr go to files (stderr apart, so a warning's address does not make a DIFF).
sub timed(Str $cmd, Str $mode, Str $out, Str $err, Int $timeout, Bool :$trace) {
    my %env = %*ENV;
    %env<RAKUPP_GRAMMAR_FAST> = $mode;
    if $trace { %env<RAKUPP_GRAMMAR_FAST_TRACE> = '1' } else { %env<RAKUPP_GRAMMAR_FAST_TRACE>:delete }
    my $guard = "perl -e 'alarm shift; exec @ARGV' $timeout";
    my $t = now;
    my $p = shell "$guard $cmd > {shq($out)} 2> {shq($err)} < /dev/null", :%env;
    (((now - $t) * 1000).Int, $p.exitcode)
}

sub shq(Str() $s) { "'" ~ $s.subst("'", "'\\''", :g) ~ "'" }
