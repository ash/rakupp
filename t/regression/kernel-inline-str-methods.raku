# A loop kernel compiles a method in place when the method computes what the
# kernel can (KERNEL-PLAN: objects the loop makes or reads, their accessors and
# plain method bodies). Two spellings kept a Str-valued method out: a
# double-quoted literal, which is an InterpStr even with nothing interpolated
# (`" has "`), and a body that is a single `return E`, which went the
# statement route whose value slot takes only an Int, a Num or a Bool. mutsu's
# benchmarks/bench-class.raku, whose methods are
#     method describe()  { return $.name ~ " has " ~ $.legs ~ " legs" }
#     method full-info() { return self.describe() ~ " (" ~ $.breed ~ ")" }
#     method bark()      { return "Woof!" }
# ran its main loop interpreted: 8.3 ms, Rakudo 7.2; 3.3 ms as a kernel.
#
# The answers are Rakudo 2026.11's, with the kernels on and off; each loop
# here must compile, but the one under a user `infix:<~>`, which must not be
# entered. The sibling probes are t/siblings/families/kernel-inline-str-methods.txt.
#
# Contract: exit 0 + last line PASS.
unless $*RAKU.compiler.name eq 'Raku++' {
    note 'kernel-inline-str-methods: not rakupp, no kernels to check';
    say 'PASS';
    exit 0;
}

my @fail;
my $bin = $*EXECUTABLE.absolute;
my $f = $*TMPDIR.add("rakupp-kernel-strmeth-{$*PID}.raku");
LEAVE { try $f.unlink }
$f.spurt: q:to/END/;
    class Animal { has $.name; has $.legs; method describe() { return $.name ~ " has " ~ $.legs ~ " legs" } }
    class Dog is Animal { has $.breed; method bark() { return "Woof!" }; method full-info() { return self.describe() ~ " (" ~ $.breed ~ ")" } }
    class Seam { has $.base; method acc() { $!base ~ "\x[301]" } }
    my $a = 0; for 1..1000 -> $i { my $d = Dog.new(name => "Rex", legs => 4, breed => "Lab"); $a += $d.full-info().chars + $d.bark().chars }
    my $s = Seam.new(base => "e"); my $b = 0; for 1..100 { $b += $s.acc().chars }
    my $r = Dog.new(name => "Rex", legs => 4, breed => "Lab"); my $c = 0; for 1..100 { $c++ if $r.describe() eq "Rex has 4 legs" }
    say "$a $b $c";
    END
my $want = '25000 100 100';

my %env = %*ENV;
%env<RAKUPP_NO_KERNELS>:delete;
%env<RAKUPP_KERNEL_TRACE> = 1;
my $k = run($bin, $f.absolute, :out, :err, :%env);
my $kout = $k.out.slurp(:close).trim;
my $trace = $k.err.slurp(:close);
@fail.push("kernels on: {$kout.raku}") unless $kout eq $want;
for 4, 5, 6 -> $line {
    @fail.push("the loop at line $line entered no kernel") unless $trace.contains("loop at line $line compiled");
}

%env<RAKUPP_KERNEL_TRACE>:delete;
%env<RAKUPP_NO_KERNELS> = 1;
my $n = run($bin, $f.absolute, :out, :err, :%env);
my $nout = $n.out.slurp(:close).trim; $n.err.slurp(:close);
@fail.push("kernels off: {$nout.raku}") unless $nout eq $want;

# …and a user `~` keeps the method's loop out (the program-wide filter, last)
my $g = $*TMPDIR.add("rakupp-kernel-strmeth-op-{$*PID}.raku");
LEAVE { try $g.unlink }
$g.spurt: q:to/END/;
    class A { has $.s; method d() { return $!s ~ "b" } }
    multi infix:<~>(Str $a, Str $b where "b") { "custom" }
    my $a = A.new(s => "a"); my $c = 0; for 1..10 { $c += $a.d().chars }; say "$c {$a.d}";
    END
%env<RAKUPP_NO_KERNELS>:delete;
%env<RAKUPP_KERNEL_TRACE> = 1;
my $u = run($bin, $g.absolute, :out, :err, :%env);
my $uout = $u.out.slurp(:close).trim;
my $utrace = $u.err.slurp(:close);
@fail.push("user infix: {$uout.raku}") unless $uout eq '60 custom';
@fail.push("the loop under a user ~ was entered") unless $utrace.contains("not entered: the program shadows operator ~");

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
