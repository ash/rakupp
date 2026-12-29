# github issue #409: a deb or rpm build installs one distribution into an empty
# root, and its package manager brings the dependencies. `rakupp install` had no
# way to be told so: it looked only in the store it was writing, found none of
# them there, and fetched and installed them all into the package.
#
# --no-deps, or RAKUPP_INSTALL_NO_DEPS=1 for a whole build, installs what is
# named and nothing it depends on.
#
# Everything runs against stores built in a temp directory, from dists made
# there too, and an index file made there. The user's own store is never
# touched, and nothing is fetched. `rakupp install` is this engine's tool, so on
# Rakudo the file says so and passes.

my $ok = True;
sub check($got, $want, $label) {
    unless $got eqv $want { note "FAIL: $label — {$got.raku} vs {$want.raku}"; $ok = False }
}

if $*RAKU.compiler.name ne 'Raku++' {
    say "PASS";   # `rakupp install` is Raku++'s own tool
    exit 0;
}

my $root = $*TMPDIR.add("rakupp-nodeps-{$*PID}");
LEAVE { try run 'rm', '-rf', $root.Str }
$root.mkdir;

sub make-dist(Str $dir, Str $name, Str $source, Str $deps) {
    my $d = $root.add($dir);
    $d.add('lib').mkdir;
    my $file = "lib/{$name.subst('::', '-', :g)}.rakumod";
    $d.add($file).spurt("unit module $name;\n$source\n");
    $d.add('META6.json').spurt:
        qq[\{"name":"$name","version":"1.0","auth":"zef:test","provides":\{"$name":"$file"\},$deps\}];
    $d
}

my $base = make-dist('Base', 'Nd::Base', 'sub base is export { "base" }', '"depends":[]');
my $top  = make-dist('Top', 'Nd::Top', 'use Nd::Base; sub top is export { "top on " ~ base }',
                     '"depends":["Nd::Base:ver<1.0+>:auth<cpan:TEST>","ssl:from<native>","Test"],'
                   ~ '"test-depends":["Nd::Checker"]');
# the build hook and the suite both need the dependency --no-deps left alone
$top.add('Build.rakumod').spurt:
    'use Nd::Base; class Build { method build($dir) { "$dir/built".IO.spurt(base); True } }';
$top.add('t').mkdir;
$top.add('t/top.rakutest').spurt: 'use Test; use Nd::Top; plan 1; is top, "top on base";';

$root.add('index.json').spurt: q:to/END/;
    [{"name":"Nd::Base","version":"1.0","auth":"zef:test","path":"B/1.tar.gz",
      "provides":{"Nd::Base":"lib/B.rakumod"},"depends":[]},
     {"name":"Nd::Checker","version":"1.0","auth":"zef:test","path":"C/1.tar.gz",
      "provides":{"Nd::Checker":"lib/C.rakumod"},"depends":[]},
     {"name":"Nd::Named","version":"1.0","auth":"zef:test","path":"N/1.tar.gz",
      "provides":{"Nd::Named":"lib/N.rakumod"},"depends":["Nd::Base"]}]
    END
%*ENV<RAKUPP_INSTALL_INDEX> = $root.add('index.json').absolute;
%*ENV<RAKUPP_SITE>          = $root.add('site').absolute;
%*ENV<RAKUPP_INSTALL_NO_DEPS>:delete;

my $program = $root.add('app.raku');
$program.spurt("use Nd::Top;\nsay top;\n");

sub tool(Str $store, *@args) {
    my $p = run $*EXECUTABLE, |@args, "--to={$root.add($store).absolute}", :out, :err;
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    %(:$out, :$err, exit => $p.exitcode)
}
sub installed(Str $store) {
    tool($store, 'install', '--list', '-q')<out>.lines.map(*.words[0]).sort.join(' ')
}
sub planned(%r) { %r<out>.lines.grep(*.starts-with('  Nd::')).map(*.words[0].subst(/':ver<' .*/, '')).sort.join(' ') }

# the package manager's half: Nd::Base is in the store every user shares
check tool('site', 'install', $base.Str)<exit>, 0, 'the dependency installs into the site store';

# 1. without the option the plan has everything, though the site store holds one
check planned(tool('pkg', 'install', '--dry-run', $top.Str)), 'Nd::Base Nd::Checker Nd::Top',
      'a plain install into an empty root plans the dependencies';

# 2. with it, the dist alone; its hook and its suite find the site store's copy
my %r = tool('pkg', 'install', '--no-deps', $top.Str);
check %r<exit>, 0, '--no-deps installs';
check installed('pkg'), 'Nd::Top:ver<1.0>:auth<zef:test>', '…the dist, and nothing else';
check $top.add('built').e && $top.add('built').slurp, 'base', '…with its build hook run against the site store';
check ?%r<out>.contains('ssl'), False, '…a system library is not reported';
# what no store has is named, and is not an error; an :auth the store's copy
# does not carry is not "missing"
check ?%r<err>.contains('Nd::Checker — Nd::Top needs it, and it is in no store'), True,
      '…and a dependency found nowhere is named';
check ?%r<err>.contains('Nd::Base'), False, '…but not one the site store holds';

# 3. --no-test leaves the test dependencies out of that report; the option may
#    follow the name; -q keeps the warning
{
    temp %*ENV<RAKUPP_SITE> = $root.add('empty').absolute;
    $top.add('Build.rakumod').unlink;
    my %q = tool('quiet', 'install', $top.Str, '--no-deps', '--no-test', '-q');
    check %q<exit>, 0, 'a dependency nothing has does not stop the install';
    check %q<out>, '', '…-q prints nothing on stdout';
    check ?%q<err>.contains('Nd::Base:ver<1.0+>:auth<cpan:TEST> — Nd::Top needs it'), True, '…and still warns';
    check ?%q<err>.contains('Nd::Checker'), False, '…not about a test dependency under --no-test';
}

# 4. a name from the index, and two dists where one answers the other
check planned(tool('n', 'install', '--dry-run', '--no-deps', 'Nd::Named')), 'Nd::Named',
      'a name from the index is planned alone';
{
    temp %*ENV<RAKUPP_SITE> = $root.add('empty').absolute;
    my %two = tool('n', 'install', '--dry-run', '--no-deps', 'Nd::Named', 'Nd::Base');
    check planned(%two), 'Nd::Base Nd::Named', 'both named dists are planned';
    check ?%two<out>.contains('skipped:'), False, '…and one that is in the plan is not missing';
}

# 5. the environment variable; 0 and empty are off, and the command line wins
{
    temp %*ENV<RAKUPP_INSTALL_NO_DEPS> = '1';
    check planned(tool('n', 'install', '--dry-run', 'Nd::Named')), 'Nd::Named', 'RAKUPP_INSTALL_NO_DEPS=1 is --no-deps';
    check planned(tool('n', 'install', '--dry-run', '--/no-deps', 'Nd::Named')), 'Nd::Base Nd::Named',
          '…which --/no-deps overrides';
    my %e = tool('n', 'install', $program.Str);
    check %e<exit>, 2, '…and a program is refused under it too';
    check ?%e<err>.contains('RAKUPP_INSTALL_NO_DEPS is set'), True, '…saying where the option came from';
    for '0', '' -> $off {
        %*ENV<RAKUPP_INSTALL_NO_DEPS> = $off;
        check planned(tool('n', 'install', '--dry-run', 'Nd::Named')), 'Nd::Base Nd::Named',
              "RAKUPP_INSTALL_NO_DEPS='$off' is off";
    }
}

# 6. a program IS its dependencies: refused, before the store is made
my %p = tool('prog', 'install', '--no-deps', $program.Str);
check %p<exit>, 2, '--no-deps with a program is a usage error';
check ?%p<err>.contains('is a program'), True, '…that says why';
check $root.add('prog').e, False, '…and touches nothing';

# 7. so is --auto, which installs what a program needs to run
my %a = tool('auto', 'install', '--auto', '--no-deps', 'Nd::Named');
check %a<exit>, 2, '--auto with --no-deps is a usage error';
check ?%a<err>.contains('--auto and --no-deps'), True, '…that names both';
check $root.add('auto').e, False, '…and touches nothing';

say $ok ?? "PASS" !! "FAIL";
