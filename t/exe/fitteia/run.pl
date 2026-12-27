#!/usr/bin/env perl
use v5.16;
use strict;
use warnings;
use Cwd qw(abs_path);
use File::Spec;
use File::Temp qw(tempdir);
use FindBin qw($RealBin);
use JSON::PP qw(decode_json);

my %exact = (
    'main-constrained-dispatch-native' =>
        "undefined:Str\ninput:sample.dat\nprotocol:1\nchosen:sample.dat\nPASS\n",
    'exe-scoped-routine-require' => "before\n3\nloaded\n97\n42\n97\n42\n3\n42\nPASS\n",
);
my %cli = (
    'exe-named-slurpy-native' => [
        [0, "PASS\nmin/1/False\nextra\n", qw(fit --fit-methods=min --workers=1 --no-parallel --extra)],
    ],
    'main-constrained-dispatch-native' => [
        [0, "protocol:1\n", qw(--protocol-version inverse-laplace)],
        [0, "input:sample.dat\n", qw(inverse-laplace sample.dat)],
        [2, "", qw(reject 2)],
        [0, "size:2.5\n", qw(--SymbSize=2.5 size)],
        [2, "", qw(--SymbSize=-1 size)],
        [0, "label:data-sample\n", qw(label data-sample)],
    ],
);

my $usage = "Usage: perl $0 /path/to/rakupp [fixture ...]\n";
die $usage unless @ARGV;
my $compiler = abs_path(shift);
die $usage unless defined $compiler && -f $compiler && -x _;
my %wanted = map { $_ => 1 } @ARGV;
my @cases;
for my $kind (qw(interpreter native)) {
    my $dir = File::Spec->catdir($RealBin, $kind);
    opendir my $dh, $dir or die "$dir: $!";
    for my $file (sort readdir $dh) {
        next unless $file =~ /^(.+)\.raku\z/;
        my $name = $1;
        next if @ARGV && !delete $wanted{$name};
        push @cases, [$kind, $name, File::Spec->catfile($dir, $file)];
    }
}
die "Unknown fixtures: ", join(', ', sort keys %wanted), "\n" if %wanted;
die "No fixtures found\n" unless @cases;

delete @ENV{qw(RAKUPP_HOME RAKULIB RAKUPP_OPT RAKUPP_NO_AOT)};
$ENV{RAKUPP_DEPS} = '0';
my $work = tempdir('fitteia-fixtures-XXXXXXXX', TMPDIR => 1, CLEANUP => 1);
$work = abs_path($work);
$| = 1;

sub read_output {
    my ($file) = @_;
    open my $fh, '<', "$work/$file" or die "$file: $!";
    local $/;
    my $text = <$fh> // '';
    $text =~ s/\r\n?/\n/g;
    return $text;
}

# Separate files let both streams drain even for large compiler diagnostics.
sub run {
    my @cmd = @_;
    my $pid = fork();
    die "fork: $!" unless defined $pid;
    unless ($pid) {
        chdir $work or die "chdir: $!";
        open STDIN, '<', File::Spec->devnull or die "stdin: $!";
        open STDOUT, '>', 'stdout' or die "stdout: $!";
        open STDERR, '>', 'stderr' or die "stderr: $!";
        exec { $cmd[0] } @cmd or die "exec $cmd[0]: $!";
    }
    my $timeout;
    local $SIG{ALRM} = sub { $timeout = 1; kill 'KILL', $pid };
    alarm 120;
    my $done;
    do { $done = waitpid($pid, 0) } while $done < 0 && $!{EINTR};
    my $status = $?;
    alarm 0;
    die "waitpid: $!" if $done < 0;
    return {code => 124, out => '', err => "timed out after 120 seconds\n"} if $timeout;
    my $code = ($status & 127) ? 128 + ($status & 127) : $status >> 8;
    return {code => $code, out => read_output('stdout'), err => read_output('stderr')};
}

sub diagnostics {
    my ($result) = @_;
    return ("exit $result->{code}", split(/\n/, $result->{err}), split(/\n/, $result->{out}));
}

sub passed {
    my ($name, $result) = @_;
    return 0 if $result->{code};
    return $result->{out} eq $exact{$name} if exists $exact{$name};
    return $result->{out} =~ /(?:^|\n)PASS\n?\z/;
}

sub check_native {
    my ($name, $path) = @_;
    my $bin = File::Spec->catfile($work, $name . ($^O eq 'MSWin32' ? '.exe' : ''));
    my $build = run($compiler, '--exe', $path, '-o', $bin);
    return ('compile error', diagnostics($build)) if $build->{code};
    my $info = run($compiler, '--exe-info', $bin);
    return ('manifest error', diagnostics($info)) if $info->{code};
    my $json = $info->{out};
    $json =~ s/^RAKUPP-EXE-MANIFEST //;
    my $mode = eval { decode_json($json)->{mode} };
    return ('missing manifest', diagnostics($info)) unless defined $mode && !ref $mode;

    my @details;
    my $result = run($bin);
    push @details, 'runtime failed', diagnostics($result) unless passed($name, $result);
    for my $case (@{$cli{$name} // []}) {
        my ($code, $out, @args) = @$case;
        my $actual = run($bin, @args);
        next if $actual->{code} == $code && $actual->{out} eq $out;
        $out =~ s/\n/\\n/g;
        push @details, "arguments @args: expected exit $code, stdout '$out'", diagnostics($actual);
    }
    if ($mode ne 'native') {
        unshift @details, grep { /^note:/ } split /\n/, $build->{err};
        @details = diagnostics($build) unless @details;
    }
    return ($mode, @details);
}

my ($count, $failed) = (0, 0);
for my $case (@cases) {
    my ($kind, $name, $path) = @$case;
    my ($mode, @details);
    if ($kind eq 'native') {
        ($mode, @details) = check_native($name, $path);
    } else {
        $mode = $kind;
        my $result = run($compiler, $path);
        @details = diagnostics($result) unless passed($name, $result);
    }
    my $ok = $mode eq $kind && !@details;
    ++$failed unless $ok;
    print ($ok ? 'ok ' : 'not ok ');
    print ++$count, " - $name [$mode]\n";
    print "# $_\n" for @details;
}
print "1..$count\n";
exit($failed ? 1 : 0);
