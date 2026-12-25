# An installation store (zef's or Rakudo's `site`) named by its plain path, with
# no `inst#`, is read as a store: in RAKULIB, in -I and in `use lib`. `file#`
# still means a plain directory. And a rakubrew version whose share/perl6 has no
# install/ level above it is among the default stores.

my $root = $*TMPDIR.add("plain-store-$*PID");
$root.mkdir;
LEAVE { run 'rm', '-rf', $root.Str }

my $dist = $root.add('dist-src');
$dist.add('lib/Plain').mkdir;
$dist.add('META6.json').spurt: q:to/J/;
    {"name":"Plain::Store","version":"0.1","auth":"zef:t","api":"0","perl":"6.d",
     "description":"x","provides":{"Plain::Store":"lib/Plain/Store.rakumod"},"depends":[]}
    J
$dist.add('lib/Plain/Store.rakumod').spurt: q:to/M/;
    unit module Plain::Store;
    sub infix:<plus3>($a, $b) is export { $a + $b + 3 }
    M

my $home = $root.add('home');
my $site = $home.add('.rakubrew/versions/moar-x/share/perl6/site');
my $none = $root.add('empty-home');
$none.mkdir;
$site.parent.mkdir;
my $ins = run $*EXECUTABLE, 'install', '--no-test', "--to=$site", $dist.Str, :out, :err;
my $said = $ins.out.slurp(:close) ~ $ins.err.slurp(:close);
note $said if $ins.exitcode;

my $bad = 0;
sub check($desc, Bool() $ok) { $bad++ unless $ok; say $ok ?? 'ok' !! 'NOT OK', " - $desc" }
# the operator also proves the PARSER found the store
my $code = 'use Plain::Store; print 1 plus3 2';
sub out-of(IO() $h, Str $lib, *@args) {
    my $p = run 'env', "HOME=$h", "RAKULIB=$lib", $*EXECUTABLE, |@args, :cwd($none), :out, :err;
    $p.err.slurp(:close);
    $p.out.slurp(:close)
}

check 'RAKULIB=<store>',            out-of($none, ~$site, '-e', $code) eq '6';
check 'RAKULIB=dir,<store>',        out-of($none, "$none,$site", '-e', $code) eq '6';
check 'RAKULIB=<store>/',           out-of($none, "$site/", '-e', $code) eq '6';
check 'RAKULIB=inst#<store>',       out-of($none, "inst#$site", '-e', $code) eq '6';
check '-I <store>',                 out-of($none, '', '-I', ~$site, '-e', $code) eq '6';
check 'use lib <store>',            out-of($none, '', '-e', "use lib '$site'; $code") eq '6';
check 'file#<store> is no store',   out-of($none, "file#$site", '-e', $code) eq '';
check 'no path, no module',         out-of($none, '', '-e', $code) eq '';
check 'rakubrew without install/',  out-of($home, '', '-e', $code) eq '6';

# a store that also has a lib/ of its own is still searched as a directory
$site.add('lib').mkdir;
$site.add('lib/Beside.rakumod').spurt: 'unit module Beside; sub beside is export { "beside" }';
check '<store>/lib is still a directory',
      out-of($none, ~$site, '-e', 'use Beside; print beside') eq 'beside';

say $bad ?? "FAIL ($bad)" !! 'PASS';
exit 1 if $bad;
