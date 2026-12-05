# `rakupp deps Foo` — a module's dependency graph, drawn as a tree. There was
# no such view: `rakupp info` shows one level, and `rakupp install --dry-run`
# the whole closure as a flat list, so neither says what pulls in what.
#
# Everything runs against a store built in a temp directory, from dists made
# there too, and an index file made there: RAKUPP_INSTALL_INDEX points the
# lookup of a name the store lacks at it. The user's own store is never
# touched, and nothing is fetched. `rakupp deps` is this engine's tool, so on
# Rakudo the file says so and passes.

my $ok = True;
sub check($got, $want, $label) {
    unless $got eqv $want { note "FAIL: $label — {$got.raku} vs {$want.raku}"; $ok = False }
}

if $*RAKU.compiler.name ne 'Raku++' {
    say "PASS";   # `rakupp deps` is Raku++'s own tool
    exit 0;
}

my $root = $*TMPDIR.add("rakupp-deps-{$*PID}");
LEAVE { try run 'rm', '-rf', $root.Str }
$root.mkdir;

sub make-dist(Str $dir, Str $name, Str $version, Str $deps) {
    my $d = $root.add($dir);
    $d.add('lib').mkdir;
    my $file = "lib/{$name.subst('::', '-', :g)}.rakumod";
    $d.add($file).spurt("unit module $name;\n");
    $d.add('META6.json').spurt:
        qq[\{"name":"$name","version":"$version","auth":"zef:test","provides":\{"$name":"$file"\},$deps\}];
    $d
}

# Base; Middle, which needs it, a system library and a core module; and Top,
# never installed, whose phase-hash depends reaches into the index
my $base   = make-dist('Base',   'Dp::Base',   '0.1.0', '"depends":[]');
my $middle = make-dist('Middle', 'Dp::Middle', '1.1',
                       '"depends":["Dp::Base:ver<0.1+>","ssl:from<native>","Test"]');
my $top    = make-dist('Top',    'Dp::Top',    '0.2.0',
                       '"depends":{"runtime":{"requires":["Dp::Middle","Dp::Base","Dp::Remote"]},'
                     ~ '"test":{"requires":["Test","Dp::Checker"]}},"build-depends":["Dp::Base"]');

# the index: two dists that depend on each other, and one with an alternation
my $index = $root.add('index.json');
$index.spurt: q:to/END/;
    [{"name":"Dp::Remote","version":"1.0.0","auth":"zef:test","path":"R/1.tar.gz",
      "provides":{"Dp::Remote":"lib/R.rakumod"},"depends":["Dp::Base","Dp::Loop"]},
     {"name":"Dp::Loop","version":"2.0","auth":"zef:test","path":"L/1.tar.gz",
      "provides":{"Dp::Loop":"lib/L.rakumod"},"depends":["Dp::Remote"]},
     {"name":"Dp::Checker","version":"3","auth":"zef:test","path":"C/1.tar.gz",
      "provides":{"Dp::Checker":"lib/C.rakumod"},"depends":[{"any":["Dp::A","Dp::B"]}]}]
    END
%*ENV<RAKUPP_INSTALL_INDEX> = $index.absolute;

my $program = $root.add('app.raku');
$program.spurt("use Dp::Middle;\nuse Dp::Remote;\nuse Test;\n");

my $store = $root.add('store');
sub tool(*@args) {
    my $p = run $*EXECUTABLE, |@args, "--to={$store.absolute}", :out, :err;
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    %(:$out, :$err, exit => $p.exitcode)
}

# before anything is installed: a name in neither place fails, and says so
my %none = tool('deps', 'Dp::Base');
check %none<exit>, 1, 'deps on an empty store, for a name the index lacks, fails';
check ?%none<err>.contains('Dp::Base: not installed, and not in the ecosystem index'), True,
      '…saying it is in neither';
check %none<out>, '', '…and draws nothing';

check tool('install', '--no-test', $base.Str)<exit>, 0, 'Dp::Base installs';
check tool('install', '--no-test', $middle.Str)<exit>, 0, 'Dp::Middle installs';

# 1. an installed module: the tree, a system library named, the core left out
my %m = tool('deps', 'Dp::Middle');
check %m<exit>, 0, 'deps Dp::Middle succeeds';
check %m<out>, q:to/END/, '…the tree, then the count';
    Dp::Middle:ver<1.1>:auth<zef:test>
    ├── Dp::Base:ver<0.1.0>:auth<zef:test>
    └── ssl:from<native>  (a system library)
    1 distribution, all installed
    END

# …and it is drawn from the store alone: an index that cannot be read is
# never opened
{
    temp %*ENV<RAKUPP_INSTALL_INDEX> = $root.add('no-such-index.json').absolute;
    my %s = tool('deps', 'Dp::Middle');
    check %s<exit>, 0, 'a fully installed tree does not read the index';
    check %s<err>, '', '…and reports nothing';
}

# 2. a directory: its own META6's dependencies; what the store lacks comes from
#    the index, marked; a test dependency says so; a dist in two phases is drawn
#    once; a cycle stops at (*); an alternation is named, not chosen
my %t = tool('deps', $top.Str);
check %t<exit>, 0, 'deps on a directory succeeds';
check %t<out>, qq:to/END/, '…the whole tree';
    Dp::Top:ver<0.2.0>:auth<zef:test>  (in $top)
    ├── Dp::Middle:ver<1.1>:auth<zef:test>
    │   ├── Dp::Base:ver<0.1.0>:auth<zef:test>
    │   └── ssl:from<native>  (a system library)
    ├── Dp::Base:ver<0.1.0>:auth<zef:test>
    ├── Dp::Remote:ver<1.0.0>:auth<zef:test>  (not installed)
    │   ├── Dp::Base:ver<0.1.0>:auth<zef:test>
    │   └── Dp::Loop:ver<2.0>:auth<zef:test>  (not installed)
    │       └── Dp::Remote:ver<1.0.0>:auth<zef:test>  (not installed)  (*)
    └── Dp::Checker:ver<3>:auth<zef:test>  (test; not installed)
        └── any(Dp::A Dp::B)  (alternatives; install chooses none)
    5 distributions, 3 not installed
    END

# 3. --runtime keeps `depends` alone; -q keeps the tree and drops the count
my %r = tool('deps', '--runtime', $top.Str);
check ?%r<out>.contains('Dp::Checker'), False, '--runtime leaves the test dependency out';
check %r<out>.lines.tail, '4 distributions, 2 not installed', '…and counts what is left';
my %q = tool('-q', 'deps', 'Dp::Middle');
check %q<out>.lines.elems, 3, '-q prints the tree only';

# 4. a name only the index has; a program is the modules it uses
my %i = tool('deps', 'Dp::Remote');
check %i<out>.lines[0], 'Dp::Remote:ver<1.0.0>:auth<zef:test>  (not installed)', 'a name only the index has is drawn from it';
my %p = tool('deps', $program.Str);
check %p<out>.lines[0], "$program  (a program)", 'a program is the root of what it uses';
check %p<out>.lines.grep(*.starts-with('├── ' | '└── ')).map(*.substr(4).words[0]).List,
      ('Dp::Middle:ver<1.1>:auth<zef:test>', 'Dp::Remote:ver<1.0.0>:auth<zef:test>'),
      '…its modules outside the core, in order';

# 5. --reverse: the installed distributions that need it, from the store alone
my %v = tool('deps', '--reverse', 'Dp::Base');
check %v<out>, q:to/END/, '--reverse draws what depends on it';
    Dp::Base:ver<0.1.0>:auth<zef:test>
    └── Dp::Middle:ver<1.1>:auth<zef:test>
    needed by 1 installed distribution
    END
check tool('deps', '--reverse', 'Dp::Middle')<out>.lines.tail, 'nothing installed depends on it',
      '…and says when nothing does';
my %vr = tool('deps', '--reverse', 'Dp::Remote');
check %vr<exit>, 1, '--reverse on a name that is not installed fails';
check ?%vr<err>.contains('not installed, so nothing installed depends on it: Dp::Remote'), True, '…saying why';

# 6. --dot: the same graph for Graphviz, arrows pointing at the dependency
my %d = tool('deps', '--dot', $top.Str);
check %d<out>.lines[0], 'digraph deps {', '--dot opens a digraph';
check %d<out>.lines.tail, '}', '…and closes it';
check ?%d<out>.contains('"Dp::Middle:ver<1.1>:auth<zef:test>" -> "Dp::Base:ver<0.1.0>:auth<zef:test>";'), True,
      '…with an edge per dependency';
check ?%d<out>.contains('"Dp::Top:ver<0.2.0>:auth<zef:test>" -> "Dp::Checker:ver<3>:auth<zef:test>" [style=dashed, label="test"];'),
      True, '…a test dependency dashed and labelled';
check ?%d<out>.contains('"Dp::Loop:ver<2.0>:auth<zef:test>" [label="Dp::Loop:ver<2.0>:auth<zef:test>\n(not installed)", style=dashed];'),
      True, '…and what is not installed marked';
check ?tool('deps', '--dot', '--reverse', 'Dp::Base')<out>.contains(
          '"Dp::Middle:ver<1.1>:auth<zef:test>" -> "Dp::Base:ver<0.1.0>:auth<zef:test>";'), True,
      '--dot --reverse keeps the arrow pointing at the dependency';

# 7. mixed and empty requests are refused, and one missing name fails the run
check tool('deps')<exit>, 2, 'deps with no name is a usage error';
check tool('deps', '--list', 'Dp::Base')<exit>, 2, 'deps --list is refused';
check tool('install', '--dot', 'Dp::Base')<exit>, 2, '--dot outside deps is refused';
check tool('deps', 'https://example.invalid/Foo.tar.gz')<exit>, 2, 'a URL is refused';
check tool('deps', '--reverse', $program.Str)<exit>, 2, '--reverse on a program is refused';
my %x = tool('deps', 'Dp::Middle', 'Not::There');
check %x<exit>, 1, 'one missing name fails the run';
check %x<out>.lines[0], 'Dp::Middle:ver<1.1>:auth<zef:test>', '…and the others are still drawn';

say $ok ?? "PASS" !! "FAIL";
exit $ok ?? 0 !! 1;
