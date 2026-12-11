unit module Home;

# Runs a program in a child whose HOME is the fixture beside the probe, so the
# head of its default repository chain is the store in home/.raku: two versions
# of Sib::Chain (0.0.3 and 0.1.0, zef:sib, api 1, each with bin/sib-chain) and
# Sib::Other 2.0 (zef:other, api 0), as Rakudo's own .install wrote them.
sub at-home(Str $code) is export {
    my $p = run $*EXECUTABLE, '-e', $code, :out,
                :env(%( |%*ENV, HOME => $*CWD.parent.add('home').Str, RAKULIB => '' ));
    print $p.out.slurp(:close);
}
