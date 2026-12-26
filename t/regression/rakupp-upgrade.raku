# Regression: `rakupp upgrade` — the engine updater (tools/upgrade.raku).
#
# Network-free. Every row here is about a decision the tool makes BEFORE it
# would fetch anything: whose install this is, and whether the release named is
# newer than the one running. `--version` short-circuits the "what is the
# latest" question, so nothing below touches GitHub.
#
# The fixtures are HARD LINKS to the running engine, not symlinks: rakupp
# resolves $*EXECUTABLE through a symlink to its real path, so a symlinked
# fixture would report the REAL prefix and every row would test the same thing.
# A hard link has no target to resolve, so the engine reports the fixture's own
# path — which is the whole point of the fixture.
#
# Three traps these rows exist for:
#
#  1. VERSION ORDER IS NUMERIC. 3.9.0 is older than 3.27.0 and sorts after it
#     as a string, so an engine on 3.27.0 offered 3.9.0 would "upgrade"
#     backwards. See docs/dev/plans/VERSIONS.md.
#  2. THE RECEIPT IS ACTUALLY READ. It is parsed with `try`, and `$j = try EXPR
#     unless $j` does NOT skip the assignment — `try` is a statement prefix, so
#     it takes the modifier inside itself and assigns the skipped statement's
#     empty Slip over the hash just parsed. That shape silently turned every
#     managed install into "not installed by the rakupp installer".
#  3. A FOREIGN PREFIX IS REFUSED, and refused LOUDLY. Overwriting a Homebrew,
#     Nix, Guix or distribution rakupp is that package manager's business, and
#     a refusal that exited 0 would let a script believe it had upgraded.
#
#  4. A MISSING ARCHIVE IS EXPLAINED, and the install stays as it was. A curl
#     of our own on PATH plays GitHub for those rows.
#
# Contract: exit 0 + last line PASS.
my @fail;
my $rakupp = $*EXECUTABLE.absolute;
my $tmp    = $*TMPDIR.add("rakupp-upgrade-{$*PID}");
$tmp.mkdir;

END { try { rmtree($tmp) } }

sub rmtree($d --> Nil) {
    return unless $d.defined && $d.IO.e;
    for $d.IO.dir -> $e {
        if $e.d && !$e.l { rmtree($e) } else { try $e.unlink }
    }
    try rmdir($d);
}

# A prefix with a rakupp in its bin/, hard-linked so the engine reports THIS
# path as its own. Returns Nil when the link cannot be made (a $TMPDIR on
# another filesystem), and the caller skips rather than fails: a fixture that
# could not be built has proved nothing either way.
sub fixture(Str $name, :$receipt, :$cmake) {
    my $prefix = $tmp.add($name);
    $prefix.add('bin').mkdir;
    my $exe = $prefix.add('bin').add('rakupp');
    my $p = try run 'ln', $rakupp, $exe.absolute, :out, :err;
    if $p { $p.out.slurp(:close); $p.err.slurp(:close) }
    return Nil unless $p && $p.exitcode == 0 && $exe.e;
    $prefix.add('rakupp-install.json').spurt($receipt) if $receipt;
    $prefix.add('CMakeCache.txt').spurt("# a build tree\n") if $cmake;
    return $exe;
}

sub managed-receipt(Str $prefix) {
    qq:to/JSON/;
    \{
      "installed_by": "install.sh",
      "version": "0.0.0",
      "asset": "rakupp-macos-universal.tar.gz",
      "prefix": "$prefix",
      "raku_symlink": false,
      "rc_files": []
    \}
    JSON
}

sub upgrade($exe, *@args) {
    my $p = run $exe.absolute, 'upgrade', |@args, :out, :err;
    my $out = $p.out.slurp(:close) ~ $p.err.slurp(:close);
    return ($p.exitcode, $out);
}

sub check($ok, $what, $detail = '') {
    @fail.push("$what" ~ ($detail ?? " — $detail" !! '')) unless $ok;
}

my $running = $*RAKU.compiler.id;
say "# running engine reports $running";

# ---- a managed install: the receipt is read, and order is numeric -----------
my $managed = fixture('managed', receipt => managed-receipt($tmp.add('managed').absolute));
if $managed {
    my ($rc, $out) = upgrade($managed, '--check', '--version', 'v99.0.0');
    check($rc == 0, '--check on a managed install exits 0', "exit $rc");
    check($out.contains('99.0.0 is available'),
          'a newer release is offered', $out.lines[0] // '');
    # The receipt was READ: without it the tool refuses instead of reporting.
    check(!$out.contains('not installed by the rakupp installer'),
          'the receipt is parsed, not silently lost', $out.lines[*-1] // '');

    # 3.9.0 is OLDER than 3.27.0 and sorts AFTER it as a string.
    ($rc, $out) = upgrade($managed, '--check', '--version', 'v3.9.0');
    check($rc == 0, '--check against an older release exits 0', "exit $rc");
    check(!$out.contains('is available'),
          'an older release is not offered as an upgrade', $out.trim);

    # And the same shape one component further out, so a comparison that
    # happened to work on two digits is not mistaken for a correct one.
    ($rc, $out) = upgrade($managed, '--check', '--version', 'v3.27.0');
    check($rc == 0 && !$out.contains('is available'),
          'the running version is not offered as an upgrade', $out.trim);
}
else {
    say '# skip: could not hard-link a fixture (a $TMPDIR on another filesystem?)';
}

# ---- a release that lacks this archive -------------------------------------
# The curl here knows the addresses in $web and answers 404 (exit 22) to every
# other. It also writes down what it was asked for: the download has to come
# from the tag the tool was told about, not from latest/download.
my $lacking = $*DISTRO.is-win ?? Nil
    !! fixture('lacking', receipt => managed-receipt($tmp.add('lacking').absolute));
if $lacking {
    my $GH    = 'https://github.com/ash/rakupp/releases';
    my $asset = 'rakupp-macos-universal.tar.gz';
    my $web   = $tmp.add('web');
    my $asked = $tmp.add('asked');
    my $fake  = $tmp.add('fakebin');
    my $served = $tmp.add('served');
    $served.mkdir;
    $fake.mkdir;
    $fake.add('curl').spurt(q:to/SH/.subst('WEB', $web.absolute, :g).subst('ASKED', $asked.absolute, :g).subst('SERVED', $served.absolute, :g));
        #!/bin/sh
        fmt= out=
        while [ $# -gt 0 ]; do
            case $1 in
                -o) out=$2; shift ;;
                --proto|--max-time) shift ;;
                -w) fmt=$2; shift ;;
                https://*) url=$1 ;;
            esac
            shift
        done
        echo "$url" >> "ASKED"
        grep -qxF "$url" "WEB" || { echo "curl: (22) error: 404" >&2; exit 22; }
        file=SERVED/${url##*/}
        [ ! -f "$file" ] || [ "$out" = /dev/null ] || cp "$file" "$out"
        [ -z "$fmt" ] || printf 'https://github.com/ash/rakupp/releases/tag/v99.1.0'
        SH
    $fake.add('curl').chmod(0o755);

    my $old-path = %*ENV<PATH>;
    %*ENV<PATH> = $fake.absolute ~ ':' ~ $old-path;
    LEAVE %*ENV<PATH> = $old-path if $old-path;

    $web.spurt(($GH, "$GH/latest", "$GH/tag/v99.1.0").join("\n") ~ "\n");
    my ($rc, $out) = upgrade($lacking);
    check($rc != 0, 'a release without the archive fails the upgrade', "exit $rc");
    check($out.contains("v99.1.0 has no $asset"), 'and says what is missing', $out.trim);
    check($out.contains("rakupp $running is still installed"), 'and that nothing changed', $out.trim);
    check($asked.lines.first("$GH/download/v99.1.0/$asset").defined,
          'the download is from the tag it was told about', $asked.slurp);
    check(!$asked.slurp.contains('latest/download'), 'and not from latest/download', $asked.slurp);
    check($lacking.e && !$tmp.add('lacking').add('.rakupp-upgrade').e,
          'the engine is there and the staging directory is not');

    ($rc, $out) = upgrade($lacking, '--version', 'v98.0.0');
    check($rc != 0 && $out.contains('there is no release v98.0.0'),
          'a version that does not exist is called that', $out.trim);

    $web.spurt('');
    ($rc, $out) = upgrade($lacking, '--version', 'v99.1.0');
    check($rc != 0 && $out.contains('download failed') && !$out.contains('has no'),
          'no network is a failed download, not a missing archive', $out.trim);

    # ---- the swap: bin/ goes file by file, the rest entry by entry ----------
    # An archive whose engine does not run, then one whose engine does.
    my $prefix = $tmp.add('lacking');
    my $bin    = $prefix.add('bin');
    sub publish($engine) {
        my $pay = $tmp.add('pay');
        rmtree($pay);
        $pay.add('rakupp/bin').mkdir;
        $pay.add('rakupp/lib').mkdir;
        $pay.add('rakupp/lib/marker').spurt('new');
        $engine($pay.add('rakupp/bin/rakupp'));
        run 'tar', '-czf', $served.add($asset).absolute, '-C', $pay.absolute, 'rakupp';
        use Digest::Native;
        $served.add("$asset.sha256").spurt(sha256-hex($served.add($asset).slurp(:bin)));
    }
    sub leftovers() { $prefix.dir.map(*.basename).grep(*.starts-with('.rakupp')).join(' ') }
    $web.spurt(($GH, "$GH/tag/v99.1.0", "$GH/download/v99.1.0/$asset",
                "$GH/download/v99.1.0/$asset.sha256").join("\n") ~ "\n");
    $prefix.add('lib').mkdir;
    $prefix.add('lib/marker').spurt('old');
    $bin.add('old-tool').spurt('old');

    publish(-> $to { $to.spurt("#!/bin/sh\necho no\n"); $to.chmod(0o755) });
    ($rc, $out) = upgrade($lacking, '--version', 'v99.1.0');
    check($rc != 0 && $out.contains('the previous one is back'), 'an engine that does not run is refused', $out.trim);
    check($bin.add('old-tool').e && $prefix.add('lib/marker').slurp eq 'old', 'and everything is back');
    check((run $lacking.absolute, '-e', 'print 42', :out).out.slurp(:close) eq '42', 'and the old engine runs');
    check(leftovers() eq '', 'and nothing is left behind', leftovers());

    publish(-> $to { run 'cp', '-p', $rakupp, $to.absolute });
    ($rc, $out) = upgrade($lacking, '--version', 'v99.1.0');
    check($rc == 0, 'an engine that runs is installed', $out.trim);
    check($prefix.add('lib/marker').slurp eq 'new', 'with its lib/');
    check(!$bin.add('old-tool').e, 'and what only the old bin/ had is gone');
    check($bin.add('raku++').l, 'and raku++ is made');
    check($prefix.add('rakupp-install.json').slurp.contains('99.1.0'), 'and the receipt says so');
    check(leftovers() eq '', 'with nothing left behind', leftovers());
}

# ---- no receipt: refuse, and say what WOULD work ---------------------------
my $bare = fixture('bare');
if $bare {
    my ($rc, $out) = upgrade($bare, '--check');
    check($rc != 0, 'an unmanaged prefix is refused with a non-zero exit', "exit $rc");
    check($out.contains('install.sh'),
          'and the refusal names the one-liner that would work', $out.trim);
}

# ---- Homebrew: its files, its command --------------------------------------
my $brew = fixture('Cellar/rakupp/9.9.9');
if $brew {
    my ($rc, $out) = upgrade($brew, '--check');
    check($rc != 0, 'a Homebrew prefix is refused', "exit $rc");
    check($out.contains('brew upgrade rakupp'),
          'and the refusal names brew upgrade', $out.trim);
}

# ---- a build tree is git's, not ours ---------------------------------------
my $build = fixture('checkout', :cmake);
if $build {
    my ($rc, $out) = upgrade($build, '--check');
    check($rc != 0, 'a build tree is refused', "exit $rc");
    check($out.contains('build tree'),
          'and the refusal says so', $out.trim);
}

if @fail {
    say "FAIL: $_" for @fail;
    say 'FAIL';
    exit 1;
}
say 'PASS';
