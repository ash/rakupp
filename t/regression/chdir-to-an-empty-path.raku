# `chdir ''` stays where it is; `''.IO`, and so `indir ''`, refuses.

my $fails = 0;
sub check($got, $want, $what) {
    if $got ne $want { say "FAIL: $what: got $got, want $want"; $fails++ }
}

my $here = $*CWD.Str;
chdir '';
check $*CWD.IO.resolve.Str, $here.IO.resolve.Str, 'chdir to nowhere';
try indir '', { 5 };
check $!.defined, True, 'indir to nowhere';

say $fails ?? "FAIL ($fails)" !! 'PASS';
exit $fails ?? 1 !! 0;
