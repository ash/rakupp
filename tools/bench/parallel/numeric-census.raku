# What each form of numeric.raku does to memory: which arrays it unpacks, the
# resident memory before and after it, the peak of the process, and the CPU
# time it took on all threads together.
#
#     rakupp tools/bench/parallel/numeric-census.raku [--n=10000000]
#         [--only=sum,axpy] [--rakupp=build/rakupp]
#
# "Unpacked" is in arrays of N elements: a native array holds machine words
# until something asks for its elements as Values, and from then on it holds
# both. "+1 empty" is an array unpacked before it had an element: it then grows
# as Values and never holds words. (Every form has two, @a and @b, which take a
# whole list next and are words again.) The count is RAKUPP_PACKED_CENSUS's, so it covers temporaries too.
# The CPU and the peak are of the whole process, with making the arrays; the
# row `none` is that alone. Needs /usr/bin/time (macOS -l, Linux -v).

sub MAIN(
    Int :$n      = 10_000_000,
    Str :$only,
    Str :$rakupp = $*EXECUTABLE.absolute,
) {
    my $script = $*PROGRAM.parent.add('numeric.raku').Str;
    my @forms = $only ?? $only.split(',') !! run($rakupp, $script, :out).out.slurp(:close).words;
    my $mac = $*KERNEL.name eq 'darwin';
    say '| form | time, s | process CPU, s | arrays unpacked | RSS before → after, MB | peak, MB |';
    say '|---|--:|--:|--:|--:|--:|';
    my $failed = 0;
    for @forms -> $f {
        my %env = |%*ENV, RAKUPP_PACKED_CENSUS => '1', NUMERIC_RSS => '1';
        my $p = run '/usr/bin/time', ($mac ?? '-l' !! '-v'), $rakupp, $script, $f, ~$n, :out, :err, :%env;
        my $out = $p.out.slurp(:close);
        my $err = $p.err.slurp(:close);
        if $p.exitcode != 0 { note "$f failed:\n$out$err"; $failed++; next }
        my $time = $out ~~ / (\d+ '.' \d+) 's' / ?? +$0 !! NaN;
        my ($before, $after) = $out ~~ / 'rss=' (\d+) '>' (\d+) / ?? (+$0, +$1) !! (0, 0);
        my $elems = [+] $err.match(/ 'unpacks, ' (\d+) ' elements' /, :g).map({ +$_[0] });
        my $empty = [+] $err.match(/ (\d+) ' unpacks, 0 elements' /, :g).map({ +$_[0] });
        my $arrays = ($elems / $n).round(0.01) ~ ($empty ?? " +$empty empty" !! '');
        my ($cpu, $peak);
        if $mac {
            $cpu  = $err ~~ / (\d+ '.' \d+) \s+ 'user' \s+ (\d+ '.' \d+) \s+ 'sys' / ?? $0 + $1 !! NaN;
            $peak = $err ~~ / (\d+) \s+ 'maximum resident' / ?? $0 / 1024 ** 2 !! NaN;
        }
        else {
            my $user = $err ~~ / 'User time (seconds): '   (<[\d.]>+) / ?? +$0 !! NaN;
            my $sys  = $err ~~ / 'System time (seconds): ' (<[\d.]>+) / ?? +$0 !! NaN;
            $cpu  = $user + $sys;
            $peak = $err ~~ / 'Maximum resident set size (kbytes): ' (\d+) / ?? $0 / 1024 !! NaN;
        }
        say sprintf '| %s | %.4f | %.2f | %s | %d → %d | %d |',
            $f, $time, $cpu, $arrays, $before, $after, $peak;
    }
    exit 1 if $failed;
}
