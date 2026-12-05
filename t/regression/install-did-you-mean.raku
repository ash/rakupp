# A misspelled module name gets a suggestion. `rakupp install JSON::Fsat`
# answered "cannot resolve: JSON::Fsat (not in the ecosystem index)" and left
# the reader to find the slip; only `info` and `deps` named a neighbour, and
# only one that at least five distributions depended on.
#
# Now every command that reports a name nothing answers names the nearest ones
# it knows: install, test, deps and info from the ecosystem index, uninstall
# and `deps --reverse` from the store. The class is "a name that was mistyped",
# so the probes walk the ways a name is mistyped — two letters swapped, a
# letter wrong, case, the separators, a plural, the namespace left off — and
# the ways a suggestion would be wrong: nothing near, a nearer name beside a
# farther one, and a name that exists.
#
# Everything runs against an index file and a store made in a temp directory.
# The installer is this engine's tool, so on Rakudo the file says so and passes.

my $ok = True;
sub check($got, $want, $label) {
    unless $got eqv $want { note "FAIL: $label — {$got.raku} vs {$want.raku}"; $ok = False }
}

if $*RAKU.compiler.name ne 'Raku++' {
    say "PASS";   # `rakupp install` is Raku++'s own tool
    exit 0;
}

my $root = $*TMPDIR.add("rakupp-dym-{$*PID}");
LEAVE { try run 'rm', '-rf', $root.Str }
$root.mkdir;

# The index. Dym::Fast is depended on by two dists and Dym::Fact by none, so
# the first is the likelier meaning of a name equally near both; likewise
# Dym::HTTP::UserAgent before Other::UserAgent.
sub entry(Str $name, *@depends) {
    my $file = "lib/{$name.subst('::', '/', :g)}.rakumod";
    qq[\{"name":"$name","version":"1.0","auth":"zef:test","path":"x/{$name.subst('::', '-', :g)}.tar.gz",]
    ~ qq["provides":\{"$name":"$file"\},"depends":[{@depends.map({ qq["$_"] }).join(',')}]\}]
}
my $index = $root.add('index.json');
$index.spurt: '[' ~ (
    entry('Dym::Fast'), entry('Dym::Fact'), entry('Dym::Functions'),
    entry('Dym::HTTP::UserAgent'), entry('Other::UserAgent'),
    entry('Dym::One', 'Dym::Fast', 'Dym::HTTP::UserAgent'), entry('Dym::Two', 'Dym::Fast'),
).join(",\n") ~ ']';
%*ENV<RAKUPP_INSTALL_INDEX> = $index.absolute;

my $store = $root.add('store');
sub tool(*@args) {
    my $p = run $*EXECUTABLE, |@args, "--to={$store.absolute}", :out, :err;
    my $out = $p.out.slurp(:close);
    my $err = $p.err.slurp(:close);
    %(:$out, :$err, exit => $p.exitcode)
}
# what a command says about a name, on either stream
sub says(*@args) {
    my %r = tool(|@args);
    %r<out> ~ %r<err>
}

# 1. install: each way of mistyping a name
my %swap = tool('install', '--dry-run', 'Dym::Fsat');
check %swap<exit>, 1, 'install of a misspelled name still fails';
check ?%swap<err>.contains('cannot resolve: Dym::Fsat (not in the ecosystem index — did you mean Dym::Fast?)'),
      True, 'two letters swapped';
for 'Dym::Fasst'      => 'did you mean Dym::Fast?',            # a letter too many
    'dym::fast'       => 'did you mean Dym::Fast?',            # case
    'dym-fast'        => 'did you mean Dym::Fast?',            # the separator, and case
    'Dym_Fast'        => 'did you mean Dym::Fast?',
    'Dym::Function'   => 'did you mean Dym::Functions?',       # a plural
    'Dym::Functionss' => 'did you mean Dym::Functions?',
    'Dym::Funtcoins'  => 'did you mean Dym::Functions?',       # two slips
    'UserAgent'       => 'did you mean Dym::HTTP::UserAgent or Other::UserAgent?',   # the namespace left off
    'Dym::Fat'        => 'did you mean Dym::Fast or Dym::Fact?'                      # two equally near
    -> $p {
    check ?says('install', '--dry-run', $p.key).contains($p.value), True, "install {$p.key}: {$p.value}";
}

# 2. …and when a suggestion would be wrong
check ?says('install', '--dry-run', 'Dym::Nothing::Like::It').contains('did you mean'), False,
      'nothing near: no suggestion';
check ?says('install', '--dry-run', 'dym-fast').contains('Dym::Fact'), False,
      'a nearer name is offered alone';
check ?says('install', '--dry-run', 'Dym::Fast').contains('did you mean'), False,
      'a name that exists is not second-guessed';
check ?says('install', '--dry-run', 'Dym::Fast:ver<9+>').contains('did you mean'), False,
      '…nor is one that exists at another version';
check ?says('install', '--dry-run', 'Fa').contains('did you mean'), False,
      'a short name needs more than a letter in common';

# 3. the other commands that resolve in the index
check ?says('test', 'Dym::Fsat').contains('cannot resolve: Dym::Fsat (not in the ecosystem index — did you mean Dym::Fast?)'),
      True, 'test';
my %deps = tool('deps', 'Dym::Fsat');
check %deps<exit>, 1, 'deps on a misspelled name fails';
check %deps<err>.lines[0], 'Dym::Fsat: not installed, and not in the ecosystem index — did you mean Dym::Fast?', '…with the suggestion';
check %deps<out>, '', '…and draws nothing under the name it guessed';
my %info = tool('info', 'Dym::Fsat');
check %info<exit>, 1, 'info on a misspelled name fails';
check %info<err>, "not installed, and not in the ecosystem index: Dym::Fsat\n  (did you mean Dym::Fast?)\n", '…with the suggestion';

# 4. a dependency somebody else misspelled: said in the plan's `skipped:` line
my $dist = $root.add('Local');
$dist.add('lib/Dym').mkdir;
$dist.add('lib/Dym/Local.rakumod').spurt("unit module Dym::Local;\n");
$dist.add('META6.json').spurt:
    '{"name":"Dym::Local","version":"0.1","auth":"zef:test","provides":{"Dym::Local":"lib/Dym/Local.rakumod"},'
    ~ '"depends":["Dym::Fsat"]}';
check ?says('install', '--dry-run', $dist.Str).contains('skipped: Dym::Fsat — not in the ecosystem index — did you mean Dym::Fast?'),
      True, 'a misspelled dependency is named in the plan';
check ?says('deps', $dist.Str).contains('└── Dym::Fsat  (not in the ecosystem index — did you mean Dym::Fast?)'),
      True, '…and in the tree';

# 5. the store's names, for the commands that read the store
check tool('install', '--no-test', $dist.Str)<exit>, 0, 'Dym::Local installs';
my %un = tool('uninstall', '--dry-run', 'Dym::Locla');
check %un<exit>, 1, 'uninstall of a misspelled name fails';
check %un<err>, "not installed: Dym::Locla — did you mean Dym::Local?\n", '…naming the installed one';
check ?says('uninstall', '--dry-run', 'Dym::Fsat').contains('did you mean'), False,
      'uninstall suggests what is installed, not what the index has';
check ?says('deps', '--reverse', 'dym-local').contains(
          'not installed, so nothing installed depends on it: dym-local — did you mean Dym::Local?'), True,
      'deps --reverse';

# 6. a suggestion is only ever said: the store holds what was installed by name
check tool('install', '--no-test', 'Dym::Fsat')<exit>, 1, 'a real install of a misspelled name fails too';
check tool('-q', 'install', '--list')<out>, "Dym::Local:ver<0.1>:auth<zef:test>  (Dym::Local)\n",
      '…and installs nothing under the name it guessed';

say $ok ?? "PASS" !! "FAIL";
exit $ok ?? 0 !! 1;
