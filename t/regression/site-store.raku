# Regression (github issue #363): modules installed once for every user.
# `sudo rakupp install Foo` wrote root's ~/.raku, and no other account found
# Foo there. The site store is the one every user of a rakupp shares:
# `rakupp install --to=site` writes it, and every user's `use` searches it
# after their own ~/.raku. RAKUPP_SITE names it here, and HOME is a temp
# directory per "user", so neither the user's own store nor the checkout's
# share/ is touched. `rakupp install` is this engine's tool, so on Rakudo the
# file says so and passes.

my $ok = True;
sub check($got, $want, $label) {
    unless $got eqv $want { note "FAIL: $label — {$got.raku} vs {$want.raku}"; $ok = False }
}

if $*RAKU.compiler.name ne 'Raku++' {
    say "PASS";   # `rakupp install` is Raku++'s own tool
    exit 0;
}

my $root = $*TMPDIR.add("rakupp-site-{$*PID}");
LEAVE { try { run 'chmod', '-R', 'u+w', $root.Str; run 'rm', '-rf', $root.Str } }
$root.mkdir;
my $site = $root.add('site');

sub make-dist($name, $ver, $says) {
    my $d = $root.add($name); $d.add('lib/Site').mkdir;
    $d.add('META6.json').spurt: qq:to/END/;
        \{"name":"Site::Probe","version":"$ver","auth":"zef:test","description":"probe",
         "provides":\{"Site::Probe":"lib/Site/Probe.rakumod"},"depends":[]}
        END
    $d.add('lib/Site/Probe.rakumod').spurt: "unit module Site::Probe; sub probe is export \{ '$says' }\n";
    $d
}

sub as-user($user, *@args, :$site-dir = $site) {
    my $home = $root.add("home-$user"); $home.mkdir unless $home.d;
    my %env = %*ENV, HOME => $home.Str, RAKUPP_SITE => $site-dir.Str;
    my $p = run $*EXECUTABLE, |@args, :%env, :out, :err;
    my $out = $p.out.slurp(:close) ~ $p.err.slurp(:close);
    ($out.trim, $p.exitcode)
}

my $d1 = make-dist('d1', '0.1', 'from site');
my $d2 = make-dist('d2', '0.05', 'from home');

# 1. --to=site writes the site store, not the installing user's ~/.raku
{
    my ($out, $rc) = as-user('root', 'install', '-q', '--no-test', '--to=site', $d1.Str);
    check($rc, 0, 'install --to=site exits 0');
    check($site.add('dist').dir.elems, 1, 'the site store holds the dist record');
    check($root.add('home-root/.raku/dist').e, False, "…and the installer's ~/.raku none");
}

# 2. another user loads it
{
    my ($out, $rc) = as-user('alice', '-MSite::Probe', '-e', 'say probe()');
    check($out, 'from site', 'another user loads the site module');
    check($rc, 0, '…and exits 0');
}

# 3. the registry and the chain name it
{
    my ($out, $) = as-user('alice', '-e',
        'say CompUnit::RepositoryRegistry.repository-for-name("site").prefix.Str; '
        ~ 'say $*REPO.repo-chain.first({ .prefix.Str eq %*ENV<RAKUPP_SITE> }).name');
    check($out.lines.List, ($site.Str, 'site'), 'repository-for-name and repo-chain answer the site store');
}

# 4. a user's own copy wins, even an older one: ~/.raku comes first in the chain
{
    my ($, $rc) = as-user('bob', 'install', '-q', '--no-test', '--to=home', $d2.Str);
    check($rc, 0, 'install --to=home exits 0');
    check($root.add('home-bob/.raku/dist').dir.elems, 1, '--to=home writes ~/.raku');
    my ($out, $) = as-user('bob', '-MSite::Probe', '-e', 'say probe()');
    check($out, 'from home', "the user's own copy wins");
}

# 5. --list reads the site store
{
    my ($out, $rc) = as-user('alice', 'install', '--to=site', '--list', '-q');
    check($out.contains('Site::Probe:ver<0.1>'), True, '--to=site --list lists the site dist');
}

# 6. an account that cannot write the store is told so before anything runs
#    (root writes anywhere, and Windows has no chmod, so neither shows it)
if !$*DISTRO.is-win && $*USER ne 'root' {
    my $ro = $root.add('ro'); $ro.mkdir;
    run 'chmod', '555', $ro.Str;
    my ($out, $rc) = as-user('alice', 'install', '--no-test', '--to=site', $d1.Str,
                             :site-dir($ro.add('site')));
    check($rc, 1, 'an unwritable site store exits 1');
    check($out.contains('cannot write to the store'), True, '…saying it cannot write');
    check($out.contains('sudo rakupp install --to=site'), True, '…and how to');
    check($out.contains('installing'), False, '…before installing anything');
}

# 7. a link to the binary is the same rakupp with the same site store: the
#    store hangs off the binary's REAL path (macOS reported the link's own,
#    so /usr/local/bin/rakupp -> /opt/rakupp/bin/rakupp looked in /usr/local)
if !$*DISTRO.is-win {
    my $bin = $root.add('linkbin'); $bin.mkdir;
    run 'ln', '-s', $*EXECUTABLE.absolute, $bin.add('rakupp').Str;
    my %env = %*ENV; %env<RAKUPP_SITE>:delete;
    my $p = run $bin.add('rakupp').Str, '-e',
        'print CompUnit::RepositoryRegistry.repository-for-name("site").prefix.Str', :%env, :out, :err;
    my $got = $p.out.slurp(:close); $p.err.slurp(:close);
    my $want = $*EXECUTABLE.absolute.IO.resolve.parent.parent.add('share/rakupp/site').Str;
    check($got, $want, 'a link to the binary answers the real binary\'s site store');
}

# 8. a relative --to names the same store for a build hook: the hook runs in
#    the dist's extract directory, and `-I inst#relstore` named nothing there
#    (no site store here: the dependency is found in relstore or nowhere)
{
    my $b = $root.add('built'); $b.add('lib/Site').mkdir;
    $b.add('META6.json').spurt: q:to/END/;
        {"name":"Site::Built","version":"0.1","auth":"zef:test","description":"probe",
         "provides":{"Site::Built":"lib/Site/Built.rakumod"},
         "depends":["Site::Probe"],"build-depends":["Site::Probe"]}
        END
    $b.add('lib/Site/Built.rakumod').spurt: "unit module Site::Built;\n";
    $b.add('Build.rakumod').spurt:
        "use Site::Probe;\nclass Build \{ method build(\$) \{ probe() eq 'from site' \} }\n";
    my $work = $root.add('work'); $work.mkdir;
    my %env = %*ENV, HOME => $root.add('home-carol').Str, RAKUPP_SITE => $root.add('no-site').Str;
    my @cmd = $*EXECUTABLE, 'install', '-q', '--no-test', '--to=relstore';
    my $p = run |@cmd, $d1.Str, :%env, :cwd($work), :out, :err;
    $p.out.slurp(:close); $p.err.slurp(:close);
    $p = run |@cmd, $b.Str, :%env, :cwd($work), :out, :err;
    my $out = $p.out.slurp(:close) ~ $p.err.slurp(:close);
    check($p.exitcode, 0, 'a build hook sees a relative --to store');
    note $out.indent(4) if $p.exitcode;
    check($work.add('relstore/dist').dir.elems, 2, '…and both dists are in it');
}

say $ok ?? "PASS" !! "FAIL";
