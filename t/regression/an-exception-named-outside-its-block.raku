# An exception a module declares under X:: is named X::… also outside the block
# that has the `use`, as `throws-like { use JSON::Tiny; … }, X::JSON::Tiny::Invalid`
# does. The module is written here: a compiled program carries no module that
# only a block uses.
BEGIN {
    my $dir = $*TMPDIR.add("rakupp-names-{$*PID}");
    $dir.mkdir;
    $dir.add('NmEx.rakumod').spurt: q:to/M/;
        unit module NmEx;
        class X::NmEx::Bad is Exception { method message { 'bad' } }
        sub fail-it is export { X::NmEx::Bad.new.throw }
        M
    %*ENV<NM_DIR> = $dir.Str;
}
use lib %*ENV<NM_DIR>;
END { .unlink for %*ENV<NM_DIR>.IO.dir(test => /rakumod$/); try %*ENV<NM_DIR>.IO.rmdir }
sub thrown(&code, $type) { try code(); $! ~~ $type }
unless thrown({ use NmEx; fail-it }, X::NmEx::Bad) { say "FAIL: got {$!.raku}"; exit 1 }
say 'PASS';
