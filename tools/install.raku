# rakupp install — the module installer (docs/dev/plans/MODULES-PLAN.md, Part A).
#
# A Raku program compiled INTO the binary: cmake/EmbedTools.cmake turns this
# file into a byte array at build time, and `rakupp install` runs it from
# there. Nothing is looked up beside the executable, and nothing generated is
# checked in — edit this file, rebuild, done.
#
# It is Raku because the project's own tooling runs on the interpreter it
# ships — an installer is index JSON, version ranges, paths and subprocesses,
# and this is the language for that. The engine gains no network code either
# way: fetching is curl and unpacking is tar, both in a subprocess, so there is
# no HTTP client, no TLS stack, no tar reader and no index parser anywhere in
# rakupp, in any language. That is a property of THIS design, not of where the
# code is compiled.
#
#   rakupp install Foo::Bar              install newest satisfying, plus deps
#   rakupp install Foo:ver<1.2.3>        a specific version (still additive)
#   rakupp install --dry-run Foo         the full plan, nothing written
#   rakupp install --no-deps .           this dist alone, for a deb or rpm build
#   rakupp install [-r] lib/Foo          module files with no META6.json
#   rakupp install app.raku              the modules a program uses
#   rakupp install --list                what is installed in the home store:
#                                        identity, installer, module files,
#                                        bin wrappers (-q: identities only)
#
# The store it writes is the CURI layout rakupp already READS (and Rakudo and
# zef share): install is the writer for a reader that already exists. Updates
# are ADDITIVE — a newer version lands beside the old one and resolution picks
# among them; nothing is ever removed here (uninstall is a separate, later,
# harder thing — see the plan's M6).
#
# Transport, v1: `curl` (TLS certificate verification on, as it always is
# unless someone passes -k, which this program never does) and `tar` — both
# present on every platform this targets. The dlopen-libssl/zlib transport
# the plan sketches remains the self-containment refinement; the checksum
# gate is ours either way: a fetched archive must hash to the SHA-1 its index
# path names, or it is refused.
#
# Resolution is zef-index-first with the community's REA archive
# (github.com/Raku/REA — a copy of every distribution ever released) as the
# fallback for names and exact pins the live index no longer carries: 48 of
# the battery's top-200 dists are REA-only, and zef itself resolves them
# through the same archive. The REA index is fetched lazily — only on the
# first zef-index miss — and cached like the zef index.
# RAKUPP_INSTALL_REA_INDEX overrides its source (file path or URL); when
# RAKUPP_INSTALL_INDEX is overridden and no REA source is given, the
# fallback stays OFF, so an offline suite or a mirror sees no surprise
# network fetch. REA archive URLs carry no content hash, so for REA fetches
# TLS is the only integrity — the install says so, per dist, out loud.
#
# Test gate: a distribution's own t/ suite runs under rakupp before it is
# marked installed (--no-test to skip). Dependencies install first, so a
# dist's tests see its deps.

# The engine this runs on: the name in messages, in the first line of what bin/
# gets, and of the link beside it. Raku++ and RK (the compiler `rk`) carry this
# same file; what an engine has built in is asked for by name (rakupp-sha1-hex,
# rakupp-repo-lock), and the RAKUPP_… variables mean the same in both.
my $ENGINE = $*RAKU.compiler.name eq 'rk' ?? 'rk' !! 'rakupp';
my $OWNER  = $ENGINE eq 'rk' ?? 'rk or rakupp' !! 'rakupp';   # they share the list of what they installed

my constant $INDEX-URL = 'https://360.zef.pm/index.json';
my constant $REA-INDEX-URL = 'https://raw.githubusercontent.com/raku/REA/main/META.json';
my constant $CACHE-TTL = 24 * 3600;

# The engine's built-in JSON codec — the installer must not depend on an
# ecosystem JSON module, since installing those is its own job. The codec's
# first-party name is Rakupp::Internals::JSON; the Rakudo spelling is the
# same codec under its compatibility alias, and doubles as the fallback that
# keeps this file runnable under Rakudo (docs/dev/ecosystem/
# RAKUDO-INTERNALS.md). Probed FUNCTIONALLY: a type object is undefined, so
# a `//` against the lookup would always reject it.
my $have-own-json = ?(try { ::('Rakupp::Internals::JSON').from-json('1') === 1 });
sub json-decode(Str $text) {
    $have-own-json
        ?? ::('Rakupp::Internals::JSON').from-json($text)
        !! Rakudo::Internals::JSON.from-json($text)
}
sub json-encode($data --> Str) {
    $have-own-json
        ?? ::('Rakupp::Internals::JSON').to-json($data)
        !! Rakudo::Internals::JSON.to-json($data)
}


# META6 lets a dependency LIST be written three ways, and the ecosystem uses
# all three. A plain identity string is the common case. 223 dists in the zef
# index instead write the PHASE hash —
#
#     "depends": { "runtime": { "requires": [ "File::Directory::Tree:ver<0.2+>" ] } }
#
# — File::Temp 0.0.12 among them, which is rank 3 by dependents, so every dist
# that needs it inherited the failure. And inside either shape one dependency
# may itself be an object, { "name": "g++", "from": "bin" }, or an
# alternation, { "any": [ "elinks:from<bin>", "lynx:from<bin>" ] }.
#
# Everything below flattens to the identity strings parse-identity() reads.
# `recommends`/`suggests`/`conflicts` are dropped on purpose: zef does not
# install them either. An alternation is NOT chosen between — picking one of
# somebody's alternatives is a policy call an installer should not make
# silently — except when every branch is a system binary or library, which
# nothing here installs anyway, and then there is nothing to report.
sub dep-identities($spec --> List) {
    return () without $spec;
    return ($spec,)                                       if $spec ~~ Str;
    return $spec.map({ dep-identities($_) }).flat.List     if $spec ~~ Positional;
    return () unless $spec ~~ Associative;

    # { name => …, ver|version => …, auth => …, from => … } — one dependency
    # written as an object rather than as an identity string.
    if $spec<name>:exists {
        my $id  = conditional-name($spec<name>);
        return () if $id eq '';   # this machine's branch names nothing
        my $ver = ~($spec<ver> // $spec<version> // '');
        $id ~= ":ver<$ver>"                if $ver ne '';
        $id ~= ":auth<{$spec<auth>}>"      if ~($spec<auth> // '') ne '';
        $id ~= ":from<{$spec<from>}>"      if ~($spec<from> // '') ne '';
        return ($id,);
    }
    return ()                                             if $spec<any>:exists;

    my @out;
    @out.append(dep-identities($spec{$_})) for <runtime test build>;
    @out.append(dep-identities($spec<requires>));
    @out.List
}

# A META6 conditional name picks by the machine it installs on:
#   {"by-distro.name": {"mswin32": "Win32::Registry", "": ""}}
# The key names a field of $*DISTRO, $*KERNEL, $*VM or $*RAKU (or by-env.X /
# by-env-exists.X); the map takes that field's value to a name, "" being the
# default; a branch may nest another condition. An empty answer means no
# dependency. Real case: File::Which 1.0.4 on REA, whose Windows-only dep was
# stringified into the dist name "by-distro.name\t\tmswin32\tWin32::Registry".
sub conditional-name($n --> Str) {
    return ~($n // '') unless $n ~~ Associative;
    return '' unless $n.elems == 1;
    my ($sel, $map) = $n.kv;
    return '' unless $map ~~ Associative;
    my $have = do given $sel {
        when /^ 'by-env-exists.' (.+) $/ { %*ENV{~$0}:exists ?? 'yes' !! 'no' }
        when /^ 'by-env.' (.+) $/        { %*ENV{~$0} // '' }
        when /^ 'by-' (distro|kernel|vm|raku) '.' (\w+) $/ {
            my $obj = %(distro => $*DISTRO, kernel => $*KERNEL, vm => $*VM, raku => $*RAKU){~$0};
            ~((try $obj."$1"()) // '')
        }
        default { '' }
    };
    my $pick = $map{$have}:exists ?? $map{$have} !! $map{''};
    conditional-name($pick)
}

# The half of a spec this installer will not act on: an alternation whose
# branches are not all system binaries. Reported, never guessed at.
sub dep-unresolved($spec --> List) {
    return ()                                              if $spec ~~ Str;
    return $spec.map({ dep-unresolved($_) }).flat.List      if $spec ~~ Positional;
    return () unless $spec ~~ Associative;
    return ()                                              if $spec<name>:exists;
    if $spec<any>:exists {
        my @alts = dep-identities($spec<any>);
        my @raku = @alts.grep({ parse-identity(~$_)<from> ne 'bin' && parse-identity(~$_)<from> ne 'native' });
        return () unless @raku;
        return ('any(' ~ @alts.join(' ') ~ ')',);
    }
    my @out;
    @out.append(dep-unresolved($spec{$_})) for <runtime test build>;
    @out.append(dep-unresolved($spec<requires>));
    @out.List
}

# A dep spelled :from<native> or :from<bin> is a system library or tool, not
# a Raku distribution — reportable, not fetchable.
sub parse-identity(Str $id) {
    my %r = name => $id, ver => '', auth => '', from => '';
    # the NAME may contain '::' — segments joined by double colons; the
    # single-colon adverbs (:ver<>, :auth<>, :from<>) end it
    if $id ~~ / ^ ( [ <-[:]>+ ]+ % '::' ) / {
        %r<name> = ~$0;
    }
    if $id ~~ / ':ver<' (<-[>]>+) '>' / {
        %r<ver> = ~$0;
    }
    if $id ~~ / ':auth<' (<-[>]>+) '>' / {
        %r<auth> = ~$0;
    }
    if $id ~~ / ':from<' (<-[>]>+) '>' / {
        %r<from> = ~$0;
    }
    %r
}

sub ver-segs(Str $v) {
    $v.comb(/\d+/).map(*.Int).List
}

# `want` forms: '' (any), '1.2.3' (exact), '1.2+' (at least), '1.2.*' (prefix).
sub ver-ok(Str $have, Str $want) {
    return True if $want eq '' || $want eq '*';
    return False if $have eq '';
    my $w = $want;
    my $plus = $w.ends-with('+');
    $w = $w.chop if $plus;
    my $star = $w.ends-with('.*');
    $w = $w.substr(0, $w.chars - 2) if $star;
    my @a = ver-segs($have);
    my @b = ver-segs($w);
    if $star {
        for @b.kv -> $i, $seg {
            return False if (@a[$i] // 0) != $seg;
        }
        return True;
    }
    for ^(@a.elems max @b.elems) -> $i {
        my $x = @a[$i] // 0;
        my $y = @b[$i] // 0;
        if $x != $y {
            return $plus ?? $x > $y !! False;
        }
    }
    True
}

sub newer(Str $a, Str $b) {
    my @a = ver-segs($a);
    my @b = ver-segs($b);
    for ^(@a.elems max @b.elems) -> $i {
        my $x = @a[$i] // 0;
        my $y = @b[$i] // 0;
        return $x > $y if $x != $y;
    }
    False
}

sub fetch-text(Str $url) {
    my $p = run 'curl', '-sSL', '--fail', '--max-time', '120', $url, :out, :err;
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    die "fetch failed: $url\n$err" if $p.exitcode != 0;
    $out
}

# DEPS-PLAN D6: the archives a plan needs, fetched side by side by one curl
# before the installs run one after another — Cro::HTTP's 21 took 14.7 s
# fetched in turn. URL => the local file holding it; fetch-file takes a
# prefetched archive from here instead of fetching it again.
my %PREFETCHED;
my $PREFETCH-DIR;
my @URL-SCRATCH;   # url-dist-entry's unpacked archives: the install reads them after it returns
END { remove-tree($_) for |@URL-SCRATCH, |($PREFETCH-DIR // ()) }

# A scratch directory and everything in it, removed in Raku: `rm -rf` is no
# command on Windows, where every cleanup printed "'rm' is not recognized"
# and the last one died in this END (#228). A symlink is unlinked, never
# followed, as rm does it; a read-only file (Windows will not unlink one) is
# made writable first. What still will not go is left — this is cleanup.
sub remove-tree(IO() $p) {
    return unless $p.e || $p.l;
    if $p.d && !$p.l {
        remove-tree($_) for (try $p.dir) // ();
        try $p.rmdir;
    }
    elsif !(try $p.unlink) {
        try { $p.chmod(0o644); $p.unlink }
    }
}

sub prefetch-archives(@entries) {
    my @urls = @entries.grep({ !.<local-root> }).map({ archive-url($_) })
                       .grep({ .starts-with('https://') || .starts-with('http://') })
                       .grep({ !%PREFETCHED{$_} }).unique;
    return if @urls < 2;
    $PREFETCH-DIR //= $*TMPDIR.add("rakupp-prefetch-{$*PID}");
    $PREFETCH-DIR.mkdir;
    my @args = '-sSL', '--fail', '--max-time', '600', '--parallel', '--parallel-max', '6';
    my %to;
    for @urls.kv -> $i, $url {
        %to{$url} = $PREFETCH-DIR.add("{%PREFETCHED.elems + $i}.tar.gz").Str;
        @args.append: '-o', %to{$url}, $url;
    }
    progress("fetching {+@urls} archives");
    trace("prefetch: {+@urls} archives with one curl --parallel");
    my $p = run 'curl', |@args, :out, :err;
    my $err = $p.err.slurp(:close);
    # Anything short of every archive arriving — a curl without --parallel, one
    # URL that fails — and nothing is kept: each install then fetches its own
    # archive and reports its own error, as it did before there was a prefetch.
    if $p.exitcode != 0 {
        trace("prefetch: curl exited {$p.exitcode}, each archive is fetched on its own — {$err.lines[0] // ''}");
        .IO.unlink for %to.values;
        return;
    }
    %PREFETCHED{.key} = .value for %to;
}

sub fetch-file(Str $url, Str $to) {
    with %PREFETCHED{$url}:delete -> $have {
        if $have.IO.f && $have.IO.rename($to) {
            trace("fetched earlier, in parallel: $url");
            return;
        }
    }
    # file:// is a real URL that names a real local file, so `rakupp install
    # file:///…/Foo.tar.gz` works and the installer gate can exercise the whole
    # URL path — fetch, unpack, find the dist, test, install — without a network.
    my $src = $url.starts-with('file://')
        ?? $url.subst(/^ 'file://' ['localhost']? /, '')
        !! $url;
    # a local-file index (RAKUPP_INSTALL_INDEX=/path) yields local archive
    # paths — the t/install suite and offline mirrors
    if !$src.starts-with('http') {
        die "no such archive: $src" unless $src.IO.f;
        $to.IO.spurt($src.IO.slurp(:bin), :bin);
        return;
    }
    my $p = run 'curl', '-sSL', '--fail', '--max-time', '600', '-o', $to, $src, :out, :err;
    my $err = $p.err.slurp(:close);
    die "fetch failed: $url\n$err" if $p.exitcode != 0;
}

# LOWERCASE, because it is compared against the hash in a fez archive's own URL.
#
# The engine's own SHA-1 first. The three command-line tools below are a POSIX
# assumption that Windows does not meet: it ships curl.exe and tar.exe (both in
# System32 since Windows 10 1803), but no shasum, no sha1sum and no openssl —
# so `rakupp install` on Windows reached the M2 checksum gate and died there
# with "no SHA-1 tool found", having already fetched the archive. Nothing in CI
# noticed, because the installer gate is POSIX-only.
#
# The primitive was there the whole time: sha1-blob has used it since the
# store check made 623 subprocesses too slow to bear. This one just never got
# it. The subprocess chain stays as the fallback, for running this program
# under Rakudo, where `::('&rakupp-sha1-hex')` is Nil.
sub sha1-file(Str $path) {
    my $native = try ::('&rakupp-sha1-hex');
    if $native ~~ Callable {
        my $bytes = try $path.IO.slurp(:bin);
        return ~$native($bytes).lc with $bytes;
    }
    for ('shasum', '-a', '1'), ('sha1sum',), ('openssl', 'sha1', '-r') -> @tool {
        my $p = try run |@tool, $path, :out, :err;
        next unless $p && $p.exitcode == 0;
        my $line = $p.out.slurp(:close);
        return ~$0 if $line ~~ / ( <[0..9 a..f]> ** 40 ) /;
    }
    die "no SHA-1 tool found (need shasum, sha1sum or openssl) — refusing to install unverified archives";
}

# The SHA-1 of a FILE's bytes, uppercase, for the store's content-addressed
# blobs. Hashed in-process: the store check runs this over every blob of every
# distribution it verifies (623 blobs, 12.8 MB, 0.17s here), and sha1-file
# spawns a subprocess per call — 623 of those is the forty seconds sha1-str
# already documents. The subprocess path stays as the fallback for running
# this tool under Rakudo. '' when the file cannot be read, which the callers
# treat as "not the bytes it was named for".
sub sha1-blob(IO::Path $f --> Str) {
    my $native = try ::('&rakupp-sha1-hex');
    if $native ~~ Callable {
        my $bytes = try $f.slurp(:bin);
        return '' without $bytes;
        return ~$native($bytes).uc;
    }
    my $hex = try sha1-file($f.absolute);
    $hex.defined ?? ~$hex.uc !! ''
}

# Where a blob id lives, or Nil. sources/ holds modules, resources/ the rest,
# and bin/ is where an older layout put bin scripts (the named wrappers beside
# them are not content-addressed and no record names them).
sub blob-path(IO::Path $p, Str $sha) {
    <sources resources bin>.map({ $p.add($_).add($sha) }).first(*.e)
}

# $*HOME, not %*ENV<HOME>. Windows does not set HOME, so `%*ENV<HOME>.IO` was
# a method call on Any there and `rakupp install Foo` died with
# "No such method 'IO' for invocant of type 'Any'" before it fetched anything.
# $*HOME falls back to USERPROFILE and HOMEDRIVE+HOMEPATH, as Rakudo's does.
sub home-dir(--> IO::Path) {
    my $h = $*HOME;
    die "cannot find your home directory (no HOME, USERPROFILE or HOMEDRIVE+HOMEPATH)"
        without $h;
    $h
}

# `--to=site` and `--to=home` name a store, as they do for zef: `site` is the
# one every user of this rakupp shares (<prefix>/share/rakupp/site, or
# $RAKUPP_SITE — the engine's CompUnit::RepositoryRegistry knows where), and
# `home` is ~/.raku. Anything else is a path; `./site` is the directory.
sub store-prefix(Str $to --> Str) {
    return home-dir().add('.raku').Str if $to eq 'home';
    # A path is made absolute here, once: the store reaches build hooks and
    # test suites as `-I inst#<prefix>`, and those run in the distribution's
    # own extract directory, where a relative path names nothing (`--to=site`
    # on v5.12.0 was such a path, and OpenSSL's Build.rakumod could not find
    # the File::Directory::Tree just installed beside it; github issue #363).
    return $to.IO.absolute unless $to eq 'site';
    CompUnit::RepositoryRegistry.repository-for-name('site').prefix.Str
}

# A command that writes the store finds out it cannot BEFORE it fetches,
# builds and tests anything: an ordinary user installing into the shared site
# store is the common case (github issue #363), and the failure it got was a
# mkdir error from deep inside the write of the first distribution.
sub ensure-writable(Str $to, Bool :$site) {
    my $p = $to.IO;
    try $p.mkdir unless $p.d;
    return if $p.d && $p.w;
    note "{$ENGINE}: cannot write to the store at $to";
    note $site
        ?? "  the site store is shared by every user of this {$ENGINE}, and writing it\n"
         ~ "  takes the account that owns it:  sudo {$ENGINE} install --to=site Foo"
        !! "  give a store you can write:  --to=PATH";
    exit 1;
}

sub cache-dir {
    my $d = home-dir().add('.raku').add('rakupp-install');
    $d.mkdir unless $d.d;
    $d
}

# ---- the trace log ----------------------------------------------------------
# Every actionable run appends a step-by-step account of itself — engine
# build, OS, arguments, resolution, fetches, checksums, hook and suite
# verdicts, store writes — to ~/.raku/rakupp-install/trace.log, so "install
# did not work on my machine" can arrive as one attachable file instead of a
# recollection of a terminal. A failure prints the file's path. Append-only
# across runs (a later --list must not erase the failure before it); at
# 512 KB the file rotates once, to trace.log.1. Tracing is a bystander:
# every write is a `try`, and a HOME where nothing can be written turns the
# whole thing off rather than adding a failure mode of its own.
my $TRACE-PATH = '';

sub trace(Str $msg) {
    return unless $TRACE-PATH;
    try $TRACE-PATH.IO.spurt("{DateTime.now.Str.substr(11, 8)} $msg\n", :append);
}

# Child output quoted into the trace is capped: a chatty suite must not turn
# the log into the thing nobody attaches because it is 40 MB.
sub clip(Str $s, Int $max = 8192) {
    $s.chars <= $max
        ?? $s
        !! $s.substr(0, $max) ~ "\n[… clipped {$s.chars - $max} more chars]"
}

sub trace-start() {
    try {
        my $f = cache-dir.add('trace.log');
        if $f.e && $f.s > 512 * 1024 {
            my $old = cache-dir.add('trace.log.1');
            $old.unlink if $old.e;
            $f.rename($old.Str);
        }
        $TRACE-PATH = $f.Str;
        $f.spurt("\n==== {$ENGINE} install trace | {DateTime.now.Str} ====\n", :append);
        # the engine's own stamp — WHICH BUILD is the first question of every
        # report, and it is not knowable from inside the language, so ask the
        # binary the way a person would
        my $stamp = 'unknown';
        with try run $*EXECUTABLE.absolute, '--version', :out, :err {
            my @l = .out.slurp(:close).lines;
            .err.slurp(:close);
            # `--version` is one line: release, build id, build date, platform
            $stamp = @l[0].trim if .exitcode == 0 && (@l[0] // '').chars;
        }
        trace("engine: $stamp");
        trace("os: {$*KERNEL.name} / {(try $*DISTRO.Str) // '?'}");
        trace("exe: {$*EXECUTABLE.absolute}");
        trace("argv: " ~ (@*ARGS ?? @*ARGS.join(' ') !! '(none)'));
        # whether a suite's modules load from the parse cache: a test that
        # passes on its first load and fails once 00-sanity has cached the
        # module is a cache fault, and the setting is the user's, not ours
        # (issue #60 — the log said nothing of it)
        with try run $*EXECUTABLE.absolute, '--precomp-info', :out, :err {
            my @l = .out.slurp(:close).lines;
            .err.slurp(:close);
            my @half = @l.map({ ~$0 ~ ' ' ~ $1 ~ " ($2)" if / ^ \s* (modules|files) ':' \s+ (\S+) \s+ '(' (<-[)]>+) ')' / });
            trace("precomp: {@half.join(', ')} — {@l[0]}") if .exitcode == 0 && @half;
        }
    }
}

sub trace-pointer() {
    note "trace: $TRACE-PATH — attach this file when reporting the problem"
        if $TRACE-PATH;
}

# ---- quiet ------------------------------------------------------------------
# -q / --quiet (issue #50, the same option every rakupp mode takes). The lines
# that only NARRATE — an index or archive being fetched, a hook building, a
# suite running, a dist installed, a plan entry the store already holds,
# `done:` — go through progress() (stderr, where `note` had them) or inform()
# (stdout, where `say` had them), and both fall silent under -q. Warnings,
# refusals, failures, usage, and the PRODUCTS of --list, --check and
# --dry-run keep their plain say/note: a quiet run that succeeds prints
# nothing at all, and one that fails prints exactly what it always did.
# --list's product is its identity lines; the detail under each (who
# installed the dist, where its module files are, which commands it put in
# bin/) is the one report part -q drops — see list-installed.
# The trace log is the record, not chatter, and is written either way.
my $QUIET = False;
sub progress(Str $msg) { note $msg unless $QUIET }
sub inform(Str $msg)   { say  $msg unless $QUIET }

# -v / --verbose: the other direction. A dist's test files run with their
# output going straight to the terminal as it is produced — the TAP, the
# diag()s, a warning — instead of being captured and shown only on failure.
my $VERBOSE = False;

# The wrappers the engine writes carry a `rakupp` shebang (what rakupp
# installed runs under rakupp) — whether that name resolves on THIS machine
# decides whether a freshly installed command runs at all.
sub rakupp-on-path(--> Bool) {
    my $sep = $*KERNEL.name.starts-with('win') ?? ';' !! ':';
    ?((%*ENV<PATH> // '').split($sep).first({ $_ ne '' && .IO.add($ENGINE).e }))
}

# A machine where `rakupp` is not on PATH (a build/ binary run by its path)
# would run every wrapper into "env: rakupp: No such file or directory" — the
# freshly installed command dead on arrival. So the store's own bin/ — the one
# directory the user already must put on PATH for named commands to work at
# all — gains a `rakupp` symlink to this engine. Only when nothing on PATH
# answers to rakupp, only when the name is free in the store (a dangling
# leftover counts as free), and said out loud when it happens. Uninstall
# leaves it alone: it is store infrastructure, like the bin/ directory itself,
# not any dist's file — the checker knows it by name.
my $RAKUPP-NAME-DONE = False;
sub ensure-rakupp-name(Str $prefix) {
    return if $RAKUPP-NAME-DONE;
    $RAKUPP-NAME-DONE = True;
    return if $*KERNEL.name.starts-with('win');   # shebangs are a POSIX story
    if rakupp-on-path() {
        trace("env: `{$ENGINE}` resolves on PATH — wrapper shebangs will run");
        return;
    }
    my $link = $prefix.IO.add('bin').add($ENGINE);
    if $link.e {
        trace("env: {$link} already exists — leaving it");
        return;
    }
    try $link.unlink;   # .e is false for a DANGLING symlink; clear it
    my $target = $*EXECUTABLE.absolute.Str;
    # `ln`, not .symlink: the engine builtin does not exist yet, and this
    # file stays runnable under Rakudo either way
    my $p = try run 'ln', '-s', $target, $link.Str, :out, :err;
    if $p && $p.exitcode == 0 && $link.e {
        progress("linked: {$link} -> $target (no `{$ENGINE}` was on PATH, and the bin wrappers' shebang needs one)");
        trace("env: linked {$link} -> $target");
    }
    else {
        trace("env: no `{$ENGINE}` on PATH and linking {$link} failed — wrappers run as `/path/to/{$ENGINE} <wrapper>`");
    }
}

sub sha1-str(Str $s) {
    # The engine's own SHA-1 when this tool runs under rakupp — hashing a
    # short string by writing a temp file and SPAWNING shasum cost a whole
    # subprocess per index key, and `uninstall fez` (~70 keys) spent forty
    # seconds looking hung. The subprocess path stays as the fallback for
    # running this tool under Rakudo.
    my $native = try ::('&rakupp-sha1-hex');
    return $native($s).uc if $native ~~ Callable;
    my $t = $*TMPDIR.add("rakupp-install-sha-$*PID");
    $t.spurt($s);
    # guarded like the other cleanups in this file: the `return` above skips this
    # declaration whenever the engine HAS a native sha1, and a phaser still runs
    # for a block it is leaving — with $t undefined (Rakudo does the same)
    LEAVE { .unlink with $t }
    # UPPERCASE: the engine names short/ index directories in uppercase hex,
    # and on a case-SENSITIVE filesystem a lowercase path is a different path
    # — the checker reported every provided module as broken on Linux, and
    # uninstall left dangling index entries, while macOS's case-insensitive
    # APFS hid both. sha1-file stays lowercase for the fez archive stems.
    sha1-file($t.Str).uc
}

# The store is shared with zef and Rakudo: every mutation happens under its
# repo.lock (a real flock — the engine builtin; on Windows the lock call
# answers -1 and we proceed unlocked, which the docs say out loud). The
# builtins are looked up DYNAMICALLY so this file stays compilable by other
# engines (Rakudo's undeclared-routine check is static and fires even on
# calls that would never run there); an engine without them proceeds
# unlocked, exactly like Windows.
sub with-repo-lock(Str $prefix, &code) {
    my $lock   = try ::('&rakupp-repo-lock');
    my $unlock = try ::('&rakupp-repo-unlock');
    my $tok = $lock ~~ Callable ?? $lock("$prefix/repo.lock") !! -1;
    LEAVE $unlock($tok) if $tok >= 0 && $unlock ~~ Callable;
    code()
}

# Provenance: the dist-ids THIS TOOL installed, one per line. Uninstall
# refuses to touch anything else by default — a distribution zef put there
# is zef's, and removing it silently is a surprise in someone else's tool.
sub owned-file(Str $prefix) {
    $prefix.IO.add('rakupp-install').add('owned')
}

sub record-owned(Str $prefix, Str $dist-id) {
    my $f = owned-file($prefix);
    $f.parent.mkdir unless $f.parent.d;
    # push into ONE array — `(@have, $x).flat.join` space-joins the array
    # whole under rakupp (flat does not descend into it), which silently
    # wrote several ids onto one line and broke every later lines-match
    my @all = $f.e ?? $f.lines.grep(*.chars) !! ();
    return if @all.first(* eq $dist-id);
    @all.push($dist-id);
    $f.spurt(@all.join("\n") ~ "\n");
}

sub is-owned(Str $prefix, Str $dist-id) {
    my $f = owned-file($prefix);
    $f.e && ?$f.lines.first(* eq $dist-id)
}

sub drop-owned(Str $prefix, Str $dist-id) {
    my $f = owned-file($prefix);
    return unless $f.e;
    $f.spurt($f.lines.grep(* ne $dist-id).join("\n") ~ "\n");
}

sub load-index(Bool $refresh) {
    # RAKUPP_INSTALL_INDEX overrides the source: a file path or URL. This is
    # how the t/install suite runs without the network, and how a mirror or
    # REA snapshot slots in.
    my $override = %*ENV<RAKUPP_INSTALL_INDEX> // '';
    if $override ne '' && !$override.starts-with('http') {
        trace("index: local file $override");
        return json-decode($override.IO.slurp);
    }
    my $url = $override ne '' ?? $override !! $INDEX-URL;
    my $cache = cache-dir.add('index.json');
    if !$refresh && $cache.e && (now.to-posix[0] - $cache.modified.to-posix[0]) < $CACHE-TTL {
        trace("index: cache hit ({$cache}, age {((now.to-posix[0] - $cache.modified.to-posix[0]) / 60).Int} min)");
        return json-decode($cache.slurp);
    }
    progress("fetching ecosystem index: $url");
    trace("index: fetching $url");
    my $text = fetch-text($url);
    my $idx = json-decode($text);    # parse BEFORE caching: a bad fetch must not poison the cache
    $cache.spurt($text);
    $idx
}

# The REA archive index, loaded lazily on the first zef-index miss. ~18 MB,
# one entry per released dist-version; the engine's JSON codec parses it in
# well under a second, so the whole index is held rather than line-scanned.
my @REA;
my $REA-STATE = 'unloaded';
my $REA-REFRESH = False;

sub rea-index() {
    return @REA if $REA-STATE eq 'ready';
    $REA-STATE = 'ready';
    my $override = %*ENV<RAKUPP_INSTALL_REA_INDEX> // '';
    if $override eq '' && (%*ENV<RAKUPP_INSTALL_INDEX> // '') ne '' {
        # a mirror or the offline suite overrode the zef index without
        # giving an REA source — no surprise fallback, no surprise network
        return @REA;
    }
    if $override ne '' && !$override.starts-with('http') {
        trace("rea-index: local file $override");
        @REA = json-decode($override.IO.slurp).list;
        return @REA;
    }
    my $url = $override ne '' ?? $override !! $REA-INDEX-URL;
    my $cache = cache-dir.add('rea-meta.json');
    if !$REA-REFRESH && $cache.e && (now.to-posix[0] - $cache.modified.to-posix[0]) < $CACHE-TTL {
        trace("rea-index: cache hit ({$cache})");
        @REA = json-decode($cache.slurp).list;
        return @REA;
    }
    progress("fetching the REA archive index: $url");
    trace("rea-index: fetching $url");
    my $text = fetch-text($url);
    my $idx = json-decode($text);    # parse BEFORE caching — same rule as the zef index
    $cache.spurt($text);
    @REA = $idx.list;
    @REA
}

# Names the ENGINE provides — never fetched, however a dist spells the dep.
# (The REA archive even carries a `Rakudo` pseudo-dist that claims to provide
# them, with no archive behind it — candidates() refuses it below.)
my constant @CORE-NAMES = <Test NativeCall lib strict v6 v6.c v6.d v6.e perl6 Perl6
                           experimental newline MONKEY MONKEY-TYPING nqp>;

# The modules the engine answers from its own primitives, with the interface
# version each implements and one primitive that shows the family is built in.
# Keep in step with kDataNativeModules in src/InterpreterModules.cpp. The probe
# is dynamic, like with-repo-lock's, so other engines claim none of them.
my constant %ENGINE-MODULES =
    'Data::Native' => ('0.0.2', 'from-json'), 'JSON::Native' => ('0.2.0', 'from-json'),
    'CSV::Native' => ('0.0.1', 'from-csv'), 'Digest::Native' => ('0.0.1', 'sha256'),
    'Compress::Zlib::Native' => ('0.0.1', 'compress');
sub engine-answers(Str $name, Str $ver --> Bool) {
    my $m = %ENGINE-MODULES{$name} // return False;
    ver-ok($m[0], $ver) && (try ::('&rakupp-' ~ $m[1])) ~~ Callable
}

# Every index entry providing `name` (as dist name or module), constraints
# applied, newest version first.
sub candidates(@index, %want) {
    my @c = @index.grep(-> %e {
        (%e<name> // '') ne 'Rakudo'    # the REA pseudo-dist: provides core, has no archive
    }).grep(-> %e {
        # the extra parens are load-bearing: a subscript adverb binds to the
        # TOP operator of its expression, so without them `:exists` lands on
        # the `||` and Rakudo refuses to compile (rakupp is laxer — it binds
        # the adverb to the subscript either way)
        (%e<name> // '') eq %want<name> || ((%e<provides> // {}){%want<name>}:exists)
    });
    @c .= grep(-> %e { ver-ok(%e<version> // '', %want<ver>) });
    @c .= grep(-> %e { (%e<auth> // '') eq %want<auth> }) if %want<auth> ne '';
    # A dist NAMED for what was asked outranks one that merely lists the module
    # in `provides`, however much newer the second is. Real case: `Log` is a
    # dist (0.3.2), and Logger 0.4.0's META claims to provide `Log` as well —
    # a typo its own 0.4.1 corrected. On version alone Logger 0.4.0 won, so
    # `install Log` installed Logger, whose Logger.rakumod opens `use
    # Logger::NDC` — a module 0.4.0 registers under the wrong name — and
    # every dist that loads Log (Config #50) died at `use Log`.
    @c.sort(-> %a, %b {   # exact dist name first, then newest version
        my $an = (%a<name> // '') eq %want<name>;
        my $bn = (%b<name> // '') eq %want<name>;
        $an != $bn ?? ($an ?? Order::Less !! Order::More)
        !! newer(%a<version> // '', %b<version> // '') ?? Order::Less
        !! newer(%b<version> // '', %a<version> // '') ?? Order::More
        !! Order::Same
    }).List
}

# The store as index-shaped entries, so candidates() can be asked "does
# anything already installed satisfy this?" with the same matcher the index
# gets. The fields that matcher reads, and the three dependency fields `rakupp
# deps` walks — there is no archive behind these.
sub installed-entries(Str $prefix) {
    my @e;
    my $d = $prefix.IO.add('dist');
    return @e unless $d.d;
    for $d.dir.grep(*.f) -> $f {
        my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
        next unless %m && %m<name>;
        my %e = name     => %m<name>,
                version  => (%m<version> // %m<ver> // ''),
                auth     => (%m<auth> // ''),
                api      => (%m<api> // ''),
                provides => (%m<provides> // {});
        for <depends build-depends test-depends> -> $k {
            %e{$k} = %m{$k} if %m{$k}:exists;
        }
        @e.push: %e;
    }
    @e
}

# A module nobody publishes, under a namespace somebody does, is most often
# one its dist gained after its newest release: a program written against
# the author's checkout. Real case: Math::NIntegrate 0.0.6 provides
# Math::NIntegrate::VariableTransformer::Affine but not …::AffineEnBloc,
# which a program used. Naming the dist tells the reader where to look.
# The name is walked up one component at a time; the longest match wins.
sub namespace-hint(@index, Str $name --> Str) {
    my @parts = $name.split('::');
    for (1 ..^ @parts.elems).reverse -> $n {
        my %prefix = name => @parts[^$n].join('::'), ver => '', auth => '', from => '';
        my @c = candidates(@index, %prefix);
        next unless @c;
        my %e = @c[0];
        return "; {%e<name>}:ver<{%e<version> // ''}>, the newest release, does not provide it"
             ~ " — a newer {%e<name>}, not yet published, may: see its author's repository";
    }
    ''
}

# What answers ONE want, in the order install trusts: the zef index, the REA
# archive, the store, and only then a loosened pin. The answer is a hash with
# one key: `entry`, the release to fetch; `installed`, the store's entry when
# only the store has it; `engine`, for a module the engine answers itself; or
# `miss`, with why nothing does. resolve() plans with it and `rakupp deps`
# draws with it, so the tree names the releases a plan would.
sub resolve-one(@index, %want, @installed --> Hash) {
    my @c = candidates(@index, %want);
    # The archive keeps EXACT identities the live index has dropped —
    # consult it before loosening any pin (the zef-then-REA order zef
    # itself uses). Real case: JSON::Fast:ver<0.19>:auth<cpan:TIMOTIMO>
    # predates the author's cpan→zef migration and exists only in REA.
    if !@c {
        @c = candidates(rea-index(), %want);
        progress("note: {%want<name>} — not in the zef index, resolved from the REA archive")
            if @c;
    }
    my $pin = %want<name>
        ~ (%want<ver>  ne '' ?? ":ver<{%want<ver>}>"   !! '')
        ~ (%want<auth> ne '' ?? ":auth<{%want<auth>}>" !! '');
    # Neither index has it — but the STORE might, and a dist installed
    # from a checkout (`rakupp install .`) is in no index at all. That is
    # exactly what a `ver<X+>` floor on an unreleased version describes.
    # Satisfied is satisfied: nothing to fetch, and nothing below runs —
    # the loosening under it would answer "at least X" with an older
    # release and downgrade the dependency out from under whoever asked.
    if !@c && @installed {
        my @have = candidates(@installed, %want);
        if @have {
            my %h = @have[0];
            progress("note: $pin — not in the index; the installed "
                   ~ "{%h<name>}:ver<{%h<version>}>:auth<{%h<auth>}> satisfies it");
            return %(installed => %h);
        }
    }
    # A pin that matches nothing ANYWHERE loosens, loudly. :auth goes
    # first — the cpan→zef migrations are why this exists — and the
    # VERSION only when the pin is not a floor: `X+` is a requirement,
    # and the one answer it cannot take is a release older than X.
    my $floor = %want<ver>.ends-with('+');
    if !@c && %want<auth> ne '' {
        my %no-auth = name => %want<name>, ver => %want<ver>, auth => '', from => %want<from>;
        @c = candidates(@index, %no-auth);
        @c = candidates(rea-index(), %no-auth) unless @c;
        progress("note: $pin is not in the index — using {@c[0]<dist> // @c[0]<name>} (the pin may predate an ecosystem migration)")
            if @c;
    }
    if !@c && %want<ver> ne '' && !$floor {
        my %bare = name => %want<name>, ver => '', auth => '', from => %want<from>;
        @c = candidates(@index, %bare);
        if @c {
            progress("note: $pin is not in the index — using {@c[0]<dist> // @c[0]<name>} (the pin may predate an ecosystem migration)");
        }
        else {
            @c = candidates(rea-index(), %bare);
            progress("note: $pin matches nothing — using {@c[0]<dist> // @c[0]<name>} from the REA archive")
                if @c;
        }
    }
    if !@c {
        # A module the engine answers itself — Data::Native and its kin —
        # is satisfied when no dist is published under its name (issue
        # #272). Declaring it is honest: zef on Rakudo stops early on it.
        return %(engine => True) if engine-answers(%want<name>, %want<ver>);
        # A near name explains a miss better than the namespace does: `Cro::
        # HTTP::Clinet` is a typo of a module Cro::HTTP has, not one a newer
        # Cro::HTTP may gain.
        my $guess = did-you-mean-index(@index, %want<name>);
        return %(miss => ($floor ?? "nothing at {%want<ver>} in the index, the archive or the store"
                                 !! 'not in the ecosystem index')
                       ~ ($guess ne '' ?? " — $guess" !! $floor ?? '' !! namespace-hint(@index, %want<name>)));
    }
    %(entry => @c[0])
}

# RAKUPP_INSTALL_NO_DEPS=1 is --no-deps for every run that inherits it: a deb
# or rpm build sets it once and its recipes stay as they are. Empty and 0 are
# off, and --no-deps or --/no-deps on the command line wins over it.
sub no-deps-env(--> Bool) {
    (%*ENV<RAKUPP_INSTALL_NO_DEPS> // '') ne '' | '0' ?? True !! False
}

# Does rakupp already ship this dist? The shadows (rakulib/NativeHelpers/*) are
# compiled into the binary this installer runs in (cmake/EmbedTools.cmake), so
# the answer no longer depends on a rakulib/ beside it — an installed rakupp
# has none, and used to fetch the MoarVM-only original and fail its suite.
# Keep in step with Interpreter::isShadowedModule. `Arduino`,
# `Arduino::LEDMatrix` and `Arduino::WiFi` are the engine's simulated board
# (ARDUINO-PLAN.md), and `MicroBit` its simulated micro:bit (MICROBIT-PLAN.md);
# the ecosystem dists of those names are stubs that tell every other Raku the
# program needs Raku++.
# RK ships none of them.
# (Above its first use: Rakudo refuses a constant that comes after it.)
my %SHADOWED = $ENGINE eq 'rk' ?? () !! <NativeHelpers::Blob NativeHelpers::CStruct NativeHelpers::Pointer Arduino Arduino::LEDMatrix Arduino::WiFi MicroBit>.map({ $_ => True });

# What --no-deps left out and nothing has: identity -> the plan's dists that
# declare it. A package manager is trusted to bring the dependencies, and may
# do it after this run, so this is said and never fatal. "Has" means a store
# `use` searches, not only the one being written: a build into an empty root
# finds its dependencies in the site store, or in Rakudo's vendor. The auth is
# not compared, as `use Foo` does not ask for one either.
sub missing-deps(@plan, Str $prefix, Bool :$no-test --> Hash) {
    my @stores = $prefix, |$*REPO.repo-chain.map({ (try .prefix.Str) // Empty });
    my @have = |@plan, |@stores.unique.map({ |installed-entries($_) });
    my %missing;
    for @plan -> %e {
        my %phase = dep-phases(%e);
        for |%phase<runtime>, |%phase<build>, |($no-test ?? () !! %phase<test>) -> $id {
            next if $id.starts-with('any(');   # an alternation: not ours to judge
            my %want = parse-identity($id);
            next if %want<from> ne '' | 'Raku' | 'Perl6';   # a system library, a tool, another language
            next if builtin-module(%want<name>) || %SHADOWED{%want<name>}
                 || engine-answers(%want<name>, %want<ver>);
            %want<auth> = '';
            next if candidates(@have, %want);
            %missing{$id} = (|(%missing{$id} // ()), %e<name>).unique.List;
        }
    }
    %missing
}

# The dependency-first install plan for the requested identities. Each plan
# entry is the index entry hash; %notes collects what was skipped and why.
# :no-deps plans the wants themselves and nothing they declare.
sub resolve(@index, @wants, %notes, Str :$prefix = '', Bool :$no-deps) {
    my @plan;
    my %planned;   # dist identity -> True
    my @installed = $prefix eq '' ?? () !! installed-entries($prefix);
    my @work = @wants.map({ parse-identity($_) });
    while @work {
        my %want = @work.shift;
        next if %want<from> eq 'native' | 'bin';
        next if %want<name> eq any(@CORE-NAMES);   # the engine ships these
        my %got = resolve-one(@index, %want, @installed);
        if %got<installed> {
            my %h = %got<installed>;
            %planned{%h<name>} = True;
            %planned{$_} = True for (%h<provides> // {}).keys;
            next;
        }
        next if %got<engine>;
        if %got<miss> {
            # a planned dist also PROVIDES names
            %notes{%want<name>} = %got<miss> unless %planned{%want<name>};
            next;
        }
        my %e = %got<entry>;
        my $identity = %e<dist> // "%e<name>:ver<{%e<version> // ''}>";
        next if %planned{$identity};
        %planned{$identity} = True;
        %planned{$_} = True for (%e<provides> // {}).keys;
        %planned{%e<name>} = True;
        @plan.push(%e);
        next if $no-deps;
        # build-depends power the Build.rakumod hook, test-depends the suite —
        # both run here, so both install (zef's default stance)
        for <depends build-depends test-depends> -> $field {
            @work.push(parse-identity($_)) for dep-identities(%e{$field});
            %notes{$_} = 'an alternation this installer does not choose between'
                for dep-unresolved(%e{$field});
        }
    }
    # Dependencies first — a topological order over the plan, NOT the reverse
    # of discovery. Discovery is breadth-first, and reversing it puts a dist
    # before its dependency whenever that dependency was discovered earlier
    # by another route: `install File::Directory::Tree OpenSSL` names both,
    # so the tree module is queued first and OpenSSL second, and the reverse
    # ran OpenSSL's Build.rakumod — which imports the tree module — against
    # a store that did not hold it yet (issue #49). Any dist whose META lists
    # a dependency before a sibling that itself needs it hit the same wall.
    plan-order(@plan)
}

# Depth-first over the plan: a dist is emitted after every planned dist it
# depends on. Dependencies name MODULES and plan entries name dists, so the
# lookup goes through `provides` too. A cycle (two dists that test-depend on
# each other) breaks at the back edge — whichever was discovered first goes
# first — rather than looping.
sub plan-order(@plan --> List) {
    my %at;   # every module or dist name a plan entry answers to -> its index
    for @plan.kv -> $i, %e {
        %at{%e<name>} //= $i;
        %at{$_} //= $i for (%e<provides> // {}).keys;
    }
    my @order;
    my @state = 0 xx @plan.elems;   # 0 unseen, 1 on the path, 2 emitted
    sub visit(Int $i) {
        return if @state[$i];
        @state[$i] = 1;
        for <depends build-depends test-depends> -> $field {
            for dep-identities(@plan[$i]{$field}) -> $id {
                my $j = %at{parse-identity(~$id)<name>};
                visit($j) if $j.defined && $j != $i;
            }
        }
        @state[$i] = 2;
        @order.push(@plan[$i]);
    }
    visit($_) for ^@plan.elems;
    @order.List
}

# Which plan entries are RUNTIME infrastructure, and which are here only so
# that somebody's test suite can run? Everything reachable from the dists the
# user named through `depends`/`build-depends` is the first kind; the rest —
# a target's test-depends, and whatever those drag in — is the second.
#
# The distinction earns its keep when a test-only dist cannot pass its own
# suite on this engine. App::RaCoCo is a coverage tool: it precompiles to
# MoarVM bytecode (`raku --target=mbc`) and reads the line tables back out, so
# it cannot work here at all — and Red lists it under test-depends without a
# single test file importing it. Aborting the whole install for that reports
# the wrong thing about Red.
sub test-only-entries(@plan, @targets --> Set) {
    my %at;   # every module or dist name a plan entry answers to -> its index
    for @plan.kv -> $i, %e {
        %at{%e<name>} //= $i;
        %at{$_} //= $i for (%e<provides> // {}).keys;
    }
    my @hard = False xx @plan.elems;
    sub visit(Int $i) {
        return if @hard[$i];
        @hard[$i] = True;
        for <depends build-depends> -> $field {
            for dep-identities(@plan[$i]{$field}) -> $id {
                my $j = %at{parse-identity(~$id)<name>};
                visit($j) if $j.defined && $j != $i;
            }
        }
    }
    for @targets -> $name {
        my $i = %at{$name};
        visit($i) if $i.defined;
    }
    (^@plan.elems).grep({ !@hard[$_] }).map({ @plan[$_]<name> }).Set
}

sub base-url {
    my $override = %*ENV<RAKUPP_INSTALL_INDEX> // '';
    if $override ne '' {
        return $override.starts-with('http')
            ?? $override.subst(/ '/' <-[/]>+ $ /, '')
            !! $override.IO.parent.Str;
    }
    'https://360.zef.pm'
}

# fez entries carry a store-relative `path`; REA entries carry an absolute
# `source-url`. Either way, this is where the archive lives.
sub archive-url(%e) {
    %e<source-url> // (base-url() ~ '/' ~ (%e<path> // ''))
}

# The source files a path argument can name besides a distribution root (see
# "modules without a META6.json" below): a module file, or a program.
my constant @MODULE-EXTS  = <rakumod pm6 pm>;
my constant @PROGRAM-EXTS = <raku rakutest p6 pl6 pl t>;

# -r / --recursive: a directory's module files at every depth, not only its own
my $RECURSIVE = False;

# A PATH identity — an argument that names a directory holding a distribution
# (META6.json at its root), never an ecosystem module. `rakupp install .` is
# the development loop: THIS dist, its ecosystem dependencies first, no fetch
# and no checksum for the dist itself (there is no archive to hash — the
# directory is the source of truth, and the test gate still stands between it
# and the store).
#
# zef's rule is `.`- or `/`-prefixed and nothing else, and it was copied here
# verbatim. It is a rule about SPELLING, and people do not spell a directory
# that way when it is sitting in front of them: they type its name. So this
# went further than zef's — see is-path-arg() below for the shapes and the one
# filesystem question it asks.
#
# A URL is not a path either, but it is not a name — it is a third thing the
# installer does not do, and it should say so instead of spending two index
# downloads finding out. url-arg() below is that check.
#
# `rakupp install https://…` used to look the whole URL up as a distribution
# NAME: the zef index, a miss, REA's ~18 MB, another miss, and a "cannot
# resolve" that described the URL as if it were a module nobody had published.
sub url-arg(Str $arg --> Bool) {
    so $arg ~~ /^ <[A..Za..z]> <[A..Za..z 0..9 + . -]>* '://' /
}

# An IDENTITY, and therefore never a path however the filesystem is arranged:
# `Foo::Bar`, or anything carrying a version/auth/api/from adverb. This is the
# guard that lets the shape rules below be generous — whatever a directory in
# the way happens to be called, `Foo::Bar` and `Foo:ver<1.2>` still resolve in
# the ecosystem.
sub identity-arg(Str $arg --> Bool) {
    so $arg.contains('::') || $arg ~~ / ':' <[a..z]>+ '<' /
}

# `~/dists/Foo` from a shell that does not expand tilde — which on Windows is
# every shell, and on POSIX is any quoted argument. The expansion is this
# program's, so it is the same everywhere: only a leading `~` alone or a
# leading `~/` (`~\` on Windows), never `~user`, whose home only the system
# knows.
sub expand-tilde(Str $arg --> Str) {
    return $arg unless $arg eq '~' || $arg.starts-with('~/') || $arg.starts-with('~\\');
    my $home = try home-dir();
    return $arg without $home;
    $arg eq '~' ?? $home.Str !! $home.add($arg.substr(2)).Str
}

# Is this argument a PATH to a distribution, rather than a name to resolve?
#
# It used to be `.` or `/` and nothing else, which misread five shapes and
# misread them expensively — anything not a path becomes a name, a name goes to
# the zef index, and a zef miss is what lazily pulls REA's ~18 MB.
#
#   C:\dist, C:/dist   a Windows absolute path. So `rakupp install C:\…` was a
#                      name lookup, and an absolute path could not be installed
#                      from on Windows at all; only `.\dist` worked.
#   \\server\share     a UNC path, same story.
#   dists/Foo          a relative path that does not START with a separator but
#                      plainly contains one. No distribution name holds `/` or
#                      `\` — identity-arg() above has already taken the two
#                      spellings that could — so a separator anywhere is a path.
#   Foo                the bare directory name, `rakupp install Foo` beside a
#                      Foo/ checkout, which is what a person types before they
#                      type `./Foo`. This one is decided by the filesystem
#                      rather than by shape: a path only when the directory
#                      exists AND holds the META6.json that makes it a
#                      distribution root. A bare word that is not that stays a
#                      name, so `rakupp install Test` still means the module
#                      even in a tree with a Test/ directory in it.
#   META6.json         the file that MAKES a directory a distribution root, so
#                      a path to it is a path to the distribution — tab
#                      completion hands it over, and it was "not a directory".
#   Foo, again         …or a directory with no META6.json that holds module
#                      files, at any depth: `rakupp install VariableTransformer`
#                      from inside a checkout's lib/. (At any depth even
#                      without -r, so that a `lib` whose modules all sit in
#                      subdirectories is answered with the -r hint, not taken
#                      for the `lib` pragma.)
#   x.raku, X.rakumod  a source file, by name — by its extension, so a typo
#                      fails as a missing file rather than as a module nobody
#                      published. No distribution's name ends in `.raku`, and
#                      without an extension a bare word stays a name: `rakupp
#                      install p` must not become a path because a file `p`
#                      lies about.
#
# The shape rules do NOT consult the filesystem, on purpose: `./nope` must fail
# as a missing directory, not travel to the ecosystem index as a module name.
sub is-path-arg(Str $arg is copy) {
    return False if url-arg($arg) || identity-arg($arg);
    $arg = expand-tilde($arg);
    return True if $arg.starts-with('.') || $arg.starts-with('/');
    return True if $arg.starts-with('\\');                      # UNC, or a rooted Windows path
    return True if $arg ~~ /^ <[A..Za..z]> ':' <[\\ /]> /;        # C:\dist or C:/dist
    return True if $arg.contains('/') || $arg.contains('\\');   # dists/Foo, dists\Foo
    return True if $arg ~~ / '.' (<[a..z 0..9]>+) $ / && ~$0 eq any(@MODULE-EXTS) | any(@PROGRAM-EXTS);
    my $io = $arg.IO;
    so (try ($io.d && ($io.add('META6.json').e || module-files($io, :all)))
            || ($arg eq 'META6.json' && $io.f))
}

# The distribution directory a path argument names. Tilde-expanded, so every
# reader of a path argument gets the same answer as is-path-arg() did, and a
# path to the META6.json stands for the directory holding it.
sub arg-path(Str $arg --> IO::Path) {
    my $p = expand-tilde($arg).IO;
    $p.basename eq 'META6.json' && $p.f ?? $p.parent !! $p
}

# A URL that names a distribution, turned into (tarball-url, subdirectory).
#
# Two shapes are understood. A tarball URL is taken as it is. A GitHub page URL
# is rewritten to the tarball GitHub already serves for it — because the URL a
# person has in their hand is the one from the address bar, not one they would
# have to construct:
#
#   …/O/R                          the default branch (main, then master)
#   …/O/R/tree/REF                 that branch or tag
#   …/O/R/tree/REF/sub/dir         …and the distribution inside it, which is
#                                  how a monorepo of modules is laid out
#
# /archive/REF.tar.gz rather than codeload: it resolves branches AND tags
# through one spelling, and curl -sSL is already following redirects.
sub github-tarball(Str $url) {
    my $u = $url.subst(/ '/' + $ /, '').subst(/ '.git' $ /, '');
    return Nil unless $u ~~ m{ ^ 'https://' ['www.']? 'github.com/'
                               $<owner>=<-[/]>+ '/' $<repo>=<-[/]>+
                               [ '/tree/' $<ref>=<-[/]>+ [ '/' $<sub>=(.+) ]? ]? $ };
    my $owner = ~$<owner>;
    my $repo  = ~$<repo>;
    my $sub   = $<sub>.defined ?? ~$<sub> !! '';
    # No ref in the URL: GitHub does not say which branch is default without an
    # API call, so try the two names that are it in practice. HEAD.tar.gz would
    # be one request, but GitHub does not serve it.
    my @refs = $<ref>.defined ?? (~$<ref>,) !! <main master>;
    # A HASH, not a two-element list: `my ($u, $s) = f()` flattens the list of
    # candidate URLs into the first variable and slides $sub into the second,
    # which is a quiet wrong answer rather than an error.
    %( urls => [@refs.map({ "https://github.com/$owner/$repo/archive/$_.tar.gz" })],
       sub  => $sub )
}

sub archive-url-arg(Str $url) {
    with github-tarball($url) -> %gh { return %gh }
    return %( urls => [$url], sub => '' ) if $url ~~ / [ '.tar.gz' | '.tgz' ] $ /;
    die "$url: not a distribution URL\n"
      ~ "  understood: a .tar.gz archive, or a github.com repo/tree page\n"
      ~ "  (a name resolves through the ecosystem index: {$ENGINE} install Prompt::Hidden)";
}

# Fetch a URL, unpack it, and hand back the same entry shape a directory on
# disk produces — everything after this point (dependencies, the build hook,
# the test gate, the store write) is then the local-directory path exactly.
#
# No checksum is possible: nothing in the URL names the bytes it should
# deliver, which is the REA situation, and it earns the same note rather than
# a quieter one.
sub url-dist-entry(Str $url) {
    my %spec = archive-url-arg($url);
    my @urls = @(%spec<urls>);
    my $sub  = %spec<sub>;
    my $tmp = $*TMPDIR.add("rakupp-install-url-{$*PID}-{$url.subst(/<-alnum>/, '-', :g).substr(*-40)}");
    $tmp.mkdir;
    @URL-SCRATCH.push: $tmp;
    my $tarball = $tmp.add('dist.tar.gz').Str;

    my $err = '';
    my $got = @urls.first({
        progress("fetching $_");
        trace("url: fetching $_");
        my $ok = try { fetch-file($_, $tarball); True };
        $err = ~$! unless $ok;
        $ok
    });
    die "$url: could not fetch it\n  $err" without $got;
    note "note: a URL carries no checksum — TLS is the only integrity here";
    trace("url: fetched {$tarball.IO.s} bytes from $got");

    my $p = run 'tar', '-xzf', $tarball, '-C', $tmp.Str, :err;
    die "$url: tar failed: {$p.err.slurp(:close)}" if $p.exitcode != 0;

    # A GitHub archive unpacks under one directory named <repo>-<ref>, and a
    # ref with a slash in it is not spelled the way the URL spells it. So find
    # the directory rather than predicting its name.
    my $top = $tmp.add('META6.json').e
        ?? $tmp
        !! ($tmp.dir.grep({ .d && .basename ne 'dist.tar.gz' }).first
            // die "$url: the archive unpacked to nothing");
    my $root = $sub ?? $top.add($sub) !! $top;
    die "$url: no META6.json in {$sub || 'the archive'}\n"
      ~ "  (a subdirectory of a monorepo needs the path to the dist itself:\n"
      ~ "   …/tree/main/Prompt-Hidden, not …/tree/main)"
        unless $root.add('META6.json').e;

    my %e = local-dist-entry($root.Str);
    %e<source-url> = $url;      # the plan line should print what was ASKED for
    %e
}

sub meta-dist-entry(IO::Path $root, Str $arg) {
    my %m = (try json-decode($root.add('META6.json').slurp))
        // die "$arg: META6.json does not parse";
    die "$arg: META6.json carries no name" unless %m<name>;
    my %e;
    for <name version auth api provides depends build-depends test-depends> -> $k {
        %e{$k} = %m{$k} if %m{$k}:exists;
    }
    %e<dist> = "%m<name>:ver<{%m<version> // ''}>:auth<{%m<auth> // ''}>";
    %e<local-root> = $root.Str;
    %e<source-url> = $root.Str;   # what the plan line prints
    %e<scan-notes> = [];
    %e
}

# A path argument as the distribution to install. A directory with a
# META6.json is one as it stands; anything else is a set of module files —
# see the section below for where its identity comes from.
sub local-dist-entry(Str $arg) {
    my $path = arg-path($arg).absolute.IO.cleanup;   # `.` spells the cwd, not a path segment to keep
    die "$arg: no such file or directory" unless $path.e;
    if $path.d && $path.add('META6.json').e {
        my %e = meta-dist-entry($path, $arg);
        # -r at a distribution root: every module file under lib/ joins what
        # the META provides — the one way to install a module it forgot to list
        add-found-modules(%e, module-files($path.add('lib'), :all), $arg)
            if $RECURSIVE && $path.add('lib').d;
        return %e;
    }
    die "$arg: not a module file (.{@MODULE-EXTS.join(', .')}) and not a directory"
        if $path.f && !module-file($path);
    my @files = $path.d ?? module-files($path, :all($RECURSIVE)) !! ($path,);
    unless @files {
        my $below = $RECURSIVE ?? 0 !! module-files($path, :all).elems;
        die $below
            ?? "$arg: no module files directly in it, and $below below it — -r installs those"
            !! "$arg: no META6.json and no module files (.{@MODULE-EXTS.join(', .')}) — nothing to install";
    }
    with enclosing-dist($path) -> $root {
        my %e = meta-dist-entry($root, $arg);
        %e<scan-notes>.push: "$arg: inside the distribution at $root — installing "
                           ~ "{%e<dist>}, with every module found here";
        add-found-modules(%e, @files, $arg);
        return %e;
    }
    loose-dist-entry($path, @files, $arg)
}

# ---- modules without a META6.json, and programs ------------------------------
# Three things a path argument can name besides a distribution root:
#
#   lib/Foo                a directory of module files with no META6.json: the
#                          modules directly in it — or, with -r, every module
#                          file below it
#   lib/Foo/Bar.rakumod    one module file
#   script.raku            a PROGRAM: the modules it `use`s install, and the
#                          program itself does not — the store has no place for
#                          a file nothing provides under a name
#
# A directory or module file inside a distribution — a META6.json above it,
# and the path under one of the directories that dist keeps its modules in —
# stands for THAT distribution, and the modules found join what its META6.json
# provides. The META is the only place the dist's name, version, auth and
# dependencies are written down. Installing the found modules under an
# identity of their own would put a partial second copy of the dist in the
# store beside the real one, and `use` would pick between the two by version.
# What the scan does add is the module the META forgot to list, which is how a
# checkout's `rakupp install .` succeeds and then fails `use`.
#
# With no META6.json anywhere above, there is no identity to take, so one is
# made (loose-dist-entry), and the dependencies are what the files `use`.
# (@MODULE-EXTS, @PROGRAM-EXTS and $RECURSIVE are declared above is-path-arg,
# which reads the first two.)

sub module-file(IO::Path $f --> Bool) {
    ?($f.f && $f.extension eq any(@MODULE-EXTS))
}

# A path argument that is a program rather than a module or a dist: an
# existing file that is neither a module file nor the META6.json.
sub program-arg(Str $arg --> Bool) {
    my $p = expand-tilde($arg).IO;
    ?((try $p.f) && $p.basename ne 'META6.json' && !module-file($p))
}

# A URL that names a PROGRAM, not a distribution: a file with a program's
# extension that is not a GitHub repository. It is what the engine runs as
# `rakupp https://…/x.raku`, and so what its missing-module hint hands back —
# `rakupp install` that URL, and the program's `use`s are what install.
sub program-url(Str $arg --> Bool) {
    ?(url-arg($arg) && !github-tarball($arg)
      && raw-program-url($arg).subst(/ '?' .* $ /, '').IO.extension eq any(@PROGRAM-EXTS))
}

# Where a program URL's text is: the engine's rewrite (InterpreterModules.cpp,
# fetchProgramUrl), so the two read the same bytes. A GitHub file page
# (OWNER/REPO/blob/REF/PATH) is the file GitHub's Raw button opens.
sub raw-program-url(Str $url --> Str) {
    my $u = $url.subst(/ '#' .* $ /, '');
    $u ~~ m{ ^ 'https://github.com/' <-[/]>+ '/' <-[/]>+ '/blob/' }
        ?? $u.subst('/blob/', '/raw/').subst(/ '?' .* $ /, '')
        !! $u
}

sub fetch-program(Str $url --> Str) {
    my $text = fetch-text(raw-program-url($url));
    die "$url: it serves a web page, not a program — give the link to the file itself"
        if $text ~~ /^ \s* '<' [:i '!doctype html' | 'html'] /;
    $text
}

# Every module file in $dir: directly in it, or with :all at any depth.
# Hidden directories (.git, .precomp) are not looked in, and neither is a
# symlinked one — a link back up the tree would never end.
sub module-files(IO::Path $dir, Bool :$all --> List) {
    my @out;
    my @todo = $dir;
    while @todo {
        my $d = @todo.shift;
        for (try $d.dir) // () -> $e {
            next if $e.basename.starts-with('.');
            if $e.d {
                @todo.push($e) if $all && !$e.l;
            }
            elsif $e.extension eq any(@MODULE-EXTS) {
                @out.push($e);
            }
        }
    }
    @out.sort(*.Str).List
}

# A path below $base as a module name: Foo/Bar.rakumod is Foo::Bar.
sub path-module-name(IO::Path $f, IO::Path $base --> Str) {
    $f.relative($base).subst(/ '.' <-[./\\]>+ $ /, '').split(/<[/\\]>/).join('::')
}

# A path below a dist root, spelled the way META6 provides spells one.
sub dist-rel(IO::Path $f, IO::Path $root --> Str) {
    $f.relative($root).subst('\\', '/', :g)
}

# A META6 provides value is a path; an installed record's is { path => … }.
sub provides-path($v --> Str) {
    ($v ~~ Associative ?? ~($v.keys[0] // '') !! ~$v).subst('\\', '/', :g).subst(/^ './' /, '')
}

# The packages a source file declares, by name.
sub declared-packages(Str $src --> List) {
    $src.match(/ ^^ \h* [ 'unit' \h+ ]? [ [ 'my' | 'our' ] \h+ ]?
                 [ 'module' | 'class' | 'role' | 'grammar' | 'package' | 'knowhow' | 'monitor' ]
                 \h+ ( <[\w]> <[\w'-]>* [ '::' <[\w]> <[\w'-]>* ]* ) /, :g)
        .map({ ~.[0] }).List
}

# A module file's name when no META6.json gives it one: the file's own
# declaration first — `unit class Foo::Bar` in …/Bar.rakumod — then the path
# below the nearest lib/ (the convention every provides list follows), then
# the path below the directory the scan started from.
sub loose-module-name(IO::Path $f, IO::Path $base --> Str) {
    my $stem = $f.basename.subst(/ '.' <-[.]>+ $ /, '');
    my $declared = declared-packages((try $f.slurp) // '')
        .first({ .split('::').tail eq $stem });
    return $declared if $declared;
    my $lib = $f.parent;
    $lib = $lib.parent while $lib.basename ne 'lib' && $lib.parent.Str ne $lib.Str;
    path-module-name($f, $lib.basename eq 'lib' ?? $lib !! $base)
}

# The distribution a path lies inside: the nearest META6.json above it, taken
# only when the path is under a directory that dist keeps its modules in
# (lib/, or wherever its provides point) — a t/lib/ helper or an examples/
# module beside a dist is not part of it. The climb stops at a repository root
# (.git), so a checkout never borrows the META of whatever directory holds it.
sub enclosing-dist(IO::Path $path) {
    my $d = $path.parent;
    loop {
        my $meta = $d.add('META6.json');
        if $meta.f {
            my %m = (try json-decode($meta.slurp)) // {};
            return Nil unless %m<name>;
            my @homes = 'lib', |(%m<provides> // {}).values.map({ provides-path($_).split('/')[0] });
            my $first = dist-rel($path, $d).split('/')[0];
            return $first eq any(@homes) ?? $d !! Nil;
        }
        last if $d.add('.git').e || $d.parent.Str eq $d.Str;
        $d = $d.parent;
    }
    Nil
}

# The module files a dist's META6.json does not provide, added to it. Named by
# their path below lib/ (or below whichever directory holds them), which is how
# `use` finds a file with -I lib and how mi6 writes a provides list. What the
# added files `use` that neither the dist nor its META's dependencies provide
# installs too, the way a program's imports do.
sub add-found-modules(%e, @files, Str $arg) {
    my $root = %e<local-root>.IO;
    my %m = json-decode($root.add('META6.json').slurp);
    my %provides = %m<provides> // {};
    my %listed;
    %listed{provides-path(.value)} = .key for %provides.pairs;
    my @added;
    for @files -> $f {
        my $rel = dist-rel($f, $root);
        next if %listed{$rel};
        my $name = path-module-name($f, $root.add($rel.split('/')[0]));
        if %provides{$name}:exists {
            %e<scan-notes>.push: "warning: {%e<name>}: $rel would be module $name, which "
                               ~ "META6.json gives to {provides-path(%provides{$name})} — keeping that";
            next;
        }
        %provides{$name} = $rel;
        @added.push: $name;
    }
    return unless @added;
    %m<provides> = %provides;
    %e<provides> = %provides;
    %e<meta>     = %m;
    %e<scanned>  = True;
    %e<scan-notes>.push: "{%e<name>}: {+@added} module{@added == 1 ?? '' !! 's'} its META6.json "
                       ~ "does not provide, added: {@added.join(', ')}";
    my %declared;
    %declared{parse-identity(~$_)<name>} = True
        for <depends build-depends test-depends>.map({ dep-identities(%m{$_}) }).flat;
    my @extra;
    for @added -> $name {
        for source-uses($root.add(%provides{$name}).slurp)<uses>.list -> $id {
            my $n = parse-identity($id)<name>;
            next if %provides{$n}:exists || %declared{$n} || @extra.first(* eq $id);
            @extra.push: $id;
        }
    }
    if @extra {
        %e<depends> = [ |dep-identities(%e<depends>), |@extra ];
        %e<scanned-wants> = @extra;
        %e<scan-notes>.push: "{%e<name>}: the added module{@added == 1 ?? '' !! 's'} also "
                           ~ "use{@added == 1 ?? 's' !! ''} {@extra.join(', ')}";
    }
}

# Module files with no META6.json anywhere above them, as a distribution of
# their own. The name is the namespace every module shares (Foo, for Foo and
# Foo::Bar; Foo::Bar, for Foo::Bar::A and Foo::Bar::B), else the directory's;
# the version is 0, because nothing states one; the dependencies are what the
# files `use`. With no version to compare, the directory's copy REPLACES the
# store's on every install: editing a module and installing again must not
# answer "already installed".
sub loose-dist-entry(IO::Path $path, @files, Str $arg) {
    my $root = $path.d ?? $path !! $path.parent;
    my %provides;
    for @files -> $f {
        my $name = loose-module-name($f, $root);
        die "$arg: {dist-rel($f, $root)} and {%provides{$name}} are both module $name"
            if %provides{$name}:exists;
        %provides{$name} = dist-rel($f, $root);
    }
    my @names = %provides.keys.sort;
    my @common = @names[0].split('::');
    for @names -> $n {
        my @s = $n.split('::');
        my $i = 0;
        $i++ while $i < @common && $i < @s && @common[$i] eq @s[$i];
        @common = @common[^$i];
    }
    my $name = @common ?? @common.join('::') !! $root.basename;
    my @depends;
    for @names -> $n {
        for source-uses($root.add(%provides{$n}).slurp)<uses>.list -> $id {
            next if %provides{parse-identity($id)<name>}:exists || @depends.first(* eq $id);
            @depends.push: $id;
        }
    }
    my %m = name => $name, version => '0', auth => '',
            description => "modules installed from $root, which has no META6.json",
            provides => %provides, depends => @depends;
    my %e = name => $name, version => '0', auth => '', provides => %provides,
            depends => @depends, dist => "{$name}:ver<0>:auth<>",
            local-root => $root.Str, source-url => $root.Str,
            meta => %m, loose => True, scanned-wants => @depends;
    %e<scan-notes> = ["$arg: no META6.json above it — installing "
                    ~ (@names == 1 && @names[0] eq $name
                        ?? "module $name as {$name}:ver<0>"
                        !! "{+@names} modules as {$name}:ver<0>: {@names.join(', ')}")];
    %e
}

# Names the engine answers itself: its pragmas, and the modules Rakudo ships
# in its core. Keep in step with isPragmaName in src/Interpreter.cpp.
my constant @BUILTIN-MODULES = <strict fatal lib isms nqp soft worries experimental js JS
    variables attributes cur Slang MONKEY Test NativeCall Pod::To::Text if newline
    precompilation trace dynamic-scope snapper safe-snapper invocant internals
    parameters routines subroutines absolute dispatch DEPRECATED Telemetry>;
sub builtin-module(Str $name --> Bool) {
    ?($name eq any(@BUILTIN-MODULES) || $name eq any(@CORE-NAMES)
      || $name ~~ /^ 'v' \d / || $name.starts-with('MONKEY-')
      || $name.starts-with('NativeCall::') || $name.starts-with('Rakupp::'))
}

# What a source file loads, read as TEXT: every `use` and `need` of a module by
# name, adverbs and all (`Foo:ver<1.2+>:auth<zef:x>`), and the literal
# directories its `use lib` adds. Not compiled: a program whose dependencies
# are missing is exactly the program that cannot be. Pod blocks and heredocs
# are skipped — a `use` line in documentation, or in code a program writes
# out, is not a dependency. `require` is not followed: it runs at run time,
# and is usually a `try` or an `if` away from being optional.
# `:from<Perl5>` and `:from<Python>` need the Inline:: dist that loads them.
sub source-uses(Str $src) {
    my (@uses, @libs);
    my @owed;          # heredoc terminators, in the order their bodies follow
    my $pod = '';      # the =begin block being skipped
    my $para = False;  # an abbreviated pod block (=head1, =for …): ends at a blank line
    for $src.lines -> $line {
        if @owed {
            @owed.shift if $line.trim eq @owed[0];
            next;
        }
        if $pod {
            $pod = '' if $line ~~ /^ \h* '=end' \h+ (\S+) / && ~$0 eq $pod;
            next;
        }
        if $line ~~ /^ \h* '=' (<[A..Za..z]> \S*) [ \h+ (\S+) ]? / {
            my $directive = ~$0;
            last if $directive eq 'finish' | 'END';
            if $directive eq 'begin' { $pod = $1 ?? ~$1 !! 'pod' }
            elsif $directive ne 'end' { $para = True }
            next;
        }
        if $para {
            $para = False if $line.trim eq '';
            next;
        }
        for $line.match(/ [ ^ | ';' | '{' ] \h* $<kw>=[ 'use' | 'need' ] \h+
                          $<id>=[ <[\w]> <[\w'-]>* [ '::' <[\w]> <[\w'-]>* ]*
                                  [ ':' <[a..z]>+ '<' <-[>]>* '>' ]* ]
                          <?before [ \s | ';' | '}' | $ ]> /, :g) -> $m {
            my $id = ~$m<id>;
            my %i = parse-identity($id);
            if %i<name> eq 'lib' {
                my $rest = $line.substr($m.to).split(';')[0];
                for $rest.match(/ \' (<-[']>*) \' | \" (<-["]>*) \" | '<' (<-[>]>*) '>' /, :g) -> $l {
                    @libs.append: (~$l[0]).words;
                }
                next;
            }
            if %i<from> ne '' {
                $id = %i<from> eq 'Perl5' ?? 'Inline::Perl5'
                   !! %i<from> eq 'Python' ?? 'Inline::Python'
                   !! next;
            }
            next if builtin-module(parse-identity($id)<name>);
            @uses.push($id) unless @uses.first(* eq $id);
        }
        @owed.append: $line.match(/ [ ':to' | ':heredoc' ] <[/<«]> (<-[/>»]>+) <[/>»]> /, :g)
                           .map({ ~.[0] });
    }
    { uses => @uses, libs => @libs }
}

# A program's dependencies: what it `use`s, less what its `use lib`
# directories hold — those it finds without an install. A `use lib` path is
# relative to wherever the program is run from; both the program's own
# directory and the current one are looked in.
sub program-wants(Str $arg --> List) {
    my $url = program-url($arg);
    my $f = $url ?? IO::Path !! expand-tilde($arg).IO.absolute.IO;
    my %u = source-uses($url ?? fetch-program($arg) !! (try $f.slurp) // die "$arg: cannot read it");
    my @libs = %u<libs>.map(-> $l {
        $l.IO.is-absolute ?? ($l.IO,) !! $url ?? ($*CWD.add($l),) !! ($f.parent.add($l), $*CWD.add($l))
    }).flat.grep(*.d);
    my @wants;
    for %u<uses>.list -> $id {
        my $rel = parse-identity($id)<name>.split('::').join('/');
        with @libs.first(-> $d { @MODULE-EXTS.first({ $d.add("$rel.$_").e }) }) -> $d {
            trace("program $arg: {parse-identity($id)<name>} is in its `use lib` {$d}");
            next;
        }
        @wants.push: $id;
    }
    @wants
}

# This engine's CompUnit install takes any object with .meta and .IO, but
# Rakudo's types the parameter `Distribution` — so without the role the same
# installer cannot run under Rakudo at all, and every dist that needs a
# dependency installed dies at "expected Distribution but got InstallableDist".
# That matters because running this harness under Rakudo is how a failure is
# told apart from a machine that cannot pass it either (docs/dev/MODULE-HUNTING.md).
# The role wants `meta` and `content`; both engines accept the composition.
class InstallableDist does Distribution {
    has %.meta;
    has $.root;
    method IO {
        $.root
    }
    method content($address) {
        $.root.IO.add($address).open(:r, :bin)
    }
}

# zef's build protocols, run BEFORE the tests. One: META6 names a `builder`
# CLASS — the whole META hash goes to its .new, and .build($cwd) compiles
# whatever the dist ships in source form (Term::termios and the LibraryMake
# family write their C helpers into resources/libraries this way; without
# this leg the suite dies loading a dylib nobody built). Two: a Build.rakumod
# (or Build.pm6/Build.pm) at the dist root with `method build($cwd)` —
# OpenSSL generates its resources/libraries.json in it, which is why the
# file is in META resources but in nobody's archive — or with only a
# `sub MAIN` that does the work. Either child sees the
# target store as `-I inst#<prefix>`, so the builder dist (a build-depends
# this plan just installed) and any `use JSON::Fast` resolve.
# The ecosystem's build recipes (MakeFromJSON, LibraryMake and their kin) read
# their toolchain out of `$*VM.config`, behind a `$*VM.name eq 'moar'` gate —
# no branch exists for anything else, and LibraryMake's get-vars ends
# `else { die "Unknown VM; don't know how to build" }`. For the DURATION OF A
# HOOK the child answers in that dialect, with this platform's honest toolchain
# values; nothing outside the hook sees it, and the engine's own identity is
# untouched — `$*VM.name` is `cpp` everywhere else, and `js` under
# `--target=js`. Prepended to both hook children (builder class, Build.rakumod).
sub vm-toolchain-shim(--> Str) {
    q:to/SHIM/
        my %tc = do {
            my $dylib = $*KERNEL.name eq 'darwin';
            obj      => '.o',
            dll      => 'lib%s' ~ ($dylib ?? '.dylib' !! '.so'),
            cc       => 'cc',
            ccshared => '-fPIC',
            ccout    => '-o ',
            cflags   => '-O2 -fPIC',
            ld       => 'cc',
            ldshared => ($dylib ?? '-dynamiclib' !! '-shared'),
            ldflags  => '',
            ldlibs   => '',
            ldout    => '-o ',
            ldusr    => '-l%s',
            make     => 'make',
            exe      => '',
        };
        my $*VM = class :: {
            has $.name = 'moar';
            has %.config;
            method platform-library-name($file, :$version) {
                my $s = $file.Str;
                my $slash = $s.rindex('/');
                my ($d, $b) = $slash.defined
                    ?? ($s.substr(0, $slash + 1), $s.substr($slash + 1))
                    !! ('', $s);
                $d ~ 'lib' ~ $b ~ ($*KERNEL.name eq 'darwin' ?? '.dylib' !! '.so')
            }
        }.new(:config(%tc));
        SHIM
}

sub run-build-hook(%e, $root, Str $prefix --> Bool) {
    my $meta-file = $root.IO.add('META6.json');
    my %m = $meta-file.e ?? ((try json-decode($meta-file.slurp)) // {}) !! {};
    if %m<builder> {
        my $builder = ~%m<builder>;
        # zef's shorthand: a bare name lives under Distribution::Builder::
        $builder = "Distribution::Builder::$builder" unless $builder.contains('::');
        # the name is spliced into a generated program: module-name matter only
        unless $builder ~~ /^ <[A..Za..z0..9_:'-]>+ $/ {
            note "BUILD FAILED: builder name '$builder' is not a module name";
            trace("BUILD FAILED: %e<name> — builder name '$builder' is not a module name");
            return False;
        }
        progress("building %e<name>: builder $builder");
        trace("build: %e<name> via builder $builder");
        my $prog = vm-toolchain-shim() ~ q:to/END/.subst('BUILDER', $builder, :g);
            use BUILDER;
            my $t = 'META6.json'.IO.slurp;
            my %m = (try ::('Rakupp::Internals::JSON').from-json($t))
                    // Rakudo::Internals::JSON.from-json($t);
            my $r = ::('BUILDER').new(:meta(%m)).build($*CWD.Str);
            exit(($r === False) ?? 1 !! 0);
            END
        my $p = run $*EXECUTABLE.absolute, '-I', "inst#$prefix", '-I', $root.IO.Str,
                    '-e', $prog, :out, :err, :cwd($root), :env(child-env($prefix));
        $p.out.slurp(:close);
        my $err = $p.err.slurp(:close);
        if $p.exitcode != 0 {
            note "BUILD FAILED: builder $builder";
            note $err.indent(2);
            trace("BUILD FAILED: builder $builder (exit {$p.exitcode})\n" ~ clip($err).indent(4));
            return False;
        }
        trace("build: builder ok");
        return True;
    }
    my $hook = <Build.rakumod Build.pm6 Build.pm>.map({ $root.IO.add($_) }).first(*.e);
    without $hook {
        trace("build: no hook");
        return True;
    }
    progress("building %e<name>: {$hook.basename}");
    trace("build: %e<name> via {$hook.basename}");
    # zef's own command: the file is `require`d by its PATH — not `use`d by
    # name — and that is what runs a hook that is a script rather than a class:
    # Timezones::ZoneInfo's Build.pm6 is a `sub MAIN` that writes its resources
    # and exits, and a required file's MAIN runs. (`use Build` ran the mainline
    # only, and `Build.new` was then an undeclared name.)
    my $file = $hook.absolute.trans(['\\', "'"] => ['\\\\', "\\'"]);
    my $p = run $*EXECUTABLE.absolute, '-I', "inst#$prefix", '-I', $root.IO.Str, '-e',
                vm-toolchain-shim()
                  ~ "require '$file'; "
                  ~ 'my $r = ::(\'Build\').new.build($*CWD.Str); exit(($r === False) ?? 1 !! 0)',
                :out, :err, :cwd($root), :env(child-env($prefix));
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    if $p.exitcode != 0 {
        note "BUILD FAILED: {$hook.basename}";
        note $err.indent(2);
        trace("BUILD FAILED: {$hook.basename} (exit {$p.exitcode})\n" ~ clip($err).indent(4));
        return False;
    }
    trace("build: {$hook.basename} ok");
    True
}

# A dist's test suite that shells out to `raku` must reach THE ENGINE THAT IS
# INSTALLING IT. On a machine that also has Rakudo — this one — `raku` resolves
# to Rakudo, so App::RaCoCo's suite compared rakupp's in-process
# `$*RAKU.compiler.id` against Rakudo's and failed a test about neither engine.
# The store never claims the name `raku` (the wrappers say `rakupp`, see
# ensure-rakupp-name); this shim lives only in the PATH handed to a test/build
# child, for the length of one install.
# POSIX only: a Windows child would need a .bat forwarder, and nothing here can
# test one.
my $TEST-SHIM = '';
sub test-shim-dir(--> Str) {
    return $TEST-SHIM if $TEST-SHIM;
    return '' if $*KERNEL.name.starts-with('win');
    my $d = $*TMPDIR.add("rakupp-install-shim-$*PID");
    my $link = $d.add('raku');
    unless $link.e {
        try mkdir $d;
        return '' unless $d.d;
        my $p = try run 'ln', '-s', $*EXECUTABLE.absolute.Str, $link.Str, :out, :err;
        unless $p && $p.exitcode == 0 && $link.e {
            trace("env: could not put a `raku` shim in {$d} — a suite that shells out to raku gets the machine's");
            return '';
        }
        trace("env: test children see `raku` -> {$*EXECUTABLE.absolute}");
    }
    $TEST-SHIM = $d.Str
}

# The environment a build hook or a test file runs in: this engine's own `raku`
# first on PATH, the store being installed into, everything else inherited.
sub child-env(Str $prefix --> Hash) {
    my $d = test-shim-dir();
    my %env = %*ENV;
    %env<PATH> = $d ~ ':' ~ (%env<PATH> // '') if $d;
    # A suite or hook that `use`s a module its META6 never declared must fail
    # here as it does under Rakudo, not fetch it (DEPS-PLAN): otherwise a dist
    # would pass on this engine only because the engine filled in its META.
    # Nothing here passes --auto, but a RAKUPP_OPT the user set might.
    %env<RAKUPP_DEPS> = '0';
    # The hook or test file has the store as `-I`, but a program IT starts has
    # not: shorten-sub-commands' suite runs scripts that `use` its dependency,
    # and with `--to=PATH` they did not find what this plan had just installed.
    # The stores every rakupp looks in need no telling.
    unless $prefix eq any(store-prefix('home'), store-prefix('site')) {
        my $own = %env<RAKULIB> // '';
        %env<RAKULIB> = $own ?? "$own,inst#$prefix" !! "inst#$prefix";
    }
    %env
}

# What `use` finds in RK itself, whatever a store holds: the originals are written in nqp.
my %OWN = $ENGINE eq 'rk' ?? <JSON::Fast AttrX::Lazy>.map({ $_ => True }) !! ();

sub run-dist-tests(%e, $root, Str $prefix) {
    my @tests = $root.IO.add('t').d
        ?? $root.IO.add('t').dir.grep({ .extension eq 't' | 'rakutest' }).sort
        !! ();
    unless @tests {
        trace("tests: none shipped");
        return True;
    }
    progress("testing %e<name>: {@tests.elems} file{@tests.elems == 1 ?? '' !! 's'}");
    trace("tests: {@tests.elems} file{@tests.elems == 1 ?? '' !! 's'}");
    my $failed = run-suite($root, $prefix, @tests, child-env($prefix));
    # A suite that stops on `$*VM.name` — LibraryMake's tests its own build
    # recipe and dies "Unknown VM; don't know how to build" on anything but
    # `moar` or `jvm` — runs once more answering `moar`, the dialect the build
    # step already speaks (vm-toolchain-shim). `$*VM.config` holds this
    # machine's real toolchain, so the name was all that was in the way; the
    # engine is untouched, and programs and every other suite still see `cpp`
    # (docs/guide/faq/unknown-vm.md).
    if $failed && $failed<vm-name> && (%*ENV<RAKUPP_VM_NAME> // '') ne 'moar' {
        progress("%e<name> stops on \$*VM.name, which is `cpp` here: testing it again as `moar`");
        trace("tests: {$failed<file>} stopped on \$*VM.name — the suite again with RAKUPP_VM_NAME=moar");
        my %env = child-env($prefix);
        %env<RAKUPP_VM_NAME> = 'moar';
        $failed = run-suite($root, $prefix, @tests, %env);
        trace("tests: green with RAKUPP_VM_NAME=moar") unless $failed;
    }
    return True unless $failed;
    note "FAILED: {$failed<file>}";
    if $VERBOSE {
        trace("test FAILED: {$failed<file>} (exit {$failed<exit>}) — run with -v, output went to the terminal");
    }
    else {
        note $failed<err>.indent(2);
        # the child's own words are the diagnosis a remote report needs
        trace("test FAILED: {$failed<file>} (exit {$failed<exit>})\n"
            ~ clip(($failed<err> ~ ($failed<out>.trim ?? "--- stdout ---\n{$failed<out>}" !! '')).trim).indent(4));
    }
    False
}

# The suite's files in order, stopping at the first that fails: Nil when all
# pass, else what failed and whether it stopped on `$*VM.name`. `-I
# inst#<prefix>`: the suite must see the dependencies this plan installed into
# the TARGET store, wherever --to pointed it.
sub run-suite($root, Str $prefix, @tests, %env) {
    my $vm-stop = / "Unknown VM; don't know how to build" | 'Unexpected backend name' /;
    for @tests -> $t {
        my @cmd = $*EXECUTABLE.absolute, '-I', $root.IO.add('lib').Str,
                  '-I', "inst#$prefix", $t.Str;
        if $VERBOSE {
            # inherited stdout/stderr: the file's output is already on the
            # terminal, so a failure needs only its name — and, to know whether
            # it stopped on the VM's name, its stderr once more, quietly
            note "=== {$t.relative($root)}";
            my $p = run |@cmd, :cwd($root), :env(%env);
            next if $p.exitcode == 0;
            my $q = run |@cmd, :out, :err, :cwd($root), :env(%env);
            $q.out.slurp(:close);
            my $qerr = $q.err.slurp(:close);
            return { file => $t.basename, exit => $p.exitcode, err => '', out => '',
                     vm-name => so $qerr ~~ $vm-stop };
        }
        my $p = run |@cmd, :out, :err, :cwd($root), :env(%env);
        my $out = $p.out.slurp(:close);
        my $err = $p.err.slurp(:close);
        return { file => $t.basename, exit => $p.exitcode, :$err, :$out, vm-name => so $err ~~ $vm-stop }
            if $p.exitcode != 0;
    }
    Nil
}

sub shadowed-by-rakulib(%e --> Bool) {
    # The DIST's own name is the question: NativeHelpers::Blob also provides
    # `MoarVM::Guts::REPRs`, which reads MoarVM's object headers and exists for
    # no other purpose — shadowing that would be a lie, and nothing that runs
    # here can want it.
    ?%SHADOWED{%e<name> // ''}
}

sub install-one(%e, Str $prefix, Bool :$no-test, Bool :$force, Bool :$test-only,
                :%have, :%broken) {
    my $tmp;   # download scratch — set only when there is a download
    LEAVE { remove-tree($tmp) if $tmp }   # never a user's directory
    my $root;
    if %e<local-root> {
        # a path install: the directory IS the dist — nothing to fetch,
        # nothing to hash, nothing to unpack, nothing of the user's to
        # clean up. The build hook and the test gate still stand between
        # it and the store, exactly as for a fetched archive.
        $root = %e<local-root>.IO;
        progress("installing {%e<dist> // %e<name>} from {$root}");
        trace("dist {%e<dist> // %e<name>}: local directory {$root} — no fetch, no checksum");
    }
    else {
        my $url = archive-url(%e);
        $tmp = $*TMPDIR.add("rakupp-install-{$*PID}-{%e<name>.subst(/<-alnum>/, '-', :g)}");
        $tmp.mkdir;

        my $tarball = $tmp.add('dist.tar.gz').Str;
        progress("fetching $url") unless %PREFETCHED{$url};
        trace("dist {%e<dist> // %e<name>}: fetching $url");
        fetch-file($url, $tarball);
        trace("fetched: {$tarball.IO.s} bytes");

        # The archive must hash to the SHA-1 its URL names (fez archives are
        # content-addressed). Refuse anything else — this is the checksum gate
        # the plan's M2 requires, and it holds for mirrors too. REA archive
        # URLs carry no hash and fall to the TLS-only note below.
        if $url ~~ / ( <[0..9 a..f]> ** 40 ) '.tar.gz' $ / {
            my $want = ~$0;
            my $got = sha1-file($tarball);
            die "checksum mismatch for %e<name>: archive is $got, index says $want"
                if $got ne $want;
            trace("checksum: ok ($want)");
        }
        else {
            note "note: index path carries no checksum for %e<name> — TLS is the only integrity here";
            trace("checksum: none in the index path — TLS only");
        }

        my $p = run 'tar', '-xzf', $tarball, '-C', $tmp.Str, :err;
        die "tar failed: {$p.err.slurp(:close)}" if $p.exitcode != 0;

        # the dist root is wherever META6.json landed (top level, or one dir down)
        $root = $tmp.add('META6.json').e
            ?? $tmp
            !! $tmp.dir.first({ .d && .add('META6.json').e })
                // die "no META6.json in %e<name>'s archive";
    }

    # A dist whose provides a scan widened, or a set of modules with no
    # META6.json at all, carries the META to write; every other reads its own.
    my %meta = %e<meta> ?? %(%e<meta>) !! json-decode($root.add('META6.json').slurp);
    trace("meta:{%meta<name> // '?'} ver<{%meta<version> // '?'}> auth<{%meta<auth> // ''}> (root {$root.basename})");

    # The index and the dist can disagree about auth — REA rewrites it, so
    # Hash::Merge 2.0.0 is auth<cpan:TYIL> in the index and auth<github:scriptkitties>
    # in its own META6.json. The store is keyed by what the META says, so the
    # plan's pre-check asked with the wrong identity and missed. Ask again with
    # the dist's own identity, now that it is known, rather than paying for a
    # build hook and a whole test suite that end in the engine's refusal.
    if !$force && !$test-only && !%e<replace>
       && %have{identity-key(%meta<name>, %meta<version> // %meta<ver>, %meta<auth>, %meta<api>)} {
        inform("already installed: {%e<dist> // %e<name>} (use --force to reinstall)");
        trace("already installed: {%e<dist> // %e<name>} — the dist's own identity "
              ~ "({%meta<name>}:auth<{%meta<auth> // ''}>) is in the store; the index calls it "
              ~ "auth<{%e<auth> // ''}>");
        return True;
    }

    # (no META6.json, no build protocol: a Build.rakumod among loose modules
    # is one of the modules)
    if !%e<loose> && !run-build-hook(%e, $root, $prefix) {
        die "%e<name>: its build hook fails under {$ENGINE} — not installing";
    }

    if !$no-test && !$test-only && %OWN{%e<name> // ''} {
        progress("%e<name>: $ENGINE has its own; this one is stored for the other engines, and its suite is not run");
        trace("tests: skipped, $ENGINE has its own %e<name>");
    }
    elsif !$no-test && !run-dist-tests(%e, $root, $prefix) {
        die "%e<name>: its own test suite fails under {$ENGINE} — not installing (--no-test to override)";
    }

    # `rakupp test`: measurement, not installation — the suite verdict IS the
    # product, and the store stays exactly as the plan's dependencies left it
    if $test-only {
        progress("tested {%e<dist> // %e<name>} — suite green, not installed (--test)");
        trace("tested: {%e<dist> // %e<name>} — suite green, not installed");
        return True;
    }

    # bin/ scripts and declared resources ride through meta<files>
    # (rel-path => source; an empty source means "the rel-path under the dist
    # root"). That default is right for every plain resource and WRONG for one
    # under libraries/: META declares those by their LOGICAL name
    # (`libraries/json`) while the file a build hook writes carries the
    # platform's spelling (libjson.dylib / libjson.so / json.dll) — the same
    # mapping %?RESOURCES applies on lookup. Hand the engine the real file, or
    # it slurps a path that does not exist and the store receives empty bytes:
    # a compiled extension that quietly never leaves the build directory, and a
    # module that silently runs on its fallback for ever after.
    my %files;
    for (%meta<resources> // []).flat -> $r {
        my $plain = $root.add("resources/$r");
        if "$r".starts-with('libraries/') && !$plain.e {
            my $stem  = "$r".substr('libraries/'.chars);
            my $lib   = $*DISTRO.is-win                ?? "$stem.dll"
                     !! $*KERNEL.name eq 'darwin'      ?? "lib$stem.dylib"
                     !!                                   "lib$stem.so";
            my $built = $root.add("resources/libraries/$lib");
            if $built.e {
                %files{"resources/$r"} = $built.absolute;
                # Rakudo keys these records by the PLATFORM spelling and maps
                # before consulting them, so the same blob rides in under that
                # name too — one content, two entries, both engines answered.
                %files{"resources/libraries/$lib"} = $built.absolute;
                next;
            }
        }
        note "warning: %e<name>: declared resource $r has no file in the dist — storing it empty"
            unless $plain.e;
        %files{"resources/$r"} = '';
    }
    if $root.add('bin').d {
        %files{"bin/{.basename}"} = '' for $root.add('bin').dir.grep(*.f);
    }
    %meta<files> = %files if %files;
    trace("files: " ~ (%files ?? %files.keys.sort.join(' ') !! 'none'));

    # Damaged record for THIS identity? The engine's refusal is decided by the
    # short/ entry alone, so it answered "already installed" to every attempt
    # to fix one while `use` kept failing with "Could not find" — the one state
    # the installer could not cure. Overwrite it instead. Asked with the META's
    # identity, like the skip above: the store is keyed by that, not the index.
    my $repair = ?%broken{identity-key(%meta<name>, %meta<version> // %meta<ver>,
                                       %meta<auth>, %meta<api>)};
    if $repair {
        progress("repairing {%e<dist> // %e<name>}: the store has its record, but its files are missing or damaged");
        trace("repair: {%e<dist> // %e<name>} — the store's blobs are missing or do not match their names; overwriting");
    }

    # repository-for-spec, not .new: it is the constructor that carries the
    # prefix through to the engine's writer (the same path zef used here).
    # The engine returns the dist-id; recording it is what makes uninstall
    # able to refuse everything we did NOT install.
    my $repo = CompUnit::RepositoryRegistry.repository-for-spec("inst#$prefix");
    my $dist = InstallableDist.new(meta => %meta, root => $root.Str);
    my $dist-id = with-repo-lock($prefix, {
        my $id = $repo.install($dist, :force($force || $repair || ?%e<replace>));
        record-owned($prefix, ~$id) if $id ~~ Str;
        $id
    });
    # Verify what the engine says it wrote, and say so in the trace. The
    # engine's file writes are silent on failure (a read-only store, a full
    # disk), and a wrapper that never hit the disk surfaces months later as
    # "the command is not in ~/.raku/bin" — the least diagnosable words a
    # report can open with. Catch it HERE, where the trace still knows
    # everything.
    if $dist-id ~~ Str {
        trace("engine install: dist-id $dist-id");
        my $rec = $prefix.IO.add('dist').add(~$dist-id);
        unless $rec.e {
            trace("VERIFY FAILED: dist record {$rec} missing");
            die "%e<name>: the engine answered dist-id $dist-id but wrote no dist record — is $prefix writable?";
        }
        for %files.keys.grep({ .starts-with('bin/') && .chars > 4 && !.substr(4).contains('/') }).sort -> $rel {
            my $w = $prefix.IO.add('bin').add($rel.substr(4));
            if $w.e && ($w.x || $*KERNEL.name.starts-with('win')) {
                trace("verify: wrapper {$w} ok");
            }
            else {
                trace("VERIFY FAILED: wrapper {$w} {$w.e ?? 'is not executable' !! 'missing'}");
                note "warning: %e<name>: bin wrapper {$w} {$w.e ?? 'is not executable' !! 'was not written'}";
            }
        }
        ensure-rakupp-name($prefix) if %files.keys.first(*.starts-with('bin/'));
    }
    progress("installed {%e<dist> // %e<name>}");
    trace("installed: {%e<dist> // %e<name>}");
    True
}

# Which blobs under sources/, resources/ and bin/ nothing points at any more.
# ONE routine, so `--check`'s count and `--gc`'s deletions can never disagree:
# a blob the report calls live is a blob the collector keeps.
sub unreferenced-blobs(IO::Path $p, %dists, %referenced) {
    my @out;
    for <sources resources bin> -> $sub {
        next unless $p.add($sub).d;
        for $p.add($sub).dir.grep(*.f) -> $b {
            next if %referenced{$b.basename};
            # A compiled library's Rakudo-named twin (resources/lib<sha>.dylib,
            # .so, <sha>.dll — what `%?RESOURCES<libraries/x>` opens there) is
            # live exactly while the bare blob it copies is.
            if $sub eq 'resources'
                && $b.basename ~~ / ^ 'lib'? (<[0..9 a..f A..F]> ** 40) ['.dylib' | '.so' | '.dll'] $ / {
                next if %referenced{~$0};
            }
            # bin/ holds NAMED wrappers beside (legacy) blobs. A wrapper is not
            # content-addressed: it is live while any dist carries bin/<name>,
            # and BROKEN-adjacent only in the sense of wasted disk otherwise.
            # The `rakupp` name is store infrastructure (ensure-rakupp-name
            # wrote it for the wrappers' shebang), owned by no dist and never
            # stale; `raku` is the same link from before the shebang said rakupp.
            next if $sub eq 'bin' && $b.basename eq 'rakupp' | 'rk' | 'raku';
            if $sub eq 'bin' && $b.basename !~~ / ^ <[0..9 a..f A..F]> ** 40 $ / {
                next if %dists.values.first({ (.<files> // {}){"bin/" ~ $b.basename}:exists });
            }
            @out.push($b);
        }
    }
    @out
}

# ---- the store checker (M6, written BEFORE the delete path) -----------------
# Reports; fixes nothing. Exit 1 on BROKEN (a dangling index entry or a
# missing blob behind a live entry — a `use` that will fail); unreferenced
# blobs are only wasted disk and do not fail the check.
sub store-check(Str $prefix) {
    my $p = $prefix.IO;
    say "store: {$p.absolute}";   # every sources/… and short/… below is under here
    unless $p.add('dist').d {
        say "store check: no dist/ — nothing installed, nothing broken";
        return 0;
    }
    my $broken = 0;
    my %dists;          # dist-id -> meta hash
    my %referenced;     # blob sha -> True (from dist files maps and short entries)
    my %said-missing;   # blob sha -> True, so one absent blob is reported once
    my %owned = owned-set($p.absolute);   # the records this tool wrote

    for $p.add('dist').dir.grep(*.f) -> $f {
        my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
        if !%m {
            say "BROKEN: dist/{$f.basename} is unreadable";
            $broken++;
            next;
        }
        %dists{$f.basename} = %m;
        %referenced{$_} = True for (%m<files> // {}).values.grep(* ne '');
    }

    if $p.add('short').d {
        for $p.add('short').dir.grep(*.d) -> $sdir {
            for $sdir.dir.grep(*.f) -> $entry {
                # the FILENAME is the dist-id in both formats; the engine's
                # writer also repeats it as line 5, zef's four-line entries
                # do not — never read the id from the content
                my @l = $entry.lines;
                my $dist-id = $entry.basename;
                my $src-sha = @l[3] // '';
                if !%dists{$dist-id} {
                    say "BROKEN: short/{$sdir.basename}/{$entry.basename} points at missing dist $dist-id";
                    $broken++;
                }
                if $src-sha && !blob-path($p, $src-sha) {
                    say "BROKEN: short/{$sdir.basename}/{$entry.basename} needs a missing blob ($src-sha in sources/, resources/ or bin/)";
                    %said-missing{$src-sha} = True;
                    $broken++;
                }
                %referenced{$src-sha} = True if $src-sha;
            }
        }
    }

    # Every blob each record names: on disk, and — for the records this tool
    # wrote — still hashing to its own name. The store is content-addressed, so
    # that second question has an exact answer and needs nothing recorded
    # alongside; a blob whose bytes changed under it (a truncated write, a full
    # disk, an interrupted install) is provably not what the record points at.
    #
    # zef and Rakudo name their blobs by something other than the content, so
    # theirs are checked for presence only. The summary says how many, rather
    # than letting "0 broken" imply more than was asked.
    for %dists.kv -> $dist-id, %m {
        my $verify = ?%owned{$dist-id};
        for (%m<files> // {}).kv -> $rel, $sha {
            next if (~$sha) eq '';
            my $blob = blob-path($p, ~$sha);
            without $blob {
                unless %said-missing{~$sha} {
                    say "BROKEN: {%m<name>} ($dist-id) needs $rel but no blob $sha is in sources/, resources/ or bin/";
                    %said-missing{~$sha} = True;
                    $broken++;
                }
                next;
            }
            next unless $verify;
            my $got = sha1-blob($blob);
            # (a resource's id carries its file's extension: <SHA>.txt)
            next if $got eq (~$sha).subst(/ '.' <-[./]>+ $ /, '').uc;
            say "BROKEN: {%m<name>} ($dist-id) $rel: {$blob.parent.basename}/$sha holds different bytes"
                ~ ($got ?? " (SHA-1 $got)" !! " (unreadable)");
            $broken++;
        }
    }

    # index entries present for every provided module of every dist?
    for %dists.kv -> $dist-id, %m {
        for (%m<provides> // {}).keys -> $mod {
            my $e = $p.add('short').add(sha1-str($mod)).add($dist-id);
            unless $e.e {
                say "BROKEN: {%m<name>} ($dist-id) provides $mod but short/{sha1-str($mod)}/$dist-id is missing";
                $broken++;
            }
        }
    }

    my $foreign = %dists.keys.grep({ !%owned{$_} }).elems;
    say "  $foreign distribution{$foreign == 1 ?? '' !! 's'} not installed by {$ENGINE}: "
        ~ "blobs checked for presence, not content" if $foreign;

    my @unref = unreferenced-blobs($p, %dists, %referenced);
    my $unref = @unref.elems;
    say "store check: {%dists.elems} distribution{%dists.elems == 1 ?? '' !! 's'}, "
        ~ "$broken broken, $unref unreferenced blob{$unref == 1 ?? '' !! 's'}"
        ~ ($unref ?? ' (wasted disk, not damage)' !! '');
    $broken ?? 1 !! 0
}

# ---- reclaiming what nothing references ------------------------------------
# `--check` names the waste; this removes it. The live picture is built exactly
# as the checker builds it — same dist files, same short/ entries, same sweep —
# and a store that does not typecheck is left ALONE: an unreadable dist file
# means the live set is incomplete, and deleting against an incomplete live set
# is how a collector eats someone's installation.
sub store-gc(Str $prefix, Bool :$dry) {
    my $p = $prefix.IO;
    say "store: {$p.absolute}";
    unless $p.add('dist').d {
        say "store gc: no dist/ — nothing installed, nothing to reclaim";
        return 0;
    }
    my %dists; my %referenced; my $unreadable = 0;
    for $p.add('dist').dir.grep(*.f) -> $f {
        my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
        unless %m { $unreadable++; next }
        %dists{$f.basename} = %m;
        %referenced{$_} = True for (%m<files> // {}).values.grep(* ne '');
    }
    if $unreadable {
        note "store gc: $unreadable unreadable dist file{$unreadable == 1 ?? '' !! 's'} — "
           ~ "refusing to sweep against an incomplete picture (`{$ENGINE} install --check` names them)";
        return 1;
    }
    if $p.add('short').d {
        for $p.add('short').dir.grep(*.d) -> $sdir {
            for $sdir.dir.grep(*.f) -> $entry {
                my $sha = ($entry.lines)[3] // '';
                %referenced{$sha} = True if $sha;
            }
        }
    }

    my @unref = unreferenced-blobs($p, %dists, %referenced);
    unless @unref {
        say "store gc: nothing to reclaim";
        return 0;
    }
    my $bytes = @unref.map({ (try .s) // 0 }).sum;
    if $dry {
        say "  {.parent.basename}/{.basename}  {human-bytes((try .s) // 0)}" for @unref;
        say "store gc: {@unref.elems} blob{@unref.elems == 1 ?? '' !! 's'}, "
            ~ "{human-bytes($bytes)} would be reclaimed (--dry-run: nothing removed)";
        return 0;
    }
    my $freed = 0; my $failed = 0;
    for @unref -> $b {
        my $size = (try $b.s) // 0;
        if (try $b.unlink) { $freed += $size }
        else { $failed++; note "store gc: cannot remove {$b.absolute}" }
    }
    trace("gc: removed {@unref.elems - $failed} blobs, {$freed} bytes");
    say "store gc: reclaimed {human-bytes($freed)} from "
        ~ "{@unref.elems - $failed} blob{@unref.elems - $failed == 1 ?? '' !! 's'}"
        ~ ($failed ?? " ($failed could not be removed)" !! '');
    $failed ?? 1 !! 0
}

# Bytes as a person reads them; the store's blobs run from a few hundred bytes
# to a few hundred KB, so one decimal is enough and MB is as far as it goes.
sub human-bytes(Int() $n) {
    return "$n B"                              if $n < 1024;
    return "{($n / 1024).round(0.1)} KB"       if $n < 1024 * 1024;
    "{($n / (1024 * 1024)).round(0.1)} MB"
}

# ---- one distribution out of the store -------------------------------------
# The gates first (provenance, dependents), then the mark-and-sweep. False
# means a gate refused it and nothing was touched. %dists is the live picture
# of the store and shrinks here: the sweep asks it which blobs are still
# referenced, so a second removal in the same run sees the first one gone.
sub remove-one(Str $prefix, Str $dist-id, %meta, %dists,
               Bool :$force, Bool :$for-reinstall, Bool :$dry) {
    my $p = $prefix.IO;
    my $identity = "{%meta<name>}:ver<{%meta<version> // ''}>:auth<{%meta<auth> // ''}>";

    # ours? (a zef-installed dist is zef's; --force means you mean it).
    # REINSTALL only warns: its destruction is bounded — the dist is
    # replaced in the same run and becomes rakupp-owned, which the warning
    # says out loud. Plain uninstall (pure removal) keeps the hard refusal.
    if !$force && !is-owned($prefix, $dist-id) {
        if $for-reinstall {
            note "warning: $identity was not installed by `{$ENGINE} install` — reinstalling anyway; it becomes rakupp-owned";
        }
        else {
            note "$identity was not installed by `{$ENGINE} install` — refusing (--force to override)";
            trace("uninstall refused: $identity is not rakupp-owned");
            return False;
        }
    }
    # reverse dependencies: anything still installed that depends on a
    # name this dist provides?
    my @provided = (%meta<provides> // {}).keys;
    my @dependents;
    for %dists.kv -> $oid, %om {
        next if $oid eq $dist-id;
        for (%om<depends> // []).flat.grep(Str) -> $dep {
            my %d = parse-identity($dep);
            @dependents.push("{%om<name>}:ver<{%om<version> // ''}>")
                if @provided.first(* eq %d<name>);
        }
    }
    if @dependents && !$force {
        if $for-reinstall {
            progress("$identity is depended on by {@dependents.unique.join(', ')} — reinstalling in place");
        }
        else {
            note "$identity is still depended on by {@dependents.unique.join(', ')} — refusing (--force to override)";
            trace("uninstall refused: $identity has dependents ({@dependents.unique.join(', ')})");
            return False;
        }
    }

    # --dry-run: every refusal above has had its say, so what is printed is
    # what a real run would do; the store itself is not touched. %dists still
    # forgets the dist, so a later name in the same run sees it gone, as it
    # would for real.
    if $dry {
        %dists{$dist-id}:delete;
        say "would uninstall $identity (--dry-run: nothing removed)";   # a report: -q keeps it
        trace("uninstall dry-run: $identity ($dist-id)");
        return True;
    }

    with-repo-lock($prefix, {
        # blobs THIS dist references, and blobs everything ELSE references
        my @mine = (%meta<files> // {}).values.grep(* ne '');
        my %still;
        for %dists.kv -> $oid, %om {
            next if $oid eq $dist-id;
            %still{$_} = True for (%om<files> // {}).values.grep(* ne '');
        }
        # 1. index entries FIRST: a missing blob behind a live entry is a
        #    broken `use`; an orphaned blob is only wasted disk. Provided
        #    modules AND files — bin/resources entries are indexed under
        #    sha1 of their rel-path, which is what Rakudo's `.files` reads.
        for |@provided, |(%meta<files> // {}).keys -> $key {
            my $e = $p.add('short').add(sha1-str($key)).add($dist-id);
            $e.unlink if $e.e;
            my $sdir = $e.parent;
            $sdir.rmdir if $sdir.d && !$sdir.dir;
        }
        # 2. blobs nothing else references (content-addressed and shared)
        for @mine.unique -> $sha {
            next if %still{$sha};
            for <sources resources bin> -> $sub {
                my $b = $p.add($sub).add($sha);
                $b.unlink if $b.e;
            }
        }
        # 2b. named bin wrappers (bin/<script>, the engine writes one per
        #     bin/ entry at install). Kept while ANY remaining dist still
        #     carries a script of that name — wrappers dispatch by name,
        #     not by dist, so the survivor keeps answering.
        for (%meta<files> // {}).keys.grep(*.starts-with('bin/')) -> $rel {
            my $script = $rel.substr(4);
            next if $script eq '' || $script.contains('/');
            my $still-provided = False;
            for %dists.kv -> $oid, %om {
                next if $oid eq $dist-id;
                $still-provided = True if (%om<files> // {}){$rel}:exists;
            }
            unless $still-provided {
                my $w = $p.add('bin').add($script);
                $w.unlink if $w.e;
            }
        }
        # 3. the dist record LAST: a crash mid-way leaves a record that
        #    still describes what to finish
        $p.add('dist').add($dist-id).unlink;
        drop-owned($prefix, $dist-id);
    });
    %dists{$dist-id}:delete;
    inform("uninstalled $identity");
    trace("uninstalled: $identity ($dist-id)");
    True
}

# ---- uninstall (M6): mark-and-sweep over a shared, content-addressed store --
# :for-reinstall relaxes three refusals, because the dist is coming right
# back: "not installed" becomes a fresh install (note, skip the removal),
# installed DEPENDENTS do not block (a removal would strand them; a reinstall
# restores what they depend on), and foreign PROVENANCE downgrades to a
# warning — the replacement becomes rakupp-owned, and the warning says so.
# Does the dist record %m answer to the parsed identity %want? By its name or
# by a module it provides, then by version and auth when the identity gives
# them. `uninstall` and `info` find what a name means the same way.
sub dist-answers(%m, %want --> Bool) {
    ((%m<name> // '') eq %want<name> || ((%m<provides> // {}){%want<name>}:exists))
    && ver-ok(%m<version> // '', %want<ver>)
    && (%want<auth> eq '' || (%m<auth> // '') eq %want<auth>)
}

sub do-uninstall(@names, Str $prefix, Bool :$force, Bool :$for-reinstall, Bool :$dry) {
    trace("uninstall: {@names.join(' ')} from $prefix" ~ ($for-reinstall ?? ' (for reinstall)' !! '')
          ~ ($dry ?? ' (dry run)' !! ''));
    my $p = $prefix.IO;
    unless $p.add('dist').d {
        if $for-reinstall {
            progress("nothing installed in $prefix — installing fresh");
            return 0;
        }
        note "nothing installed in $prefix";
        trace("uninstall refused: nothing installed in $prefix");
        return 1;
    }
    my %dists;
    for $p.add('dist').dir.grep(*.f) -> $f {
        my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
        %dists{$f.basename} = %m if %m;
    }

    # Names are independent: one that refuses does not stop the rest, and the
    # exit code reports that something asked for did not happen.
    my $rc = 0;
    for @names -> $want-str {
        my %want = parse-identity($want-str);
        my @hits = %dists.grep({ dist-answers(.value, %want) });
        if !@hits {
            if $for-reinstall {
                progress("not installed: $want-str — installing fresh");
                next;
            }
            my $guess = did-you-mean(%want<name>, entry-names(%dists.values));
            note "not installed: $want-str" ~ ($guess ne '' ?? " — $guess" !! '');
            trace("uninstall refused: $want-str is not installed");
            $rc = 1;
            next;
        }
        # More than one installed distribution answers to this name — the
        # ordinary shape after an upgrade, and what `zef uninstall` handles by
        # matching every installed dist against the spec and removing each one
        # that matches. Refusing instead made the name unremovable in practice:
        # the identity the refusal asked to be typed instead (`Foo:ver<1.0>`)
        # is a redirection to every shell that would have to pass it through.
        if @hits.elems > 1 {
            progress("$want-str matches {@hits.elems} installed distributions — removing all");
            trace("uninstall: $want-str matches {@hits.elems} distributions");
        }
        for @hits.sort(-> $a, $b {   # newest first
            newer($a.value<version> // '', $b.value<version> // '') ?? Order::Less
            !! newer($b.value<version> // '', $a.value<version> // '') ?? Order::More
            !! Order::Same
        }) -> $hit {
            $rc = 1 unless remove-one($prefix, $hit.key, $hit.value, %dists,
                                      :$force, :$for-reinstall, :$dry);
        }
    }
    $rc
}

# The dist-ids this tool installed, read once for a whole listing
# (is-owned re-reads the file per call — right for one uninstall, wrong for
# eighty dists).
sub owned-set(Str $prefix) {
    my $f = owned-file($prefix);
    my %o;
    %o{$_} = True for ($f.e ?? $f.lines.grep(*.chars) !! ());
    %o
}

# The blob behind one provided module. Both writers record provides as
# { "Foo": { "lib/Foo.rakumod": { "file": <sha> } } }; the raw META6 shape
# ({ "Foo": "lib/Foo.rakumod" }) resolves through the files map instead.
sub provided-blob(%m, Str $mod --> Str) {
    my $v = (%m<provides> // {}){$mod};
    return '' without $v;
    if $v ~~ Associative {
        for $v.values -> $rec {
            return ~$rec<file> if $rec ~~ Associative && ($rec<file> // '') ne '';
        }
        return '';
    }
    ~((%m<files> // {}){~$v} // '')
}

# One dist per identity line, as always. Under it (not under -q): who
# installed the dist — `rakupp` if its id is in this tool's owned record,
# else `zef`, the only other writer of this store in practice — then one
# line per provided module with the store path of its source blob, and one
# per bin/ script with the path of its wrapper. Absolute paths, so a line
# can be pasted into an editor as it stands; a blob or wrapper that should
# be on disk and is not says so beside its path (--check is the full audit).
sub list-installed(Str $prefix) {
    my $p = $prefix.IO;
    my $dist-dir = $p.add('dist');
    unless $dist-dir.d {
        say "nothing installed in $prefix";
        return;
    }
    my %owned = owned-set($prefix);
    for $dist-dir.dir.grep(*.f).sort -> $f {
        my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
        next unless %m;
        my @mods = (%m<provides> // {}).keys.sort;
        say "{%m<name>}:ver<{%m<version> // '?'}>:auth<{%m<auth> // ''}>  ({@mods.join(', ')})";
        # the identity line is the product; the rest is what -q drops
        next if $QUIET;
        say "    installed by: {%owned{$f.basename} ?? $OWNER !! 'zef'}";
        my @rows;
        for @mods -> $mod {
            my $sha = provided-blob(%m, $mod);
            if $sha eq '' {
                @rows.push: $mod => '(no file recorded)';
                next;
            }
            my $blob = $p.add('sources').add($sha);
            @rows.push: $mod => $blob.absolute ~ ($blob.e ?? '' !! '  (missing)');
        }
        for (%m<files> // {}).keys.grep({ .starts-with('bin/') && .chars > 4 && !.substr(4).contains('/') }).sort -> $rel {
            my $w = $p.add('bin').add($rel.substr(4));
            @rows.push: $rel => $w.absolute ~ ($w.e ?? '' !! '  (wrapper missing)');
        }
        next unless @rows;
        my $wide = @rows.map(*.key.chars).max;
        say "    {.key}{' ' x ($wide - .key.chars + 2)}{.value}" for @rows;
    }
}

# `rakupp info Foo` — what the store knows about one installed distribution,
# the way `zef info` answers: its identity, the META6 fields a reader asks
# about, who installed it, what it depends on, what it provides and where,
# its bin/ wrappers, and which installed distributions depend on IT (the
# question before an uninstall). A name matches as it does for uninstall —
# the dist's own name or a module it provides, narrowed by :ver/:auth — and
# every installed version that answers is shown, newest first.
#
# A name the store does not have is looked up in the ecosystem index, as
# `zef info` does: the newest release that answers is described from its
# META6, marked not installed. The index is the one install reads — the 24h
# cache, fetched only when it is stale or absent, RAKUPP_INSTALL_INDEX
# overriding it — so a store hit never touches the network. Found in neither:
# exit 1, with the index's nearest names if any is close (did-you-mean).
sub info-installed(@names, Str $prefix --> Int) {
    my $p = $prefix.IO;
    my %dists;
    if $p.add('dist').d {
        for $p.add('dist').dir.grep(*.f) -> $f {
            my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
            %dists{$f.basename} = %m if %m;
        }
    }
    my %owned = owned-set($prefix);
    my $rc = 0;
    my $first = True;
    for @names -> $want-str {
        my %want = parse-identity($want-str);
        my @hits = %dists.grep({ dist-answers(.value, %want) }).sort(-> $a, $b {   # newest first
            newer($a.value<version> // '', $b.value<version> // '') ?? Order::Less
            !! newer($b.value<version> // '', $a.value<version> // '') ?? Order::More
            !! $a.key cmp $b.key
        });
        unless @hits {
            $rc = 1 unless info-from-index($want-str, %want, $first);
            $first = False;
            next;
        }
        for @hits -> $hit {
            say '' unless $first || $QUIET;
            $first = False;
            show-dist-info($hit.key, $hit.value, %dists, ?%owned{$hit.key}, $p);
        }
    }
    $rc
}

# The index, loaded once per run and only if a name needs it. A failure to
# fetch is reported once and leaves every later lookup a plain miss.
my $INFO-INDEX;
sub info-from-index(Str $want-str, %want, Bool $first --> Bool) {
    $INFO-INDEX //= do {
        my $i = try load-index(False);
        unless $i.defined {
            note "{$ENGINE} info: the ecosystem index could not be read: {$!.Str.lines[0] // 'unknown error'}";
            trace("info: index unreadable: {$! // ''}");
        }
        $i // []
    };
    my @c = candidates($INFO-INDEX.list, %want);
    unless @c {
        note "not installed, and not in the ecosystem index: $want-str";
        if $INFO-INDEX.list && (my $guess = did-you-mean-index($INFO-INDEX.list, %want<name>)) {
            note "  ($guess)";
        }
        return False;
    }
    my %e = @c[0];
    my $releases = +$INFO-INDEX.list.grep({ (.<name> // '') eq (%e<name> // '') });
    say '' unless $first || $QUIET;
    show-dist-info('', %e, {}, False, IO::Path, :$want-str, :$releases);
    True
}

# A distribution's identity as every report here spells it: name, version,
# auth, and the api when it is not the default.
sub dist-identity(%m --> Str) {
    "{%m<name>}:ver<{%m<version> || '?'}>:auth<{%m<auth> // ''}>"
        ~ ((%m<api> // '0') ne '0' && (%m<api> // '') ne '' ?? ":api<{%m<api>}>" !! '')
}

# A dist's dependencies by phase. `depends` may be a list (runtime) or a hash
# of phases; build-depends and test-depends are the older top-level spellings
# of two of those phases. An alternation nothing here chooses between comes
# back as the `any(…)` text dep-unresolved() gives it.
sub dep-phases(%m --> Hash) {
    my %phase = runtime => [], build => [], test => [];
    my $d = %m<depends>;
    if $d ~~ Associative && !($d<name>:exists) && !($d<any>:exists) {
        for <runtime build test> -> $ph {
            %phase{$ph}.append: |dep-identities($d{$ph}), |dep-unresolved($d{$ph});
        }
    }
    else {
        %phase<runtime>.append: |dep-identities($d), |dep-unresolved($d);
    }
    %phase<build>.append: |dep-identities(%m<build-depends>);
    %phase<test>.append:  |dep-identities(%m<test-depends>);
    %phase
}

# One dist record (or, with no $p, one index entry) in `info`'s layout.
sub show-dist-info(Str $id, %m, %dists, Bool $ours, IO::Path $p, Str :$want-str, Int :$releases) {
    my $indexed = !$p.defined;
    say dist-identity(%m) ~ ($indexed ?? '  (not installed)' !! '');
    return if $QUIET;
    my @authors = (%m<authors> // %m<author> // ()).list.map(~*);
    my $source  = %m<source-url> // ((%m<support> // {}) ~~ Associative ?? %m<support><source> !! Nil);
    my @fields = (
        description    => %m<description>,
        authors        => @authors ?? @authors.join(', ') !! Nil,
        license        => %m<license>,
        source-url     => $source,
        tags           => (%m<tags> // ()).list ?? (%m<tags> // ()).list.join(', ') !! Nil,
        |($indexed
          ?? (installed => "no — `{$ENGINE} install $want-str` fetches it",
              index    => "the newest of {$releases} release{$releases == 1 ?? '' !! 's'} in the ecosystem index",
              archive  => archive-url(%m))
          !! ('installed by' => $ours ?? $OWNER !! 'zef',
              record         => $p.add('dist').add($id).absolute)),
    ).grep({ .value.defined && ~.value ne '' });

    my %phase = dep-phases(%m);

    my @needed-by = %dists.grep({ .key ne $id }).grep(-> $kv {
        my %o = $kv.value;
        my @deps = |dep-identities(%o<depends>), |dep-identities(%o<build-depends>);
        so @deps.first({ dist-answers(%m, parse-identity(~$_)) })
    }).map({ "{.value<name>}:ver<{.value<version> // '?'}>" }).sort.unique;

    my $wide = (|@fields.map(*.key), 'depends', 'build-depends', 'test-depends', 'required by').map(*.chars).max;
    say "    {.key}:{' ' x ($wide - .key.chars + 1)}{.value}" for @fields;
    # a list field: its first item on the label's line, one per line below it
    my sub items(Str $label, @items, Str $none) {
        my @l = @items ?? @items.unique !! ($none,);
        say "    $label:{' ' x ($wide - $label.chars + 1)}{@l[0]}";
        say "    {' ' x ($wide + 2)}$_" for @l.skip;
    }
    for (depends => %phase<runtime>, build-depends => %phase<build>, test-depends => %phase<test>) -> $sec {
        items($sec.key, $sec.value.list, '(none)') if $sec.value || $sec.key eq 'depends';
    }

    my @rows;
    for (%m<provides> // {}).keys.sort -> $mod {
        if $indexed { @rows.push: $mod => provides-path(%m<provides>{$mod}); next }
        my $sha = provided-blob(%m, $mod);
        if $sha eq '' { @rows.push: $mod => '(no file recorded)'; next }
        my $blob = $p.add('sources').add($sha);
        @rows.push: $mod => $blob.absolute ~ ($blob.e ?? '' !! '  (missing)');
    }
    my @bins;
    for ($indexed ?? () !! (%m<files> // {}).keys).grep({ .starts-with('bin/') && .chars > 4 && !.substr(4).contains('/') }).sort -> $rel {
        my $w = $p.add('bin').add($rel.substr(4));
        @bins.push: $rel => $w.absolute ~ ($w.e ?? '' !! '  (wrapper missing)');
    }
    for (provides => @rows, bin => @bins) -> $sec {
        next unless $sec.value;
        say "    {$sec.key}:";
        my $w = $sec.value.map(*.key.chars).max;
        say "        {.key}{' ' x ($w - .key.chars + 2)}{.value}" for $sec.value.list;
    }
    items('required by', @needed-by, '(nothing installed)') unless $indexed;
}

# `rakupp deps Foo` — the dependency graph `info` shows one level of, drawn
# as a tree. Each line is the distribution that ANSWERS a dependency: the
# installed one when the store has one that satisfies it, and otherwise the
# release `install` would fetch, marked `(not installed)` — resolve-one()
# picks it, so the tree and a plan name the same releases. A fully installed
# module is therefore drawn from the store alone, and the index is read (the
# 24h cache `install` and `info` use) only for the first name the store lacks.
#
#   Top:ver<0.2.0>:auth<zef:me>
#   ├── Middle:ver<1.1>:auth<zef:me>
#   │   └── Base:ver<0.1.0>:auth<zef:me>
#   ├── Base:ver<0.1.0>:auth<zef:me>
#   ├── ssl:from<native>  (a system library)
#   └── Checker:ver<3>:auth<zef:me>  (test; not installed)
#
# Every phase `install` fetches is drawn — a build or test dependency says so
# on its line — and --runtime keeps `depends` alone, which is what a program
# needs to LOAD the module. A distribution drawn once is not expanded again:
# `(*)` marks the repeat, as `cargo tree` does, and is also where a cycle
# stops. What the engine ships (Test, NativeCall) is not drawn at all.
#
# A path is the distribution in that directory, with the dependencies its own
# META6.json declares; a program is the modules it uses.
#
# --reverse turns the question round — which INSTALLED distributions need this
# one, and what needs those — and reads the store only. --dot prints either
# graph for Graphviz instead of drawing it.
sub do-deps(@args, Str $prefix, Bool :$runtime, Bool :$reverse, Bool :$dot --> Int) {
    my @store = installed-entries($prefix);
    my $index;                  # loaded for the first name the store lacks
    my $index-failed = False;
    my sub the-index() {
        $index //= do {
            my $i = try load-index(False);
            unless $i.defined {
                note "{$ENGINE} deps: the ecosystem index could not be read: {$!.Str.lines[0] // 'unknown error'}";
                trace("deps: index unreadable: {$! // ''}");
                $index-failed = True;
            }
            ($i // []).list
        };
        $index
    }

    # key -> { label, mark, kind, entry, kids }. A kid is [key, phase]; only a
    # node with an entry (a distribution, a directory, a program) has any.
    my %node;
    my sub add-node(Str $key, Str $label, Str $mark, Str $kind, $entry --> Str) {
        %node{$key} //= %(:$label, :$mark, :$kind, :$entry, kids => [], done => False);
        $key
    }
    my sub leaf(Str $label, Str $mark, Str $kind = 'other' --> Str) {
        add-node("leaf\0$label", $label, $mark, $kind, Nil)
    }
    my sub dist-node(%e, Bool $installed --> Str) {
        my $shadow = shadowed-by-rakulib(%e);
        add-node(identity-key(%e<name>, %e<version>, %e<auth>, %e<api>), dist-identity(%e),
                 $shadow ?? "provided by $ENGINE" !! $installed ?? '' !! 'not installed',
                 $installed ?? 'installed' !! $shadow ?? 'shadow' !! 'absent', %e)
    }

    # One dependency, or one name on the command line, to the node that
    # answers it. Asked once per spelling, so a note is printed once too.
    my %answer;
    my sub answer(Str $id --> Str) {
        my %w = parse-identity($id);
        return leaf($id, 'alternatives; install chooses none') if $id.starts-with('any(');
        return leaf($id, 'a system library')                   if %w<from> eq 'native';
        return leaf($id, 'a system command')                   if %w<from> eq 'bin';
        return leaf($id, "part of $ENGINE", 'core')             if %w<name> eq any(@CORE-NAMES);
        my @have = candidates(@store, %w);
        return dist-node(@have[0], True)                       if @have;
        return leaf($id, 'not installed', 'miss')              if $reverse;   # the store is all it reads
        my $idx = the-index();
        return leaf($id, 'not installed; the ecosystem index could not be read', 'miss') if $index-failed;
        my $got = try resolve-one($idx, %w, ());
        return leaf($id, 'not installed; the archive index could not be read', 'miss') without $got;
        return dist-node($got<entry>, False)                   if $got<entry>;
        return leaf(%w<name>, "provided by $ENGINE")           if $got<engine>;
        leaf($id, $got<miss>, 'miss')
    }
    my sub want-node(Str $id --> Str) {
        %answer{$id} //= answer($id)
    }

    # A node's dependencies, once. One that the node itself provides is not a
    # dependency, and a dist asked for in two phases is drawn under the first.
    my sub expand(Str $key) {
        return if %node{$key}<done>;
        %node{$key}<done> = True;
        my %e = %node{$key}<entry>;
        my %phase = dep-phases(%e);
        for <runtime build test> -> $phase {
            next if $runtime && $phase ne 'runtime';
            for %phase{$phase}.list -> $id {
                my $name = parse-identity(~$id)<name>;
                next if $name eq (%e<name> // '') || ((%e<provides> // {}){$name}:exists);
                my $kid = want-node(~$id);
                next if $kid eq $key || %node{$kid}<kind> eq 'core';
                next if $reverse && %node{$kid}<kind> eq 'miss';
                next if %node{$key}<kids>.first({ .[0] eq $kid });
                %node{$key}<kids>.push: [$kid, $phase];
                expand($kid) if %node{$kid}<entry>.defined;
            }
        }
    }

    my @roots;
    my $rc = 0;
    if $reverse {
        # the whole store's graph, then every edge turned round
        expand(dist-node($_, True)) for @store;
        my %needed-by;
        for %node.keys -> $k {
            %needed-by{.[0]}.push: [$k, .[1]] for %node{$k}<kids>.list;
        }
        for %node.keys -> $k {
            %node{$k}<kids> = (%needed-by{$k} // []).sort({ %node{.[0]}<label> }).Array;
        }
        for @args -> $a {
            my $name = $a;
            if is-path-arg($a) {
                my $e = try local-dist-entry($a);
                without $e { note $!.Str.lines[0] // "$a: cannot be read"; $rc = 1; next }
                $name = $e<name>;
            }
            my $key = want-node($name);
            if %node{$key}<kind> ne 'installed' {
                my $guess = did-you-mean(parse-identity($name)<name>, entry-names(@store));
                note %node{$key}<kind> eq 'core'
                    ?? "$name is part of {$ENGINE}: no installed distribution has to declare it"
                    !! "not installed, so nothing installed depends on it: $name"
                       ~ ($guess ne '' ?? " — $guess" !! '');
                $rc = 1;
                next;
            }
            @roots.push: $key;
        }
    }
    else {
        for @args -> $a {
            if is-path-arg($a) && program-arg($a) {
                my $uses = try program-wants($a);
                without $uses { note $!.Str.lines[0] // "$a: cannot be read"; $rc = 1; next }
                @roots.push: add-node("program\0$a", $a, 'a program', 'program', %(depends => $uses.List));
            }
            elsif is-path-arg($a) {
                my $e = try local-dist-entry($a);
                without $e { note $!.Str.lines[0] // "$a: cannot be read"; $rc = 1; next }
                for @($e<scan-notes> // []) -> $n {
                    $n.starts-with('warning:') ?? note($n) !! progress($n);
                }
                @roots.push: add-node("path\0{$e<local-root>}", dist-identity($e), "in $a", 'path', $e);
            }
            else {
                my $key = want-node($a);
                if %node{$key}<kind> eq 'miss' {
                    note "$a: {%node{$key}<mark>.starts-with('not installed') ?? '' !! 'not installed, and '}{%node{$key}<mark>}";
                    $rc = 1;
                    next;
                }
                @roots.push: $key;
            }
            expand(@roots.tail) if %node{@roots.tail}<entry>.defined;
        }
    }
    trace("deps: {@args.join(' ')} — {%node.elems} nodes"
        ~ ($reverse ?? ', reversed' !! '') ~ ($runtime ?? ', runtime only' !! ''));

    if $dot {
        # one graph for every name asked about; an arrow always points at the
        # dependency, whichever way the graph was walked
        my sub esc(Str $t) { $t.subst('\\', '\\\\', :g).subst('"', '\\"', :g) }
        my sub name(Str $key) { '"' ~ esc(%node{$key}<label>) ~ '"' }
        my (@lines, %drawn);
        my sub emit(Str $key) {
            return if %drawn{$key}++;
            my %n = %node{$key};
            my @attr;
            # (\n is Graphviz's own line break, so it goes out as two characters)
            @attr.push: 'label="' ~ esc(%n<label>) ~ '\n(' ~ esc(%n<mark>) ~ ')"' if %n<mark> ne '';
            @attr.push: 'style=dashed' unless %n<kind> eq 'installed' | 'path' | 'program';
            @attr.push: 'shape=ellipse' unless %n<entry>.defined;
            @lines.push: "    {name($key)}" ~ (@attr ?? " [{@attr.join(', ')}]" !! '') ~ ';';
            for %n<kids>.list -> $kid {
                emit($kid[0]);
                my ($from, $to) = $reverse ?? ($kid[0], $key) !! ($key, $kid[0]);
                @lines.push: "    {name($from)} -> {name($to)}"
                           ~ ($kid[1] eq 'runtime' ?? '' !! " [style=dashed, label=\"{$kid[1]}\"]") ~ ';';
            }
        }
        emit($_) for @roots;
        say 'digraph deps {';
        say '    rankdir=LR;';
        say '    node [shape=box];';
        .say for @lines;
        say '}';
        return $rc;
    }

    my $first = True;
    for @roots -> $root {
        say '' unless $first;
        $first = False;
        my %shown;
        my sub draw(Str $key, Str $phase, Str $lead, Str $branch) {
            my %n = %node{$key};
            my @kids = %n<kids>.list;
            my $again = ?(%shown{$key} && @kids);
            my @tags;
            @tags.push: $phase   if $phase ne 'runtime';
            @tags.push: %n<mark> if %n<mark> ne '';
            say $lead ~ $branch ~ %n<label> ~ (@tags ?? "  ({@tags.join('; ')})" !! '') ~ ($again ?? '  (*)' !! '');
            return if $again;
            %shown{$key} = True;
            my $below = $lead ~ ($branch eq '' ?? '' !! $branch.starts-with('└') ?? '    ' !! '│   ');
            for @kids.kv -> $i, $kid {
                draw($kid[0], $kid[1], $below, $i == @kids.end ?? '└── ' !! '├── ');
            }
        }
        draw($root, 'runtime', '', '');
        # the count under the tree is narration; the tree is the product
        my @below = %shown.keys.grep({ $_ ne $root && %node{$_}<entry>.defined });
        my $absent = +@below.grep({ %node{$_}<kind> eq 'absent' });
        my $n = +@below;
        inform($reverse
            ?? ($n ?? "needed by $n installed distribution{$n == 1 ?? '' !! 's'}" !! 'nothing installed depends on it')
            !! !$n ?? 'no dependencies'
            !! "$n distribution{$n == 1 ?? '' !! 's'}" ~ ($absent ?? ", $absent not installed" !! ', all installed'));
    }
    $rc
}

# The identity key the store and the index agree on: name, version, auth,
# api — api<0> and no api are the same thing to both, so they key the same.
sub identity-key($name, $ver, $auth, $api) {
    my $a = ~($api // '');
    $a = '' if $a eq '0';
    (~($name // ''), ~($ver // ''), ~($auth // ''), $a).join("\0")
}

# What the store ALREADY holds, read from dist/ in one pass. The engine
# refuses an identity it has — but only at the END of install-one, after the
# archive is fetched, the build hook has run and the dist's whole suite has
# passed. Asking the store FIRST is what makes a repeated
# `rakupp install Sparrow6` a listing instead of seventeen fetch-build-test
# cycles that all end in "already installed".
#
# …and DAMAGED, in the same pass: a record whose blobs are gone, or whose blobs
# no longer hold what they were named for. Neither is an installation — one
# fails `use` with "Could not find", the other loads an empty module — so
# neither may answer "already installed" to the plan, and install-one overwrites
# it rather than letting the engine refuse. (--check reports the same two
# conditions as BROKEN; this is what makes install the cure for what it names.)
#
# %verify names the identities to check by CONTENT, and the caller passes the
# plan: reading every blob of every installed distribution would put the whole
# store through SHA-1 on each install, while the only records whose damage
# changes this run are the ones about to be installed. Presence is still checked
# for all of them, and it is free.
#
# %mods answers which modules each identity's records provide — a scan can
# widen a dist's provides past what the store holds under the same identity.
sub store-state(Str $prefix, %verify = {}) {
    my (%have, %broken, %mods);
    my $dist-dir = $prefix.IO.add('dist');
    return { have => %have, broken => %broken, mods => %mods } unless $dist-dir.d;
    my %owned = owned-set($prefix);
    for $dist-dir.dir.grep(*.f) -> $f {
        my %m = (try json-decode($f.slurp)) // {};   # (a hash store of Nil dies, as on Rakudo)
        next unless %m;
        my $key = identity-key(%m<name>, %m<version> // %m<ver>, %m<auth>, %m<api>);
        my $verify = ?%verify{$key} && ?%owned{$f.basename};
        (store-blobs-intact($prefix, %m, :$verify) ?? %have !! %broken){$key} = True;
        %mods{$key}{$_} = True for (%m<provides> // {}).keys;
    }
    { have => %have, broken => %broken, mods => %mods }
}

# Every blob a dist record names, still on disk — and, with :verify, still the
# bytes it was named for. The store is content-addressed: a blob's FILE NAME is
# the SHA-1 of its content, so an intact copy proves itself and a damaged one
# cannot.
#
# Presence alone was not enough. A blob truncated to nothing stat()s fine, so
# the record answered "already installed" for ever; the module it holds compiles
# to an empty unit, so `use` SUCCEEDS and imports nothing. That is issue #72:
# fez's installed script is one `use Fez::CLI`, an empty Fez::CLI left the
# program with no MAIN, and every fez subcommand answered with silence and
# exit 0 — no error to go on, and no reinstall allowed.
#
# :verify only for records THIS TOOL wrote. zef and Rakudo name their blobs by
# something other than the content, so hashing theirs reports every one of them
# damaged — and what the caller does about damage is overwrite the distribution.
sub store-blobs-intact(Str $prefix, %m, Bool :$verify --> Bool) {
    my $p = $prefix.IO;
    for (%m<files> // {}).values.grep(* ne '') -> $sha {
        my $want = (~$sha).subst(/ '.' <-[./]>+ $ /, '').uc;   # <SHA>.txt holds <SHA>'s bytes
        my $blob = blob-path($p, ~$sha);
        return False without $blob;
        return False if $verify && sha1-blob($blob) ne $want;
    }
    True
}

# ---- --auto: a `use` the engine could not find (DEPS-PLAN) -------------------
# The engine runs `rakupp install --auto --for=PROGRAM IDENTITY…` when a `use`
# or `need` finds nothing on the search path, in any store or bundled in the
# binary. This mode answers that one question — can the ecosystem supply it? —
# and installs what it can. Its contract with the engine:
#
#   stdout   one `installed IDENTITY for PROGRAM` line per distribution
#            written, and nothing else; the engine copies it to its stderr
#   stderr   on a refusal, the reason, which the engine adds to its error
#   exit     0 something useful happened (or the store already had it)
#            3 not in the index          4 the index could not be reached
#            5 refused by the typo guard 1 anything else
#
# No test suites run (most of the ecosystem's could not pass here, so a test
# gate would make half of it unfetchable), and the REA archive is not
# consulted for the names asked about: it is 18 MB, and a name only REA has
# is an old release a program is unlikely to mean. resolve() still reaches
# REA for a dependency pinned to such a release.
my constant $AUTO-NOT-FOUND = 3;
my constant $AUTO-OFFLINE   = 4;
my constant $AUTO-GUARD     = 5;
# How long an unreachable index is believed unreachable: a machine with no
# network pays the connect timeout once, not once per process (a Roast run
# starts 1,425 of them).
my constant $OFFLINE-TTL = 600;
# A name absent from a cache older than this refreshes it once: a module
# published today is in the live index and not yet in yesterday's copy.
my constant $MISS-REFRESH-AGE = 3600;

sub file-age(IO::Path $f) { now.to-posix[0] - $f.modified.to-posix[0] }

# The index for --auto: load-index's cache and source, with short timeouts, the
# offline stamp, and no exception when the network is gone. Nil means there is
# no index to ask.
my $AUTO-FETCHED = False;
sub auto-index(Bool :$refresh) {
    my $override = %*ENV<RAKUPP_INSTALL_INDEX> // '';
    if $override ne '' && !$override.starts-with('http') {
        return Nil unless $override.IO.f;
        return json-decode($override.IO.slurp);
    }
    my $url   = $override ne '' ?? $override !! $INDEX-URL;
    my $cache = cache-dir.add('index.json');
    my $stamp = cache-dir.add('offline');
    my $cached = $cache.e ?? -> { json-decode($cache.slurp) } !! -> { Nil };
    return $cached() if !$refresh && $cache.e && file-age($cache) < $CACHE-TTL;
    if $stamp.e && file-age($stamp) < $OFFLINE-TTL {
        trace("index: offline since {$stamp.modified.DateTime} — not fetching");
        return $cached();
    }
    trace("index: fetching $url (auto)");
    my $p = run 'curl', '-sSL', '--fail', '--connect-timeout', '5', '--max-time', '60',
                $url, :out, :err;
    my $text = $p.out.slurp(:close);
    $p.err.slurp(:close);
    my $idx = $p.exitcode == 0 ?? (try json-decode($text)) !! Nil;
    if $idx.defined {
        $cache.spurt($text);
        try $stamp.unlink;
        $AUTO-FETCHED = True;
        return $idx;
    }
    trace("index: $url unreachable (auto) — offline for {$OFFLINE-TTL}s");
    try $stamp.spurt(~now);
    $cached()
}

# How many distributions depend on each module name. Each dist NAME votes
# once, however many versions of it the index lists.
sub dependents(@index --> Hash) {
    my %voters;
    for @index -> %e {
        my $who = %e<name> // next;
        for <depends build-depends test-depends> -> $field {
            for dep-identities(%e{$field}) -> $id {
                %voters{parse-identity($id)<name>}{$who} = True;
            }
        }
    }
    %voters.map({ .key => .value.elems }).Hash
}

# Edit distance, giving up once it exceeds $max: the answer is then $max + 1.
# With :swaps, two neighbouring letters exchanged count as ONE edit, which is
# what a slip of the fingers is (`Fsat` for `Fast`). The typo guard counts
# without it, as it always has; `did you mean` counts with it.
sub edit-distance(Str $a, Str $b, Int $max, Bool :$swaps --> Int) {
    return $max + 1 if abs($a.chars - $b.chars) > $max;
    my @p = 0 .. $b.chars;
    my @pp;                       # the row before @p, which a swap reaches back to
    my $before = 0;               # …and its smallest entry
    for 1 .. $a.chars -> $i {
        my @c = $i;
        my $best = $i;
        my $ca = $a.substr($i - 1, 1);
        for 1 .. $b.chars -> $j {
            my $cb = $b.substr($j - 1, 1);
            my $d = min(@p[$j] + 1, @c[$j - 1] + 1, @p[$j - 1] + ($ca eq $cb ?? 0 !! 1));
            $d = min($d, @pp[$j - 2] + 1)
                if $swaps && $i > 1 && $j > 1 && $ca eq $b.substr($j - 2, 1) && $a.substr($i - 2, 1) eq $cb;
            @c[$j] = $d;
            $best = $d if $d < $best;
        }
        # a later row is built from this one — and, by a swap, from the one
        # before — so both must be past $max before the answer is known
        return $max + 1 if $best > $max && (!$swaps || $before > $max);
        $before = $best;
        @pp = @p;
        @p = @c;
    }
    @p[*-1]
}

sub near(Str $a, Str $b, Int $max --> Bool) {
    edit-distance($a, $b, $max) <= $max
}

# ---- did you mean ------------------------------------------------------------
# A name nothing answers is, more often than not, a name somebody mistyped. Every
# command that reports one — install, test, reinstall, deps and info against the
# ecosystem index, uninstall and `deps --reverse` against the store — names the
# nearest ones it does know. It only ever SAYS so: nothing is installed, removed
# or drawn under a name that was not typed.
#
# How a name is compared: case set aside, and the spelling of its separators,
# so that `json-fast`, `JSON:Fast` and `Json::Fast` are all JSON::Fast.
sub loose-name(Str $n --> Str) {
    $n.lc.subst(/<[-_:]>+/, ':', :g)
}

# Every name a list of entries answers to — index entries or store records,
# which agree on `name` and `provides`.
sub entry-names(@entries --> List) {
    my %n;
    for @entries -> %e {
        %n{%e<name>} = True if %e<name>;
        %n{$_} = True for (%e<provides> // {}).keys;
    }
    %n.keys.grep({ .chars >= 2 && !builtin-module($_) }).List
}

# The names in @pool nearest to $name, best first, three at most; none at all
# when $name is itself in the pool, because then it was not mistyped.
#
#   - 0: the same name but for case or separators (HTTP::Useragent, json-fast);
#   - 1: one slip — a letter wrong, missing, extra, or two swapped (JSON::Fsat,
#        LLM::Function for LLM::Functions) — or the END of a longer name, its
#        namespace left off (UserAgent for HTTP::UserAgent);
#   - 2: two slips, for a name of five characters or more.
#
# Only the nearest distance found is offered: beside JSON::Fast at 0, JSON::Mask
# at 2 is noise. Among equals $weight (a name's dependents, when the caller has
# them) decides, then the shorter name.
sub nearest-names(Str $name, @pool, $weight = Nil --> List) {
    my $k = loose-name($name);
    return () if $k.chars < 2;
    my $max = $k.chars < 5 ?? 1 !! 2;
    my %score;
    for @pool -> $n {
        return () if $n eq $name;
        my $nk = loose-name($n);
        my $d = $nk.ends-with(':' ~ $k) ?? 1 !! edit-distance($k, $nk, $max, :swaps);
        %score{$n} = $d if $d <= $max;
    }
    return () unless %score;
    my $least = %score.values.min;
    my @best = %score.grep(*.value == $least).map(*.key);
    return @best.List if @best == 1;
    my %w;
    %w{$_} = $weight.defined ?? $weight($_) !! 0 for @best;
    @best.sort(-> $a, $b { %w{$b} <=> %w{$a} || $a.chars <=> $b.chars || $a cmp $b }).head(3).List
}

# …as the sentence a message ends with, or '' when nothing is near.
sub did-you-mean(Str $name, @pool, $weight = Nil --> Str) {
    my @n = nearest-names($name, @pool, $weight);
    return '' unless @n;
    'did you mean ' ~ (@n == 1 ?? @n[0] !! @n[0 ..^ @n.end].join(', ') ~ ' or ' ~ @n.tail) ~ '?'
}

# Against the ecosystem index, where how many distributions depend on a name
# says which of two equally near ones was more likely meant. Counted only if
# there is a tie to break.
sub did-you-mean-index(@index, Str $name --> Str) {
    my $dependents;
    did-you-mean($name, entry-names(@index), -> $n { ($dependents //= dependents(@index)){$n} // 0 })
}

# The typo guard: a module name a far more depended-on one is a typo away
# from. Fetching runs code the user did not write, so `use JSON::Mask` meant
# as JSON::Fast must not install whatever is published under that name.
#
#   - names compare lowercased; a distance of 1 for a name under 8
#     characters, 2 otherwise;
#   - a neighbour that the asked name's own distribution also provides is no
#     hazard: either spelling installs the same thing (LLM::Function is a
#     module of LLM::Functions);
#   - a case-only difference is the strongest signal: the neighbour needs 3
#     dependents and 3 times the asked name's own;
#   - any other needs 5 and 10 times, and the asked name is credited with its
#     providing distribution's standing too (Cro::TCP, a module of the
#     well-used Cro::Core, is not a typo of Cro::HTTP);
#   - core names and empty ones (malformed `depends` entries) are never
#     neighbours; an explicit :auth or :ver on the `use` is intent and passes.
#
# On the zef index of 2026-10-14 this refuses 4 of 9,698 module names
# (DEPS-PLAN.md lists them). Returns the neighbour, or ''.
sub typo-neighbour(@index, %want --> Str) {
    return '' if %want<auth> ne '' || %want<ver> ne '';
    my %dep = dependents(@index);
    my %provider;   # module or dist name -> the dist names that provide it
    for @index -> %e {
        my $d = %e<name> // next;
        %provider{$d}{$d} = True;
        %provider{$_}{$d} = True for (%e<provides> // {}).keys;
    }
    my $name   = %want<name>;
    my $own    = %dep{$name} // 0;
    my $credit = max($own, |(%provider{$name} // {}).keys.map({ %dep{$_} // 0 }));
    my $lc     = $name.lc;
    my $max    = $name.chars < 8 ?? 1 !! 2;
    my @near = %dep.grep(-> $p {
        my $n = $p.key;
        $n ne $name && $n.chars >= 2 && !builtin-module($n)
            && !((%provider{$name} // {}).keys (&) (%provider{$n} // {}).keys)
            && do {
                my $case = $n.lc eq $lc;
                my ($floor, $ratio, $mine) = $case ?? (3, 3, $own) !! (5, 10, $credit);
                $p.value >= $floor && $p.value >= $ratio * max(1, $mine)
                    && ($case || near($lc, $n.lc, $max))
            }
    });
    @near ?? @near.max(*.value).key !! ''
}

# A script's pin record (DEPS-PLAN D3): the versions its fetches chose, so the
# next run loads those even after a newer one is installed for something else.
# Keyed by the SHA-1 of the script's resolved path — the engine computes the
# same key with realpath() — so an edit keeps the pins and a move starts over.
# Every module a fetched distribution provides is pinned to it; a name pinned
# before keeps its pin unless this run installed it again.
sub pin-record-path(Str $program --> IO::Path) {
    my $d = cache-dir.add('scripts');
    $d.mkdir unless $d.d;
    $d.add(sha1-str($program.IO.resolve.Str) ~ '.json')
}
sub write-pins(Str $program, @dists) {
    my $f = pin-record-path($program);
    my %rec = $f.e ?? ((try json-decode($f.slurp)) // {}) !! {};
    my %pins = %rec<pins> // {};
    for @dists -> %e {
        my %pin = ver => ~(%e<version> // ''), auth => ~(%e<auth> // '');
        %pins{$_} = %pin for (%e<name>, |(%e<provides> // {}).keys).unique;
    }
    $f.spurt: json-encode({ program => $program.IO.resolve.Str, pins => %pins });
    trace("pins: {%pins.elems} names for $program in $f");
}

sub auto-install(@missed, Str $for, Str $to --> Int) {
    my $idx = auto-index();
    my @index = $idx.defined ?? $idx.list !! ();
    unless @index {
        note "could not reach the ecosystem index";
        return $AUTO-OFFLINE;
    }
    trace("auto: {@missed.join(' ')} for $for");
    my $cache = cache-dir.add('index.json');
    my $status = 0;
    my @wants;
    for @missed -> $id {
        my %w = parse-identity($id);
        if !candidates(@index, %w) && !$AUTO-FETCHED && $cache.e
           && file-age($cache) >= $MISS-REFRESH-AGE
           && !(cache-dir.add('offline').e && file-age(cache-dir.add('offline')) < $OFFLINE-TTL) {
            with auto-index(:refresh) -> $fresh { @index = $fresh.list }
        }
        if !candidates(@index, %w) {
            trace("auto: $id is not in the index");
            note "(not in the ecosystem index either)";
            with did-you-mean-index(@index, %w<name>) -> $guess {
                note $guess if $guess ne '';
            }
            $status ||= $AUTO-NOT-FOUND;
            next;
        }
        my $n = typo-neighbour(@index, %w);
        if $n {
            my $auth = candidates(@index, %w)[0]<auth> // '…';
            trace("auto: $id refused — a typo away from $n");
            note "did you mean $n? (to install %w<name> itself, pin it: use %w<name>:auth<$auth>)";
            $status ||= $AUTO-GUARD;
            next;
        }
        @wants.push: $id;
    }
    # The rest of the program comes along in the same run, so its first miss
    # is its last: each `use` it makes that the store cannot answer and the
    # index can, without a guard objection. A refusal there is silent — the
    # engine asks about that name again if the program really reaches it.
    if program-url($for) || $for ne '-e' && $for ne '-' && $for.IO.f {
        my @installed = installed-entries($to);
        for (try program-wants($for)) // () -> $id {
            my %w = parse-identity($id);
            next if @wants.first(* eq $id) || @missed.first(* eq $id);
            next if candidates(@installed, %w);
            next unless candidates(@index, %w);
            next if typo-neighbour(@index, %w);
            @wants.push: $id;
        }
    }
    return $status unless @wants;
    my %notes;
    my @plan = resolve(@index, @wants, %notes, :prefix($to));
    my %planned;
    %planned{identity-key(.<name>, .<version>, .<auth>, .<api>)} = True for @plan;
    my %state = store-state($to, %planned);
    my %have   = %state<have>;
    my %broken = %state<broken>;
    my $program = $for ne '-e' && $for ne '-' && $for.IO.f;
    my @pinned;
    LEAVE { write-pins($for, @pinned) if $program && @pinned }
    prefetch-archives(@plan.grep({ !shadowed-by-rakulib($_) &&
                                   !%have{identity-key(.<name>, .<version>, .<auth>, .<api>)} }));
    for @plan -> %e {
        next if shadowed-by-rakulib(%e);
        if %have{identity-key(%e<name>, %e<version>, %e<auth>, %e<api>)} {
            @pinned.push: %e;
            next;
        }
        my $done = try install-one(%e, $to, :no-test, :%have, :%broken);
        my $id = %e<dist> // "{%e<name>}:ver<{%e<version> // ''}>:auth<{%e<auth> // ''}>";
        if $done {
            say "installed $id for $for";
            trace("auto: installed $id");
            @pinned.push: %e;
        }
        elsif !$!.Str.contains('already installed') {
            note "$id: {$!.Str.lines[0]}";
            trace("auto: FAILED $id — {$!.Str}");
            return 1;
        }
    }
    0
}

# Raku's default MAIN parsing stops reading options at the first positional, so
# `rakupp install Config --no-test` put `--no-test` in @modules and installed
# with the test gate still on — silently, and the failure message that suggests
# the option is printed AFTER the name it follows. Every option this command
# takes reads naturally on either side of the dist name; let both spellings work.
my %*SUB-MAIN-OPTS = :named-anywhere;

# The usage text says `rakupp`; what stands in its second column stays there under a shorter name.
sub engine-usage(Str $text --> Str) {
    my $less = 'rakupp'.chars - $ENGINE.chars;
    $text.lines.map(-> $l {
        my $n = $l.subst('rakupp ', "$ENGINE ", :g);
        $n ne $l && $l.substr(34) ~~ /^ ' ' \S /
            ?? $n.substr(0, 35 - $less) ~ ' ' x $less ~ $n.substr(35 - $less) !! $n
    }).join("\n")
}

sub MAIN(
    *@modules,                 #= modules or dists to install (Foo, Foo:ver<1.2+>)
    Bool :$dry-run,            #= resolve and print the plan; write nothing
    Bool :$list,               #= list what is installed in the target store (identity, installer, files, bin; -q: identities only)
    Bool :$check,              #= check the store's integrity; fix nothing
    Bool :$gc,                 #= remove blobs nothing references (--dry-run lists them)
    Bool :$uninstall,          #= remove distributions (rakupp uninstall Foo)
    Bool :$reinstall,          #= uninstall then install fresh (rakupp reinstall Foo)
    Bool :$info,               #= describe distributions (rakupp info Foo): the store's, else the index's
    Bool :$deps,               #= draw the dependency tree (rakupp deps Foo)
    Bool :$runtime,            #= (with deps) only what loading the module needs: no build or test dependencies
    Bool :$reverse,            #= (with deps) the installed distributions that depend on it
    Bool :$dot,                #= (with deps) print the graph for Graphviz
    Bool :$no-test,            #= skip the per-distribution test suites
    Bool :$no-deps is copy,    #= install only what is named, none of its dependencies
    Bool :$test-only,          #= build + run the named dists' suites; install only their deps (rakupp test)
    Bool :$force,              #= reinstall / uninstall despite refusals
    Bool :$refresh,            #= refetch the ecosystem index (else cached 24h)
    Bool :q(:$quiet),          #= only warnings and failures; nothing on success
    Bool :v(:$verbose),        #= show each test file's output as it runs
    Bool :r(:$recursive),      #= a directory's module files at every depth, not only its own
    Str  :$to is copy = 'home',  #= the store to write: home (~/.raku), site (every user's) or a PATH
    Bool :$auto,               #= (the engine's) install what a `use` could not find
    Str  :$for = '-e',         #= (with --auto) the program that asked
) {
    my $site = $to eq 'site';
    $to = store-prefix($to);
    # --auto is there to make a program run, and a module without what it
    # depends on would not. Only the option clashes: RAKUPP_INSTALL_NO_DEPS set
    # for a whole build leaves --auto as it is (RAKUPP_DEPS=0 turns that off).
    if $auto && $no-deps {
        note "{$ENGINE} install: --auto and --no-deps pull in opposite directions — pick one";
        exit 2;
    }
    if $auto {
        $QUIET = True;
        CATCH { default { trace("FATAL (auto): " ~ .Str); note .Str.lines[0]; exit 1 } }
        trace-start();
        exit auto-install(@modules, $for, $to);
    }
    if $quiet && $verbose {
        note "{$ENGINE}: -q and -v pull in opposite directions — pick one";
        exit 2;
    }
    $QUIET = ?$quiet;
    $VERBOSE = ?$verbose;
    $RECURSIVE = ?$recursive;
    # the one-symlink PATH shim the test/build children see, if one was made
    LEAVE { remove-tree($TEST-SHIM) if $TEST-SHIM }
    # `rakupp uninstall --list` is a mode mix, not a synonym for install
    # --list — refuse it rather than silently answering as a different command
    if ($uninstall || $reinstall || $test-only) && ($list || $check || $gc) {
        note "{$ENGINE} {$uninstall ?? 'uninstall' !! $reinstall ?? 'reinstall' !! 'test'} "
           ~ "--{$list ?? 'list' !! $check ?? 'check' !! 'gc'}: --list/--check/--gc belong to "
           ~ "`{$ENGINE} install` — pick one";
        exit 2;
    }
    if $info && ($uninstall || $reinstall || $test-only || $list || $check || $gc) {
        note "{$ENGINE} info only reads the store — it takes no --list/--check/--gc "
           ~ "and no uninstall/reinstall/test";
        exit 2;
    }
    if $deps && ($uninstall || $reinstall || $test-only || $list || $check || $gc || $info) {
        note "{$ENGINE} deps only reads — it takes no --list/--check/--gc "
           ~ "and no uninstall/reinstall/test/info";
        exit 2;
    }
    if !$deps && ($runtime || $reverse || $dot) {
        note "--{$runtime ?? 'runtime' !! $reverse ?? 'reverse' !! 'dot'} belongs to `{$ENGINE} deps`";
        exit 2;
    }
    if 1 < ($list, $check, $gc).grep(?*).elems {
        note "{$ENGINE} install: --list, --check and --gc each answer on their own — pick one";
        exit 2;
    }
    if $test-only && !@modules {
        note "usage: {$ENGINE} test Module ...";
        exit 2;
    }
    # Anything actionable from here on leaves its account in the trace log,
    # and a fatal ANYWHERE below (a dead mirror, a store that will not lock,
    # a JSON the codec refuses) still lands there and points the reporter at
    # the file. `exit` is not an exception, so the usage and store-check
    # verdicts above and below keep their codes.
    CATCH {
        default {
            trace("FATAL: " ~ .Str);
            note .Str;
            trace-pointer();
            exit 1;
        }
    }
    trace-start();
    trace("store: $to");
    if $list {
        list-installed($to);
        return;
    }
    if $info {
        unless @modules {
            note "usage: {$ENGINE} info Module ...";
            exit 2;
        }
        exit info-installed(@modules.map(-> $a {
            is-path-arg($a) && !program-arg($a) ?? ((try local-dist-entry($a))<name> // $a) !! $a
        }).List, $to);
    }
    if $deps {
        unless @modules {
            note "usage: {$ENGINE} deps [--runtime] [--reverse] [--dot] Module|Path ...";
            exit 2;
        }
        with @modules.first({ url-arg($_) }) -> $u {
            note "{$ENGINE} deps: $u";
            note "  a URL would have to be downloaded to be read. Give a name or a path:";
            note "  {$ENGINE} deps Foo::Bar";
            exit 2;
        }
        with ($reverse ?? @modules.first({ is-path-arg($_) && program-arg($_) }) !! Nil) -> $p {
            note "{$ENGINE} deps --reverse: $p is a program, and nothing depends on a program";
            exit 2;
        }
        exit do-deps(@modules, $to, :runtime(?$runtime), :reverse(?$reverse), :dot(?$dot));
    }
    if $check {
        exit store-check($to);
    }
    my $no-deps-by-env = !$no-deps.defined && no-deps-env();
    $no-deps //= $no-deps-by-env;
    # A program installs as the modules it uses, so without them there is
    # nothing left to do. Said before anything is fetched or removed.
    if $no-deps && !$uninstall && !$gc {
        with @modules.first({ program-url($_) || (is-path-arg($_) && program-arg($_)) }) -> $p {
            my $cmd = $test-only ?? 'test' !! $reinstall ?? 'reinstall' !! 'install';
            note "{$ENGINE} $cmd --no-deps: $p is a program, and installing a program means";
            note "  installing the modules it uses, which --no-deps leaves out. Nothing was done.";
            note "  RAKUPP_INSTALL_NO_DEPS is set; --/no-deps overrides it for one run" if $no-deps-by-env;
            note "  {$ENGINE} deps $p   lists what it uses" unless program-url($p);
            exit 2;
        }
    }
    ensure-writable($to, :$site) if !$dry-run && ($gc || $uninstall || $reinstall || @modules);
    if $gc {
        # the lock, because this REMOVES files another process may be about to
        # reference; --dry-run still takes it, so what it lists is what a real
        # run would have found
        exit with-repo-lock($to, { store-gc($to, :dry($dry-run)) });
    }
    # `rakupp uninstall .` / `reinstall .` — the store knows dists by NAME,
    # so a path argument stands for whatever its directory's META6 names —
    # or, for a directory or module file without one, the dist an install of
    # it would write
    if $uninstall {
        with @modules.first({ url-arg($_) }) -> $u {
            note "{$ENGINE} uninstall: $u";
            note "  the store knows distributions by NAME, and finding the name behind";
            note "  a URL would mean downloading it. Give the name:  {$ENGINE} uninstall Foo::Bar";
            note "  (`{$ENGINE} install --list` prints what is installed)";
            exit 2;
        }
    }
    my @removal-names = @modules.map(-> $a {
        is-path-arg($a) && !program-arg($a)
            ?? ((try local-dist-entry($a))<name> // $a)
            !! $a
    });
    if $uninstall {
        unless @modules {
            note "usage: {$ENGINE} uninstall [--dry-run] [--force] Module ...";
            exit 2;
        }
        exit do-uninstall(@removal-names, $to, :force($force // False), :dry($dry-run // False));
    }
    if $reinstall {
        unless @modules {
            note "usage: {$ENGINE} reinstall [--no-test] [--force] Module ...";
            exit 2;
        }
        # the uninstall half; the normal install flow below is the other half
        # with --dry-run the removal is only reported, and the install flow
        # below stops at its plan, so a dry reinstall writes nothing either
        my $rc = do-uninstall(@removal-names, $to, :force($force // False), :for-reinstall,
                              :dry($dry-run // False));
        exit $rc if $rc != 0;
    }
    if $refresh && !@modules {
        # bare --refresh is a complete command: refetch the index, report,
        # stop. The REA cache refreshes only if it exists — nobody pays for
        # the 18 MB archive index before their first REA-resolved install.
        my @index = load-index(True).list;
        inform("index refreshed: {@index.elems} distributions");
        if cache-dir.add('rea-meta.json').e {
            $REA-REFRESH = True;
            my @rea = rea-index();
            inform("REA archive index refreshed: {@rea.elems} archived releases");
        }
        return;
    }
    unless @modules {
        note engine-usage q:to/END/.trim;
            usage: rakupp install [options] Module|Path|URL ...
                   rakupp install .            this directory's dist
                   rakupp install my-dist      a Path: a directory holding a META6.json, however
                                               spelled — my-dist, ./x, ~/x, /x, dists/x, C:\x, \\\\host\x
                   rakupp install [-r] lib/Foo a directory of module files with no META6.json:
                                               the modules in it (-r: and in every directory
                                               below it). Inside a dist's lib/, that dist, with
                                               any module its META6.json does not list added
                   rakupp install Foo.rakumod  one module file, the same way
                   rakupp install app.raku     what a program uses: its modules, not the program
                   rakupp install https://…/app.raku  …a program at a URL, the same way
                   rakupp install https://github.com/OWNER/REPO[/tree/REF[/SUBDIR]]
                   rakupp install https://host/Foo-1.0.tar.gz
                   rakupp install --list | --check | --gc | --refresh
                   rakupp info Module|Path ... one dist: META6 fields, dependencies, files
                   rakupp deps [--runtime] [--reverse] [--dot] Module|Path ...
                                               the dependency tree, or what depends on it
                   rakupp test Module|Path ... run the dists' own suites; installs only their deps
                   rakupp uninstall [--dry-run] [--force] Module|Path ...
                   rakupp reinstall [--dry-run] [--no-test] [--force] Module|Path ...
            options:
              --dry-run        resolve and print the plan; write nothing
              --list           what is installed in the target store: identity,
                               installer, module files, bin wrappers (-q: identities only)
              --check          store integrity report (exit 1 on damage); fixes nothing
              --gc             remove the blobs --check counts as unreferenced;
                               with --dry-run, list them and remove nothing
              --no-test        skip the per-distribution test suites
              --no-deps        install only what is named, none of its dependencies:
                               for a deb or rpm build, whose package manager brings
                               them (also RAKUPP_INSTALL_NO_DEPS=1)
              --force          reinstall / uninstall despite refusals
              --refresh        refetch the ecosystem index(es) (else cached 24h);
                               alone: refresh and stop
              --to=PATH        the store prefix to use (default: ~/.raku)
              --to=site        the store every user of this rakupp shares
                               (sudo rakupp install --to=site Foo)
              -r, --recursive  a directory's module files at every depth, not only its own
              -q, --quiet      only warnings and failures; nothing on success
                               (with any command, before or after it)
              -v, --verbose    show each test file's output as it runs
            END
        exit 2;
    }

    $REA-REFRESH = $refresh // False;
    # is-path-arg(): an argument that spells a path, or bare-names a directory
    # with a META6.json or module files in it, or a source file, is something
    # on disk to install from; everything else resolves in the ecosystem.
    # A path dist contributes its DEPENDENCIES to the resolver — they install
    # first, like any plan's — while the dist itself installs from its
    # directory, never from the index's copy of the same name. A program
    # contributes ONLY its dependencies.
    #
    # A URL is fetched and unpacked into a directory FIRST, and is a local dist
    # from there on: same dependency handling, same build hook, same test gate,
    # same store write. Nothing downstream knows the difference. A URL to a
    # program is a program: its text is fetched and only its `use`s install.
    my @path-args = @modules.grep({ is-path-arg($_) });
    my @programs = |@path-args.grep({ program-arg($_) }), |@modules.grep({ program-url($_) });
    my @local-entries = @path-args.grep({ !program-arg($_) }).map({ local-dist-entry($_) });
    @local-entries.append(@modules.grep({ url-arg($_) && !program-url($_) }).map({ url-dist-entry($_) }));
    my @names = @modules.grep({ !is-path-arg($_) && !url-arg($_) });
    my %notes;
    my @wants = @names;
    # What a SCAN found — a program's imports, or what module files with no
    # META6.json `use` — rather than what anybody declared. Nothing states a
    # version for those, so whatever is installed already answers them.
    my @scanned;
    my @program-wants;
    my %used-by;   # module name -> the programs that `use` it
    for @programs -> $p {
        my @w = program-wants($p);
        %used-by{parse-identity($_)<name>}.push($p) for @w;
        progress(@w ?? "$p: a program — installing the {+@w} module{@w == 1 ?? '' !! 's'} it uses, not the program"
                    !! "$p: a program that uses no module outside the core");
        trace("program $p: uses {@w ?? @w.join(' ') !! 'nothing outside the core'}");
        @program-wants.append(@w);
    }
    @wants.append(@program-wants);
    @scanned.append(@program-wants);
    for @local-entries -> %e {
        trace("local: {%e<dist>} from {%e<local-root>}");
        for @(%e<scan-notes> // []) -> $n {
            $n.starts-with('warning:') ?? note($n) !! progress($n);
            trace("scan: $n");
        }
        next if $no-deps;
        @scanned.append(@(%e<scanned-wants> // []));
        for <depends build-depends test-depends> -> $field {
            @wants.append(dep-identities(%e{$field}));
            %notes{$_} = 'an alternation this installer does not choose between'
                for dep-unresolved(%e{$field});
        }
    }
    # A module a local entry provides installs from its directory — not from
    # the index's copy of it, and not as "not in the ecosystem index" when only
    # the checkout has it.
    my %local-provides;
    for @local-entries -> %e {
        %local-provides{%e<name>} = True;
        %local-provides{$_} = True for (%e<provides> // {}).keys;
    }
    my %scanned-set = @scanned.map({ $_ => True });
    my @installed = @scanned && !$force ?? installed-entries($to) !! ();
    my $satisfied = 0;
    @wants = @wants.grep(-> $id {
        my %w = parse-identity(~$id);
        if %local-provides{%w<name>} {
            trace("want $id: provided by a directory on this command line");
            False
        }
        elsif %scanned-set{$id} && @installed && candidates(@installed, %w) {
            trace("want $id: found by a scan, and installed already");
            $satisfied++;
            False
        }
        else {
            True
        }
    });
    progress("$satisfied of the modules found by reading the source "
           ~ "{$satisfied == 1 ?? 'is' !! 'are'} installed already") if $satisfied;
    # a pure-path install with no ecosystem wants needs no index at all —
    # `rakupp install .` on a dependency-free dist works offline
    my @index = @wants ?? load-index($refresh // False).list !! ();
    if @wants {
        trace("index: {@index.elems} distributions");
        trace("resolve: {@wants.join(' ')}");
    }
    my %local-names;
    %local-names{.<name>} = True for @local-entries;
    my @plan = (@wants ?? resolve(@index, @wants, %notes, :prefix($to), :$no-deps) !! ())
        .grep(-> %e { !%local-names{%e<name>} });
    @plan.append(@local-entries);

    if !@plan && %notes {
        note "cannot resolve: {%notes.map({ "{.key} ({.value})" }).join('; ')}";
        # A bare name that is ALSO a directory here is a path the caller meant
        # as one, and the only reason it came this far is the missing
        # META6.json — is-path-arg() would have taken it otherwise. Say that,
        # rather than leaving "not in the ecosystem index" to describe a
        # checkout on their disk. (An identity is never a path, whatever the
        # directory beside it is called, so it earns no such note.)
        for %notes.keys.sort.grep({ !identity-arg($_) && (try .IO.d)
                                    && !(try .IO.add('META6.json').e) }) -> $d {
            my $below = module-files($d.IO, :all).elems;
            note "  $d is a directory here, but has no META6.json and no module files"
               ~ ($below ?? " directly in it — -r installs the $below below it"
                         !! " — nothing in it to install");
            trace("cannot resolve: $d is a META6-less directory ($below module files below it)");
        }
        trace("cannot resolve: {%notes.map({ "{.key} ({.value})" }).join('; ')}");
        trace-pointer();
        exit 1;
    }
    # only a program can get here with nothing to do: everything it uses is
    # in the core or in the store
    if !@plan && !%notes {
        inform("nothing to install");
        trace("plan: empty — nothing to install");
        return;
    }
    if $no-deps {
        trace('no-deps: ' ~ ($no-deps-by-env ?? 'RAKUPP_INSTALL_NO_DEPS' !! 'the command line'));
        for missing-deps(@plan, $to, :$no-test) {
            %notes{.key} = "{.value.join(', ')} needs it, and it is in no store {$ENGINE} searches (--no-deps)";
        }
    }
    trace("plan: {@plan.elems} — " ~ (@plan ?? @plan.map(-> %e { %e<dist> // %e<name> }).join(', ') !! '(empty)'));
    trace("skipped: {.key} — {.value}") for %notes.sort;

    # --force means "do it anyway", so it asks the store nothing. Under
    # `rakupp reinstall` this runs AFTER the removal above — the dists it
    # took out are gone from dist/ and install fresh.
    my (%have, %broken);
    unless $force {
        my %planned;
        %planned{identity-key(.<name>, .<version>, .<auth>, .<api>)} = True for @plan;
        my %state = store-state($to, %planned);
        %have   = %state<have>;
        %broken = %state<broken>;
        # In the store is not the same as installed, for a dist this run builds
        # from module files. Loose modules have no version to tell one copy
        # from the next, so the directory's always replaces the store's; a dist
        # whose provides a scan widened replaces a stored copy that lacks a
        # module it now provides — the copy installed before that module was
        # found, or the ecosystem's release, which never had it.
        for @plan.grep({ .<loose> || .<scanned> }) -> %e {
            my $key = identity-key(%e<name>, %e<version>, %e<auth>, %e<api>);
            next unless %have{$key};
            my @missing = %e<loose> ?? () !! (%e<provides> // {}).keys.grep({ !%state<mods>{$key}{$_} }).sort;
            next unless %e<loose> || @missing;
            %have{$key}:delete;
            %e<replace> = True;
            progress("{%e<dist>}: the store's copy does not provide {@missing.join(', ')} — replacing it")
                if @missing;
            trace("replace: {%e<dist>}" ~ (@missing ?? " — the store's copy lacks {@missing.join(', ')}" !! ' — loose modules'));
        }
    }

    # The plan is narration on a real run and THE product of --dry-run, so -q
    # drops it only on the former. What was skipped is neither: a dependency
    # this run will not provide is always said — here, and once more as the
    # run's last word (where -q leaves only that one).
    my $show-plan = $dry-run || !$QUIET;
    say "plan ({@plan.elems} distribution{@plan.elems == 1 ?? '' !! 's'}, dependencies first):"
        if $show-plan;
    for @plan -> %e {
        my $known = %have{identity-key(%e<name>, %e<version>, %e<auth>, %e<api>)};
        my $note = shadowed-by-rakulib(%e) ?? "   (provided by $ENGINE, not fetched)"
                !! $known ?? '   (already installed)'
                !! %e<replace> ?? '   (replaces the copy in the store)' !! '';
        say "  {%e<dist> // %e<name>}   {archive-url(%e)}$note"
            if $show-plan;
    }
    for %notes.sort -> $n {
        say "  skipped: {$n.key} — {$n.value}" if $show-plan;
    }

    if $dry-run {
        say "dry run: nothing written";
        return;
    }

    # under `rakupp test`, only the NAMED dists stay uninstalled — their
    # dependencies really install, or the suites would have nothing to import
    my %target;
    if $test-only {
        %target{parse-identity($_)<name>} = True for @names;
        %target{.<name>} = True for @local-entries;   # `rakupp test .` targets the dist the dir names
    }
    my @named = |@names.map({ parse-identity($_)<name> }), |@local-entries.map(*.<name>),
                |@program-wants.map({ parse-identity($_)<name> });
    my $test-only-deps = test-only-entries(@plan, @named);
    prefetch-archives(@plan.grep({ !shadowed-by-rakulib($_) &&
                                   !%have{identity-key(.<name>, .<version>, .<auth>, .<api>)} }));
    for @plan -> %e {
        my $is-target = $test-only
            && ?(%target{%e<name>} || (%e<provides> // {}).keys.first({ %target{$_} }));
        # A dist rakupp SHADOWS (rakulib/) is already provided, by a module written
        # for this engine. The ecosystem original reads MoarVM's own memory layout
        # to do its job — NativeHelpers::Blob finds a Blob's bytes by scanning
        # object headers — so it cannot run here (nor on JVM Rakudo), and its suite
        # cannot pass. Installing it would only put a broken copy behind the shadow.
        if !$is-target && shadowed-by-rakulib(%e) {
            inform("provided by {$ENGINE}: {%e<dist> // %e<name>} — using the bundled shadow");
            trace("shadowed by rakulib: {%e<dist> // %e<name>} — skipped");
            next;
        }
        # Already in the store? install-one would fetch it, build it, run its
        # suite and only THEN be refused by the engine — say so now instead.
        # (`rakupp test` still tests the dists it was NAMED, installed or not.)
        if !$is-target && %have{identity-key(%e<name>, %e<version>, %e<auth>, %e<api>)} {
            inform("already installed: {%e<dist> // %e<name>} (use --force to reinstall)");
            trace("already installed: {%e<dist> // %e<name>} — skipped");
            next;
        }
        my $done = try install-one(%e, $to, :$no-test, :$force, :test-only($is-target),
                                   :%have, :%broken);
        unless $done {
            if $!.Str.contains('already installed') {
                inform("already installed: {%e<dist> // %e<name>} (use --force to reinstall)");
                trace("already installed: {%e<dist> // %e<name>} — the engine refused");
                next;
            }
            # A dist nothing will IMPORT at runtime, whose own suite is what
            # failed: say so and carry on. If the suite that wanted it really
            # needed it, that suite now fails with "Could not find …", which
            # names the real problem instead of this one.
            if $test-only-deps{%e<name>} && $!.Str.contains('its own test suite fails') {
                note "{%e<name>}: its own test suite fails under {$ENGINE} — skipped "
                   ~ "(a test dependency; nothing depends on it at runtime)";
                trace("test-dependency skipped: {%e<dist> // %e<name>} — suite fails here");
                next;
            }
            trace("FAILED: {%e<dist> // %e<name>} — {$!.Str}");
            note $!.Str;
            note "reinstall: the previous installation was already removed — `{$ENGINE} install {%e<name>}` (or --no-test) to restore"
                if $reinstall;
            trace-pointer();
            exit 1;
        }
    }
    inform("done: {@plan.elems} distribution{@plan.elems == 1 ?? '' !! 's'} processed into $to");
    trace("done: {@plan.elems} distribution{@plan.elems == 1 ?? '' !! 's'} processed into $to");
    # The plan's `skipped:` lines scroll away under every fetch and suite run
    # that follows, and `done:` reads as all done. Real case: a program's one
    # unpublished module surfaced only as "Could not find" on its first run.
    if %notes {
        note "warning: {+%notes} module{%notes == 1 ?? ' was' !! 's were'} not installed:";
        for %notes.sort -> $n {
            my $who = %used-by{$n.key} ?? "{%used-by{$n.key}.join(', ')} uses it: " !! '';
            note "  {$n.key} — " ~ $who ~ $n.value;
        }
    }
}
