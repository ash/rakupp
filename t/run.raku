#!/usr/bin/env rakupp
# The rakupp example + showcase regression suite. Runs every example and
# showcase with the same rakupp binary that runs this file ($*EXECUTABLE) and
# checks output — byte-for-byte against a golden where the program is
# deterministic, or by asserting on structure where it is not. TAP output;
# exits non-zero on any failure.
#
#   build/rakupp t/run.raku
#
# After an *intentional* output change, refresh a golden:
#   build/rakupp examples/NAME.raku > t/expected/NAME.out
#
# (Kept as one self-contained file on purpose — but NOT for the reason this note
# used to give. It said rakupp's `is export` was "still flaky for many-sub
# modules"; that was measured on 2026-08-29 and is not true, and while it stood
# it was the reason six tools carried six copies of the same binary-picking code
# instead of sharing one (findings/TOOLS-3.23.md, O2). The real reason is
# narrower and still holds: this harness runs under the binary UNDER TEST, so
# loading its helpers through a module would make the test suite depend on the
# very module system it is testing — a broken `use` would look like 580 broken
# checks. Tools that merely measure rakupp have no such constraint and now share
# tools/lib/Gate.rakumod.)

my $ROOT  = $?FILE.IO.parent.parent;                 # repo root, CWD-independent
my $EXP   = $?FILE.IO.parent.add('expected');
my $count = 0;
my $fails = 0;
# Nothing this suite runs may fetch a module into the user's store
# (DEPS-PLAN): fetching needs --auto, which nothing here passes, but a
# RAKUPP_OPT in the developer's environment could carry it, and then a
# `#?requires Foo` probe would install Foo. t/deps/run.raku is where fetching
# is tested, against a fixture index.
%*ENV<RAKUPP_DEPS> = '0';

# ---- TAP helpers ------------------------------------------------------
sub ok(Mu $cond, Str $desc) {
    $count++;
    if $cond { say "ok $count - $desc" }
    else     { $fails++; say "not ok $count - $desc" }
}
sub is(Mu $got, Mu $want, Str $desc) {
    ok($got eq $want, $desc);
    diag("got '$got', expected '$want'") unless $got eq $want;
}
# Windows runs this suite too (the CI leg was POSIX-only until it wasn't), and
# a handful of checks below shell out in ways that have no portable spelling.
# Each one is named at its site rather than quietly dropped.
my $WIN = $*DISTRO.is-win;

sub skip(Str $desc) {   # counts as a pass, but SAYS it did not run
    $count++;
    say "ok $count - $desc # SKIP";
}
sub diag(Str $m) { note "# $m" }
sub section(Str $t) { note ""; note "# ── $t ──" }

# Run `rakupp <args>`, return (stdout, exitcode).
sub run-rakupp(*@args) {
    my $p = run($*EXECUTABLE, |@args, :out, :!err);
    ($p.out.slurp(:close), $p.exitcode)
}

# stdout of `rakupp @args` must equal the golden file, byte for byte.
sub golden(@args, Str $goldenfile, Str $desc, :$retries = 0) {
    unless $goldenfile.IO.e { ok(False, $desc); diag("missing golden: $goldenfile"); return }
    my $want = $goldenfile.IO.slurp;
    my ($out, $exit);
    # Timing-based demos (sleep-sort) can misorder under load; a retry or
    # two distinguishes scheduler jitter from a real regression.
    for 0..$retries {
        ($out, $exit) = run-rakupp(|@args);
        last if $exit == 0 && $out eq $want;
    }
    if $exit != 0 { ok(False, $desc); diag("non-zero exit: $exit"); return }
    if $out eq $want { ok(True, $desc) }
    else {
        ok(False, $desc);
        diag("differs from {$goldenfile.IO.basename}: got {$out.chars} chars, want {$want.chars}");
        for ^min($out.chars, $want.chars) -> $i {
            if $out.substr($i,1) ne $want.substr($i,1) {
                diag("first diff at char $i: got …{$out.substr(max(0,$i-8),18).subst("\n","⏎",:g)}…");
                last;
            }
        }
    }
}

sub contains-all(Str $hay, @needles, Str $desc) {
    my @missing = @needles.grep({ !$hay.contains($_) });
    ok(!@missing, $desc);
    diag("missing: {@missing.join(' | ')}") if @missing;
}

# ---- examples ---------------------------------------------------------
section('examples/ (golden output)');
my @deterministic = <
    anagrams brainfuck calculator cipher echo-server factorize fibonacci hanoi
    json mandel matrix nqueens parallel pascal primes quicksort quine rationals
    roman rpn sierpinski sleep-sort wordcount
>;
for @deterministic -> $name {
    golden([$ROOT.add("examples/$name.raku").Str], $EXP.add("$name.out").Str, "example: $name",
           :retries($name eq 'sleep-sort' ?? 4 !! 0));
}
{
    my ($out, $exit) = run-rakupp($ROOT.add('examples/life.raku').Str);   # random seed
    ok($exit == 0 && $out.chars > 100, "example: life runs and draws (smoke)");
}

# ---- lisp showcase ----------------------------------------------------
section('showcase/lisp (a Scheme on a Raku grammar)');
my $lisp = $ROOT.add('showcase/lisp/lisp.raku').Str;
for <fact closures> -> $n {
    golden([$lisp, $ROOT.add("showcase/lisp/examples/$n.scm").Str],
           $EXP.add("lisp/$n.out").Str, "lisp example: $n.scm");
}
golden([$lisp, $ROOT.add('t/fixtures/lisp-features.scm').Str],
       $EXP.add('lisp-features.out').Str, "lisp: feature fixture (lists, HOFs, quasiquote, bignums)");
{
    my ($fact, $) = run-rakupp($lisp, $ROOT.add('showcase/lisp/examples/fact.scm').Str);
    ok($fact.contains('100! = 933262154439441526816992388562667004907'),
       "lisp: (fact 100) is exact to all 158 digits");
}

# ---- forth showcase ---------------------------------------------------
section('showcase/forth (a stack machine)');
{
    my $forth = $ROOT.add('showcase/forth/forth.raku').Str;
    golden([$forth, $ROOT.add('showcase/forth/examples/demo.fth').Str],
           $EXP.add('forth-demo.out').Str, "forth: demo.fth → golden output");
}

# ---- js showcase ------------------------------------------------------
# The seven .js goldens were taken from `node`, the four .ts ones from the
# interpreter itself (tsc's runtime semantics, checked by hand). Byte-for-byte
# here is the thing that catches a silent AST-shape regression: js.raku reads
# every capture through mklist, and when a capture changes shape the failure is
# a wrong answer, not an error.
section('showcase/js (a JavaScript/TypeScript interpreter)');
{
    my $js = $ROOT.add('showcase/js/js.raku').Str;
    for <fizzbuzz fib closures quicksort wordcount gameoflife bits> -> $n {
        golden([$js, $ROOT.add("showcase/js/examples/$n.js").Str],
               $EXP.add("js/$n.js.out").Str, "js example: $n.js (golden: node)");
    }
    for <bank roman shapes calculator> -> $n {
        golden([$js, $ROOT.add("showcase/js/examples/$n.ts").Str],
               $EXP.add("js/$n.ts.out").Str, "js example: $n.ts (TypeScript erased)");
    }
}

# ---- perl showcase ----------------------------------------------------
section('showcase/perl (a Perl 5 interpreter)');
{
    my $perl = $ROOT.add('showcase/perl/perl.raku').Str;
    for <fizzbuzz histogram quicksort regex sieve wordfreq> -> $n {
        golden([$perl, $ROOT.add("showcase/perl/examples/$n.pl").Str],
               $EXP.add("perl/$n.pl.out").Str, "perl example: $n.pl (golden: perl)");
    }
}

# ---- python showcase --------------------------------------------------
section('showcase/python (a Python 3 interpreter)');
{
    my $py = $ROOT.add('showcase/python/python.raku').Str;
    for <fizzbuzz fib sieve wordcount classes> -> $n {
        golden([$py, $ROOT.add("showcase/python/examples/$n.py").Str],
               $EXP.add("python/$n.py.out").Str, "python example: $n.py (golden: python3)");
    }
}

# ---- markdown showcase ------------------------------------------------
section('showcase/markdown (grammar → HTML)');
my $md = $ROOT.add('showcase/markdown/md2html.raku').Str;
golden([$md, $ROOT.add('showcase/markdown/sample.md').Str],
       $EXP.add('markdown-sample.out').Str, "markdown: sample.md → golden HTML");
{
    my ($out, $) = run-rakupp($md, $ROOT.add('showcase/markdown/sample.md').Str);
    contains-all($out, [
        '<h1>Raku++ Markdown</h1>', '<strong>Markdown</strong>', '<em>Raku</em>',
        '<code>grammar</code>', '<a href="https://github.com/ash/rakupp">links</a>',
        '<ul>', '<ol>', '<blockquote>', '<pre><code>', '<hr>',
    ], "markdown: every block and inline construct is present");
}

# ---- json showcase ----------------------------------------------------
section('showcase/json (parse + serialize + query)');
{
    my $json   = $ROOT.add('showcase/json/json.raku').Str;
    my $sample = $ROOT.add('showcase/json/sample.json').Str;
    golden([$json, $sample], $EXP.add('json-sample.out').Str, "json: pretty-print → golden");
    my ($name, $) = run-rakupp($json, '--query=.users[1].name', $sample);
    ok($name.trim eq '"Grace"', "json: --query pulls a nested value (indexes correctly)");
    my ($compact, $) = run-rakupp($json, '--compact', $sample);
    ok($compact.contains('"version":"0.5.1"') && !$compact.contains("\n  "),
       "json: --compact minifies to one line");
}

# ---- raku showcase (a grammar of Raku, run by rakupp) ------------------
# The coverage counts are asserted as floors, not exact figures: they should
# only ever go up, and a drop means the grammar stopped describing something
# the compiler still accepts.
section('showcase/raku (Raku parsed by a Raku grammar)');
{
    my $gram = $ROOT.add('showcase/raku/raku-grammar.raku').Str;

    my ($self, $rc) = run-rakupp($gram, $gram);
    ok($rc == 0 && $self.contains('parsed'), "raku: the grammar parses itself");

    my ($ex, $) = run-rakupp($gram, "--check={$ROOT.add('examples')}");
    my $ex-ok = ($ex ~~ / (\d+) '/' (\d+) ' files parsed' /);
    ok($ex-ok && +$ex-ok[0] == +$ex-ok[1],
       "raku: every examples/ file parses ({$ex-ok ?? ~$ex-ok !! 'no count'})");

    my ($sh, $) = run-rakupp($gram, "--check={$ROOT.add('showcase')}");
    my $sh-ok = ($sh ~~ / (\d+) '/' (\d+) ' files parsed' /);
    ok($sh-ok && +$sh-ok[0] >= 25, "raku: at least 25 showcase/ files parse ({$sh-ok ?? ~$sh-ok !! 'no count'})");

    # the ladder is the point: `2 * 3` has to sit under `1 + 2 * 3`
    my $tmp = $ROOT.add('t/.raku-grammar-tree.raku');
    $tmp.spurt("my \$x = 1 + 2 * 3;\n");
    my ($tree, $) = run-rakupp($gram, '--tree', $tmp.Str);
    $tmp.unlink;
    ok($tree.contains('additive-expr') && $tree.contains('multiplicative-expr  2 * 3'),
       "raku: --tree nests multiplication under addition");
}

# ---- eclipse showcase --------------------------------------------------
# The goldens here are answers, not just output shapes: the dates, types and
# saros numbers below are NASA's, and reference/catalogue.tsv holds 64 more.
# A regression in Rat/Num arithmetic, sprintf or sorting shows up as a wrong
# eclipse rather than as a crash, which is exactly what a golden is for.
section('showcase/eclipse (eclipse prediction from periodic series)');
{
    my $ecl = $ROOT.add('showcase/eclipse/eclipse.raku').Str;

    for <2026 check explain phases> -> $n {
        my @args = $n eq '2026' ?? ($ecl, '2026')
                !! $n eq 'check' ?? ($ecl, '--check')
                !! $n eq 'explain' ?? ($ecl, '--explain=2026-08-12')
                !! ($ecl, '--phases=2026-08');
        golden(@args, $EXP.add("eclipse-$n.out").Str, "eclipse: --$n");
    }

    # a whole saros family, walked 223 lunations at a time from one member:
    # NASA's series 139 is 71 eclipses, 1501-05-17 to 2763-07-03
    my ($saros, $rc) = run-rakupp($ecl, '--saros=139');
    ok($rc == 0 && $saros.contains('71 solar eclipses, 1501-05-17 to 2763-07-03'),
       "eclipse: saros 139 matches the catalogue end to end");

    # the eclipse window: five New Moons in six are rejected on |sin F| > 0.36
    my ($seasons, $rc2) = run-rakupp($ecl, '--seasons', '2025', '2026');
    ok($rc2 == 0 && $seasons.lines.grep({ / ^ \d\d\d\d '-' / && (.contains('*') || .contains('#')) }) == 4,
       "eclipse: the 2025-2026 season strip marks exactly four solar eclipses");
}

# ---- fourier showcase --------------------------------------------------
# The engine carries its own proof obligations: every check in --check has an
# exact answer (the FFT must equal the DFT, Parseval must balance, the closed
# forms must equal their integrals, Gibbs must land on 2*Si(pi)/pi), so a
# numeric regression anywhere in Complex/Num/sqrt shows up as a failed
# identity rather than as changed output.
section('showcase/fourier (Fourier series and the FFT)');
{
    my $fou = $ROOT.add('showcase/fourier/fourier.raku').Str;

    for <check gibbs plot coef dft> -> $n {
        my @args = $n eq 'check' ?? ($fou, '--check')
                !! $n eq 'gibbs' ?? ($fou, '--gibbs')
                !! $n eq 'plot'  ?? ($fou, '-n=7')
                !! $n eq 'coef'  ?? ($fou, '--coefficients=square', '-n=9')
                !! ($fou, '--dft=1,0,-1,0');
        golden(@args, $EXP.add("fourier-$n.out").Str, "fourier: --$n");
    }

    # the fast transform really is faster, and really does agree
    my ($b, $rc) = run-rakupp($fou, '--bench=256');
    ok($rc == 0 && $b ~~ / 'they agree to' \s+ \d '.' \d+ 'e-1' \d /,
       "fourier: DFT and FFT agree to better than 1e-10 at n = 256");

    # a signal built from three tones is taken apart into exactly those three
    my ($sp, $rc2) = run-rakupp($fou, '--spectrum=3,7,11');
    ok($rc2 == 0 && $sp.lines.grep({ / ^ \s+ \d+ ' cycles' / }) == 3,
       "fourier: the spectrum of three tones has exactly three lines");
}

# ---- orbits showcase ---------------------------------------------------
# The goldens are answers from the almanacs, not just output shapes: the ten
# opposition dates in reference/known.tsv have to land on the day. A drift in
# trigonometry, iteration or Num formatting moves a planet rather than
# crashing, which is what these are for.
section('showcase/orbits (Kepler, the planets, and Hohmann transfers)');
{
    my $orb = $ROOT.add('showcase/orbits/orbits.raku').Str;

    for <check kepler transfer planet table map events> -> $n {
        my @args = $n eq 'check'    ?? ($orb, '--check')
                !! $n eq 'kepler'   ?? ($orb, '--kepler=0.6')
                !! $n eq 'transfer' ?? ($orb, '--transfer=Earth,Mars')
                !! $n eq 'planet'   ?? ($orb, '--planet=Mars', '2026-09-04')
                !! $n eq 'table'    ?? ($orb, '2026-09-04')
                !! $n eq 'map'      ?? ($orb, '--map', '2026-09-04')
                !! ($orb, '--events=Mars', '2020', '2035');
        golden(@args, $EXP.add("orbits-$n.out").Str, "orbits: --$n");
    }

    # the 42 checks in --check are the real assertion; make its count explicit
    # so a silently shrinking reference table cannot pass
    my ($c, $rc) = run-rakupp($orb, '--check');
    ok($rc == 0 && $c.contains('all 42 checks passed'),
       "orbits: all 42 catalogued and internal checks pass");

    # Kepler's equation must actually converge, at every eccentricity
    my ($k, $rc2) = run-rakupp($orb, '--kepler=0.95');
    ok($rc2 == 0 && $k.lines.grep({ / ^ \s* \d+ '°' \s+ \d+ \s / }) == 7,
       "orbits: Newton converges at e = 0.95 for every mean anomaly tried");
}

# ---- ledger showcase ---------------------------------------------------
# Money as FatRat: the goldens are sums to the cent, and the 24 balance
# assertions in household.journal were worked out in integer cents by a
# separate program (tools/household.raku). A drift in FatRat arithmetic,
# rounding, Date or grammar matching shows up as a wrong balance or a failed
# assertion, not as a crash.
section('showcase/ledger (plain-text accounting, exactly)');
{
    my $led = $ROOT.add('showcase/ledger/ledger.raku').Str;

    for <balance value register monthly budget print float check> -> $n {
        my @args = $n eq 'balance'  ?? ($led, 'balance', '--depth=2')
                !! $n eq 'value'    ?? ($led, 'balance', 'Assets', '--value')
                !! $n eq 'register' ?? ($led, 'register', 'Dining', '-p=2026-02')
                !! $n eq 'print'    ?? ($led, 'print', '@Osteria', '-p=2026-02')
                !! ($led, $n);
        golden(@args, $EXP.add("ledger-$n.out").Str, "ledger: $n");
    }

    # the self-checks are the real assertion; pin their count so that a
    # shrinking list cannot pass
    my ($c, $rc) = run-rakupp($led, '--check');
    ok($rc == 0 && $c.contains('all 20 checks passed'), "ledger: all 20 self-checks pass");

    # broken.journal's six mistakes are each reported, on their own lines
    my $p = run($*EXECUTABLE, $led, 'check', "-f={$ROOT.add('showcase/ledger/examples/broken.journal')}", :out, :err);
    $p.out.slurp(:close);
    my @lines = $p.err.slurp(:close).lines.map({ / 'broken.journal:' (\d+) ':' / ?? +$0 !! Empty });
    ok($p.exitcode == 1 && @lines eqv [10, 15, 20, 23, 26, 30],
       "ledger: check finds broken.journal's six mistakes on their lines (got @lines[])");

    # and it stays natively compilable, engine module and all
    ok(run($*EXECUTABLE, '--cpp', $led, :!out, :!err).exitcode == 0,
       'ledger: --exe would compile it natively');
}

# ---- server showcases (pastebin + chat) -------------------------------
# The servers are long-lived accept loops. rakupp's Proc::Async deadlocks when
# the same process then does blocking socket I/O, so we background them through
# the shell (proven to work), poll until they accept, drive them over real
# sockets, then pkill by script name.
# `command -v NAME`, portably. Returns the path or ''.
sub which(Str $name --> Str) {
    my $p = $WIN
        ?? (try run('where', $name, :out, :!err))
        !! (try run('/bin/sh', '-c', "command -v $name", :out, :!err));
    return '' without $p;
    # `where` prints every match, one per line; take the first.
    ($p.out.slurp(:close).lines[0] // '').trim
}

sub start-server(Str $script, Int $port) {
    shell("$*EXECUTABLE $script $port >/dev/null 2>&1 &");
    for ^40 {                                    # up to ~8 s to bind
        my $s = try IO::Socket::INET.new(:host('127.0.0.1'), :port($port));
        if $s { $s.close; return True }
        sleep 0.2;
    }
    False;
}
# `|| true` so a no-match pkill (or a server that already exited) can't fail the
# suite. NB pkill -f takes a REGEX and the full path contains `raku++` — an
# invalid pattern that matches nothing, so servers leaked and piled up across
# runs (a zombie on a colliding port answered INCR with a stale count). Kill by
# basename instead.
sub stop-server(Str $script) {
    return True if $WIN;          # nothing was started there
    my $b = $script.IO.basename;
    # The leading character goes in a character class so the pattern cannot
    # match the `sh -c` process running it: on Linux pkill -f reads that shell's
    # own command line and SIGTERMs it, so the suite died at the stop-server
    # call. macOS never matched the shell, so only the Linux leg ever failed.
    my $pat = '[' ~ $b.substr(0, 1) ~ ']' ~ $b.substr(1);
    # Bound and never sunk: a Proc checks its exit status when it is sunk, and
    # no enclosing `try` catches that — the throw lands at whoever sinks it.
    my $ignored = shell("pkill -f '$pat' 2>/dev/null || true");
    True;
}

sub recv-all($sock --> Str) {              # read until the peer closes
    my $r = '';
    loop { my $c = $sock.recv; last unless $c.defined && $c ne ''; $r ~= $c }
    $r;
}
sub http(Int $port, Str $req --> Str) {
    my $s = IO::Socket::INET.new(:host('127.0.0.1'), :port($port));
    $s.print($req);
    my $resp = recv-all($s);
    $s.close;
    $resp;
}

# The four server showcases below background a process through the shell and
# then kill it by name. Both halves are POSIX — `… &` and `pkill -f` — and the
# Windows equivalents (`start /b`, taskkill matched on a command line) are not
# something to write without a Windows box to watch them on: a server that
# fails to die poisons the next section's port or hangs the runner outright.
# Skipped there, out loud, so the gap is visible rather than assumed covered.
section('showcase/pastebin (HTTP on raw sockets)');
{
    my $script = $ROOT.add('showcase/pastebin/pastebin.raku').Str;
    my $port = 8391;
    if $WIN {
        skip('showcase/pastebin: server showcases are POSIX-only in this gate');
    }
    elsif start-server($script, $port) {
        my $home = http($port, "GET / HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($home.contains('200') && $home.contains('rakupp pastebin'), "pastebin: GET / serves the form");

        my $body = 'content=hello+from+the+test+suite';
        my $post = http($port, "POST /paste HTTP/1.0\r\nHost: x\r\nContent-Type: application/x-www-form-urlencoded\r\nContent-Length: {$body.chars}\r\n\r\n$body");
        my $loc = ($post ~~ /'Location: ' (\S+)/) ?? ~$0 !! '';
        ok($post.contains('303') && $loc.starts-with('/p/'), "pastebin: POST /paste redirects to a new paste");

        my $view = http($port, "GET $loc HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($view.contains('hello from the test suite'), "pastebin: the paste is retrievable at $loc");

        my $raw = http($port, "GET {$loc.subst('/p/','/raw/')} HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($raw.contains('text/plain') && $raw.contains('hello from the test suite'), "pastebin: /raw/<id> serves plain text");
    }
    else { ok(False, "pastebin: server did not start"); }
    stop-server($script);
}

section('showcase/chat (concurrent TCP)');
{
    my $script = $ROOT.add('showcase/chat/chat.raku').Str;
    my $port = 6691;
    if $WIN {
        skip('showcase/chat: server showcases are POSIX-only in this gate');
    }
    elsif start-server($script, $port) {
        # The two-client interaction runs in its own process (see the fixture).
        my ($out, $) = run-rakupp($ROOT.add('t/fixtures/chat-client.raku').Str, ~$port);
        ok($out.contains('CHAT-OK'), "chat: nick, join, broadcast, and /who across two clients");
        diag($out.trim) unless $out.contains('CHAT-OK');
    }
    else { ok(False, "chat: server did not start"); }
    stop-server($script);
}

section('showcase/kvstore (a key-value protocol)');
{
    my $script = $ROOT.add('showcase/kvstore/kvstore.raku').Str;
    my $port = 6300 + $*PID % 200; # per-run port: a leaked server from a
                                   # previous run can't poison this run's INCR
    if $WIN {
        skip('showcase/kvstore: server showcases are POSIX-only in this gate');
    }
    elsif start-server($script, $port) {
        # one connection, a sequence of commands, each reply read in turn.
        # NB replies are read per LINE through a buffer — two back-to-back
        # commands can coalesce into one recv, and a raw recv here would eat
        # the next command's reply (the INCR check flapped on exactly that).
        # The replies end in "\r\n", ONE character with no "\n" inside it
        # (#132), so the line end is found with a regex `\n`, which matches it.
        my $s = IO::Socket::INET.new(:host('127.0.0.1'), :port($port));
        $s.recv;                                   # greeting
        my $rbuf = '';
        sub cmd(Str $c --> Str) {
            $s.print("$c\r\n");
            until $rbuf ~~ /\n/ {
                my $r = $s.recv // '';
                last if $r eq '';
                $rbuf ~= $r;
            }
            if $rbuf ~~ /\n/ { my $line = $/.prematch; $rbuf = $/.postmatch; return $line.trim }
            my $line = $rbuf; $rbuf = ''; $line.trim
        }
        ok(cmd('SET name ada') eq 'OK',            "kvstore: SET replies OK");
        ok(cmd('GET name') eq 'ada',               "kvstore: GET returns the value");
        ok(cmd('SET g "hello world"') eq 'OK' && cmd('GET g') eq 'hello world',
                                                   "kvstore: quoted values keep their spaces");
        cmd('INCR hits');
        is(cmd('INCR hits'), '2',                  "kvstore: INCR counts up");
        ok(cmd('EXISTS name') eq '1' && cmd('EXISTS nope') eq '0',
                                                   "kvstore: EXISTS reports presence");
        ok(cmd('DEL name') eq '1' && cmd('GET name') eq '(nil)',
                                                   "kvstore: DEL removes the key");
        $s.print("QUIT\r\n"); $s.close;
    }
    else { ok(False, "kvstore: server did not start"); }
    stop-server($script);
}

section('showcase/rakus (a static HTTP file server)');
{
    my $script = $ROOT.add('showcase/rakus/rakus.raku').Str;
    my $port = 8493;
    if $WIN {
        skip('showcase/rakus: server showcases are POSIX-only in this gate');
    }
    elsif start-server($script, $port) {
        my $home = http($port, "GET / HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($home.contains('200') && $home.contains('rakus is serving'), "rakus: serves index.html at /");

        my $css = http($port, "GET /style.css HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($css.contains('200') && $css.contains('text/css'), "rakus: serves a file with the right Content-Type");

        my $list = http($port, "GET /files/ HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($list.contains('200') && $list.contains('Index of /files/') && $list.contains('data.json'),
                                                   "rakus: auto directory listing when there's no index");

        my $miss = http($port, "GET /nope HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($miss.contains('404'),                  "rakus: 404 for a missing path");

        my $redir = http($port, "GET /files HTTP/1.0\r\nHost: x\r\n\r\n");
        ok($redir.contains('301') && $redir.contains('Location: /files/'),
                                                   "rakus: redirects a dir without a trailing slash");
    }
    else { ok(False, "rakus: server did not start"); }
    stop-server($script);
}

# ---- once-broken regressions ------------------------------------------
# t/regression/ holds minimal repros of bugs a rakupp change INTRODUCED and
# a later commit fixed (each file's header says what broke and what fixed
# it). Auto-discovered: a case passes iff it exits 0 with `PASS` as its
# last stdout line. Add new cases as plain files; nothing to register.
section('t/regression (once broken, must stay fixed)');
for dir($ROOT.add('t/regression')).grep(*.Str.ends-with('.raku')).sort -> $f {
    # `#?requires Foo::Bar` — a case that needs a module which is not part of this
    # repo (the Cro dists, CBOR::Simple) declares it, and we probe for it and SKIP
    # when it is absent. Two cases used to lean on a missing `use` being silently
    # ignored instead, which meant they passed on every machine that did NOT have
    # the module — testing nothing, indistinguishably from testing everything. Now
    # that a failed load is fatal, a declared requirement is the honest way to say
    # "not applicable here".
    my $needs = $f.slurp.lines.grep(*.starts-with('#?requires ')).map(*.substr(11).trim);
    my $missing = $needs.first({
        my $probe = run($*EXECUTABLE, '-e', "use $_;", :out, :err);
        $probe.out.slurp(:close); $probe.err.slurp(:close);
        $probe.exitcode != 0;
    });
    with $missing {
        skip("regression: {$f.basename} (needs $missing)");
        next;
    }
    # capture stderr too: a failing case prints WHICH check failed on stderr via
    # `note`, and run-rakupp discards it — so a CI failure used to say only
    # "exit=0 last-line='FAIL'", which is not enough to act on. (Learned the hard
    # way from a macOS-only failure of the blocking-receive case.)
    my $p = run($*EXECUTABLE, $f.Str, :out, :err);
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    my $exit = $p.exitcode;
    # a case KILLED by a signal reports exitcode 0 (Rakudo agrees) -- the signal
    # is on .signal, and a crash at exit, after PASS was flushed, must not read
    # as green. Unchecked, an aarch64 crash showed as "exit=0 last-line=''".
    my $sig = $p.signal;
    my $last = $out.lines.tail // '';
    # Green is either shape a case may take: the house pattern's final PASS
    # line, or a `use Test` file — a plan (`1..N`, first line under `plan`,
    # last under `done-testing`), every line ok, and Test's END exiting 0.
    my $tap-green = $exit == 0 && $sig == 0
        && $out.lines.first({ /^ '1..' \d+ $/ }).defined
        && !$out.lines.grep(*.starts-with('not ok'));
    my $green = $exit == 0 && $sig == 0 && ($last eq 'PASS' || $tap-green);
    ok($green, "regression: {$f.basename}");
    unless $green {
        diag("exit={$exit}{$sig ?? " signal=$sig" !! ''} last-line='$last'");
        # …and the house pattern reports on STDOUT (`ck` says "FAIL: <desc> — got
        # vs want"), so stderr alone leaves a CI log saying only "FAIL (2)" —
        # which is what sent the libuuid case to a log dive. Echo the failing
        # lines themselves, both shapes, capped so a file that fails every check
        # cannot bury the rest of the run.
        diag("stdout: $_") for $out.lines.grep({ .starts-with('FAIL') || .starts-with('not ok') }).head(20);
        diag("stderr: $_") for $err.lines;
    }
}

# ---- loading and running stay linear --------------------------------------
# t/scaling/run.raku times every shape it knows — n statements of one kind, or
# a program doing n of one thing — at two sizes, and fails one whose time grows
# faster than its size. Issue #141 was a lexer pass that made loading quadratic,
# and nothing in this file could have seen it: every check here is about
# output. The gate's own TAP is folded in, one check per shape; a TODO (a shape
# known to be superlinear, with the reason beside it) counts as a pass.
section('t/scaling (load and run time stay linear)');
{
    my $p = run($*EXECUTABLE, $ROOT.add('t/scaling/run.raku').Str, :out, :err);
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    my @tap = $out.lines.grep(/^ 'not '? 'ok ' \d+ ' - '/);
    ok(@tap.elems > 0 && $out.lines.first(*.starts-with('1..')).defined, 'scaling: the gate ran');
    unless @tap {
        diag("stderr: $_") for $err.lines.head(10);
    }
    for @tap -> $l {
        my $desc = $l.subst(/^ 'not '? 'ok ' \d+ ' - '/, '');
        ok(!$l.starts-with('not ') || $l.contains('# TODO'), "scaling: $desc");
    }
}

# ---- cyclic garbage is freed -----------------------------------------------
# t/leak/run.raku runs the leak corpus: objects, arrays, hashes and closure
# scopes that refer to each other, each counted by DESTROY, plus the live
# cycles that must survive a collection. Every file also runs under
# RAKUPP_CYCLE_POISON=1, the check that the cycle collector never freed
# something still reachable (docs/dev/plans/CYCLE-GC-PLAN.md).
section('t/leak (the cycle collector)');
{
    my $p = run($*EXECUTABLE, $ROOT.add('t/leak/run.raku').Str, :out, :err);
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    my @tap = $out.lines.grep(/^ 'not '? 'ok ' \d+ ' - '/);
    ok(@tap.elems > 0 && $out.lines.first(*.starts-with('1..')).defined, 'leak: the corpus ran');
    diag("stderr: $_") for $err.lines.head(10);
    for @tap -> $l {
        my $desc = $l.subst(/^ 'not '? 'ok ' \d+ ' - '/, '');
        ok(!$l.starts-with('not '), "leak: $desc");
    }
}

# ---- a real module's own suite -------------------------------------------
# YAMLish 0.1.2 (zef:leont, Artistic-2.0), vendored in t/fixtures/yamlish. It
# is a large grammar with parameterised tokens, runtime-bounded quantifiers and
# aliased captures, and three engine regressions broke it at once before
# anything here noticed (issue #100). Its t/*.t run as shipped; a warning on
# stderr fails the file too, since the suite passing while it printed "Use of
# Nil" hundreds of times is how the third regression hid.
section('t/fixtures/yamlish (YAMLish\'s own test suite)');
{
    my $ydir = $ROOT.add('t/fixtures/yamlish');
    for dir($ydir.add('t')).grep(*.Str.ends-with('.t')).sort -> $t {
        my $p = run($*EXECUTABLE, '-I', $ydir.add('lib').Str, $t.Str, :out, :err, :cwd($ydir.Str));
        my $out = $p.out.slurp(:close);
        my @err = $p.err.slurp(:close).lines.grep({ !.starts-with('#') });
        my $green = $p.exitcode == 0 && $p.signal == 0
            && $out.lines.first({ /^ '1..' \d+ $/ }).defined
            && !$out.lines.grep(*.starts-with('not ok'))
            && !@err;
        ok($green, "yamlish: {$t.basename}");
        unless $green {
            diag("exit={$p.exitcode}{$p.signal ?? " signal={$p.signal}" !! ''}");
            diag("stdout: $_") for $out.lines.grep(*.starts-with('not ok')).head(20);
            diag("stderr: $_") for @err.unique.head(10);
        }
    }
}

# ---- native codegen coverage -------------------------------------------
# Every example and bench kernel must stay NATIVELY compilable: `--cpp` exits
# 0 when the transpiler covers the program, 5 when `--exe` would fall back to
# bundling. This pins the codegen's coverage so a change can't silently knock
# a program back onto the interpreter bundle.
section('native codegen coverage (--exe compiles these natively)');
# …with the exceptions NAMED, so the set is pinned in both directions: a new
# fallback fails here, and so does one of these starting to compile — which is
# the day to delete its line rather than quietly widen the gate.
my %expected-fallback =
    # The codegen REFUSES a `where`/`:D` constraint rather than emitting it
    # (Codegen.cpp), because dropping it silently is a wrong answer and not
    # merely a slow one. This kernel exists to time constrained dispatch across
    # engines, so it is the one bench program that cannot compile natively until
    # the constraint is emitted rather than refused.
    'multiwhere.raku' => 'a `where` constraint on a routine parameter',
    'multiwhere-steady.raku' => 'a `where` constraint on a routine parameter',
;
for <examples tools/bench tools/optbench> -> $dir {
    my (@fellback, @unexpected-pass);
    for dir($ROOT.add($dir)).grep(*.Str.ends-with('.raku')).sort -> $f {
        my $fell = run($*EXECUTABLE, '--cpp', $f.Str, :!out, :!err).exitcode != 0;
        my $known = %expected-fallback{$f.basename}:exists;
        @fellback.push($f.basename)        if $fell && !$known;
        @unexpected-pass.push($f.basename) if !$fell && $known;
    }
    ok(!@fellback && !@unexpected-pass, "$dir: every program transpiles natively, bar the known");
    diag("fell back (or parse error): {@fellback.join(', ')}") if @fellback;
    diag("now compiles natively — drop it from %expected-fallback: {@unexpected-pass.join(', ')}")
        if @unexpected-pass;
}
# The JavaScript backend (--target=js, docs/guide/JS.md): the six P1 kernels
# transpile, run under node and agree with the interpreter byte for byte
# (--verify), a program outside the core is refused in the --cpp shape, and the
# WebAssembly-wrapper tier is one flag away. Skipped without node on PATH.
section('--target=js (JavaScript backend)');
{
    my $node = run('sh', '-c', 'command -v node', :!out, :!err).exitcode == 0;
    if $node {
        my $js = $*TMPDIR.add("rakupp-suite-js-$*PID.js");
        for <fib loopsum strcat hash streq sortnums> -> $k {
            my $p = run($*EXECUTABLE, '--target=js', '--standalone', '--verify', '-q',
                        $ROOT.add("tools/bench/$k.raku").Str, '-o', $js.Str, :out, :err);
            ok($p.exitcode == 0, "--target=js --verify: $k agrees with the interpreter");
            diag($p.err.slurp(:close)) if $p.exitcode != 0;
        }
        # a Junction argument autothreads every routine a call reaches, as in the
        # interpreter; a Mu parameter takes it whole (JS printed "all(Past, …)")
        my $jsrc = $*TMPDIR.add("rakupp-suite-js-junction-$*PID.raku");
        $jsrc.spurt(q:to/END/);
            sub live(Str $time) { say "I will live in the $time." }
            live 'Past' & 'Present' & 'Future';
            sub f(Int $x) { say $x * 2 }
            f 1 | 2;
            sub tp($a, $b) { "$a$b" }
            say tp('a' | 'b', 'x' & 'y'), ' ', so tp('a' | 'b', 'x') eq 'bx';
            sub whole(Mu $x) { $x.^name }
            say whole(1 | 2);
            class C { method m(Int $x) { $x + 1 } }
            say C.new.m(5 | 6);
            multi g(Int $x) { "int $x" }
            multi g(Str $x) { "str $x" }
            say g(1 | 'a');
            sub n(:$n) { $n * 10 }
            say n(n => 1 | 2);
            my &anon = sub (Int $x) { $x + 100 };
            say anon(1 ^ 2);
            END
        my $jp = run($*EXECUTABLE, '--target=js', '--standalone', '--verify', '-q', $jsrc.Str, '-o', $js.Str, :out, :err);
        ok($jp.exitcode == 0, '--target=js --verify: a junction argument autothreads subs, methods and multis');
        diag($jp.err.slurp(:close)) if $jp.exitcode != 0;
        $jsrc.unlink;
        my $r = run($*EXECUTABLE, '--target=js', '-e', 'say EVAL "1 + 1"', :out, :err);
        my $err = $r.err.slurp(:close);
        ok($r.exitcode == 5 && $err.starts-with('note: EVAL'), 'a program outside the JS core is refused with exit 5');
        my $w = run($*EXECUTABLE, '--target=js', '--fallback=wasm', '-q', '-e', 'say EVAL "1 + 1"', :out, :err);
        ok($w.exitcode == 0 && $w.out.slurp(:close).contains('"mode":"js-wasm"'), '--fallback=wasm emits the WebAssembly wrapper with its manifest');
        my $i = run($*EXECUTABLE, '--exe-info', $js.Str, :out, :err);
        ok($i.out.slurp(:close).contains('"mode":"js"'), '--exe-info reads a .js manifest');
        my $map = $js.Str ~ '.map';
        ok($map.IO.e && $map.IO.slurp.contains('"mappings":"') && $js.slurp.lines.tail.starts-with('//# sourceMappingURL='), '-o writes the source map beside the program');
        $map.IO.unlink if $map.IO.e;
        $js.unlink if $js.e;
        # --module: an ES module a JavaScript file imports; the .d.ts beside it
        my $mdir = $*TMPDIR.add("rakupp-suite-jsmod-$*PID"); $mdir.mkdir;
        $mdir.add('M.rakumod').spurt(q:to/END/);
            unit module M;
            sub greet(Str $n, Int :$times = 1) is export { ("hi $n" xx $times).join(' ') }
            sub hidden { 'no' }
            class C { has Int $.n = 0; method bump { $!n++; self } }
            grammar G { token TOP { <k> '=' <v> }; token k { \w+ }; token v { \d+ } }
            END
        $mdir.add('package.json').spurt('{ "type": "module" }');
        $mdir.add('use.mjs').spurt(q:to/END/);
            import M, { greet, C, G } from './m.js';
            const c = C.new({ n: 2 }); c.bump();
            console.log(greet('x', { times: 2 }), c.n(), String(G.parse('a=1').v), typeof M.hidden);
            END
        my $mb = run($*EXECUTABLE, '--target=js', '--module', '-q', $mdir.add('M.rakumod').Str, '-o', $mdir.add('m.js').Str, :out, :err);
        ok($mb.exitcode == 0 && $mdir.add('m.d.ts').e && $mdir.add('m.d.ts').slurp.contains('export const greet: (n: string, named?: { times?: number }) => any'),
           '--module writes the ES module and its .d.ts');
        my $mu = run('node', $mdir.add('use.mjs').Str, :out, :err, :cwd($mdir.Str));
        is($mu.out.slurp(:close), "hi x hi x 3 1 undefined\n", 'a JavaScript file imports and calls the module');
        # a browser cannot resolve a bare 'module' specifier, and a static import of one fails the
        # whole module graph before any of it runs: the runtime may only reach for it dynamically
        ok(!$mdir.add('rakupp-rt.js').slurp.contains("from 'module'"), 'the ES-module runtime has no static import a browser cannot resolve');
        # a program's `is export` subs, classes and enums are globals: how a page's own <script>
        # calls them. Run as a browser runs it: a context with no `process`, so no exit at the end
        $mdir.add('g.raku').spurt(q:to/END/);
            sub duct($lang, $token) is export { my %h = en => %( :one<thing> ); %h{$lang}{$token} }
            sub add-all(*@n) is export { [+] @n }
            sub hidden { 'no' }
            class P is export { has $.n; method twice { $!n * 2 } }
            say 'loaded';
            END
        $mdir.add('page.cjs').spurt(q:to/END/);
            const vm = require('vm'), fs = require('fs');
            const out = [];
            const page = vm.createContext({ console: { log: (...a) => out.push(a.join(' ')), error: () => {} } });
            vm.runInContext(fs.readFileSync(process.argv[2], 'utf8'), page);
            out.push(vm.runInContext("[duct('en', 'one'), this['add-all'](1, 2, 3), P.new({ n: 4 }).twice(), typeof hidden].join(' ')", page));
            console.log(out.join('|'));
            END
        my $gb = run($*EXECUTABLE, '--target=js', '--standalone', '-q', $mdir.add('g.raku').Str, '-o', $mdir.add('g.cjs').Str, :out, :err);
        my $gu = run('node', $mdir.add('page.cjs').Str, $mdir.add('g.cjs').Str, :out, :err);
        is($gb.exitcode == 0 ?? $gu.out.slurp(:close) !! $gb.err.slurp(:close), "loaded|thing 6 8 undefined\n",
           "--standalone: a program's `is export` names are globals a page's script calls");
        # …and a script that `require`s it keeps the process: the program does not exit under its caller.
        # .cjs, not .js: this directory's package.json says "type": "module", and node then loads a .js
        # as an ES module even through require, with no `module` to tell it was required (bun does not)
        $mdir.add('req.cjs').spurt(qq[require('./g.cjs'); console.log(duct('en', 'one'), P.new(\{ n: 1 \}).twice());\n]);
        my $gr = run('node', $mdir.add('req.cjs').Str, :out, :err, :cwd($mdir.Str));
        is($gr.out.slurp(:close), "loaded\nthing 2\n", "--standalone: a Node script that requires the program calls its globals");
        try { for $mdir.dir { .unlink }; $mdir.rmdir; }
    }
    else { ok(True, '--target=js checks skipped: no node on PATH'); }
}
# And one full end-to-end native build: transpile + C++-compile + run + golden.
{
    my $bin = $*TMPDIR.add("rakupp-suite-exe-$*PID").Str;
    my $p = run($*EXECUTABLE, '--exe', $ROOT.add('examples/fibonacci.raku').Str, '-o', $bin, :out, :err);
    $p.out.slurp(:close);
    my $msg = $p.err.slurp(:close);   # "Compiled (native) …" is reported on stderr
    ok($p.exitcode == 0 && $msg.contains('(native)'), "--exe builds fibonacci as a native binary");
    $p = run($bin, :out);
    my $got = $p.out.slurp(:close);
    ok($got eq $EXP.add('fibonacci.out').IO.slurp, "the native fibonacci binary matches the golden");
    try unlink $bin;
    # …and -q drops the "Compiled (native)" line and nothing else (issue #50)
    my $qbin = $*TMPDIR.add("rakupp-suite-exe-q-$*PID").Str;
    $p = run($*EXECUTABLE, '--exe', '-q', $ROOT.add('examples/fibonacci.raku').Str, '-o', $qbin, :out, :err);
    $p.out.slurp(:close);
    my $qmsg = $p.err.slurp(:close);
    ok($p.exitcode == 0 && $qmsg eq '' && $qbin.IO.e, "--exe -q builds the binary and says nothing");
    try unlink $qbin;
    # …and a precompiled header is one per macOS deployment target: clang reads
    # MACOSX_DEPLOYMENT_TARGET from the environment, and refused a header built
    # for another one (issue #199)
    if $*KERNEL.name eq 'darwin' {
        my $pch = $*TMPDIR.add("rakupp-suite-pch-$*PID");
        my @built;
        for <11.0 13.0> -> $min {
            my $tbin = $*TMPDIR.add("rakupp-suite-exe-min-$*PID").Str;
            my $tp = run($*EXECUTABLE, '--exe', '-q', $ROOT.add('examples/fibonacci.raku').Str, '-o', $tbin, :out, :err,
                         :env(%(|%*ENV, MACOSX_DEPLOYMENT_TARGET => $min, RAKUPP_PCH_DIR => $pch.Str)));
            $tp.out.slurp(:close); $tp.err.slurp(:close);
            @built.push($tp.exitcode == 0 && $tbin.IO.e);
            try unlink $tbin;
        }
        ok(@built.all.so, '--exe builds for two deployment targets with one header cache');
        try { for $pch.dir { .unlink }; $pch.rmdir; }
    }
}
# Native parity: deep recursion (real main-thread stack), CATCH .message on
# builtin errors, block-final if/else value, Order-comparator sort — each of
# these once behaved differently under --exe than under the interpreter.
{
    my $bin = $*TMPDIR.add("rakupp-suite-parity-$*PID").Str;
    my $p = run($*EXECUTABLE, '--exe', $ROOT.add('t/fixtures/native-parity.raku').Str, '-o', $bin, :out, :err);
    $p.out.slurp(:close);
    my $msg = $p.err.slurp(:close);
    ok($p.exitcode == 0 && $msg.contains('(native)'), "--exe builds the native-parity fixture natively");
    $p = run($bin, :out);
    my $got = $p.out.slurp(:close);
    my $want = q:to/END/;
        deep: 30000
        caught: No such method 'nosuchmethod' for invocant of type 'Int'
        pick: one two many
        sort: 1,2,5,9
        shape: (3 2) elems: 3 at: 4
        raku: Array.new(:shape(3, 2), [1, 12], [99, 4], [5, 6])
        flat: 6 1,12,99,4,5,6
        grid: Array.new(:shape(2, 3), [1, 2, 3], [4, 5, 6]) sum: 21
        dyn: (2 2) 4
        comma-hash: 3 4
        comma-array: 2 3
        comma-slot: 2 9
        hash-copy: 2 3
        hash-nest: 3 13
        hash-kv: 2
        cycle: [[...] 2] True
        cycle-str: True
        item-param: 11111 $[1, 2]
        item-assign: 133
        item-loop: 11 11
        item-hash: 2
        loop-param: 10 20 30 | 1/3 3/5 | 1+2 3+0 | 6,7
        topic: outer outer a1 a2 outer5| U p mine outer
        END
    ok($got eq $want, "the native binary matches the interpreter on the parity probes");
    diag("got: $got") if $got ne $want;
    try unlink $bin;
}
# Regression files that exist to be COMPILED, so they must stay native: one
# refusal and the whole program bundles, which t/exe/run.raku only counts.
# `next`, `last` and `return` written as an operand compile to their statement
# forms' jumps (#195), a LEAVE runs however its block is left, an unpassed
# `:@a` or `:%h` is an empty container (#191), `+$0` is an Int (#189), `+` of
# what is no number a Failure, and `@!xs = …` and `@*d = …` store through the
# attribute's and the dynamic's own place, not a C++ local, and a `constant @L`
# is the List it was given (it was assigned as an Array). A loop's
# `-> (:$key, :$value)` binds a Pair's .key and .value (#162), and `$b[*-1]`
# reads and stores a Buf's last byte (#163). Each thread's matches set a `$/`
# of its own: a `start` block's compiled closure wrote the program's, beside
# the main thread, and both binaries died with SIGSEGV in every run. An EVAL
# of a literal that reads nothing of the program's compiles (it refused
# whole), and a loop's `-> $_, $name` makes that parameter the topic. An
# allomorph literal (`<42>`) compiles, and a Num literal keeps -0, Inf and NaN.
# A class declared in a routine or block compiles, and `~~` topicalizes its
# right side, a list gists by its elements' own `gist`, and `@a[lazy ^N]` ends
# with the array. Core-type parents, a declaration as a block's value or a
# condition, `my @a := …`, `\(…)` and sigilless names compile, with a `$!` per
# routine, mutators named at run time and `.arity` past a default.
# A compiled program's enum is declared to the runtime: its type object
# answers from the table of its members (exe-enum-table-native).
for <next-return-in-expression-native leave-on-every-exit-native named-container-param-absent-native
     match-numifies-exact-native prefix-plus-failure-native attribute-array-assign-native
     list-constant-native exe-pair-subsignature-loop-native exe-buf-whatever-index-native
     threads-own-match-var-native issue-209-threads-share-a-dir-walking-sub
     exe-eval-literal-native exe-for-topic-parameter-native exe-allomorph-literal-native
     exe-nested-class-native exe-mechanical-native exe-enum-table-native> -> $name {
    my $bin = $*TMPDIR.add("rakupp-suite-native-$name-$*PID").Str;
    my $p = run($*EXECUTABLE, '--exe', $ROOT.add("t/regression/$name.raku").Str, '-o', $bin, :out, :err);
    $p.out.slurp(:close);
    my $msg = $p.err.slurp(:close);
    ok($p.exitcode == 0 && $msg.contains('(native)'), "--exe builds $name.raku natively");
    diag($msg.lines.grep(*.contains('note:')).join("\n")) unless $msg.contains('(native)');
    $p = run($bin, :out);
    my $got = $p.out.slurp(:close);
    ok($got.lines.tail eq 'PASS', "…and its binary passes");
    diag($got) unless $got.lines.tail eq 'PASS';
    try unlink $bin;
}
# Terms that a compiled binary once got WRONG WITHOUT SAYING SO: `now` and
# `time` fell through to the "unknown bareword is a type object" default (so
# `now.Num` was 0 — every timing in a compiled program read zero), and a
# class-scoped `my` used from a method failed to compile at all. Unlike the
# fixture above, this one runs under the interpreter too, so the test diffs
# the two outputs against each other rather than trusting one of them.
{
    my $src = $ROOT.add('t/fixtures/native-terms.raku').Str;
    my $bin = $*TMPDIR.add("rakupp-suite-terms-$*PID").Str;
    my $interp = run($*EXECUTABLE, $src, :out).out.slurp(:close);
    my $p = run($*EXECUTABLE, '--exe', $src, '-o', $bin, :out, :err);
    $p.out.slurp(:close);
    my $msg = $p.err.slurp(:close);
    ok($p.exitcode == 0 && $msg.contains('(native)'), '--exe compiles a class-scoped `my` (it once failed to build)');
    my $native = $p.exitcode == 0 ?? run($bin, :out).out.slurp(:close) !! '';
    ok($native eq $interp && $interp.contains('classmy: alpha/2'),
       'compiled and interpreted agree on class-scoped `my`, now, time and i');
    diag("interp: $interp\nnative: $native") if $native ne $interp;
    # the exact shape of the old bug: a type object stringifies, and .Num is 0
    ok(!$native.contains('(now)') && !$native.contains('(time)') && $native.contains('advanced: True'),
       '`now` advances and `time` resolves in a compiled binary');
    try unlink $bin;
}

# ---- a user operator that overloads a built-in one ----------------------
# Every compiled backend used to emit the built-in operator straight through,
# because Codegen writes `applyArith(op, l, r)` and that function has no access
# to the program's symbol table. So a program that overloaded `infix:<+>`
# computed one answer interpreted and a different one compiled, with no
# diagnostic. The fixture runs under the interpreter too, so this diffs the two
# against each other rather than trusting either.
{
    my $src = $ROOT.add('t/fixtures/operator-overloads.raku').Str;
    my $interp = run($*EXECUTABLE, $src, :out).out.slurp(:close);
    ok($interp.contains('value    £10 True') && $interp.contains('ints     45 10 5 -4 True'),
       'the operator-overload fixture runs interpreted');
    for '', '-O' -> $opt {
        my $bin = $*TMPDIR.add("rakupp-suite-ops$opt-$*PID").Str;
        my @a = $opt ?? ('--exe', $opt, $src, '-o', $bin) !! ('--exe', $src, '-o', $bin);
        my $p = run($*EXECUTABLE, |@a, :out, :err);
        my $msg = $p.out.slurp(:close) ~ $p.err.slurp(:close);
        my $lbl = $opt ?? '--exe -O' !! '--exe';
        # The load-bearing half of this test. Anything Codegen refuses — a
        # CATCH block was what caught us — makes `--exe` bundle the interpreter
        # instead, and a bundled binary reproduces the interpreter's answer
        # whatever the emitter does. Without this line the two checks below
        # passed while proving nothing at all.
        ok($msg.contains('(native)'), "$lbl compiles the fixture NATIVELY, so the next check means something");
        my $native = $p.exitcode == 0 ?? run($bin, :out).out.slurp(:close) !! '';
        ok($native eq $interp, "$lbl agrees with the interpreter on user-defined operators");
        diag("interp:\n$interp\n$lbl:\n$native") if $native ne $interp;
        try unlink $bin;
    }
}

# ---- is `--cnp` live in THIS binary? ------------------------------------
# The copy-and-patch backend is the one half of tier-up that is not available
# everywhere yet, and three SUPPORTED configurations carry none of it: a build
# with no stencil table (a cross-compile, or the universal macOS build, which
# has no single instruction set to extract for), an instruction set with no
# patcher, and x86-64 on Linux, whose patcher is gated off until it has been
# verified on ELF (CNP-PLAN.md P1). All three say so on stderr and run the loop
# interpreted — the same answer by a slower road — so a check that requires a
# KERNEL can only be put where there is one to enter. The flag-surface checks
# further down are asked everywhere, because the flag exists everywhere.
#
# `-V` answers it for the binary in front of us, which is the right question to
# ask: the universal build runs on the very arm64 machine whose stencils it
# declined to carry, so the ARCHITECTURE does not decide this and the binary
# does.
my $CNP-V   = run($*EXECUTABLE, '-V', :out).out.slurp(:close).lines.first(*.starts-with('Cnp')) // '';
my $CNP     = so $CNP-V.contains('copy-and-patch stencils for');
my $CNP-WHY = $CNP-V.contains('—') ?? $CNP-V.split('—', 2)[1].trim !! 'no copy-and-patch backend';
diag("--cnp is not live in this build, so its tier-up checks are skipped: $CNP-WHY") unless $CNP;

# The two TIER-UP backends cannot emit the call — a kernel may not call
# anything, which is what pins its slot pointers — so they refuse the loop
# instead. The byte comparison that proves they agree is t/jit/run.raku's; what
# is pinned here is that the refusal is what produced the agreement, rather than
# the loop having failed to be eligible for some unrelated reason.
{
    my $case = $ROOT.add('t/jit/cases/operator-overload.raku').Str;
    for '--cnp=threshold=0,verbose', '--jit=sync,threshold=0,nocache,verbose' -> $lane {
        my $name = $lane.substr(0, 5);
        if $name eq '--cnp' && !$CNP {
            skip("$name refuses a loop whose operator the program overloads");
            next;
        }
        my $p = run($*EXECUTABLE, $lane, $case, :out, :err);
        $p.out.slurp(:close);
        my $e = $p.err.slurp(:close);
        ok($e.contains('shadows an operator this loop uses'),
           "$name refuses a loop whose operator the program overloads");
    }
}

# A counted `for` must actually ENTER a kernel, not merely agree with the
# interpreter about the answer.
#
# This is here because agreeing is what a dead backend does. `for` over a Range
# tiered up in d1316d5 and stopped two commits later in 773537d, which made the
# loop variable a read-only binding and so tripped the written-slot guard the
# kernel's own synthetic `$i++` runs into. Thirteen kernels were built and
# thrown away at entry on every run for three commits, and every differential
# gate stayed green throughout — because a loop that never tiers up cannot
# disagree with the interpreter. The only thing that knew was a tier-up COUNT in
# a gate that takes ten minutes, and it reads like a rounding error.
{
    my $case = $ROOT.add('t/jit/cases/counted-for.raku').Str;
    for '--cnp=threshold=0,stats', '--jit=sync,threshold=0,nocache,stats' -> $lane {
        my $name = $lane.substr(0, 5);
        if $name eq '--cnp' && !$CNP {
            skip("$name enters a kernel for a counted `for`");
            next;
        }
        # with the interpreter's own loop kernels off, as t/jit/run.raku's lanes
        # run: they take every loop in this case before a tier-up is asked for
        my $p = run($*EXECUTABLE, $lane, $case, :out, :err, :env(%(|%*ENV, RAKUPP_NO_KERNELS => 1)));
        $p.out.slurp(:close);
        my $e = $p.err.slurp(:close);
        my $entered = $e ~~ / 'kernels entered ' (\d+) / ?? +$0 !! 0;
        ok($entered > 0, "$name enters a kernel for a counted `for` (entered $entered)");
    }
}

# ---- the Arduino backend ----------------------------------------------------
# --target=arduino (ARDUINO-PLAN.md): t/arduino/run.raku holds each case's run
# on the interpreter's simulated board to its golden, and the case's sketch,
# built for this computer with --sim, to the interpreter byte for byte; then
# the refusals. Its own runner, so it can be run alone (and with --arduino15
# to compile every sketch for a Due); here it is one check, with its failures.
section('--target=arduino (Arduino backend and the simulated board)');
{
    my $p = run($*EXECUTABLE, $ROOT.add('t/arduino/run.raku').Str, :out, :err);
    my $out = $p.out.slurp(:close);
    $p.err.slurp(:close);
    my @failed = $out.lines.grep(*.starts-with('not ok'));
    my $n = +$out.lines.grep(*.starts-with('ok'));
    ok($p.exitcode == 0 && $n > 0, "t/arduino/run.raku: all $n checks pass");
    diag($_) for @failed;
}

# ---- the micro:bit backend --------------------------------------------------
# --target=microbit (MICROBIT-PLAN.md), the same emitter with a second board:
# t/microbit/run.raku holds each case's run on the interpreter's simulated
# micro:bit to its golden, and its C++, built for this computer with --sim, to
# the interpreter byte for byte; then the refusals. Its own runner (with
# --codal=DIR it builds every program with CODAL); here it is one check.
section('--target=microbit (micro:bit backend and the simulated board)');
{
    my $p = run($*EXECUTABLE, $ROOT.add('t/microbit/run.raku').Str, :out, :err);
    my $out = $p.out.slurp(:close);
    $p.err.slurp(:close);
    my @failed = $out.lines.grep(*.starts-with('not ok'));
    my $n = +$out.lines.grep(*.starts-with('ok'));
    ok($p.exitcode == 0 && $n > 0, "t/microbit/run.raku: all $n checks pass");
    diag($_) for @failed;
}

# ---- compile modes carry their modules ---------------------------------
# All three compile modes must produce a SELF-SUFFICIENT binary: it has to run
# with its module tree gone from the machine. Each mode reached this differently
# and only --exe was ever checked, so --bundle shipped for a while embedding the
# mainline alone and failing the moment a `use`d module moved.
#
# The fixture uses a module that itself `use`s another, so this also pins that
# the bundler follows the graph rather than the program's own `use` lines, and
# it exercises an exported sub, class and operator — not merely "the file was
# found". The module tree is moved aside for the run, which is the only way to
# prove the binary is not quietly reading it.
section('compile modes embed their modules (run with the module tree removed)');
{
    my $lib   = $ROOT.add('t/fixtures/modlib');
    my $prog  = $ROOT.add('t/fixtures/uses-modules.raku');
    my $want  = "outer(inner)\nshape-7\n34\n";
    my $hide  = $*TMPDIR.add("rakupp-modlib-hidden-$*PID");

    my %bin;
    for <bundle aot exe> -> $mode {
        my $bin = $*TMPDIR.add("rakupp-suite-mod-$mode-$*PID").Str;
        my $p = run($*EXECUTABLE, "--$mode", $prog.Str, '-I', $lib.Str, '-o', $bin, :out, :err);
        $p.out.slurp(:close); my $err = $p.err.slurp(:close);
        ok($p.exitcode == 0, "--$mode builds a program that uses modules");
        diag("--$mode: $err") if $p.exitcode != 0;
        %bin{$mode} = $bin;
    }

    # the only honest test: take the modules away
    rename($lib, $hide);
    LEAVE { rename($hide, $lib) if $hide.e }
    for <bundle aot exe> -> $mode {
        my $p = run(%bin{$mode}, :out, :err);
        my $got = $p.out.slurp(:close); $p.err.slurp(:close);
        ok($got eq $want, "--$mode binary runs with its module tree deleted");
        diag("--$mode got: {$got.raku}") if $got ne $want;
    }
    # …and the interpreter must NOT: otherwise the modules are still reachable
    # and the three checks above proved nothing.
    {
        my $p = run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, :out, :err);
        my $got = $p.out.slurp(:close); $p.err.slurp(:close);
        ok($got ne $want, "control: the interpreter cannot run it without the modules");
    }
    try unlink %bin{$_} for <bundle aot exe>;
}

# ---- --static composes with every compile mode ------------------------
# The flag shapes the LINK (Linux: libstdc++/libgcc into the binary; MinGW:
# the whole runtime; a no-op elsewhere), so what is portable to check here is
# that every mode accepts it, the product runs, and the manifest records it —
# the Linux floor gate (tools/floor-gate.raku) reads the link result itself.
# Like --slim it means nothing outside a compile mode.
section('--static: accepted by every compile mode, recorded in the manifest');
{
    for <bundle aot exe> -> $mode {
        my $bin = $*TMPDIR.add("rakupp-suite-static-$mode-$*PID").Str;
        my $c = run($*EXECUTABLE, "--$mode", '--static', '-q', '-e', 'say 6 * 7', '-o', $bin, :out, :err);
        $c.out.slurp(:close); my $err = $c.err.slurp(:close);
        unless $c.exitcode == 0 { ok(False, "--$mode --static builds"); diag("--$mode --static: $err"); next }
        my $r = run($bin, :out, :err);
        my $got = $r.out.slurp(:close); $r.err.slurp(:close);
        is($got, "42\n", "--$mode --static: the product runs");
        my $info = run($*EXECUTABLE, '--exe-info', $bin, :out, :err);
        my $line = $info.out.slurp(:close); $info.err.slurp(:close);
        ok($line.contains('"static":"yes"'), "--$mode --static: the manifest says so");
        try unlink $bin;
    }
    my $p = run($*EXECUTABLE, '--static', '-e', 'say 1', :out, :err);
    $p.out.slurp(:close); my $e = $p.err.slurp(:close);
    ok($e.contains('Illegal option --static'), '--static outside a compile mode is an illegal option');
}

# ---- a module export vs a same-named built-in --------------------------
# The interpreter resolves a call through the environment BEFORE the builtin
# table, so an `is export`ed `sub val` wins over the built-in `val` (and a
# non-exported one deliberately does not — loadModule's publish carve-out).
# `--exe` resolved calls by NAME at compile time and emitted a cached builtin
# pointer for anything in the table, so the env lookup never happened and the
# binary printed the built-in's answer where the interpreter printed the
# module's. -O is checked too: its direct named-builtin calls (`lc` is one)
# bypass even that pointer. Rakudo agrees with the expected output.
section('an exported module sub shadows a built-in (every compile mode)');
{
    my $lib  = $ROOT.add('t/fixtures/shadowlib');
    my $prog = $ROOT.add('t/fixtures/shadows-builtin.raku');
    my $want = "export-wins\nab\nprivate-lc(X)\n";

    my $p = run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, :out, :err);
    my $got = $p.out.slurp(:close); $p.err.slurp(:close);
    is($got, $want, 'interpreter: the export wins, the private sub does not');

    for ('bundle',), ('aot',), ('exe',), ('exe', '-O') -> @mode {
        my $desc = @mode.join(' ');
        my $bin  = $*TMPDIR.add("rakupp-suite-shadow-{@mode.join('')}-$*PID").Str;
        my $c = run($*EXECUTABLE, "--@mode[0]", |@mode[1..*], $prog.Str, '-I', $lib.Str, '-o', $bin, :out, :err);
        $c.out.slurp(:close); my $err = $c.err.slurp(:close);
        unless $c.exitcode == 0 { ok(False, "--$desc builds the shadowing program"); diag("--$desc: $err"); next }
        my $r = run($bin, :out, :err);   # the binary carries the module: no -I
        my $out = $r.out.slurp(:close); $r.err.slurp(:close);
        is($out, $want, "--$desc agrees with the interpreter on built-in shadowing");
        try unlink $bin;
    }
}

# ---- native bodies for embedded modules (--exe) -------------------------
# `--exe` compiles the routines of the modules it embeds to native bodies
# (src/AotModules.h) that the interpreter enters after binding each call. The
# regression program checks itself (PASS); here the binary is built from it,
# must report native module routines, and must answer as the interpreter does —
# with the native bodies and, through RAKUPP_NO_AOT=1, without them.
section('native bodies for embedded module routines (--exe)');
# exe-module-buf-and-bind-issues-160-161-200 holds the module routines of
# #160 (a native function's bytes written into a Buf argument), #161 (`$b[0] =`
# on an untyped Buf) and #200 (`my @a := f()[0]`).
for <exe-module-native-bodies exe-module-buf-and-bind-issues-160-161-200> -> $name {
    my $lib  = $ROOT.add('t/regression/lib');
    my $prog = $ROOT.add("t/regression/$name.raku");
    my $want = run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, :out).out.slurp(:close);
    is($want.lines.tail, 'PASS', "interpreter: $name passes");
    for (), ('-O',) -> @opt {
        my $desc = ('--exe', |@opt).join(' ') ~ " $name";
        my $bin  = $*TMPDIR.add("rakupp-suite-aot{@opt.join}-$name-$*PID").Str;
        my $c = run($*EXECUTABLE, '--exe', |@opt, '-I', $lib.Str, $prog.Str, '-o', $bin, :out, :err);
        $c.out.slurp(:close); my $err = $c.err.slurp(:close);
        unless $c.exitcode == 0 { ok(False, "$desc builds the native-bodies program"); diag($err); next }
        my $n = $err ~~ / (\d+) ' of ' \d+ ' module routines compiled natively' / ?? +$0 !! 0;
        ok($n > 0, "$desc compiles module routines natively ($n)");
        is(run($bin, :out, :err).out.slurp(:close), $want, "$desc: native module bodies agree with the interpreter");
        my %env = %*ENV, RAKUPP_NO_AOT => '1';
        is(run($bin, :out, :err, :%env).out.slurp(:close), $want, "$desc: RAKUPP_NO_AOT=1 runs the modules interpreted");
        try unlink $bin;
    }
}

# …and a module the program finds through its own `use lib` is embedded too,
# with `-I` given or not: the binary runs with the module's directory gone
{
    my $dir = $*TMPDIR.add("rakupp-suite-uselib-$*PID");
    my $mods = $dir.add('mods');
    $mods.mkdir;
    $mods.add('UseLibMod.rakumod').spurt: "unit module UseLibMod;\nsub hello(\$n) is export \{ \"hello, \$n\" \}\n";
    my %forms = literal => "use lib '{$mods.Str}';", relative => "use lib \$?FILE.IO.parent.add('mods');";
    for %forms.sort -> (:key($form), :value($line)) {
        my $prog = $dir.add("$form.raku");
        $prog.spurt: "$line\nuse UseLibMod;\nsay hello('world');\n";
        my $bin = $dir.add("{$form}-bin").Str;
        my $c = run($*EXECUTABLE, '--exe', $prog.Str, '-o', $bin, :out, :err);
        $c.out.slurp(:close); my $err = $c.err.slurp(:close);
        ok($c.exitcode == 0 && $err.contains('embedded 1 module: UseLibMod'), "--exe embeds a module its `use lib` finds ($form)");
        $mods.rename($dir.add('gone'));
        is(run($bin, :out, :err).out.slurp(:close), "hello, world\n", "…and its binary needs no module directory ($form)");
        $dir.add('gone').rename($mods);
    }
    try { for $mods.dir { .unlink }; $mods.rmdir; for $dir.dir { .unlink }; $dir.rmdir; }
}

# ---- atomic operations in native code (--exe) ----------------------------
# `$n⚛++` and `cas` are special forms on a container; native codegen used to
# emit them as calls of routines that do not exist. The program checks itself
# (PASS); the binary must be native and print what the interpreter prints.
section('atomic operations in native code (--exe)');
{
    my $prog = $ROOT.add('t/regression/exe-atomic-ops.raku');
    my $want = run($*EXECUTABLE, $prog.Str, :out).out.slurp(:close);
    is($want.lines.tail, 'PASS', 'interpreter: the atomic-ops program passes');
    for (), ('-O',) -> @opt {
        my $desc = ('--exe', |@opt).join(' ');
        my $bin  = $*TMPDIR.add("rakupp-suite-atomic{@opt.join}-$*PID").Str;
        my $c = run($*EXECUTABLE, '--exe', |@opt, $prog.Str, '-o', $bin, :out, :err);
        my $cout = $c.out.slurp(:close) ~ $c.err.slurp(:close);
        unless $c.exitcode == 0 { ok(False, "$desc builds the atomic-ops program"); diag($cout); next }
        ok($cout.contains('Compiled (native)'), "$desc compiles the atomic-ops program natively");
        is(run($bin, :out, :err).out.slurp(:close), $want, "$desc: atomic operations agree with the interpreter");
        try unlink $bin;
    }
}

# ---- module loading & the precomp cache --------------------------------
# Smoke coverage for the module system itself, and specifically for the parsed-
# AST cache's INVALIDATION. Every bug found in that cache so far — entries
# accumulating per edit, a stale entry surviving a rakupp rebuild, one script
# run from two directories sharing an entry — was in deciding WHETHER to reuse
# an entry, never in the serializer. Round-tripping ASTs proves nothing about
# any of them, so these drive the real decisions instead.
#
# The cache is pointed at a scratch directory: the suite must not read, write or
# empty the developer's own.
section('module loading and the precompiled-AST cache');
{
    my $work  = $*TMPDIR.add("rakupp-modsmoke-$*PID");
    my $cache = $work.add('cache');
    my $lib   = $work.add('lib');
    mkdir $lib.add('Deep');
    LEAVE { try { for $work.dir(:!all) { } }; }   # best-effort; $*TMPDIR is transient

    $lib.add('Deep/Leaf.rakumod').spurt: q:to/END/;
        unit module Deep::Leaf;
        sub leaf() is export { 'leaf' }
        END
    $lib.add('Mid.rakumod').spurt: q:to/END/;
        unit module Mid;
        use Deep::Leaf;
        sub mid() is export { 'mid(' ~ leaf() ~ ')' }
        END
    my $prog = $work.add('p.raku');
    $prog.spurt: q:to/END/;
        use Mid;
        say mid();
        END

    # the cache fans out one directory level, so this has to recurse
    sub all-files($d) {
        return () unless $d.e;
        my @out;
        for $d.dir -> $e { $e.d ?? (@out.append(all-files($e))) !! @out.push($e) }
        @out
    }
    sub entry-count() { +all-files($cache).grep(*.Str.ends-with('.ast')) }

    # A properly MERGED environment. `:env(%*ENV, K => v)` builds a list, not a
    # hash, so the override is silently dropped and the run uses the real cache —
    # which would make this section both meaningless and destructive, since it
    # calls --precomp-clean.
    #
    # Caching is OFF by default, so every run here opts in explicitly. That also
    # keeps the suite from depending on whatever the developer has configured.
    sub env-with(%extra) {
        my %e = %*ENV;
        %e<RAKUPP_PRECOMP_DIR>     = $cache.Str;
        %e<RAKUPP_PRECOMP_MODULES> = '1';
        %e<RAKUPP_PRECOMP_FILES>   = '1';
        %e<RAKUPP_CONFIG>          = $work.add('rakupp.config').Str;  # never the real one
        %e{.key} = .value for %extra;
        %e
    }
    # run with the scratch cache; returns stdout
    sub cached-run(*@extra) {
        my $p = run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, |@extra, :out, :!err,
                    :env(env-with({})));
        $p.out.slurp(:close)
    }

    # THE DEFAULTS, with nothing configured: nothing cached at all. rakupp does
    # not put files on a user's disk until asked. `modules` is the switch likely
    # to become a default later — on the measurements it is a clear win — so this
    # counts what was written rather than merely asserting the program ran, and
    # will say exactly what changed when that day comes.
    {
        my $virgin = $work.add('virgin-cache');
        my %e = %*ENV;
        %e<RAKUPP_PRECOMP_DIR> = $virgin.Str;
        %e<RAKUPP_CONFIG>      = $work.add('none.config').Str;   # no settings at all
        %e<RAKUPP_PRECOMP_MODULES>:delete;
        %e<RAKUPP_PRECOMP_FILES>:delete;
        %e<RAKUPP_NO_PRECOMP>:delete;
        my $p = run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, :out, :!err, :env(%e));
        is($p.out.slurp(:close), "mid(leaf)\n", 'runs with the default settings');
        my @wrote = $virgin.e ?? all-files($virgin).grep(*.Str.ends-with('.ast')) !! ();
        ok(+@wrote == 0, "nothing is cached until asked (wrote {+@wrote} entries)");

        # …and RAKUPP_NO_PRECOMP still silences everything
        my $silent = $work.add('silent-cache');
        %e<RAKUPP_PRECOMP_DIR> = $silent.Str;
        %e<RAKUPP_NO_PRECOMP>  = '1';
        run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, :!out, :!err, :env(%e));
        my $n = $silent.e ?? +all-files($silent) !! 0;
        ok($n == 0, "RAKUPP_NO_PRECOMP=1 writes nothing at all (wrote $n)");
    }

    is(cached-run(), "mid(leaf)\n", 'nested modules load (cold cache)');
    is(cached-run(), "mid(leaf)\n", 'nested modules load (warm cache)');
    ok(entry-count() == 3, "one cache entry per source file (got {entry-count()}, want 3)");

    # an edit REPLACES its entry — it must not add one, or a module under
    # development strands a new file on every save
    $lib.add('Mid.rakumod').spurt: q:to/END/;
        unit module Mid;
        use Deep::Leaf;
        sub mid() is export { 'MID2(' ~ leaf() ~ ')' }
        END
    is(cached-run(), "MID2(leaf)\n", 'editing a module invalidates its entry');
    ok(entry-count() == 3, "an edit replaces an entry, never adds one (got {entry-count()})");

    # timestamps are not consulted: content is. Backdate an edit far into the
    # past — the mtime+size scheme this deliberately avoids would miss it.
    my $mid = $lib.add('Mid.rakumod');
    $mid.spurt: q:to/END/;
        unit module Mid;
        use Deep::Leaf;
        sub mid() is export { 'MID3(' ~ leaf() ~ ')' }
        END
    run('touch', '-t', '197001010000', $mid.Str, :!out, :!err);
    is(cached-run(), "MID3(leaf)\n", 'an edit backdated to 1970 is still picked up');

    # the cache must never change behaviour
    my $p = run($*EXECUTABLE, '-I', $lib.Str, $prog.Str, :out, :!err,
                :env(env-with({ RAKUPP_NO_PRECOMP => '1' })));
    is($p.out.slurp(:close), "MID3(leaf)\n", 'RAKUPP_NO_PRECOMP=1 gives the same answer');

    # --precomp-info lists sources; --precomp-clean empties it and leaves no
    # empty directories behind
    my $info = run($*EXECUTABLE, '--precomp-info', :out, :!err,
                   :env(env-with({}))).out.slurp(:close);
    ok($info.contains('Mid.rakumod') && $info.contains('Deep/Leaf.rakumod'),
       '--precomp-info names the sources it cached');

    # A DELETED source leaves an entry that will never be read or rewritten —
    # a checkout thrown away, a module version zef replaced, a per-run temp
    # directory. Those used to pile up forever and be reported as merely
    # "stale", i.e. as though the next run would deal with them.
    $lib.add('Gone.rakumod').spurt: q:to/END/;
        unit module Gone;
        sub gone() is export { 'gone' }
        END
    my $gone-prog = $work.add('g.raku');
    $gone-prog.spurt("use Gone;\nsay gone();\n");
    run($*EXECUTABLE, '-I', $lib.Str, $gone-prog.Str, :!out, :!err, :env(env-with({})));
    $lib.add('Gone.rakumod').unlink;
    my $orphan-info = run($*EXECUTABLE, '--precomp-info', :out, :!err,
                          :env(env-with({}))).out.slurp(:close);
    my $gone-line = $orphan-info.lines.first(*.contains('Gone.rakumod')) // '';
    ok($gone-line.starts-with('  x '),
       "a deleted source marks its entry orphaned (line: '{$gone-line.trim}')");
    ok($orphan-info.contains('orphaned') && $orphan-info.contains('the source file is gone'),
       '--precomp-info says orphans are never rewritten');

    run($*EXECUTABLE, '--precomp-clean', :!out, :!err,
        :env(env-with({})));
    ok(entry-count() == 0, '--precomp-clean empties the cache');
    my $left = $cache.e ?? +$cache.dir.grep(*.d) !! 0;
    ok($left == 0, "--precomp-clean removes its directories too (left $left)");

    # The same script in two directories can `use` DIFFERENT modules, because
    # `.` and `lib` are in the search path. Sharing one entry between them once
    # replayed one directory's parse in the other.
    my $x = $work.add('x'); my $y = $work.add('y');
    mkdir $x; mkdir $y; mkdir $x.add('lib'); mkdir $y.add('lib');
    # NB: q:to/END/, not a "…" string — a double-quoted Raku string interpolates
    # `{ … }`, which silently eats a sub body.
    $x.add('lib/Same.rakumod').spurt: q:to/END/;
        unit module Same;
        sub who() is export { 'X' }
        END
    $y.add('lib/Same.rakumod').spurt: q:to/END/;
        unit module Same;
        sub who() is export { 'Y' }
        END
    my $shared = $work.add('shared.raku');
    $shared.spurt: q:to/END/;
        use Same;
        say who();
        END
    sub in-dir($d) {
        my $p = run($*EXECUTABLE, '../shared.raku', :out, :!err, :cwd($d.Str),
                    :env(env-with({})));
        $p.out.slurp(:close).trim
    }
    my ($x1, $y1, $x2) = in-dir($x), in-dir($y), in-dir($x);
    ok($x1 eq 'X' && $y1 eq 'Y' && $x2 eq 'X',
       "the same script keeps its own meaning per directory (got $x1/$y1/$x2)");

    # An entry's identity is (source, search path), not the source alone: one
    # file reached through two different `-I` sets is two parses and two
    # entries. `--precomp-info`'s footer used to say "one entry per source
    # file", which is what this proves wrong, and which made a legitimately
    # large cache look like a leak.
    my $two = $work.add('two');
    mkdir $two; mkdir $two.add('lib'); mkdir $two.add('alt');
    $two.add('lib/Twice.rakumod').spurt: q:to/END/;
        unit module Twice;
        sub twice() is export { 'twice' }
        END
    $two.add('alt/Twice.rakumod').spurt($two.add('lib/Twice.rakumod').slurp);
    my $tprog = $two.add('t.raku');
    $tprog.spurt("use Twice;\nsay twice();\n");
    run($*EXECUTABLE, '--precomp-clean', :!out, :!err, :env(env-with({})));
    run($*EXECUTABLE, '-I', $two.add('lib').Str, $tprog.Str,
        :!out, :!err, :env(env-with({})));
    run($*EXECUTABLE, '-I', $two.add('lib').Str, '-I', $two.add('alt').Str, $tprog.Str,
        :!out, :!err, :env(env-with({})));
    my $two-info = run($*EXECUTABLE, '--precomp-info', :out, :!err,
                       :env(env-with({}))).out.slurp(:close);
    my $twice-entries = +$two-info.lines.grep(*.contains('lib/Twice.rakumod'));
    ok($twice-entries == 2,
       "one source under two search paths is two entries (got $twice-entries)");
    ok($two-info.contains('one entry per source file and search path'),
       "--precomp-info's footer names the search path as part of an entry's identity");

    # the serializer itself, over a file with a bit of everything
    my $rt = run-rakupp('--ast-roundtrip', $ROOT.add('t/fixtures/native-parity.raku').Str);
    ok($rt[1] == 0, 'the AST survives a serialize/deserialize round trip');
}

# ---- the CLI surface ---------------------------------------------------
# Goldens for every command-line spelling that works today, written BEFORE
# the v3 option-parser refactor (docs/dev/plans/CLI-PLAN.md, step 1) so the
# refactor has something to be measured against. Each pin is a behavior to
# PRESERVE; the position-dependence bugs the refactor fixes are deliberately
# not pinned here.
section('the CLI surface (goldens for the v3 parser refactor)');
{
    # Like run-rakupp, but stderr is part of the contract here.
    sub run-rakupp-err(*@args) {
        my $p = run($*EXECUTABLE, |@args, :out, :err);
        ($p.out.slurp(:close), $p.err.slurp(:close), $p.exitcode)
    }
    my $work = $*TMPDIR.add("rakupp-cli-$*PID");
    # Fresh every time: macOS keeps $*TMPDIR across runs, and a PID that comes
    # round again found an older run's jitcache/ here, which failed the
    # "writes nothing to the cache directory unasked" check below.
    run('rm', '-rf', $work.Str);
    mkdir $work;

    # -e, both spellings, and where the program's own args begin
    is(run-rakupp('-e', 'say 42')[0], "42\n", '-e CODE');
    is(run-rakupp('-esay 42')[0], "42\n", '-eCODE (glued)');
    is(run-rakupp('-e', 'say @*ARGS.join(",")', 'a', 'b')[0], "a,b\n",
       'args after the -e code reach @*ARGS');
    is(run-rakupp('-e', 'say @*ARGS.join(",")', '--', '-x')[0], "--,-x\n",
       'everything after the code is program args, -- included');

    # the perl line-loop clusters
    my $lines = $work.add('lines.txt'); $lines.spurt("a\nb\n");
    my $more  = $work.add('more.txt');  $more.spurt("c\n");
    is(run-rakupp('-n', '-e', 'say $_.uc', $lines.Str)[0], "A\nB\n", '-n -e loops over lines');
    is(run-rakupp('-ne', 'say $_.uc', $lines.Str)[0], "A\nB\n", '-ne cluster');
    is(run-rakupp('-pe', '$_ = $_ ~ "!"', $lines.Str)[0], "a!\nb!\n", '-pe prints $_ after the body');
    is(run-rakupp('-ne', 'say $_', $lines.Str, $more.Str)[0], "a\nb\nc\n", '-n merges multiple files');

    # the program arriving on stdin, both spellings
    {
        my $p = run($*EXECUTABLE, '-', :in, :out, :!err);
        $p.in.print("say 7\n"); $p.in.close;
        is($p.out.slurp(:close), "7\n", 'explicit - reads the program from stdin');
    }
    {
        my $p = run($*EXECUTABLE, :in, :out, :!err);
        $p.in.print("say 8\n"); $p.in.close;
        is($p.out.slurp(:close), "8\n", 'bare rakupp with stdin redirected runs it as a program');
    }

    # -I, both spellings
    my $mlib = $work.add('mlib'); mkdir $mlib;
    $mlib.add('CliM.rakumod').spurt: q:to/END/;
        unit module CliM;
        sub cli-m() is export { 'from-module' }
        END
    my $useprog = $work.add('use.raku');
    $useprog.spurt("use CliM;\nsay cli-m();\n");
    is(run-rakupp('-I', $mlib.Str, $useprog.Str)[0], "from-module\n", '-I PATH (separate)');
    is(run-rakupp("-I{$mlib.Str}", $useprog.Str)[0], "from-module\n", '-IPATH (attached)');

    # a script's flags are its own business
    my $argsee = $work.add('argsee.raku');
    $argsee.spurt("say \@*ARGS.join(',');\n");
    is(run-rakupp($argsee.Str, '--lint', '-h')[0], "--lint,-h\n",
       'flags after the program file pass through untouched');

    # --doc renders the pod and runs nothing past INIT, as Rakudo's does
    my $podp = $work.add('pod.raku');
    $podp.spurt("=begin pod\nHello Pod\n=end pod\nINIT say 'init';\nsay 'ran';\nEND say 'end';\n");
    is(run-rakupp('--doc', $podp.Str)[0], "init\nHello Pod\n", '--doc renders POD instead of running');

    # help / version / ffi-info
    my ($ho, $hx) = run-rakupp('--help');
    ok($hx == 0 && $ho.contains('Usage:') && $ho.contains('--exe'), '--help prints usage, exit 0');
    ok(run-rakupp('-h')[0] eq $ho, '-h is --help');
    # -v / --version: ONE line, because it is quoted into issues, CI logs and
    # tables. Release, the build it came from, the date, the platform. The
    # build id says "unknown" rather than guessing outside a git checkout, so
    # assert its SHAPE and let a stamped build assert the content.
    my ($vo, $vx) = run-rakupp('--version');
    ok($vx == 0 && $vo.starts-with('Raku++ '), '--version identifies itself');
    is($vo.lines.elems, 1, '--version is one line');
    # `Raku++ 3.28.0-6-gcb851ea-modified (2026-09-12) arm64-darwin`, or on a
    # release build `Raku++ 3.28.0 (2026-09-12) arm64-darwin`. A build id that
    # is NOT this release's tag cannot fold, and says so: `(build unknown, …)`.
    my $vm = $vo.trim ~~ /^ 'Raku++ ' $<rel>=[\d+ ['.' \d+]+] \S*
                           ' (' ['build ' <-[)]>+ ', ']? \d**4 '-' \d\d '-' \d\d ') ' \S+ $/;
    ok(?$vm, '--version: release, build, date, platform');
    # The release number is printed ONCE: `git describe` says "v3.28.0" where
    # project(VERSION) says "3.28.0", and the line folds the two together.
    ok($vm && !$vo.contains("(v{$vm<rel>}"),
       '--version does not repeat the release inside the build id');
    ok(run-rakupp('-v')[0] eq $vo, '-v is --version');
    # -V: the same identity, plus what only the binary itself can answer.
    my ($Vo, $Vx) = run-rakupp('-V');
    ok($Vx == 0 && $Vo.starts-with('Raku++ '), '-V identifies itself');
    ok($Vo.lines.elems > 1 && $Vo ne $vo, '-V is not -v');
    ok($Vo.contains('Home ') && $Vo.contains('raku.online'),
       '-V carries the project link');
    ok($Vo ~~ /^^ 'Build ' \s+ \S+ ', ' \d**4 '-' \d\d '-' \d\d $$/,
       '-V build line has commit and date');
    ok($Vo ~~ /^^ 'Target ' \s+ \S+ ', ' \S/,
       '-V target line has platform and compiler');
    ok($Vo ~~ /^^ 'FFI ' \s+ \S/, '-V names the FFI backend');
    # Which binary answered — the question a machine with two builds asks.
    ok($Vo ~~ /^^ 'Exe ' \s+ \S/, '-V names the binary that answered');
    ok(run-rakupp('--version-full')[0] eq $Vo, '--version-full is -V');
    ok(run-rakupp('--info')[0] eq $Vo, '--info is -V');
    # Camelia is ASCII whenever the output is captured — a pipe, a file, a CI
    # log, this harness — so every machine records the same bytes. The env knob
    # is the only way to see her through a pipe, which is what makes this
    # testable without a pty.
    ok($Vo.contains(Q[}i{]) && !$Vo.contains("\x[1F98B]"),
       '-V through a pipe draws Camelia in ASCII');
    {
        # The merged hash is deliberate: `:env(%*ENV, K => V)` drops the pair
        # here while Rakudo applies it — see TRIAGE.md (2026-09-12).
        my %env = %*ENV; %env<RAKUPP_UNICODE> = '1';
        my $p = run($*EXECUTABLE, '-V', :out, :!err, :env(%env));
        my $forced = $p.out.slurp(:close);
        ok($forced.contains("\x[1F98B]") && !$forced.contains(Q[}i{]),
           'RAKUPP_UNICODE=1 draws the butterfly even through a pipe');
        # …and the rest of the row is untouched: same label column, same version.
        ok($forced.lines[0].starts-with('Raku++  ') && $forced.lines[1..*] eqv $Vo.lines[1..*],
           'the butterfly changes that one glyph and nothing else');
    }
    # Every row's value in the same column, the name included: the first row is
    # a label and a value like the six below it, not a banner above them. It
    # was a banner once, one space wide, and nothing here noticed.
    ok($Vo.lines.grep({ .substr(8, 1) eq ' ' || .substr(0, 8) !~~ /^ \S+ \s* $/ }).elems == 0,
       '-V: one label column, every value at column 9');
    my ($fo, $fx) = run-rakupp('--ffi-info');
    ok($fx == 0 && $fo.chars > 0, '--ffi-info answers');

    # the single-dash long-option courtesy
    {
        my ($o, $e, $x) = run-rakupp-err('-version');
        ok($x == 0 && $o.starts-with('Raku++ ')
                   && $e.contains("treating '-version' as '--version'"),
           '-version is accepted as --version, with a note');
    }

    # -c: parse only
    is(run-rakupp('-c', '-e', 'say 42')[0], "Syntax OK\n", '-c -e, clean');
    my $cleanf = $work.add('clean.raku'); $cleanf.spurt("say 1;\n");
    is(run-rakupp('-c', $cleanf.Str)[0], "Syntax OK\n", '-c FILE, clean');
    {
        my ($o, $e, $x) = run-rakupp-err('-c', '-e', 'my $x = ;');
        ok($x == 2 && $e.contains('===SORRY!==='), '-c on a parse error: SORRY to stderr, exit 2');
    }

    # --lint: findings to stdout, summary to stderr, -q drops the summary
    {
        my ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'my $x = 1;');
        ok($x == 1 && $o.contains('[unused-variable]') && $e.contains('1 warning'),
           '--lint warns, exit 1, summary on stderr');
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'my $x = 1;', '-q');
        ok($x == 1 && $o.contains('[unused-variable]') && !$e.contains('warning'),
           '--lint -q keeps findings, drops the summary');
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'say 1');
        ok($x == 0, '--lint on a clean program exits 0');

        # numeric-op-on-string: the comparison rule's arithmetic half. `"a" + 1`
        # does not quietly become 1 — it cannot convert and DIES, possibly on a
        # branch nothing tests, which is why this is worth a warning.
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'say "a" + 1');
        ok($x == 1 && $o.contains('[numeric-op-on-string]') && $o.contains("concatenation is '~'"),
           'lint: numeric + on a string literal, and it names ~');
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'say "42" + 1');
        ok($x == 0, 'lint: a NUMERIC string literal in arithmetic is not flagged');
        # …and the empty string really does numify to 0, so it must stay silent
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'say "" + 1');
        ok($x == 0, 'lint: "" + 1 is 1 on both engines, not a finding');

        # exact-power: an exact Rat raised to a power that is not a small
        # literal builds (n+1)**n and n**n in full before becoming a Num. A
        # NOTE, since `$n` may not be an Int; quiet for a Num base, a small
        # literal power and an Int base.
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'my $n = 10; say (1 + 1/$n) ** $n');
        ok($o.contains('[exact-power]') && $o.contains('1e0'), 'lint: an exact Rat to a variable power is a note');
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'my $n = 10; say (1 + 1e0/$n) ** $n; say (1/3) ** 2; say 2 ** $n');
        ok(!$o.contains('[exact-power]'), 'lint: a Num base, a small literal power and an Int base are not');
    }

    # --rat=num: a decimal literal is a Num and a division gives one, in the
    # program and in its modules, with the source and the parsed-module cache
    # left alone; --rat=check runs the program as written and says where its
    # Rats come from; --rat=compare runs it both ways (RatNum.h).
    {
        my $prog = 'my $n = 4; my $h = 1 / $n; my $s = 0; $s += $_ * $h for ^3; say $s, " ", $s.^name, " ", 0.1 + 0.2 == 0.3';
        my ($o, $e, $x) = run-rakupp-err('-e', $prog);
        ok($x == 0 && $o eq "0.75 Rat True\n", 'without --rat, a division of Ints is a Rat');
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-e', $prog);
        ok($x == 0 && $o eq "0.75 Num False\n" && $e eq '', '--rat=num: the same program computes with Nums, and says nothing');
        my $p = run($*EXECUTABLE, '-e', $prog, :out, :!err, :env(%(|%*ENV, RAKUPP_RAT => 'num')));
        ok($p.out.slurp(:close) eq "0.75 Num False\n", 'RAKUPP_RAT=num is the same switch');
        ($o, $e, $x) = run-rakupp-err('--rat=off', '-e', $prog);
        ok($o eq "0.75 Rat True\n", '--rat=off: as written');
        ($o, $e, $x) = run-rakupp-err('--rat=sometimes', '-e', $prog);
        ok($x == 4 && $e.contains('--rat wants num, fat, check, compare or off'), '--rat with a value it does not know is a usage error');

        # every spelling of a Rat literal and of a division
        my %forms =
            '(7 / 2).raku'                        => '3.5e0',
            '("7" / 2).raku'                      => '3.5e0',
            '{ my $v = 12; $v /= 5; $v }().raku'  => '2.4e0',
            '0.25.raku'                           => '0.25e0',
            '<3/4>.raku'                          => '0.75e0',
            '<0.75>.^name'                        => 'NumStr',
            '½.raku'                              => '0.5e0',
            ':16<A.8>.raku'                       => '10.5e0',
            '(* / 4)(2).raku'                     => '0.5e0',
            '(2 / *)(4).raku'                     => '0.5e0',
            '((1, 2, 4) »/» 2).raku'              => '(0.5e0, 1e0, 2e0)',
            '{ my @m = 2, 4; (1, 2) »/« @m }().raku' => '(0.5e0, 0.5e0)',
            '(1, 2 X/ 4).raku'                    => '(0.25e0, 0.5e0).Seq',
            '(sub ($d = 0.5) { $d })().raku'      => '0.5e0',
            # …and what is not a Rat is not touched
            '((1+2i) / 2).raku'                   => '<0.5+1i>',
            '(7 div 2).raku'                      => '3',
            '(2 ** 10).raku'                      => '1024',
            '(6e0 / 4).raku'                      => '1.5e0',
            'sprintf("%.3f", 1 / 3)'              => '0.333';
        my @off;
        for %forms.sort -> (:key($src), :value($want)) {
            ($o, $e, $x) = run-rakupp-err('--rat=num', '-e', "say $src");
            @off.push("$src gave {$o.chomp}, not $want") unless $x == 0 && $o eq "$want\n";
        }
        ok(!@off, "--rat=num: {%forms.elems} spellings of a literal and of a division");
        diag($_) for @off;
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-e', 'my $z = 0; my $r = 1 / $z; say $r.^name');
        ok($o eq "Failure\n", '--rat=num: a division by zero is a Failure at the division, as a Num division is');

        # a unit that names Rat is left as written, and the main program says so
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-e', 'my Rat $x = 0.5; say $x.nude');
        ok($x == 0 && $o eq "(1 2)\n" && $e.contains('names Rat (line 1), so it runs as written'),
           '--rat=num: a program that names Rat runs as written, with one line saying why');
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-e', 'say "a Rat is exact: ", 0.5.raku');
        ok($o eq "a Rat is exact: 0.5e0\n" && $e eq '', '--rat=num: the word in a string names nothing');
        # …and so are a unit's divisions when it declares a `/` of its own
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-e',
            'class V { has $.x }; multi infix:</>(V $a, Int $n) { V.new(x => $a.x div $n) }; say (V.new(x => 9) / 2).x, " ", 0.5.raku');
        ok($x == 0 && $o eq "4 0.5e0\n", '--rat=num: a unit with its own infix:</> keeps its divisions, and its literals still change');

        # modules: switched in memory, kept when they name Rat, the cache untouched
        my $dir = $*TMPDIR.add("rakupp-suite-rat-$*PID");
        my $lib = $dir.add('lib');
        $lib.mkdir;
        $lib.add('RatGeom.rakumod').spurt: "unit module RatGeom;\nsub half(\$x) is export \{ \$x / 2 \}\nsub tenth() is export \{ 0.1 \}\n";
        $lib.add('RatMoney.rakumod').spurt: "unit module RatMoney;\nsub cents(Rat \$x) is export \{ (\$x * 100).Int \}\nsub price() is export \{ 19.99 \}\n";
        my $main = $dir.add('main.raku');
        $main.spurt: q:to/END/;
            use RatGeom;
            use RatMoney;
            my $a = 0;
            $a += half($_) for 1..3;
            say $a.raku, " ", tenth().raku, " ", cents(price());
            END
        my @run = '-I', $lib.Str, $main.Str;
        ($o, $e, $x) = run-rakupp-err(|@run);
        ok($x == 0 && $o eq "3.0 0.1 1999\n", 'a program and two modules, as written');
        ($o, $e, $x) = run-rakupp-err('--rat=num', |@run);
        ok($x == 0 && $o eq "3e0 0.1e0 1999\n" && $e eq '',
           '--rat=num reaches a module, and leaves the one that names Rat as written');
        ($o, $e, $x) = run-rakupp-err('--rat=num', |@run);
        ok($o eq "3e0 0.1e0 1999\n", '…and again with the modules read from the cache');
        ($o, $e, $x) = run-rakupp-err(|@run);
        ok($o eq "3.0 0.1 1999\n", '…which still holds them as written');

        # what a kept unit declared a Rat stays one, and takes the Num a switched
        # unit hands it: a parameter, an attribute, a variable
        $lib.add('RatBank.rakumod').spurt: q:to/END/;
            unit module RatBank;
            sub cents(Rat $x) is export { ($x * 100).Int ~ " " ~ $x.^name }
            class Account is export {
                has Rat $.balance;
                method add(Rat $d) { Account.new(balance => $!balance + $d) }
            }
            multi kind(Rat $x) is export { "rat" }
            multi kind(Num $x) is export { "num" }
            multi lone(Rat $x) is export { $x.^name }
            END
        my $bank = $dir.add('bank.raku');
        $bank.spurt: q:to/END/;
            use RatBank;
            my $p = 0.1 + 0.2;
            say cents(19.99), " ", cents($p);
            my $a = Account.new(balance => 10.5).add(0.25);
            say $a.balance.raku, " ", $a.balance.^name;
            say lone(0.5), " ", kind(0.5), " ", (try cents("x")) // "refused";
            END
        ($o, $e, $x) = run-rakupp-err('-I', $lib.Str, $bank.Str);
        ok($x == 0 && $o eq "1999 Rat 30 Rat\n10.75 Rat\nRat rat refused\n", 'a module with Rat parameters and a Rat attribute, as written');
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-I', $lib.Str, $bank.Str);
        ok($x == 0 && $o eq "1999 Rat 30 Rat\n10.75 Rat\nRat num refused\n",
           '--rat=num: its declared Rats stay Rats and take a Num; a multi with a Num sibling is left to dispatch');
        my $keptmain = $dir.add('keptmain.raku');
        $keptmain.spurt: "use RatGeom;\nmy Rat \$r = half(3);\n\$r = half(5);\nsay \$r.raku, ' ', \$r.^name;\n";
        ($o, $e, $x) = run-rakupp-err('--rat=num', '-I', $lib.Str, $keptmain.Str);
        ok($x == 0 && $o eq "2.5 Rat\n" && $e.contains('names Rat (line 2), so it runs as written'),
           '--rat=num: a declared Rat variable in a kept program takes a switched module\'s Num');

        # --rat=check: stdout as written; on stderr, where the Rats come from
        ($o, $e, $x) = run-rakupp-err('--rat=check', |@run);
        ok($x == 0 && $o eq "3.0 0.1 1999\n", '--rat=check: the program runs as written');
        contains-all($e, ['--rat=check: ' ~ $main.Str,
                          'Divisions that made a Rat', 'RatGeom line 2', '3 times', 'sub half($x) is export { $x / 2 }',
                          'Decimal literals, each one a Rat',
                          'Variables that held a Rat', 'Int once, then Rat 3 times',
                          'With --rat=num', '1 literal and 1 division give Nums',
                          'kept as written', 'it names Rat (line 2)',
                          'rakupp --rat=compare ' ~ $main.Str],
                     '--rat=check: the report names the division, the variable, and what each unit would get');
        ($o, $e, $x) = run-rakupp-err('--rat=check', '-e', 'my $s = 0; $s += $_ * 2 for ^5; say $s');
        ok($o eq "20\n" && $e.contains('--rat=num would change nothing'), '--rat=check: a program with no Rat is told so');
        ($o, $e, $x) = run-rakupp-err('--rat=check', '-e', 'my $t = now; my $d = now - $t; say 1');
        ok($e.contains('--rat=num would change nothing'), '--rat=check: an Instant is not one of the program\'s Rats');
        # the recorder sees a store inside a loop a kernel would have run
        ($o, $e, $x) = run-rakupp-err('--rat=check', '-e', 'my $h = 1 / 8; my $s = 0; for ^1000 -> $i { $s = $s + $i * $h }; say $s');
        ok($o eq "62437.5\n" && $e.contains('Int once, then Rat 1,000 times'), '--rat=check: every store in a hot loop is counted');

        # a variable's kinds are "then" only when each was held once, in turn;
        # one that goes back and forth is given as counts, with its Rat-to-Num steps
        ($o, $e, $x) = run-rakupp-err('--rat=check', '-e',
            'for ^4 { my $z = 1/3; $z = $z * $z for ^7; my $t = $z; }; my $w = 0.5; for ^3 { $w = 1; $w = 0.5 }; my $y = 1/3; $y = $y * $y for ^8; say 1');
        contains-all($e, ['Rat 24 times, Num 8 times, going from Rat to Num 4 times',
                          'Rat 4 times, Int 3 times, back and forth',
                          'Rat 6 times, then Num 3 times',
                          'A variable usually goes from Rat to Num because exact arithmetic needed'],
                     '--rat=check: a variable that goes back and forth is counted, not given as "then"');
        ($o, $e, $x) = run-rakupp-err('--rat=check', '-e', 'for ^4 { my $u = $_ %% 2 ?? 1/3 !! 1e0 }; say 1');
        ok($e.lines.grep(*.starts-with('  $u ')).join.ends-with('Rat 2 times, Num 2 times'),
           '--rat=check: a variable declared anew for each store has no changes to report');

        # $*RAT-OVERFLOW says what a Rat past its 64-bit denominator becomes: Num by
        # default, FatRat, Failure, Exception or CX::Warn, as Rakudo reads it. The
        # operands are variables: a literal expression is Rakudo's to fold first.
        my $over = 'my $one = 1; my $p = 2 ** 40; my $q = $one / $p; ';
        ($o, $e, $x) = run-rakupp-err('-e', $over ~ 'say ($q * $q).^name, " ", $*RAT-OVERFLOW.raku');
        ok($o eq "Num Num\n", 'a Rat past a 64-bit denominator is a Num, and $*RAT-OVERFLOW says so');
        ($o, $e, $x) = run-rakupp-err('-e', 'my $*RAT-OVERFLOW = FatRat; ' ~ $over ~
            'say ($q * $q).raku; say ($one / 2 ** 70).^name, " ", ($q / $p).^name, " ", ($q + $one / 3 ** 30).^name, " ", ((1/3) ** ($one * 50)).^name, " ", (2 ** -($one * 70)).^name, " ", ($q * $q + 1e0).^name, " ", ($one / 3).^name');
        ok($o eq "FatRat.new(1, 1208925819614629174706176)\nFatRat FatRat FatRat FatRat FatRat Num Rat\n",
           '$*RAT-OVERFLOW = FatRat: every result that overflows is exact, and one that fits is still a Rat');
        ($o, $e, $x) = run-rakupp-err('-e', $over ~ 'sub f { $q * $q }; { my $*RAT-OVERFLOW = FatRat; print f().^name, " " }; print f().^name, " "; PROCESS::<$RAT-OVERFLOW> = FatRat; say f().^name, " ", await(start { f().^name })');
        ok($o eq "FatRat Num FatRat FatRat\n", '$*RAT-OVERFLOW is dynamic: a block has it, the block\'s end does not, PROCESS sets it for every thread');
        ($o, $e, $x) = run-rakupp-err('-e', 'my $*RAT-OVERFLOW = Exception; ' ~ $over ~ 'my $r = try { $q * $q }; say $!.^name, " | ", $!.message');
        ok($o eq "X::AdHoc | Upgrading of Rat 1 / 1208925819614629174706176 not allowed\n", '$*RAT-OVERFLOW = Exception dies, with Rakudo\'s message');
        ($o, $e, $x) = run-rakupp-err('-e', 'my $*RAT-OVERFLOW = Failure; ' ~ $over ~ 'my $r = $q * $q; say $r.^name, " ", $r.exception.message');
        ok($o eq "Failure Upgrading of Rat 1 / 1208925819614629174706176 not allowed\n", '$*RAT-OVERFLOW = Failure fails');
        ($o, $e, $x) = run-rakupp-err('-e', 'my $*RAT-OVERFLOW = CX::Warn; ' ~ $over ~ 'say ($q * $q).^name');
        ok($o eq "Num\n" && $e.contains('Downgrading Rat 1 / 1208925819614629174706176 to Num'), '$*RAT-OVERFLOW = CX::Warn warns and gives the Num');

        # --rat=fat is that setting for the whole run, without touching the source
        my $harm = $dir.add('harmonic.raku');
        $harm.spurt: "my \$s = 0;\nfor 1..60 -> \$i \{ \$s += 1 / \$i \}\nsay \$s.^name, ' ', \$s.denominator // 'none';\n";
        ($o, $e, $x) = run-rakupp-err($harm.Str);
        ok($x != 0 || $o.starts-with('Num'), 'a sum of sixty fractions is a Num as written');
        ($o, $e, $x) = run-rakupp-err('--rat=fat', $harm.Str);
        ok($x == 0 && $o eq "FatRat 3230237388259077233637600\n" && $e eq '', '--rat=fat: the same sum is exact');
        ($o, $e, $x) = run-rakupp-err('--rat=fat', '-e', 'say $*RAT-OVERFLOW.raku; { my $*RAT-OVERFLOW = Num; ' ~ $over ~ 'say ($q * $q).^name }');
        ok($o eq "FatRat\nNum\n", '--rat=fat is the default the variable reads as, and a program that sets it is obeyed');
        my $fbin = $dir.add('harmonic-bin').Str;
        my $fc = run($*EXECUTABLE, '--rat=fat', '--exe', $harm.Str, '-o', $fbin, :out, :err);
        $fc.out.slurp(:close); $fc.err.slurp(:close);
        my $fb = run($fbin ~ ($*DISTRO.is-win ?? '.exe' !! ''), :out, :err);
        ok($fb.out.slurp(:close) eq "FatRat 3230237388259077233637600\n", '--rat=fat --exe: the binary keeps the setting');
        $fb.err.slurp(:close);

        # --rat=compare: the program as written, with Nums and exact; the times,
        # and whether each output agrees. The exact run needs a child that can
        # be stopped, which Windows does not give: it has the first two only.
        ($o, $e, $x) = run-rakupp-err('--rat=compare', '-e', 'say (1 / 4) + 1');
        ok($x == 0 && $o eq '' && $e.contains('running') && $e.contains('With --rat=num the output is the same (1 line).'),
           '--rat=compare: a program whose output is the same every way exits 0');
        ($o, $e, $x) = run-rakupp-err('--rat=compare', '-e', 'say 1; say 0.1 + 0.2');
        ok($x == 1 && $e.contains('With --rat=num the output differs in 1 of 2 lines, first at line 2:') &&
           $e.contains('as written   0.3') && $e.contains('--rat=num    0.30000000000000004'),
           '--rat=compare: a difference is shown, both sides, and exits 1');
        ($o, $e, $x) = run-rakupp-err('--rat=compare', '-e', 'my Rat $r = 0.5; say $r');
        ok($x == 0 && $e.contains('With --rat=num nothing changes: -e names Rat (line 1), so it runs as written.'),
           '--rat=compare: what --rat=num says of a kept program is relayed, not counted as its output');
        unless $*DISTRO.is-win {
            ($o, $e, $x) = run-rakupp-err('--rat=compare', '-e', 'say (1 / 4) + 1');
            ok($e.contains('three times') && $e.contains('With --rat=fat the output is the same (1 line).'),
               '--rat=compare: the exact run is the third');
            ($o, $e, $x) = run-rakupp-err('--rat=compare', $harm.Str);
            # (as written the sum is a Num, and asking it for a denominator dies)
            ok($x == 1 && $e.contains('With --rat=num nothing changes') &&
               $e.contains('With --rat=fat the exit status differs: 1 as written, 0.') &&
               $e.contains('With --rat=fat the output differs in 1 of 1 line, first at line 1:') &&
               $e.contains('--rat=fat    FatRat 3230237388259077233637600'),
               '--rat=compare: a sum that overflows as written is shown exact beside it');
            # a value squared in a loop doubles its digits each time round: the
            # exact run is stopped, and the other two are still compared
            ($o, $e, $x) = run-rakupp-err('--rat=compare', '-e',
                'my $x = 1 / 3; my $n = 0; for ^40 { $x = $x * $x + 1 / 7; $n++ }; say $n');
            ok($x == 0 && $e.contains('--rat=fat    stopped after 5.') && $e.contains('the exact arithmetic did not finish') &&
               $e.contains('With --rat=num the output is the same (1 line).') && !$e.contains('With --rat=fat'),
               '--rat=compare: an exact run that does not finish is stopped after five seconds, and said so');
        }

        # --exe: the program and the modules it embeds are compiled switched
        my $bin = $dir.add('main-bin').Str;
        my $c = run($*EXECUTABLE, '--rat=num', '--exe', '-I', $lib.Str, $main.Str, '-o', $bin, :out, :err);
        $c.out.slurp(:close); $c.err.slurp(:close);
        my $b = run($bin ~ ($*DISTRO.is-win ?? '.exe' !! ''), :out, :err);
        ok($b.out.slurp(:close) eq "3e0 0.1e0 1999\n", '--rat=num --exe: the binary computes with Nums, its module too');
        $b.err.slurp(:close);
        run('rm', '-rf', $dir.Str) unless $*DISTRO.is-win;
    }

    # --hints: the same finding at run time, once per line, on stderr only.
    {
        my $prog = 'my $n = 10 ** 4; say ((1 + 1/$n) ** $n).^name; say ((1 + 1/$n) ** $n).^name';
        my ($o, $e, $x) = run-rakupp-err('--hints', '-e', $prog);
        ok($x == 0 && $o eq "Num\nNum\n" && $e.lines.grep(*.starts-with('hint: line 1: an exact Rat raised to 10000')) == 1,
           '--hints: one hint for an exact Rat power that becomes a Num, stdout untouched');
        ($o, $e, $x) = run-rakupp-err('-e', $prog);
        ok($x == 0 && $o eq "Num\nNum\n" && !$e.contains('hint:'), 'without --hints, nothing on stderr');
        ($o, $e, $x) = run-rakupp-err('--hints', '-e', 'say (1/3) ** 50; say (1.5 ** 40).^name');
        ok(!$e.contains('hint:'), '--hints: a small exact power says nothing');

        # assignment-in-condition, and the idiom it must stay silent about
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'my $x = 0; if $x = 5 { say 1 }');
        ok($x == 1 && $o.contains('[assignment-in-condition]'),
           'lint: `if $x = 5` is the == typo');
        ($o, $e, $x) = run-rakupp-err('--lint', '-e', 'if my $x = 5 { say $x }');
        ok(!$o.contains('[assignment-in-condition]'),
           'lint: `if my $x = …` is a binding, not flagged');

        # duplicate-condition, and the impure case it must NOT judge
        ($o, $e, $x) = run-rakupp-err('--lint', '-e',
            'my $n = 1; if $n == 1 { say "a" } elsif $n == 1 { say "b" }');
        ok($x == 1 && $o.contains('[duplicate-condition]'),
           'lint: the same condition twice in one if/elsif chain');
        ($o, $e, $x) = run-rakupp-err('--lint', '-e',
            'sub f() { 1 }; if f() { say "a" } elsif f() { say "b" }');
        ok(!$o.contains('[duplicate-condition]'),
           'lint: two calls are not assumed to answer the same thing');
    }

    # -q / --quiet is ONE option, taken by every mode (issue #50): a mode's
    # own narration goes; its output, warnings and errors stay
    {
        is(run-rakupp('-q', '-e', 'say 42')[0], "42\n", '-q in run mode: the program is the output, untouched');
        my ($o, $e, $x) = run-rakupp-err('-c', '-q', '-e', 'say 42');
        ok($x == 0 && $o eq '' && $e eq '', '-c -q: a clean program prints nothing, exit 0');
        ($o, $e, $x) = run-rakupp-err('--quiet', '-c', '-e', 'my $x = ;');
        ok($x == 2 && $e.contains('===SORRY!==='), '-c --quiet keeps the error and its exit code');
        ($o, $e, $x) = run-rakupp-err('-q', '--ast', '-e', 'say 1');
        ok($x == 0 && $o eq run-rakupp('--ast', '-e', 'say 1')[0],
           '-q under --ast: the tree is the product, printed unchanged');
    }

    # --ast and its alias print the same tree
    my ($ao, $ax) = run-rakupp('--ast', '-e', 'say 1');
    ok($ax == 0 && $ao.chars > 0, '--ast prints a tree');
    ok(run-rakupp('--dump-ast', '-e', 'say 1')[0] eq $ao, '--dump-ast is the same tree');

    # --cpp emits C++
    my ($go, $gx) = run-rakupp('--cpp', '-e', 'say 1');
    ok($gx == 0 && $go.contains('#include'), '--cpp emits C++');

    # --highlight family: html default, ansi variant, flags compose either way
    my ($so, $sx) = run-rakupp('--highlight', '-e', 'say 42');
    ok($sx == 0 && $so.contains('<span'), '--highlight emits HTML by default');
    my $ansi = run-rakupp('--highlight', '--ansi', '-e', 'say 42')[0];
    ok($ansi.contains(27.chr), '--highlight --ansi emits ANSI');
    ok(run-rakupp('--ansi', '--highlight', '-e', 'say 42')[0] eq $ansi,
       'highlight flags compose in any order');
    ok(run-rakupp('--ansi', '-e', 'say 42')[0] eq $ansi, 'bare --ansi implies --highlight');

    # a mode with no source is a usage error, exit 4
    for <--exe --aot --bundle --ast --lint -c> -> $m {
        my ($o, $e, $x) = run-rakupp-err($m);
        ok($x == 4 && ($e.contains('Usage') || $o.contains('Usage')),
           "$m with no source: usage error, exit 4");
    }

    # the unknown-option banner (Rakudo-compatible: exit 0), and a missing file
    {
        my ($o, $e, $x) = run-rakupp-err('-Z');
        ok($x == 0 && $e.contains('Illegal option -Z'), 'unknown option: banner, exit 0');
        ($o, $e, $x) = run-rakupp-err('/no/such/file.raku');
        ok($x == 1 && $e.contains('Could not open'), 'missing file: error, exit 1');
        ($o, $e, $x) = run-rakupp-err('--precomp-modules=bogus');
        ok($x == 4 && $e.contains('Usage'), '--precomp-modules=bogus: usage error, exit 4');
    }

    # rat-roundtrip: off, Num.Rat is Rakudo's (absolute 1e-6: 1e-5 is 1/99999,
    # 1e-6 is 0); on, from the env var or the saved setting, no epsilon means 0
    {
        my $cfg = $work.add('rat.config');
        sub rat-run(*%extra) {
            my %e = %*ENV; %e<RAKUPP_RAT_ROUNDTRIP>:delete; %e<RAKUPP_CONFIG> = $cfg.Str;
            %e{.key} = .value for %extra;
            my $p = run($*EXECUTABLE, '-e',
                'say (1e-5, 1e-6, pi).map(*.Rat.nude.join("/")).join(" "), " ", pi.Rat(1e-6).nude.join("/")',
                :out, :!err, :env(%e));
            $p.out.slurp(:close)
        }
        my $rakudo = "1/99999 0/1 355/113 355/113\n";
        my $round  = "1/100000 1/1000000 245850922/78256779 355/113\n";
        ok(rat-run() eq $rakudo, 'Num.Rat by default: Rakudo\'s absolute 1e-6');
        ok(rat-run(:RAKUPP_RAT_ROUNDTRIP<1>) eq $round, 'RAKUPP_RAT_ROUNDTRIP=1: the round-trip fraction; an explicit epsilon still wins');
        my $set = run($*EXECUTABLE, '--rat-roundtrip=on', :out, :!err, :env(%(%*ENV, RAKUPP_CONFIG => $cfg.Str)));
        $set.out.slurp(:close);
        ok($set.exitcode == 0 && $cfg.slurp.contains('rat-roundtrip = on'), '--rat-roundtrip=on saves the setting');
        ok(rat-run() eq $round, 'the saved setting turns it on');
        ok(rat-run(:RAKUPP_RAT_ROUNDTRIP<0>) eq $rakudo, 'RAKUPP_RAT_ROUNDTRIP=0 overrides the saved setting');
        my ($o, $e, $x) = run-rakupp-err('--rat-roundtrip=bogus');
        ok($x == 4 && $e.contains('Usage'), '--rat-roundtrip=bogus: usage error, exit 4');
    }

    # a program named by a URL, fetched with curl — offline: file:// is a URL
    # curl reads, and a stand-in curl on PATH shows what a GitHub page becomes
    {
        sub file-url(IO::Path $p) { 'file://' ~ ($WIN ?? '/' !! '') ~ $p.absolute.subst('\\', '/', :g) }
        my $prog = $work.add('from-url.raku');
        $prog.spurt: 'say $?FILE; say @*ARGS.join(",");' ~ "\n";
        my $url = file-url($prog);
        my ($o, $e, $x) = run-rakupp-err($url, 'a', 'b');
        ok($x == 0 && $o eq "$url\na,b\n", 'a file:// URL runs; $?FILE is the URL, the arguments follow it');
        ok(run-rakupp('-c', $url)[0] eq "Syntax OK\n", '-c checks a program at a URL');
        ($o, $e, $x) = run-rakupp-err(file-url($work.add('no-such.raku')));
        ok($x == 1 && $e.starts-with('Could not fetch file://') && $e.contains('curl:'),
           'a URL curl cannot fetch: its error, exit 1');
        ($o, $e, $x) = run-rakupp-err('http://example.invalid/x.raku');
        ok($x == 1 && $e.starts-with('Will not run http://') && $e.contains('https://'),
           'plain http is refused before anything is fetched');
        my $page = $work.add('page.html');
        $page.spurt("\n<!DOCTYPE html>\n<html><body>say 1</body></html>\n");
        ($o, $e, $x) = run-rakupp-err(file-url($page));
        ok($x == 1 && $e.contains('a web page, not a program') && $o eq '',
           'a URL that serves a web page is refused, not parsed');
        ($o, $e, $x) = run-rakupp-err('--watch', $url);
        ok($x == 4 && $e.contains('not -e code, stdin or a URL'), '--watch refuses a URL');
        if $WIN {
            skip('program URL: a stand-in curl is a /bin/sh script, POSIX-only in this gate');
            skip('program URL: no curl on PATH — the PATH spelling is POSIX-only in this gate');
        }
        else {
            my $bin = $work.add('fake-curl-bin');
            $bin.mkdir;
            $bin.add('curl').spurt: "#!/bin/sh\nfor a; do last=\$a; done\necho \"say '\$last'\"\n";
            $bin.add('curl').chmod(0o755);
            my %env = %*ENV;
            %env<PATH> = "{$bin.absolute}:{%*ENV<PATH>}";
            my $p = run($*EXECUTABLE, 'https://github.com/o/r/blob/main/ex/x.raku?plain=1#L3', :out, :err, :%env);
            ok($p.out.slurp(:close) eq "https://github.com/o/r/raw/main/ex/x.raku\n" && $p.err.slurp(:close) eq '',
               'a GitHub file page is fetched as the file: /blob/ becomes /raw/, no query or fragment');
            $p = run($*EXECUTABLE, 'https://example.org/x.raku', :out, :err, :env(%(|%env, PATH => '/nonexistent')));
            $p.out.slurp(:close);
            ok($p.exitcode == 1 && $p.err.slurp(:close).contains('curl did not run'), 'no curl on PATH: says so');
        }
    }

    # -M / -m — load a module before the program (v3 CLI step 3)
    {
        my @I = ('-I', $mlib.Str);
        is(run-rakupp(|@I, '-M', 'CliM', '-e', 'say cli-m()')[0], "from-module\n",
           '-M MODULE (separate)');
        is(run-rakupp(|@I, '-MCliM', '-e', 'say cli-m()')[0], "from-module\n",
           '-MMODULE (glued)');
        is(run-rakupp(|@I, '-m', 'CliM', '-e', 'say cli-m()')[0], "from-module\n",
           '-m is the Perl-style alias');
        $mlib.add('CliN.rakumod').spurt: q:to/END/;
            unit module CliN;
            sub cli-n() is export { 'second' }
            END
        is(run-rakupp(|@I, '-M', 'CliM', '-M', 'CliN', '-e', 'say cli-m() ~ cli-n()')[0],
           "from-modulesecond\n", '-M is repeatable');
        is(run-rakupp('-c', |@I, '-M', 'CliM', '-e', 'say cli-m()')[0], "Syntax OK\n",
           '-c composes with -I and -M');
        my $ml = $work.add('mlines.txt'); $ml.spurt("x\ny\n");
        is(run-rakupp(|@I, '-M', 'CliM', '-ne', 'say cli-m()', $ml.Str)[0],
           "from-module\nfrom-module\n", '-M sits outside the -n loop');
        my ($o, $e, $x) = run-rakupp-err('--ast', '-M', 'CliM', '-e', 'say 1');
        ok($x == 0 && $e.contains('Illegal option -M'),
           '--ast is a source tool: -M is illegal there');
        # line numbers must not shift: a parse error on line 2 still says line 2
        # (the use-prefix joins the program's own first line)
        my $errf = $work.add('lineno.raku');
        $errf.spurt("my \$x = 1;\nmy \$y = ;\n");
        ($o, $e, $x) = run-rakupp-err(|@I, '-M', 'CliM', $errf.Str);
        ok($e.contains('line 2'), '-M does not shift error line numbers');
    }

    # -a / -F / -l / -0777 / -0 — the perl family completed (v3 CLI step 4)
    {
        my $ab  = $work.add('ab.txt');  $ab.spurt("a b\nc d\n");
        my $csv = $work.add('c.csv');   $csv.spurt("a,b\nc,d\n");
        my $tsv = $work.add('t.tsv');   $tsv.spurt("a\tb\n");
        is(run-rakupp('-a', '-e', 'say @F[1]', $ab.Str)[0], "b\nd\n", '-a implies -n');
        is(run-rakupp('-lane', 'say @F[1]', $ab.Str)[0], "b\nd\n", '-lane clusters (l is a no-op)');
        is(run-rakupp('-F,', '-ane', 'say @F[1]', $csv.Str)[0], "b\nd\n", '-F, literal separator');
        is(run-rakupp('-F\t', '-ane', 'say @F[1]', $tsv.Str)[0], "b\n", '-F\t escape means TAB');
        is(run-rakupp('-F,', '-e', 'say @F[0]', $csv.Str)[0], "a\nc\n", '-F implies -a implies -n');
        my $num = $work.add('n.txt'); $num.spurt("a1b22c\n");
        is(run-rakupp('-F/\d+/', '-ane', 'say @F.join("|")', $num.Str)[0], "a|b|c\n",
           '-F/…/ is a Raku regex separator');
        my $s1 = $work.add('s1.txt'); $s1.spurt("x\ny\n");
        my $s2 = $work.add('s2.txt'); $s2.spurt("z\n");
        is(run-rakupp('-0777', '-ne', 'print $_.chars ~ ","', $s1.Str, $s2.Str)[0], "4,2,",
           '-0777: one record per file');
        is(run-rakupp('-0777', '-pe', '$_ = $_.subst("\n", ".", :g)', $s1.Str, $s2.Str)[0], "x.y.z.",
           '-0777 -p prints records raw');
        {   # NUL records in, one per line out (records arrive chomped).
            # Written straight to the child's stdin rather than through a
            # `printf | rakupp` pipeline: no shell means no quoting of a NUL
            # through two layers, and it works where /bin/sh does not.
            my $p = run($*EXECUTABLE.absolute, '-0ne', 'say "[$_]"', :in, :out, :!err);
            $p.in.write("aa\0bb\0".encode('latin-1'));
            $p.in.close;
            is($p.out.slurp(:close), "[aa]\n[bb]\n", '-0: NUL-separated records');
        }
        # the perl differentials, where perl is present (the plan's own gate)
        my $perl = which('perl');
        if $perl {
            my $pl = run($perl, '-lane', 'print $F[1]', $ab.Str, :out, :!err).out.slurp(:close);
            is(run-rakupp('-lane', 'say @F[1]', $ab.Str)[0], $pl, 'differential: -lane matches perl');
            my $ps = run($perl, '-0777', '-pe', 's/\n/./g', $s1.Str, $s2.Str, :out, :!err).out.slurp(:close);
            is(run-rakupp('-0777', '-pe', '$_ = $_.subst("\n", ".", :g)', $s1.Str, $s2.Str)[0], $ps,
               'differential: -0777 -p matches perl');
        }
        else {
            skip('perl differential: -lane (no perl on PATH)');
            skip('perl differential: -0777 -p (no perl on PATH)');
        }
    }

    # -i[.ext] — in-place editing (v3 CLI step 5). File contents are the
    # assertions here, never captured stdout: an edit that leaks to stdout
    # prints exactly what a working edit prints (that ambiguity hid the
    # $*OUT-rebind interpreter bug this step found).
    {
        my $e1 = $work.add('e1.txt'); $e1.spurt("aa\nba\n");
        my $e2 = $work.add('e2.txt'); $e2.spurt("ca\n");
        my ($o, $x) = run-rakupp('-pi', '-e', '$_ = $_.subst("a", "X")', $e1.Str, $e2.Str);
        ok($o eq '' && $x == 0 && $e1.IO.slurp eq "Xa\nbX\n" && $e2.IO.slurp eq "cX\n",
           '-pi edits every file in place, nothing on stdout');
        my $g = $work.add('g.txt'); $g.spurt("aa\n");
        run-rakupp('-pi.bak', '-e', '$_ = $_.subst("a", "Y")', $g.Str);
        ok($g.IO.slurp eq "Ya\n" && ($g.Str ~ '.bak').IO.slurp eq "aa\n",
           '-pi.bak keeps the original as the backup');
        my $k = $work.add('k.txt'); $k.spurt("k1\nk2\n");
        run-rakupp('-ni', '-e', 'say $_.uc', $k.Str);
        ok($k.IO.slurp eq "K1\nK2\n", '-n -i: explicit say goes to the file');
        my $w7 = $work.add('w7.txt'); $w7.spurt("x\ny\n");
        run-rakupp('-0777', '-pi', '-e', '$_ = $_.subst("\n", "|", :g)', $w7.Str);
        ok($w7.IO.slurp eq "x|y|", '-0777 -pi: whole-file transform in place');
        my ($ro, $re, $rx) = run-rakupp-err('-pi', '-e', '1');
        ok($rx == 1 && $re.contains('requires file arguments'),
           '-i with no files is refused (perl would read stdin)');
        ($ro, $re, $rx) = run-rakupp-err('-i', '-e', '1', $g.Str);
        ok($rx == 4 && $re.contains('only meaningful'),
           '-i without -n/-p is refused (perl silently ignores it)');
        my $h5 = $work.add('h5.txt'); $h5.spurt("dd\n");
        ($ro, $re, $rx) = run-rakupp-err('-pi', '-e', '$_ = $_.subst("d", "D")',
                                         $work.add('nosuch.txt').Str, $h5.Str);
        ok($rx == 1 && $re.contains("Can't open") && $h5.IO.slurp eq "Dd\n",
           'an unopenable file is reported and skipped; the rest are edited; exit 1');
        # the current file is visible as $*ARGV
        my $v5 = $work.add('v5.txt'); $v5.spurt("z\n");
        run-rakupp('-ni', '-e', 'say $*ARGV.IO.basename ~ ":" ~ $_', $v5.Str);
        ok($v5.IO.slurp eq "v5.txt:z\n", '$*ARGV names the file being edited');
        # differential: same edit under perl, byte-identical files and backups
        my $perl5 = which('perl');
        if $perl5 {
            my $q1 = $work.add('q1.txt'); $q1.spurt("aa\nba\n");
            my $q2 = $work.add('q2.txt'); $q2.spurt("aa\nba\n");
            run($perl5, '-pi.orig', '-e', 's/a/Z/', $q1.Str, :!out, :!err);
            run-rakupp('-pi.orig', '-e', '$_ = $_.subst("a", "Z")', $q2.Str);
            ok($q1.IO.slurp eq $q2.IO.slurp
               && ($q1.Str ~ '.orig').IO.slurp eq ($q2.Str ~ '.orig').IO.slurp,
               'differential: -pi.orig matches perl, files and backups');
        }
        else {
            skip('perl differential: -pi.orig (no perl on PATH)');
        }
    }

    # --profile — routine-level wall-time profiling (v3 CLI step 6). fib(15)
    # makes the call count DETERMINISTIC: 2·F(16)−1 = 1973 — an exact number,
    # not a smoke check.
    {
        my $fp = $work.add('fib15.raku');
        $fp.spurt(q:to/END/);
            sub fib($n) { $n < 2 ?? $n !! fib($n-1) + fib($n-2) }
            say fib(15);
            END
        my ($po, $pe, $px) = run-rakupp-err('--profile', $fp.Str);
        ok($px == 0 && $po eq "610\n"
           && $pe.contains('Profile') && $pe.contains('fib') && $pe.contains('1973'),
           '--profile: table on stderr, exact call count, clean exit');
        ok(run-rakupp($fp.Str)[0] eq $po,
           'a profiled run\'s program output is byte-identical to an unprofiled one');
        my $pj = $work.add('prof.json');
        run-rakupp('--profile=' ~ $pj.Str, $fp.Str);
        ok($pj.IO.e && $pj.IO.slurp.contains('"name": "fib"')
                    && $pj.IO.slurp.contains('"calls": 1973'),
           '--profile=FILE.json writes the JSON form');
        # multi candidates share a name; each row says which one it is
        my $mp = $work.add('prof-multi.raku');
        $mp.spurt(q:to/END/);
            multi qs()        { () }
            multi qs($p, *@r) { |qs(|@r.grep(* < $p)), $p, |qs(|@r.grep(* >= $p)) }
            class C { multi method m(Int $x) { 1 }; multi method m(Str:D $s) { 2 } }
            say qs(3, 1, 2); C.m(1); C.m('a');
            END
        my ($mo, $me, $mx) = run-rakupp-err('--profile', $mp.Str);
        ok($mx == 0 && $me.contains('multi qs() (') && $me.contains('prof-multi.raku:1)')
                    && $me.contains('multi qs($p, *@r) (') && $me.contains('prof-multi.raku:2)')
                    && $me.contains('multi m(Int $x)') && $me.contains('multi m(Str:D $s)'),
           '--profile: each multi candidate is its own row, with its signature and line');
        my ($xo, $xe, $xx) = run-rakupp-err('--lint', '--profile', '-e', '1');
        ok($xx == 0 && $xe.contains('Illegal option --profile'),
           '--profile outside run mode is illegal');
    }

    # ---- the borrowed flags (docs/dev/plans/CLI-BORROW-PLAN.md, batch 1) ----
    # -x: perl's "skip until the #! line", for a program embedded in a mail
    {
        my $mail = $work.add('mail.txt');
        $mail.spurt("From: someone\nSubject: a script\n\n#!/usr/bin/env raku\nsay 'from-mail';\nsay \$?LINE;\n");
        is(run-rakupp('-x', $mail.Str)[0], "from-mail\n6\n",
           '-x skips to the #! line, and line numbers still match the file');
        my ($o, $e, $x) = run-rakupp-err('-x', $lines.Str);
        ok($x == 2 && $e.contains('No Raku script found'), '-x with no #! line is refused');
        ($o, $e, $x) = run-rakupp-err('-x', '-e', 'say 1');
        ok($x == 4 && $e.contains('-x'), '-x with -e is refused');
        is(run-rakupp('-c', '-x', $mail.Str)[0], "Syntax OK\n", '-x composes with -c');
    }

    # --seed: a pinned run reproduces; a bare --seed says what it picked
    {
        my @rp = '-e', 'say rand; say (1..1000).pick(3); say (1..20).roll(3)';
        my $a = run-rakupp('--seed=42', |@rp)[0];
        ok($a eq run-rakupp('--seed=42', |@rp)[0], '--seed=N reproduces rand, pick and roll');
        ok($a ne run-rakupp('--seed=43', |@rp)[0], 'a different seed differs');
        my ($o, $e, $x) = run-rakupp-err('--seed', |@rp);
        ok($x == 0 && $e ~~ /'--seed=' \d+/, 'bare --seed announces the seed it picked');
        $e ~~ /'--seed=' (\d+)/;
        my $picked = ~$0;
        ok($o eq run-rakupp("--seed=$picked", |@rp)[0], 'and rerunning with it reproduces the run');
        ok(run-rakupp('--seed=1', '-e', 'srand(7); say rand')[0] eq run-rakupp('-e', 'srand(7); say rand')[0],
           'an explicit srand still wins');
        is(run-rakupp('--seed=5', '-e', 'my @p = (^3).map({ start { rand } }); my @v = await @p; say @v.unique.elems')[0],
           "3\n", 'worker threads draw distinct sequences under one seed');
        ok(run-rakupp-err('--seed=x', '-e', '1')[2] == 4, '--seed wants a number');
        ok(run-rakupp-err('--lint', '--seed=1', '-e', '1')[1].contains('Illegal option --seed'),
           '--seed outside a run is illegal');
    }

    # --sandbox: the flag at the command line (t/sandbox/run.raku is its gate)
    {
        my ($o, $e, $x) = run-rakupp-err('--sandbox', '-e', 'say 6 * 7; slurp $*PROGRAM');
        ok($o eq "42\n" && $x != 0 && $e.contains('slurp is not allowed in the sandbox: it needs read access'),
           '--sandbox computes and refuses a file read');
        is(run-rakupp('--sandbox', '-e', 'say %*ENV.elems')[0], "0\n", '--sandbox hides the environment');
        ok(run-rakupp-err('--lint', '--sandbox', '-e', '1')[1].contains('Illegal option --sandbox'),
           '--sandbox outside a run is illegal');
        ok(run-rakupp-err('--sandbox', '--jit', '-e', '1')[2] == 4, '--sandbox refuses --jit');
    }

    # --detect-races: the race detector by flag (t/race-detect/run.raku is its gate)
    {
        my ($o, $e, $x) = run-rakupp-err('--detect-races', '-e',
            'my $n = 0; await (^2).map: { start { $n++ for ^2_000 } }; say "done"');
        ok($o eq "done\n" && $x == 66 && $e.contains('rakupp: data race on $n'),
           '--detect-races reports a race on stderr and exits 66, stdout untouched');
        ($o, $e, $x) = run-rakupp-err('--detect-races', '-e',
            'my $n = 0; my $l = Lock.new; await (^2).map: { start { $l.protect({ $n++ }) for ^2_000 } }; say $n');
        ok($o eq "4000\n" && $x == 0 && !$e.contains('data race'), '--detect-races: a Lock orders the accesses, silence');
        is(run-rakupp('--detect-races', '-e', 'say %*ENV<RAKUPP_RACE>:exists')[0], "False\n",
           "--detect-races leaves the program's environment, and so its child processes, alone");
        ok(run-rakupp-err('--lint', '--detect-races', '-e', '1')[1].contains('Illegal option --detect-races'),
           '--detect-races outside a run is illegal');
        ok(run-rakupp-err('--detect-races', '--jit', '-e', '1')[2] == 4, '--detect-races refuses --jit');
        # (from RAKUPP_OPT the re-run must take the OS's argv: the merged one has no null at its end)
        my $p = run($*EXECUTABLE, '-e', 'my $n = 0; await (^2).map: { start { $n++ for ^2_000 } }',
                    :out, :err, :env(%(|%*ENV, RAKUPP_OPT => '--detect-races')));
        $p.out.slurp(:close);
        ok($p.err.slurp(:close).contains('rakupp: data race on $n') && $p.exitcode == 66,
           'RAKUPP_OPT=--detect-races reports as the flag does');
    }

    # --stack-size: the recursion ceiling, exposed
    #
    # 128M, not the 64M this was written with. What the pair below proves is
    # that the flag is HONOURED — a bigger stack takes more frames, and the
    # guard fires instead of the process taking SIGSEGV. The frame COUNT that
    # fits is not the contract, and 64M was calibrated on arm64, where 1000
    # frames needed 44M at the time. x86_64 frames are wider: the same tree
    # needed ~60M there, so 64M cleared it by a hair on macOS-x86_64 and not at
    # all on linux-x86_64, which is the one runner this failed on
    # (linux-aarch64 and macos-universal, both arm64, passed throughout). It
    # passed on linux-x86_64 as late as 2026-09-14 and drifted over the line by
    # 2026-09-22 on ordinary frame growth, which is a knife-edge number failing,
    # not a ceiling being breached.
    #
    # The frames are cheaper since: splitting the declaration cases out of exec
    # and the construction cases out of eval took 1000 frames from 44M to 28M on
    # arm64. The line stays at 128M anyway. It was never the frame count that
    # was worth asserting, and re-tightening it would only rebuild the
    # knife-edge that made three pushes red.
    #
    # The sub works in Nums: a closed integer sub runs on the int64 kernel,
    # whose frames are so small that 8000 of them fit in 64M — these lines
    # are about the interpreter's frames.
    {
        my @deep = '-e', 'sub f($n) { $n == 0 ?? 0e0 !! 1e0 + f($n-1) }; say f(+@*ARGS[0])';
        is(run-rakupp('--stack-size=128M', |@deep, '1000')[0], "1000\n", '--stack-size=128M: 1000 frames fit');
        my ($o, $e, $x) = run-rakupp-err('--stack-size=64', |@deep, '8000');
        ok($x == 1 && $e.contains('Too many levels of recursion'),
           '--stack-size=64 (MiB): 8000 frames do not, and the guard fires rather than SIGSEGV');
        is(run-rakupp(|@deep, '8000')[0], "8000\n", 'the default 1 GiB takes them');
        ok(run-rakupp-err('--stack-size=abc', '-e', '1')[2] == 4, '--stack-size wants a size');
        ok(run-rakupp-err('--stack-size=100K', '-e', '1')[2] == 4, 'and at least 1M of it');
        ok(run-rakupp-err('--exe', '--stack-size=64M', '-e', '1')[1].contains('Illegal option --stack-size'),
           '--stack-size outside a run is illegal');
    }

    # --env-file: defaults into the environment; the shell's own values win
    {
        my $envf = $work.add('t.env');
        $envf.spurt(q:to/END/);
            # a comment
            PLAIN=hello world
            QUOTED="a\\tb"
            export SINGLE='keep $this'
            TRAIL=value # trailing comment
            CLI_KEEP=from-file
            END
        my %e = %*ENV; %e<CLI_KEEP> = 'from-shell';
        my $p = run($*EXECUTABLE, '--env-file=' ~ $envf.Str, '-e',
                    'say %*ENV<PLAIN QUOTED SINGLE TRAIL CLI_KEEP>.join("|")', :out, :!err, :env(%e));
        is($p.out.slurp(:close), "hello world|a\tb|keep \$this|value|from-shell\n",
           '--env-file: plain, quoted, export, trailing comment; the shell wins');
        my ($o, $e, $x) = run-rakupp-err('--env-file=' ~ $work.add('nope.env').Str, '-e', '1');
        ok($x == 4 && $e.contains('cannot open'), 'a missing env file is an error');
        $envf.spurt("1BAD=x\n");
        ($o, $e, $x) = run-rakupp-err('--env-file', $envf.Str, '-e', '1');
        ok($x == 4 && $e.contains(':1:'), 'a bad line is reported with its number');
        # RAKULIB from the file reaches the module loader (with no RAKULIB in
        # the shell, since the shell's would win)
        $envf.spurt("RAKULIB={$mlib.Str}\n");
        my %noLib = %*ENV; %noLib<RAKULIB>:delete;
        $p = run($*EXECUTABLE, '--env-file=' ~ $envf.Str, '-e', 'use CliM; say cli-m()',
                 :out, :!err, :env(%noLib));
        is($p.out.slurp(:close), "from-module\n", 'RAKULIB set from the file is seen by the loader');
    }

    # RAKUPP_OPT: standing options from the environment — options only
    {
        my %e = %*ENV; %e<RAKUPP_OPT> = "-I {$mlib.Str} -M CliM";
        my $p = run($*EXECUTABLE, '-e', 'say cli-m()', :out, :!err, :env(%e));
        is($p.out.slurp(:close), "from-module\n", 'RAKUPP_OPT prepends -I and -M');
        %e<RAKUPP_OPT> = '-e "say 1"';
        $p = run($*EXECUTABLE, '-e', 'say 2', :out, :err, :env(%e));
        my $po = $p.out.slurp(:close);
        my $pe = $p.err.slurp(:close);
        ok($p.exitcode == 4 && $pe.contains('RAKUPP_OPT') && $pe.contains("'-e'"),
           'RAKUPP_OPT may not carry a program');
        %e<RAKUPP_OPT> = '-I "a dir with spaces" -q';
        $p = run($*EXECUTABLE, '-c', '-e', 'say 2', :out, :!err, :env(%e));
        is($p.out.slurp(:close), '', 'a quoted token keeps its spaces; -q from the environment is honoured');
    }

    # --color / NO_COLOR: an uncaught error's frames, and the REPL
    {
        my $prog = 'sub f { die "boom" }; f';
        ok(run-rakupp-err('--color=always', '-e', $prog)[1].contains(27.chr),
           '--color=always colours the backtrace even into a pipe');
        my $plain = run-rakupp-err('--color=never', '-e', $prog)[1];
        ok(!$plain.contains(27.chr) && $plain.contains('boom'), '--color=never: no escapes');
        ok(run-rakupp-err('--color=sometimes', '-e', '1')[2] == 4, '--color wants auto, always or never');
        # the REPL, driven through RAKUPP_REPL=1: colour is its default
        my %e = %*ENV; %e<RAKUPP_REPL> = '1'; %e<RAKUPP_HISTORY> = '';
        %e<NO_COLOR>:delete; %e<RAKUPP_COLOR>:delete;
        sub repl-out(@args, %env) {
            my $p = run($*EXECUTABLE, '-q', |@args, :in, :out, :!err, :env(%env));
            $p.in.print("1 + 1\n"); $p.in.close;
            $p.out.slurp(:close)
        }
        my $c = repl-out([], %e);
        ok($c.contains('2') && $c.contains(27.chr), 'the REPL colours its prompt and echo by default');
        %e<NO_COLOR> = '1';
        my $n = repl-out([], %e);
        ok($n.contains('2') && !$n.contains(27.chr), 'NO_COLOR: the REPL prompts and answers without escapes');
        %e<NO_COLOR>:delete;
        my $v = repl-out(['--color=never'], %e);
        ok($v.contains('2') && !$v.contains(27.chr), '--color=never reaches the REPL');
    }

    # ---- the borrowed flags, batch 2 ----
    # --json: -c and --lint findings as data
    {
        is(run-rakupp('-c', '--json', '-e', 'say 1')[0], "[]\n", '-c --json: the empty list is the verdict');
        my ($o, $e, $x) = run-rakupp-err('-c', '--json', '-e', 'my $x = ;');
        ok($x == 2 && $o.contains('"rule": "parse-error"') && $o.contains('"severity": "error"') && $e eq '',
           '-c --json: a parse error is a finding on stdout, nothing on stderr');
        ($o, $e, $x) = run-rakupp-err('-c', '--json', '-e', 'say $nope');
        ok($x == 1 && $o.contains('"rule": "undeclared-variable"') && $o.contains('$nope'),
           '-c --json: an undeclared variable is a finding');
        my $lf = $work.add('lint.raku');
        $lf.spurt("my \$x = 1;\nmy \$y = 2;\nsay 1;\n");
        ($o, $e, $x) = run-rakupp-err('--lint', '--json', $lf.Str);
        ok($x == 1 && $o.starts-with('[') && $o.contains('"line": 1') && $o.contains('"line": 2')
                   && $o.contains('"rule": "unused-variable"'),
           '--lint --json: one object per finding, the exit code as before');
        ok($o.contains('"file": "' ~ $lf.Str ~ '"'), 'each finding names its file');
        ok(run-rakupp-err('--json', '-e', '1')[1].contains('Illegal option --json'),
           '--json outside -c and --lint is illegal');
    }

    # --jit: the flag surface. Whether a loop actually tiers up is t/jit/run.raku's
    # job; what is pinned HERE is that the option parses the same way everywhere,
    # that a bad spec word teaches the grammar rather than being ignored, and —
    # the one that matters most — that the DEFAULT is off, so a plain run reaches
    # none of it.
    {
        my $jdir = $work.add('jitcache');
        my %e = %*ENV; %e<RAKUPP_JIT_DIR> = $jdir.Str;
        # The interpreter's own loop kernels (IntKernel.cpp) run a loop this
        # plain before a tier-up is ever asked for, so the JIT is left nothing
        # to compile; t/jit/run.raku turns them off for its lanes too.
        %e<RAKUPP_NO_KERNELS> = 1;
        sub jit-run(*@a) {
            my $p = run($*EXECUTABLE, |@a, :out, :err, :env(%e));
            ($p.out.slurp(:close), $p.err.slurp(:close), $p.exitcode)
        }
        my $prog = 'my $s = 0; my $i = 0; while $i < 20000 { $s = $s + $i; $i = $i + 1 }; say $s';
        my ($o0, $e0, $x0) = jit-run('-e', $prog);
        ok($x0 == 0 && $o0 eq "199990000\n" && $e0 eq '',
           '--jit: the default run says nothing about a JIT and is not one');
        ok(!$jdir.e, 'and writes nothing to the cache directory unasked');

        my ($o1, $e1, $x1) = jit-run('--jit=sync,threshold=0,stats', '-e', $prog);
        ok($x1 == 0 && $o1 eq $o0, '--jit: a tiered loop answers what the interpreter answered');
        ok($e1 ~~ / 'kernels entered ' <[1..9]> /, 'and --jit=stats says a kernel ran');

        ok(jit-run('--jit=bogus', '-e', '1')[1].contains("unknown spec word 'bogus'"),
           '--jit: an unknown spec word names the ones that exist');
        ok(jit-run('--jit=threshold=x', '-e', '1')[1].contains('wants a number'),
           '--jit: threshold= refuses a non-number');
        ok(jit-run('--jit=off', '-e', $prog)[0] eq $o0, '--jit=off runs the program plainly');

        # ONE option, every mode, either side of the command — the -q rule.
        ok(jit-run('--jit', '-c', '-e', '1')[0].contains('Syntax OK'), '--jit before a mode is legal');
        ok(jit-run('-c', '--jit', '-e', '1')[0].contains('Syntax OK'), '--jit after a mode is legal');
        ok(jit-run('--jit', '--cpp', '-e', 'say 1')[0].contains('#include'),
           '--jit is accepted, and ignored, by a mode that never runs the program');

        # The cache is small by DEFAULT. The precompiled header halves every
        # kernel compile and costs 31 MB per build of rakupp, which is the wrong
        # trade for a program with one hot loop — so it is opt-in, and this is
        # the check that keeps it that way.
        my @f = $jdir.e ?? $jdir.dir(:!all).map({ .d ?? .dir.Slip !! $_ }).flat !! ();
        ok(!@f.grep(*.extension eq 'pch'), '--jit writes no precompiled header unless asked');
        jit-run('--jit=sync,pch,nocache,threshold=0', '-e', $prog);
        my @g = $jdir.e ?? $jdir.dir(:!all).map({ .d ?? .dir.Slip !! $_ }).flat !! ();
        # The lane is clang-only, and not by oversight: a .pch is what
        # `-include-pch` takes, and GCC's own precompiled headers are a
        # different mechanism under a different name. So a machine whose `c++`
        # is GCC builds no header here however loudly it is asked, and the run
        # says which lane it is on when asked with `verbose` — over a program
        # with no loop in it, so the answer costs nothing and leaves nothing.
        # Both sides are still pinned: a header where there is a lane to build
        # it in, and NO header where there is not.
        my $pch-lane = jit-run('--jit=verbose', '-e', '1')[1].contains('PCH lane on');
        my $built    = ?@g.grep(*.extension eq 'pch');
        ok($pch-lane ?? $built !! !$built,
           $pch-lane ?? '--jit=pch builds one when it is'
                     !! '--jit=pch builds no header where the compiler is not clang');

        my ($io, $ie, $ix) = jit-run('--jit-info');
        ok($ix == 0 && $io.contains('precompiled header'), '--jit-info reports what is cached');
        my ($co, $ce, $cx) = jit-run('--jit-clean');
        ok($cx == 0 && $co.contains('removed'), '--jit-clean empties it');
        ok(!$jdir.dir(:!all).map({ .d ?? .dir.Slip !! $_ }).flat.elems, 'and leaves nothing behind');

        # A kernel's TU is removed by the SHELL, not by a `remove()` after the
        # compiler returns — a program that exits before its own compile finishes
        # never reaches that line, which left one orphaned .cpp per run.
        jit-run('--jit', '-e', $prog);
        sleep 2;
        my @left = $jdir.e ?? $jdir.dir(:!all).map({ .d ?? .dir.Slip !! $_ }).flat !! ();
        ok(!@left.grep({ .extension eq 'cpp' | 'tmp' }),
           '--jit leaves no intermediate files behind, even when the program outruns its compile');
    }

    # --cnp: the copy-and-patch backend's flag surface. What it shares with
    # --jit is deliberate — one harness, one option grammar — so what is pinned
    # here is the SAME set of questions plus the two things only this backend
    # can answer: that it needs nothing on the machine, and that it writes
    # nothing to it.
    {
        my $cdir = $work.add('cnpcache');
        my %e = %*ENV;
        %e<RAKUPP_JIT_DIR> = $cdir.Str;
        %e<RAKUPP_NO_KERNELS> = 1;   # (the interpreter's loop kernels would run it first; see --jit above)
        # The copy-and-patch backend must not consult a C++ compiler at all. An
        # impossible $CXX proves it: --jit would refuse the run, --cnp cannot
        # notice.
        %e<CXX> = '/nonexistent/no-such-compiler';
        sub cnp-run(*@a) {
            my $p = run($*EXECUTABLE, |@a, :out, :err, :env(%e));
            ($p.out.slurp(:close), $p.err.slurp(:close), $p.exitcode)
        }
        my $prog = 'my $s = 0; my $i = 0; while $i < 20000 { $s = $s + $i; $i = $i + 1 }; say $s';
        my ($o0, $e0, $x0) = cnp-run('-e', $prog);
        ok($x0 == 0 && $o0 eq "199990000\n" && $e0 eq '',
           '--cnp: the default run says nothing about it and is not one');

        my ($o1, $e1, $x1) = cnp-run('--cnp=threshold=0,stats', '-e', $prog);
        ok($x1 == 0 && $o1 eq $o0, '--cnp: a tiered loop answers what the interpreter answered');
        # A build MAY carry no stencils, and that is a supported configuration,
        # not a failure: CMakeLists turns the table off for a cross-compile, for
        # a universal build (no single instruction set to extract for) and for
        # any toolchain that will not compile them. Such a build says so on
        # stderr and runs interpreted — which is the same answer by a different
        # road, and is what the check above already pinned. So the kernel is
        # required only where there IS one to enter; what is pinned everywhere
        # is that the run is one of those two things and never a third.
        my $no-stencils = $e1.contains('running interpreted');
        ok($no-stencils || $e1 ~~ / 'kernels entered ' <[1..9]> /,
           $no-stencils ?? 'and --cnp says this build has no stencils, and ran interpreted'
                        !! 'and --cnp=stats says a kernel ran');
        ok(!$cdir.e, '--cnp writes nothing to disk, with or without a cache directory');

        ok(cnp-run('--cnp=bogus', '-e', '1')[1].contains("unknown spec word 'bogus'"),
           '--cnp: an unknown spec word names the ones that exist');
        # The words that only mean something to a compiler-and-cache backend are
        # not quietly accepted here: there is no background compile to wait for
        # and no cache to bypass, so offering them would be a lie.
        ok(cnp-run('--cnp=sync', '-e', '1')[1].contains("unknown spec word 'sync'"),
           '--cnp: sync is not offered, because there is nothing to synchronise');
        ok(cnp-run('--cnp=nocache', '-e', '1')[1].contains("unknown spec word 'nocache'"),
           '--cnp: nocache is not offered, because there is no cache');
        ok(cnp-run('--cnp=threshold=x', '-e', '1')[1].contains('wants a number'),
           '--cnp: threshold= refuses a non-number');
        ok(cnp-run('--cnp=off', '-e', $prog)[0] eq $o0, '--cnp=off runs the program plainly');

        # ONE option, every mode, either side of the command — the -q rule.
        ok(cnp-run('--cnp', '-c', '-e', '1')[0].contains('Syntax OK'), '--cnp before a mode is legal');
        ok(cnp-run('-c', '--cnp', '-e', '1')[0].contains('Syntax OK'), '--cnp after a mode is legal');
        ok(cnp-run('--cnp', '--cpp', '-e', 'say 1')[0].contains('#include'),
           '--cnp is accepted, and ignored, by a mode that never runs the program');

        # -V is where a bug report looks first: the snippets are baked into the
        # binary, so which instruction set they are for is a property of the
        # binary in front of you.
        ok(cnp-run('-V')[0] ~~ /^^ 'Cnp' \s+ \S/, '-V reports what --cnp has to work with');
    }

    # --stagestats: the phases, and every module load
    {
        my ($o, $e, $x) = run-rakupp-err('--stagestats', '-I', $mlib.Str, '-e', 'use CliM; say cli-m()');
        ok($x == 0 && $o eq "from-module\n" && $e ~~ /'Stage lex'/ && $e ~~ /'Stage parse'/ && $e ~~ /'Stage run'/,
           '--stagestats: phases on stderr, the program untouched');
        ok($e ~~ /'use CliM' \s+ \d+ '.' \d\d ' ms'/, 'and each module load, timed');
        ok(run-rakupp-err('-c', '--stagestats', '-e', '1')[1].contains('Illegal option --stagestats'),
           '--stagestats outside a run is illegal');
    }

    # --trace: every statement as it runs
    {
        my $tf = $work.add('trace.raku');
        $tf.spurt("sub f(\$n) \{\n    return \$n + 1;\n\}\nfor 1..2 -> \$i \{\n    say f(\$i);\n\}\n");
        my ($o, $e, $x) = run-rakupp-err('--trace', $tf.Str);
        is($o, "2\n3\n", '--trace leaves the program\'s output alone');
        my @t = $e.lines.grep(*.starts-with('[trace]'));
        ok(@t.grep(/':5  say f($i);'/).elems == 2, 'the loop body is traced once per iteration');
        ok(@t.grep(/':2  return $n + 1;'/).elems == 2, 'and so is the sub body, with its own line');
        ok(@t[0] ~~ /':1  sub f'/, 'the sub declaration comes first: it is hoisted');
        # (the `use` on a line of its own: a trace names a statement by its
        # line, so two statements on one line would show the text twice)
        my $uf = $work.add('usetrace.raku');
        $uf.spurt("use CliM;\nsay cli-m();\n");
        ($o, $e, $x) = run-rakupp-err('--trace', '-I', $mlib.Str, $uf.Str);
        ok($e ~~ /'CliM.rakumod:2'/, 'a statement inside a module names the module file');
        ok($e.lines.grep(/':1  use CliM;'/).elems == 1, 'a use is traced once, when it loads');
        ok(run-rakupp-err('--lint', '--trace', '-e', '1')[1].contains('Illegal option --trace'),
           '--trace outside a run is illegal');
    }

    # --repl-after: the program, then a session on what it left behind
    {
        my $rf = $work.add('after.raku');
        $rf.spurt("my \$x = 5;\nsub f \{ \$x * 2 \}\nclass Foo \{ method hi \{ 'hi' \} \}\nsay 'ran';\nsay \@*ARGS.join(',');\n");
        my %e = %*ENV; %e<RAKUPP_HISTORY> = ''; %e<NO_COLOR> = '1';
        my $p = run($*EXECUTABLE, '-q', '--repl-after', $rf.Str, 'a', 'b', :in, :out, :!err, :env(%e));
        $p.in.print("say f()\nsay Foo.new.hi\n"); $p.in.close;
        my $out = $p.out.slurp(:close);
        ok($out.contains("ran\na,b\n") && $out.contains("10\n") && $out.contains("hi\n"),
           '--repl-after: the program runs with its args, then its subs and classes answer at the prompt');
        my $mf = $work.add('main.raku');
        $mf.spurt("sub MAIN(\$name) \{ say \"hello \$name\" \}\n");
        $p = run($*EXECUTABLE, '-q', '--repl-after', $mf.Str, 'World', :in, :out, :!err, :env(%e));
        $p.in.print("say 'after'\n"); $p.in.close;
        $out = $p.out.slurp(:close);
        ok($out.contains("hello World\n") && $out.contains("after\n"), 'MAIN is dispatched before the prompt opens');
        $p = run($*EXECUTABLE, '--repl-after', '-e', 'say 1; exit 3', :in, :out, :!err, :env(%e));
        $p.in.print("say 2\n"); $p.in.close;
        $out = $p.out.slurp(:close);
        ok($out.contains("1\n") && $out.contains('exited 3') && $out.contains("2\n"),
           'an exit is reported, and the session still opens');
        ok(run-rakupp-err('-c', '--repl-after', '-e', '1')[1].contains('Illegal option --repl-after'),
           '--repl-after outside a run is illegal');
    }

    # --completions: a script per shell, from the option table
    {
        sub have-shell(Str $sh) { (try run($sh, '-c', 'true', :!out, :!err).exitcode == 0) // False }
        my ($b, $bx) = run-rakupp('--completions=bash');
        ok($bx == 0 && $b.contains('--lint') && $b.contains('--seed') && $b.contains('install'),
           '--completions=bash covers the flags and the commands');
        my $bf = $work.add('c.bash'); $bf.spurt($b);
        if have-shell('bash') { ok(run('bash', '-n', $bf.Str, :!out, :!err).exitcode == 0, 'and bash parses it') }
        else { skip('bash parses the completion script (no bash here)') }
        my ($z, $zx) = run-rakupp('--completions=zsh');
        my $zf = $work.add('c.zsh'); $zf.spurt($z);
        ok($zx == 0 && $z.starts-with('#compdef rakupp') && $z.contains('_arguments'), '--completions=zsh is a compdef file');
        if have-shell('zsh') { ok(run('zsh', '-n', $zf.Str, :!out, :!err).exitcode == 0, 'and zsh parses it') }
        else { skip('zsh parses the completion script (no zsh here)') }
        my ($f, $fx) = run-rakupp('--completions=fish');
        ok($fx == 0 && $f.contains('complete -c rakupp -l lint') && $f.contains("-a 'auto always never'"),
           '--completions=fish: one complete per flag, with the value words');
        ok(run-rakupp-err('--completions=ksh')[2] == 4, '--completions wants bash, zsh or fish');
    }

    # ---- the borrowed flags, batch 3 ----
    # rakupp doc SYMBOL: the reference, offline
    {
        my ($o, $x) = run-rakupp('doc', 'trim');
        ok($x == 0 && $o.contains('REFERENCE.md') && $o.contains('.trim') && $o.contains('# → hi'),
           'rakupp doc trim: the reference entry, with its verified example');
        ($o, $x) = run-rakupp('doc', '<=>');
        ok($x == 0 && $o.contains('three-way'), 'an operator made of punctuation is looked up as a substring');
        # An adverb is exactly what a reader asks `doc` about, and a leading
        # colon used to read as a NAMED argument: `rakupp doc :i` printed the
        # usage and exited 2 instead of finding the entry.
        ($o, $x) = run-rakupp('doc', ':i');
        ok($x == 0 && $o.contains('ignorecase'),
           'rakupp doc :i finds the adverb rather than printing the usage');
        ($o, $x) = run-rakupp('doc', 'zzzqqq');
        ok($x == 1 && $o.contains('nothing in REFERENCE.md'), 'an unknown symbol says so, exit 1');
        ok(run-rakupp-err('doc')[2] == 2, 'no symbol: usage, exit 2');
        ($o, $x) = run-rakupp('doc', '--code', '.comb');
        ok($x == 0 && $o.contains("'foo'.comb") && !$o.contains('|'),
           '--code: examples only; a leading dot is the method spelling');
    }

    # --watch: rerun on change. Driven through Proc::Async; its taps deliver at
    # the await, so the script is timed rather than polled (the poll is 300 ms).
    {
        my $wf = $work.add('watch-me.raku'); $wf.spurt("say 'v1';\n");
        my $p = Proc::Async.new($*EXECUTABLE, '--watch', $wf.Str);
        my @out; my @err;
        $p.stdout.tap({ @out.push($_) }); $p.stderr.tap({ @err.push($_) });
        my $done = $p.start;
        sleep 1.5; $wf.spurt("say 'v2';\n");
        sleep 1.5; unlink $wf;
        await Promise.anyof($done, Promise.in(20));
        my $o = @out.join; my $e = @err.join;
        ok($done.status ~~ Kept, '--watch ends when the watched file goes');
        ok($o.contains("v1\n") && $o.contains("v2\n"), 'it ran once at start and once more on the change');
        ok($e.contains('changed; rerunning') && $e.contains('is gone; stopping'), 'and narrated both on stderr');
        ok(run-rakupp-err('--watch', '-e', '1')[2] == 4, '--watch needs a program file');
        ok(run-rakupp-err('--exe', '--watch', $lines.Str)[1].contains('Illegal option --watch'),
           '--watch outside run, -c and --lint is illegal');
    }
}

# ---- --slim: every level, feature and directive (SLIM-PLAN P5 gate) ----
section('--slim: levels, features, directives');
{
    sub slim-err(*@args) {
        my $p = run($*EXECUTABLE, |@args, :out, :err);
        ($p.out.slurp(:close), $p.err.slurp(:close), $p.exitcode)
    }
    # help stands alone and documents the whole grammar
    my ($out, $exit) = run-rakupp('--slim=help');
    ok($exit == 0, '--slim=help exits 0');
    contains-all($out, <none safe auto max unicode-names unicode-collation
                        unicode-props eval unicode all symbols
                        list why:FEAT verify --exe-info>,
                 '--slim=help names every level, feature and directive');

    my $demo = $ROOT.add('t/fixtures/slim-demo.raku').Str;

    # list: the scan's decisions, with reasons and sites — and no compile
    ($out, $exit) = run-rakupp('--exe', $demo, '--slim=list');
    ok($exit == 0, '--slim=list exits 0 without compiling');
    contains-all($out, ['used: uniname (line 1)', 'used: EVAL (line 2)',
                        'dynamic constructs keeping everything', 'would cut'],
                 '--slim=list shows keep/cut, the reasons, and the trigger');
    ($out, $exit) = run-rakupp('--exe', $demo, '--slim=max,list');
    contains-all($out, ['proven unused (dynamic constructs ignored)'],
                 '--slim=max,list cuts on static evidence and says so');

    # why:FEAT — the sites that force a keep, or the honest "nothing does"
    ($out, $exit) = run-rakupp('--exe', $demo, '--slim=why:unicode-names');
    contains-all($out, ['kept: unicode-names', 'uniname', 'line 1'],
                 'why:unicode-names lists the forcing site with its line');
    ($out, $exit) = run-rakupp('--exe', $demo, '--slim=max,why:unicode-collation');
    contains-all($out, ['cut: unicode-collation', 'no use anywhere'],
                 'why: on a cut feature says nothing forces it');

    # the grammar refuses nonsense, naming the alternatives
    for ('help,max',     'stands alone'),
        ('list,verify',  'one directive at a time'),
        ('why:bogus',    'takes a feature name')
    -> ($spec, $expect) {
        my ($xo, $xe, $xx) = slim-err('--exe', $demo, "--slim=$spec");
        ok($xx == 4 && $xe.contains($expect), "--slim=$spec is refused: $expect");
    }

    # every LEVEL compiles fibonacci, lands in the manifest, and behaves
    my $fib = $ROOT.add('examples/fibonacci.raku').Str;
    my $want = $EXP.add('fibonacci.out').IO.slurp;
    for <none safe auto max> -> $lvl {
        my $bin = $*TMPDIR.add("rakupp-suite-slim-$lvl-$*PID").Str;
        my $p = run($*EXECUTABLE, '--exe', $fib, "--slim=$lvl", '-o', $bin, :!out, :err);
        $p.err.slurp(:close);
        ok($p.exitcode == 0, "--slim=$lvl compiles fibonacci");
        my ($info, $) = run-rakupp('--exe-info', $bin);
        contains-all($info, ["\"slim\":\"$lvl\""], "--exe-info shows level $lvl");
        $p = run($bin, :out);
        ok($p.out.slurp(:close) eq $want, "the --slim=$lvl binary matches the golden");
        try unlink $bin;
    }

    # every FEATURE, cut explicitly in one spec: fibonacci uses none of the
    # four, so -all behaves identically and the manifest names each feature
    {
        my $bin = $*TMPDIR.add("rakupp-suite-slim-all-$*PID").Str;
        my $p = run($*EXECUTABLE, '--exe', $fib, '--slim=-all', '-o', $bin, :!out, :err);
        $p.err.slurp(:close);
        ok($p.exitcode == 0, '--slim=-all compiles fibonacci');
        my ($info, $) = run-rakupp('--exe-info', $bin);
        contains-all($info, ['"unicode-names"', '"unicode-collation"',
                             '"unicode-props"', '"eval"'],
                     'the manifest names all four cut features');
        $p = run($bin, :out);
        ok($p.out.slurp(:close) eq $want, 'the -all binary matches the golden');
        try unlink $bin;
    }

    # verify: builds slim AND full, emits only on agreement — and it agreed
    {
        my $bin = $*TMPDIR.add("rakupp-suite-slim-vf-$*PID").Str;
        my ($xo, $xe, $xx) = slim-err('--exe', $fib, '--slim=verify', '-o', $bin);
        ok($xx == 0 && $xe.contains('slim and full agree'),
           '--slim=verify emits after proving agreement');
        my $p = run($bin, :out);
        ok($p.out.slurp(:close) eq $want, 'the verified binary matches the golden');
        try unlink $bin;
    }

    # The Arduino backend (ARDUINO-PLAN.md) costs a compiled binary nothing
    # unless its program asks for it: the emitter, the --sim host core and the
    # board modules live in the rakupp CLI alone, and a binary carries the
    # `Arduino` module only when its program `use`s it. The markers are the
    # host core (rk_sim), the matrix class (ArduinoLEDMatrix) and the sources
    # of the board module (RAKUPP_ARDUINO_STOP) and the network's
    # (RAKUPP_ARDUINO_WIFI): none in fibonacci's binary at the default level,
    # the board module's alone in blink's, and both modules' in wifi's, which
    # shows the check can see them. The micro:bit's likewise: its host core
    # (MicroBitAccelerometer) never, its board module (RAKUPP_MICROBIT_STOP)
    # in the binary of a program that `use`s it, and nothing of the Arduino's.
    {
        my @markers = <rk_sim ArduinoLEDMatrix RAKUPP_ARDUINO_STOP RAKUPP_ARDUINO_WIFI MicroBitAccelerometer RAKUPP_MICROBIT_STOP>;
        my $sfx = $WIN ?? '.exe' !! '';
        my sub carries(Str $src) {
            my $bin = $*TMPDIR.add("rakupp-suite-slim-ard-$*PID").Str;
            my $p = run($*EXECUTABLE, '-q', '--exe', $src, '-o', $bin, :!out, :err);
            $p.err.slurp(:close);
            return Nil if $p.exitcode != 0;
            my $bytes = ($bin ~ $sfx).IO.slurp(:bin).decode('latin-1');
            try unlink $bin ~ $sfx;
            @markers.grep({ $bytes.contains($_) }).join(',')
        }
        my $f = carries($fib);
        ok($f.defined && $f eq '', 'a binary whose program has no `use Arduino` carries nothing of the Arduino backend');
        diag("it carries: $f") if $f;
        my $b = carries($ROOT.add('t/arduino/cases/blink.raku').Str);
        ok($b.defined && $b eq 'RAKUPP_ARDUINO_STOP', 'one whose program does carries the board module, and nothing else of it');
        diag("it carries: {$b // '(no build)'}") unless $b.defined && $b eq 'RAKUPP_ARDUINO_STOP';
        my $w = carries($ROOT.add('t/arduino/cases/wifi.raku').Str);
        ok($w.defined && $w eq 'RAKUPP_ARDUINO_STOP,RAKUPP_ARDUINO_WIFI', 'one that uses Arduino::WiFi carries that module too');
        diag("it carries: {$w // '(no build)'}") unless $w.defined && $w eq 'RAKUPP_ARDUINO_STOP,RAKUPP_ARDUINO_WIFI';
        my $m = carries($ROOT.add('t/microbit/cases/tilt.raku').Str);
        ok($m.defined && $m eq 'RAKUPP_MICROBIT_STOP', 'one that uses MicroBit carries that module, and nothing of the Arduino\'s');
        diag("it carries: {$m // '(no build)'}") unless $m.defined && $m eq 'RAKUPP_MICROBIT_STOP';
    }
}

section('the source size budget (tools/source-helpers/budget.raku)');
# A full build takes as long as its slowest file. The budget fails when a source
# file, a function or a widely included header grows past its recorded ceiling,
# which is how a 59,000-line Interpreter.cpp would have been noticed at 20,000.
{
    my $p = run($*EXECUTABLE, $ROOT.add('tools/source-helpers/budget.raku').Str,
                "--root={$ROOT}", :out, :err);
    my $out = $p.out.slurp(:close);
    $p.err.slurp(:close);
    ok($p.exitcode == 0, 'no source file, function or header is over its size ceiling');
    diag($_) for $out.lines.grep(*.contains('over:'));
}

section('shortcut guards go through src/Pristine.h (tools/source-helpers/guards.raku)');
# A shortcut asks pristine() whether user code could answer instead of it. A
# hand-written `builtinExt_.empty()`, or a method added to a built-in type
# past extMethodsFor, is how a shortcut comes to answer for a built-in the
# program changed.
{
    my $p = run($*EXECUTABLE, $ROOT.add('tools/source-helpers/guards.raku').Str,
                "--root={$ROOT}", :out, :err);
    my $out = $p.out.slurp(:close);
    $p.err.slurp(:close);
    ok($p.exitcode == 0, 'no shortcut guard is written by hand');
    diag($_) for $out.lines.grep(*.starts-with('finding:'));
}

# ---- summary ----------------------------------------------------------
note "";
say "1..$count";
note $fails == 0 ?? "# all $count checks passed"
                 !! "# $fails of $count checks FAILED";
exit($fails ?? 1 !! 0);
