#!/usr/bin/env rakupp
# The sibling gate: a fix must hold for the neighbours of the case it fixed.
#
# Each file in families/ is one family: a behaviour that was fixed or probed
# once, and the same behaviour reached another way — another spelling, another
# method of the family, another declarator, type or argument shape. Every probe
# is a small program. What Rakudo answers for it is committed in expected/, so
# this gate needs no Rakudo to run.
#
#   rakupp t/siblings/run.raku                    # every family
#   rakupp t/siblings/run.raku shadow-class …     # just those families
#   rakupp t/siblings/run.raku -j=4               # parallel workers (default 8)
#   rakupp t/siblings/run.raku --prune            # drop from known.txt what now agrees
#   rakupp t/siblings/run.raku --accept FAMILY …  # list FAMILY's new divergences in known.txt
#   rakupp t/siblings/run.raku --reference=/path/to/rakudo [FAMILY …]
#                                                 # (re)write expected/ from Rakudo
#   rakupp t/siblings/run.raku --tier=exe         # the probes compiled with --exe, against the interpreter
#   rakupp t/siblings/run.raku --tier=exe-O       # …and with --exe -O
#   rakupp t/siblings/run.raku --tier=cnp         # …and with --cnp
#
# A family file:
#
#   # what was fixed, the commit, and the class the case belongs to
#   #?args -I ../lib          (optional: arguments both engines get)
#   #?reference-args -I ../lib   (optional: arguments only Rakudo gets, after
#                              those: a stand-in for what Raku++ has built in)
#   === probe-name
#   the program, to the next `=== ` line
#
# A directory families/NAME.d/, when there is one, is copied beside every probe
# of NAME: a probe runs in ROOT/w/ and the fixtures are in ROOT/, so `../lib`
# reaches them.
#
# What is compared, probe by probe:
#   - stdout, line by line, after addresses, the working directory and today's
#     date are replaced by placeholders;
#   - the exit status;
#   - the TYPE of the exception a run died with (both engines run with
#     RAKU_EXCEPTIONS_HANDLER=JSON, which names it). The wording of an error is
#     not compared, and neither is anything else on stderr. Where an engine
#     does not name the type (a parse error here, a handler that itself died
#     there), dying is enough.
#
# What is not compared: a probe Rakudo did not finish, or answered differently
# on two runs (hash order, a clock). --reference marks those `[skip …]`.
#
# known.txt lists the probes that diverge today, `family/probe` a line. A
# listed probe that diverges passes. The gate fails on a divergence that is not
# listed, on a listed probe that now agrees (run --prune and commit the
# shorter list), and on a probe with no reference. The list only shrinks,
# except on purpose: --accept, in the commit that adds the probes.
#
# Exit 1 on any of those.
#
# --tier=NAME asks another question of the same probes: does a COMPILED tier
# answer what the interpreter answers? Each probe is run interpreted and then
# built with the tier's flags and run as a binary; the two are compared the way
# a probe is compared with Rakudo. What Rakudo says is not consulted, except
# that a probe it has no stable answer for is skipped here too. A tier may
# REFUSE a program: `--exe` falls back to bundling the interpreter for what it
# does not compile, and such a probe is counted as bundled and not run. What
# it compiles it has to get right. known-NAME.txt is the tier's own list, and
# --prune and --accept work on it (a listed probe the tier now refuses is
# pruned too: the binary runs the interpreter).
#
# --tier=cnp builds nothing: the same interpreter runs the probe again with
# its loops tiering up to native code, on their first iteration and before
# they go on (the lane of t/jit/run.raku: `--cnp=threshold=0`). A loop the tier cannot lower stays interpreted, so a
# probe with no such loop agrees by running as it did.

my $HERE     = $*PROGRAM.parent;
my $FAMILIES = $HERE.add('families');
my $EXPECTED = $HERE.add('expected');
my $KNOWN    = $HERE.add('known.txt');   # (known-TIER.txt under --tier)
my $rakupp   = $*EXECUTABLE.Str;

my $jobs = 8;
my $rakudo;
my $prune = False;
my $accept = False;
my $tier;
my %tier-flags = 'exe' => ('--exe',), 'exe-O' => ('--exe', '-O'),
                 'cnp' => ('--cnp=threshold=0',);
my %run-tier = 'cnp' => True;   # (run by the interpreter, not built)
my @only;
for @*ARGS {
    if /^ '-j=' (\d+) $/               { $jobs = +$0 }
    elsif /^ '--reference=' (.+) $/    { $rakudo = ~$0 }
    elsif /^ '--tier=' (.+) $/         { $tier = ~$0 }
    elsif $_ eq '--prune'              { $prune = True }
    elsif $_ eq '--accept'             { $accept = True }
    elsif .starts-with('-')            { note "unknown option: $_"; exit 2 }
    else                               { @only.push: .subst(/'.txt' $/, '') }
}
if $accept && !@only { note "--accept needs the families to accept, by name"; exit 2 }
if $rakudo.defined && !$rakudo.IO.e { note "no such Rakudo: $rakudo"; exit 2 }
if $tier.defined && !%tier-flags{$tier} { note "no such tier: $tier (one of {%tier-flags.keys.sort})"; exit 2 }
if $tier.defined && $rakudo.defined { note "--tier compares with the interpreter: it takes no --reference"; exit 2 }
$KNOWN = $HERE.add("known-$tier.txt") if $tier.defined;

my $scratch = $*TMPDIR.add("rakupp-siblings-$*PID");
$scratch.mkdir;
END { run 'rm', '-rf', $scratch.Str if $scratch.defined && $scratch.e }

my %env = %*ENV;
%env<RAKU_EXCEPTIONS_HANDLER> = 'JSON';
my $today = Date.today.Str;
my constant MAXLINES = 200;

# ---- reading the files -------------------------------------------------------

# a family: its arguments, and its probes in order as [name, program]
sub read-family($file) {
    my @args;
    my @ref-args;
    my @probes;
    my $cur;
    for $file.lines -> $l {
        if $l ~~ /^ '=== ' (\S+) \s* $/ { $cur = [~$0, '']; @probes.push: $cur }
        elsif $cur                      { $cur[1] ~= $l ~ "\n" }
        elsif $l ~~ /^ '#?args' \s+ (.+) $/ { @args = (~$0).words }
        elsif $l ~~ /^ '#?reference-args' \s+ (.+) $/ { @ref-args = (~$0).words }
    }
    (@args, @probes, @ref-args)
}

# expected/NAME.txt: name => record. A record is a hash: `skip` (why), or
# `lines`, `exit` and `type`.
sub read-expected($file) {
    my %recs;
    return %recs unless $file.e;
    my $name;
    my @lines;
    for $file.lines -> $l {
        if $l ~~ /^ '=== ' (\S+) \s* $/ { $name = ~$0; @lines = () }
        elsif $l.starts-with('| ')      { @lines.push: $l.substr(2) }
        elsif $l eq '|'                 { @lines.push: '' }
        elsif $l ~~ /^ '[skip ' (.+) ']' $/ { %recs{$name} = %( skip => ~$0 ) }
        elsif $l ~~ /^ '[exit ' (\d+) [' ' (\S+)]? ']' $/ {
            %recs{$name} = %( lines => [@lines], exit => +$0, type => ($1 ?? ~$1 !! '') );
        }
    }
    %recs
}

sub write-expected($file, @probes, %recs) {
    my $text = '';
    for @probes -> $p {
        my $name = $p[0];
        my %r = %recs{$name};
        $text ~= "=== $name\n";
        if %r<skip> { $text ~= "[skip {%r<skip>}]\n"; next }
        $text ~= ($_ eq '' ?? "|\n" !! "| $_\n") for @(%r<lines>);
        $text ~= "[exit {%r<exit>}{%r<type> ?? ' ' ~ %r<type> !! ''}]\n";
    }
    $file.spurt: $text;
}

# ---- running a probe ---------------------------------------------------------

# Every run is bounded and gets a closed stdin. A run cut off answers Nil.
sub bounded($limit, *@cmd, :$cwd) {
    my $p = Proc::Async.new(|@cmd, :w);
    my ($o, $e) = '', '';
    $p.stdout.tap({ $o ~= $_ });
    $p.stderr.tap({ $e ~= $_ });
    my $done = $p.start(:$cwd, :ENV(%env));
    $p.close-stdin;
    await Promise.anyof($done, Promise.in($limit));
    unless $done { $p.kill: SIGKILL; my $ = try await $done; return (Nil, $o, $e) }
    ((try await $done).exitcode, $o, $e)
}

# The type RAKU_EXCEPTIONS_HANDLER=JSON names: the first key of the object it
# prints. `+{X::Comp}`, which Rakudo mixes into a compile-time error, is not
# part of the comparison. '?' where the run died and nothing names the type.
sub exception-type($err) {
    if $err ~~ / ^^ '{' \s* '"' (<-["]>+) '"' \s* ':' / {
        return (~$0).subst('+{X::Comp}', '');
    }
    '?'
}

sub normalise($out, @roots) {
    my $s = $out;
    $s = $s.subst($_, '<CWD>', :g) for @roots;
    $s = $s.subst(/ '<' \d ** 6..* '>' /, '<ADDR>', :g);
    $s = $s.subst(/ '|' \d ** 6..* /, '|ADDR', :g);
    $s = $s.subst(/ '0x' <[0..9 a..f A..F]> ** 6..* /, '0xADDR', :g);
    $s.subst($today, '<TODAY>', :g)
}

my $serial = 0;
my $serial-lock = Lock.new;

sub run-probe($engine, $limit, $family, $name, $program, @args) {
    my $n = $serial-lock.protect({ ++$serial });
    my $root = $scratch.add("r$n");
    $root.mkdir;
    my $fix = $FAMILIES.add("$family.d");
    run 'cp', '-R', $fix.Str ~ '/.', $root.Str if $fix.d;
    my $w = $root.add('w');
    $w.mkdir;
    $w.add('p.raku').spurt: $program;
    my ($rc, $out, $err) = bounded($limit, $engine, |@args, 'p.raku', :cwd($w));
    # (the longer spelling first: on macOS the resolved path contains the other)
    my @roots = ($root.Str, $root.resolve.Str).unique.sort(-*.chars);
    run 'rm', '-rf', $root.Str;
    return %( skip => 'timeout' ) without $rc;
    my @lines = normalise($out, @roots).lines;
    if @lines > MAXLINES { @lines = @lines.head(MAXLINES); @lines.push: '[truncated]' }
    %( lines => @lines, exit => $rc, type => ($rc == 0 ?? '' !! exception-type($err)) )
}

# A probe under a compiled tier: the interpreter's record and the binary's,
# from one directory. `built` says how the tier took the program: 'native',
# 'bundled' (it fell back to the interpreter, and is not run), 'refused' (it
# does not compile, and does not interpreted either) or 'failed'.
sub run-tier-probe(@flags, $family, $name, $program, @args) {
    my $n = $serial-lock.protect({ ++$serial });
    my $root = $scratch.add("r$n");
    $root.mkdir;
    my $fix = $FAMILIES.add("$family.d");
    run 'cp', '-R', $fix.Str ~ '/.', $root.Str if $fix.d;
    my $w = $root.add('w');
    $w.mkdir;
    $w.add('p.raku').spurt: $program;
    LEAVE run 'rm', '-rf', $root.Str;
    my @roots = ($root.Str, $root.resolve.Str).unique.sort(-*.chars);
    my sub record($rc, $out, $err) {
        return %( skip => 'timeout' ) without $rc;
        my @lines = normalise($out, @roots).lines;
        if @lines > MAXLINES { @lines = @lines.head(MAXLINES); @lines.push: '[truncated]' }
        %( lines => @lines, exit => $rc, type => ($rc == 0 ?? '' !! exception-type($err)) )
    }
    my %interp = record(|bounded(30, $rakupp, |@args, 'p.raku', :cwd($w)));
    return %( built => 'skipped', why => 'the interpreter did not finish' ) if %interp<skip>;
    return %( built => 'native', interp => %interp, bin => record(|bounded(60, $rakupp, |@args, |@flags, 'p.raku', :cwd($w))) )
        if @flags.head.starts-with('--cnp');
    my ($brc, $, $berr) = bounded(180, $rakupp, |@args, |@flags, 'p.raku', '-o', 'p.bin', :cwd($w));
    unless ($brc // -1) == 0 && $w.add('p.bin').e {
        # (a program that does not compile interpreted either is refused by both)
        return %( built => 'refused' ) if %interp<exit> != 0 && !%interp<lines>;
        return %( built => 'failed', why => ($berr.lines.grep(/error|fatal/).head // $berr.lines.head // 'no binary') );
    }
    return %( built => 'bundled' ) unless $berr.contains('Compiled (native)');
    my %bin = record(|bounded(60, $w.add('p.bin').Str, :cwd($w)));
    %( built => 'native', interp => %interp, bin => %bin )
}

# '' when the two records agree, or what differs
sub difference(%got, %exp) {
    return 'did not finish' if %got<skip>;
    my @g = @(%got<lines>);
    my @e = @(%exp<lines>);
    for ^max(+@g, +@e) -> $i {
        my $a = $i < @g ?? @g[$i] !! '(no line)';
        my $b = $i < @e ?? @e[$i] !! '(no line)';
        return "line {$i + 1}: {$a.substr(0, 60)} | rakudo: {$b.substr(0, 60)}" if $a ne $b;
    }
    return "exit {%got<exit>} | rakudo: exit {%exp<exit>} {%exp<type>}" if %got<exit> != %exp<exit>;
    my ($tg, $te) = %got<type>, %exp<type>;
    return "died {$tg} | rakudo: {$te}" if $tg ne $te && $tg ne '?' && $te ne '?';
    ''
}

# (workers pulling from one queue, as in t/exe/parity.raku)
sub in-parallel(@work, &job) {
    my @queue = @work;
    my @results;
    my $lock = Lock.new;
    await (^$jobs).map: {
        start {
            loop {
                my $item = $lock.protect({ @queue ?? @queue.shift !! Nil });
                last without $item;
                my $r = job($item);
                $lock.protect({ @results.push: $r });
            }
        }
    };
    @results
}

# ---- the families ------------------------------------------------------------

my @families = $FAMILIES.dir.grep({ .extension eq 'txt' }).map({ .basename.subst(/'.txt' $/, '') }).sort;
if @only {
    for @only -> $o { unless $o (elem) @families { note "no such family: $o"; exit 2 } }
    @families = @families.grep({ $_ (elem) @only });
}
my %args;     # family => its arguments
my %ref-args; # family => what Rakudo gets: those, and the family's #?reference-args
my %probes;   # family => its probes
my @work;     # [family, name, program]
for @families -> $f {
    my ($a, $p, $ra) = read-family($FAMILIES.add("$f.txt"));
    %args{$f} = $a;
    %ref-args{$f} = [|@$a, |@$ra];
    %probes{$f} = $p;
    my %seen;
    for @$p -> $probe {
        if %seen{$probe[0]}++ { note "$f: two probes are named $probe[0]"; exit 2 }
        @work.push: [$f, $probe[0], $probe[1]];
    }
}

# ---- --reference: what Rakudo answers ----------------------------------------

if $rakudo.defined {
    $EXPECTED.mkdir;
    my @results = in-parallel(@work, -> $item {
        my ($f, $name, $program) = @$item;
        my %a = run-probe($rakudo, 90, $f, $name, $program, @(%ref-args{$f}));
        my %rec = %a;
        unless %a<skip> {
            my %b = run-probe($rakudo, 90, $f, $name, $program, @(%ref-args{$f}));
            %rec = %( skip => 'unstable' ) if %b<skip> || difference(%a, %b) ne '' || %a<type> ne %b<type>;
        }
        [$f, $name, %rec]
    });
    my %by;
    for @results -> $r { %by{$r[0]}{$r[1]} = $r[2] }
    my ($n, $skipped) = 0, 0;
    for @families -> $f {
        write-expected($EXPECTED.add("$f.txt"), @(%probes{$f}), %by{$f});
        for %by{$f}.values -> %r { $n++; $skipped++ if %r<skip> }
    }
    say "references   $n   in {+@families} families ($skipped skipped: Rakudo did not finish, or is not stable)";
    exit 0;
}

# ---- the gate ----------------------------------------------------------------

my %expected;
%expected{$_} = read-expected($EXPECTED.add("$_.txt")) for @families;
%env<RAKUPP_EXE_INTERPRETER> = $rakupp if $tier.defined;   # a binary's `$*EXECUTABLE` (t/exe/parity.raku)

my @results = in-parallel(@work, -> $item {
    my ($f, $name, $program) = @$item;
    my $id = "$f/$name";
    my $exp = %expected{$f}{$name};
    if !$exp.defined      { ['noref', $id, ''] }
    elsif $exp<skip>      { ['skip', $id, $exp<skip>] }
    elsif $tier.defined && '-c' (elem) %args{$f} { ['skip', $id, 'a -c probe runs nothing'] }
    elsif $tier.defined {
        my %r = run-tier-probe(%tier-flags{$tier}, $f, $name, $program, @(%args{$f}));
        given %r<built> {
            when 'bundled' { ['bundled', $id, ''] }
            when 'refused' { ['agree', $id, ''] }
            when 'skipped' { ['skip', $id, %r<why>] }
            when 'failed'  { ['differ', $id, "does not build: {%r<why>.substr(0, 90)}"] }
            default {
                my $why = difference(%r<bin>, %r<interp>).subst('rakudo:', 'interpreter:', :g);
                [$why eq '' ?? 'agree' !! 'differ', $id, $why]
            }
        }
    }
    else {
        my %got = run-probe($rakupp, 30, $f, $name, $program, @(%args{$f}));
        my $why = difference(%got, %$exp);
        [$why eq '' ?? 'agree' !! 'differ', $id, $why]
    }
});

my @known-lines = $KNOWN.e ?? $KNOWN.lines !! ();
my %known = @known-lines.map(*.trim).grep({ $_ && !.starts-with('#') }).map(* => True);

my %n;
my (@new, @fixed, @noref);
for @results.sort(*.[1]) -> ($kind, $id, $why) {
    %n{$kind}++;
    if $kind eq 'differ' {
        if %known{$id} { %n<known>++ }
        else { @new.push: $id; say "not ok - $id: $why" unless $accept }
    }
    elsif $kind eq 'agree' { @fixed.push: $id if %known{$id} }
    # (a listed probe the tier now refuses runs the interpreter: it agrees)
    elsif $kind eq 'bundled' { @fixed.push: $id if %known{$id} }
    elsif $kind eq 'noref' { @noref.push: $id }
}
# a listed probe that no longer exists (only a full run can tell)
my @gone;
unless @only {
    my %ids = @results.map({ .[1] => True });
    @gone = %known.keys.grep({ !%ids{$_} }).sort;
}

if $accept && @new {
    $KNOWN.spurt: (|@known-lines, |@new).join("\n") ~ "\n";
    say "listed in {$KNOWN.basename}: $_" for @new;
    @new = ();
}
if $prune && (@fixed || @gone) {
    my %drop = (|@fixed, |@gone).map(* => True);
    $KNOWN.spurt: @known-lines.grep({ !%drop{.trim} }).join("\n") ~ "\n";
    say "taken off {$KNOWN.basename}: $_" for |@fixed, |@gone;
    @fixed = ();
    @gone = ();
}
say "now agrees, take it off {$KNOWN.basename} (--prune): $_" for @fixed;
say "listed in {$KNOWN.basename}, but there is no such probe (--prune): $_" for @gone;
say "no reference, run --reference=/path/to/rakudo: $_" for @noref;

say "";
say "families     {+@families}";
say "tier         $tier   ({%run-tier{$tier // ''} ?? 'the interpreter tiering up' !! 'a binary'} against the interpreter)" if $tier.defined;
say "agree        {%n<agree> // 0}";
say "differ       {%n<differ> // 0}   ({%n<known> // 0} listed in {$KNOWN.basename}, {+@new} new)";
say "bundled      {%n<bundled> // 0}   (the tier fell back to the interpreter: not run)" if $tier.defined && !%run-tier{$tier};
say "skipped      {%n<skip> // 0}   (no stable answer from Rakudo{$tier.defined ?? ', a -c probe, or the interpreter did not finish' !! ''})";
exit (@new || @fixed || @gone || @noref) ?? 1 !! 0;
