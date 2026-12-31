# NUMERIC-PARALLEL-PLAN P0: a hyper expression over numbers gives the same
# bits with the kernels and without them, on any number of threads.
#
# A round writes one program of random hyper expressions — a tree of operators
# and methods over native arrays, plain lists, ranges and single numbers, kept
# as a list, put into an `int` or `num` array, or folded by a reduction — and
# runs it four ways:
#
#   hand       every element from the scalar operators, in a loop, kernels off
#   generic    RAKUPP_NO_KERNELS=1
#   one        the kernels on one thread (RAKUPP_HYPER_THREADS=1)
#   kernels    as anybody runs it
#
# `generic` and the two kernel lanes must print the same, `hand` as well where
# an expression has a by-hand spelling. `hand` is the one that judges `.sum`,
# `[+]` and the like, whose folds RAKUPP_NO_KERNELS leaves on. The numbers include
# NaN, Inf, -0e0, subnormals, the largest Num, Ints beside 2**53 and 2**63,
# and zeros to divide by. The lengths lie on both sides of what a kernel splits
# over threads (2 x 16,384).
#
# Each program also has every operator and method with a kernel once by itself,
# whatever was drawn, and products and sums that come out as exactly 0e0 when
# rounded twice, as Raku asks, and as 2**-60 when a compiler fuses them.
#
#   rakupp t/oracle/hyper-bits.raku [--seconds=60] [--seed=N] [--rounds=N]
#       [--cases=40] [--keep]      # --cases: random ones a round; --keep: leave the programs, and say where
#
# Every round prints its seed; `--seed=N --rounds=1` replays it.
#
# Contract: exit 0 + last line PASS.

my $seconds = 60;
my $seed    = Int;
my $rounds  = Int;
my $cases   = 40;
my $keep    = False;
for @*ARGS -> $a {
    if    $a.starts-with('--seconds=') { $seconds = +$a.substr(10) }
    elsif $a.starts-with('--seed=')    { $seed    = +$a.substr(7) }
    elsif $a.starts-with('--rounds=')  { $rounds  = +$a.substr(9) }
    elsif $a.starts-with('--cases=')   { $cases   = +$a.substr(8) }
    elsif $a eq '--keep'               { $keep    = True }
    else { note "unknown option $a"; exit 2 }
}

# ---- the program ----------------------------------------------------------
my $prelude = q:to/END/;
    my $hand = ?%*ENV<BITS_HAND>;
    my $x = SEED;
    sub r($m) { $x = ($x * 1103515245 + 12345) % 2147483648; ($x div 8) % $m }
    my @numedge = 0e0, -0e0, NaN, Inf, -Inf, 5e-324, -2.5e-310, 1.7976931348623157e308,
                  -1.7976931348623157e308, 9007199254740993e0, 1e16, 0.1e0, -1e0, 3.5e0;
    my @intedge = 0, 1, -1, 9007199254740993, -9007199254740993, 9223372036854775807,
                  -9223372036854775807, 4611686018427387904, 3037000500, 7;
    sub num-of($kind) {
        my $v = (r(200000000) - 100000000) * 1.0000001e-3 / (1 + r(1000));
        $kind eq 'calm' ?? ($v == 0 ?? 1e0 !! $v) !! r(5) == 0 ?? @numedge[r(+@numedge)] !! $v
    }
    sub int-of($kind) {
        my $v = r(2000) - 1000;
        $kind eq 'calm' ?? ($v == 0 ?? 1 !! $v) !! r(5) == 0 ?? @intedge[r(+@intedge)] !! $v
    }
    sub shown($v) {     # (.raku writes a Num so that it reads back as the same bits, -0e0 too)
        my $s = try { $v ~~ Failure ?? "Failure({$v.exception.message})" !! $v.raku };
        ($s // "died({$!.message})").subst(' ', '_', :g)
    }
    sub put-list($id, @l) { say $id, "\t", @l.map(&shown).join(' ') }
    sub put-one($id, $v)  { say $id, "\t", shown($v) }
    END

sub program(Int $seed) {
    my $r = $seed;
    my sub r($m)     { $r = ($r * 1103515245 + 12345) % 2147483648; ($r div 8) % $m }
    my sub pick-of(@l) { @l[r(+@l)] }

    my $n    = pick-of([0, 1, 2, 3, 17, 255, 256, 257, 1000, 20000, 33000, 40000]);
    my $kind = pick-of(<calm edgy>);
    my @out  = $prelude.subst('SEED', $seed), "my \$n = $n;",
        "my num @na = (^\$n).map(\{ num-of('$kind') });",
        "my num @nb = (^\$n).map(\{ num-of('calm') });",
        "my int @ia = (^\$n).map(\{ int-of('$kind') });",
        "my int @ib = (^\$n).map(\{ int-of('calm') });",
        "my @pn = (^\$n).map(\{ num-of('$kind') });",
        "my @pi = (^\$n).map(\{ int-of('$kind') });",
        "my @mx = (^\$n).map(\{ r(2) ?? num-of('calm') !! int-of('calm') });",
        'my num @on; my int @oi;',
        'my num (@na0, @nb0); @na0 = @na; @nb0 = @nb; my int (@ia0, @ib0); @ia0 = @ia; @ib0 = @ib;',
        'my @pn0 = @pn; my @pi0 = @pi;';

    # A tree: (hyper spelling, by-hand spelling at index $i, 'int' / 'num' / 'any', a list?)
    my @num-leaf = <@na @nb @pn>.map({ ($_, "$_\[\$i]", 'num', True) });
    my @int-leaf = |<@ia @ib @pi>.map({ ($_, "$_\[\$i]", 'int', True) }), ('(^$n)', '$i', 'int', True);
    my @num-one  = <2e0 -0e0 0.1e0 1e300 -3.5e0>.map({ ("($_)", "($_)", 'num', False) });
    my @int-one  = <3 -1 7 1000>.map({ ("($_)", "($_)", 'int', False) });
    my sub leaf($want) {
        given $want {
            when 'int' { r(5) ?? pick-of(@int-leaf) !! pick-of(@int-one) }
            when 'num' { r(5) ?? pick-of(@num-leaf) !! pick-of(@num-one) }
            default    { r(6) ?? pick-of([|@num-leaf, |@int-leaf, ('@mx', '@mx[$i]', 'any', True)])
                              !! pick-of([|@num-one, |@int-one]) }
        }
    }
    my sub tree($depth, $want) {
        return leaf($want) if $depth == 0;
        if r(4) == 0 {
            my @t := tree($depth - 1, $want);
            if @t[3] {
                my $m = pick-of($want eq 'int' ?? ('abs',) !! <sqrt abs exp sin cos tan atan sinh floor round ceiling truncate sign log log2 log10>);
                return ("(@t[0])».$m", "(@t[1]).$m", $m eq 'abs' ?? @t[2] !! 'any', True);
            }
        }
        my @l := tree($depth - 1, $want);
        my @m := tree(r($depth), $want);
        my $type = @l[2] eq @m[2] ?? @l[2] !! 'any';
        my $op = pick-of($type eq 'int' ?? <+ - * + - * min max % div> !! <+ - * / + - * / min max>);
        $op = '+' if $op eq '/' && !@l[3] && !@m[3];     # (1e0/0e0 dies even where the list is empty)
        ("({hyper(@l, $op, @m)})", "(@l[1] $op @m[1])", $type, @l[3] || @m[3])
    }
    my sub hyper(@l, $op, @m) {
           @l[3] && @m[3] ?? "@l[0] »$op« @m[0]"
        !! @l[3]          ?? "@l[0] »$op» @m[0]"
        !! @m[3]          ?? "@l[0] «$op« @m[0]"
        !!                   "@l[0] $op @m[0]"
    }

    # Every operator and method a kernel has, once a round over each kind of
    # number. Each on fresh copies: an array that was unpacked once (a division
    # by zero is enough) gets no kernel, and the random cases below share theirs.
    my $fresh = 'my num (@na, @nb); @na = @na0; @nb = @nb0; my int (@ia, @ib); @ia = @ia0; @ib = @ib0; '
              ~ 'my @pn = @pn0; my @pi = @pi0;';
    my $id = $cases;
    my sub kept($hyper, $scalar) {
        @out.push: "# $hyper";
        @out.push: "\{ my \$ok = try \{ $fresh my @r = \$hand ?? (^\$n).map(-> \$i \{ $scalar }) !! ($hyper); put-list($id, @r); True }; say \"$id\\tdied\" without \$ok }";
        $id++;
    }
    for ('@pn', '@na'), ('@pn', '@nb'), ('@pi', '@ia'), ('@na', '@ib') -> ($l, $m) {
        kept("$l »$_« $m", "$l\[\$i] $_ $m\[\$i]") for '+', '-', '*', '/', '<', '<=', '>', '>=', '==', '!=';
    }
    for '@pn', '@ia' -> $l {
        kept("$l».$_", "$l\[\$i].$_") for <sqrt abs exp sin cos tan asin acos atan sinh cosh tanh
                                          log log2 log10 floor ceiling round truncate sign>;
    }

    for ^$cases -> $c {
        my $want = pick-of(<int num any>);
        my @t := tree(1 + r(3), $want);
        redo unless @t[3];
        my ($hyper, $scalar, $type) = @t;
        my $list = "(^\$n).map(-> \$i \{ $scalar })";
        my $form = r(10);
        if $form < 3 {
            if $form == 0 {     # a comparison on top, of the same type more often than not
                my $op = pick-of(['<', '<=', '>', '>=', '==', '!=']);
                @t := leaf($want) if r(2);
                my @o := leaf(@t[2]);
                if @t[3] || @o[3] {
                    $hyper = hyper(@t, $op, @o);
                    $list  = "(^\$n).map(-> \$i \{ @t[1] $op @o[1] })";
                }
            }
            @out.push: "# $hyper";
            @out.push: "\{ my \$ok = try \{ my @r = \$hand ?? $list !! ($hyper); put-list($c, @r); True }; say \"$c\\tdied\" without \$ok }";
        }
        elsif $form < 5 && $type ne 'any' {
            my ($t, $o) = $type eq 'num' ?? ('num', '@on') !! ('int', '@oi');
            my $to = r(2) ?? "my $t @r" !! $o;
            my $name = $to.words.tail;
            @out.push: "# $to = $hyper";
            @out.push: "\{ my \$ok = try \{ $to = $hyper; put-list($c, $name); True }; say \"$c\\tdied\" without \$ok }";
        }
        else {
            my $op = pick-of(<+ + * min max>);
            my ($text, $by-hand);
            if r(4) == 0 {
                $text    = "[\\+] ($hyper)";
                $by-hand = "\{ my @s; my \$acc; for ^\$n -> \$i \{ my \$v = $scalar; \$acc = \$i ?? \$acc + \$v !! \$v; \@s.push(\$acc) }; put-list($c, @s) }";
                @out.push: "# $text";
                @out.push: "\{ my \$ok = try \{ if \$hand $by-hand else \{ my @s = $text; put-list($c, @s) }; True }; say \"$c\\tdied\" without \$ok }";
                next;
            }
            # (over Ints and Nums together min and max have no one answer by hand:
            # an Int and the Num it rounds to tie, so the order of asking shows)
            $op = '+' if $type eq 'any' && $op ne '*';
            my $method = %( '+' => 'sum', min => 'min', max => 'max' ){$op};
            $text    = $method && r(2) ?? "($hyper).$method" !! "[$op] ($hyper)";
            # (`.sum` starts from 0 and `[+]` from the first number: -0e0 tells them apart)
            my $first = $text.ends-with('.sum') ?? '0 + $v' !! '$v';
            $by-hand = "\{ my \$acc; for ^\$n -> \$i \{ my \$v = $scalar; \$acc = \$i ?? (\$acc $op \$v) !! $first }; put-one($c, \$acc) }";
            @out.push: "# $text";
            @out.push: "\{ my \$ok = try \{ if \$hand && \$n > 1 $by-hand else \{ put-one($c, $text) }; True }; say \"$c\\tdied\" without \$ok }";
        }
    }

    # the products that a fused multiply-add answers differently
    @out.push: q:to/END/;
        my $one = 1e0 + 2e0 ** -30;
        my num @fa = $one xx 600;
        my num @fc = -(1e0 + 2e0 ** -29) xx 600;
        my num @fd = (@fc[0], $one);
        my num @fe = (1e0, $one);
        my num @fr = @fa »*« @fa »+« @fc;
        say 'fma-list', "\t", @fr.unique.map(&shown).join(' ');
        say 'fma-dot', "\t", shown([+] (@fd »*« @fe));
        put-list('na', @na); put-list('ia', @ia); put-list('pn', @pn); put-list('pi', @pi);
        END
    @out.join("\n")
}

# ---- the lanes ------------------------------------------------------------
my @lanes = 'hand'    => %(BITS_HAND => '1', RAKUPP_NO_KERNELS => '1'),
            'generic' => %(RAKUPP_NO_KERNELS => '1'),
            'one'     => %(RAKUPP_HYPER_THREADS => '1'),
            'kernels' => %();

sub short(Str $s) { $s.chars > 60 ?? "{$s.substr(0, 57)}…" !! $s }

# the first element two answers disagree on
sub first-difference(Str $want, Str $got) {
    my @w = $want.words;
    my @g = $got.words;
    return "lengths {+@w} and {+@g}" if @w != @g;
    my $i = (^@w).first({ @w[$_] ne @g[$_] }) // return 'spacing';
    "element $i of {+@w}: want {short @w[$i]}, got {short @g[$i]}"
}

my @fails;
my $compared = 0;
my $dir = $*TMPDIR.add("rakupp-oracle-hyper-bits-$*PID");
$dir.mkdir;

sub one-round(Int $round-seed) {
    my $file = $dir.add("$round-seed.raku");
    my $text = program($round-seed);
    $file.spurt($text);
    my %source;     # case number => its expression
    my @lines = $text.lines;
    for @lines.kv -> $k, $l {
        %source{~$0} = @lines[$k - 1].substr(2) if $l ~~ / 'say "' (\d+) '\tdied"' /;
    }
    my %said;
    for @lanes -> $lane {
        my %env = %*ENV;
        %env<RAKUPP_NO_KERNELS>:delete;
        %env<RAKUPP_HYPER_THREADS>:delete;
        %env{.key} = .value for $lane.value.pairs;
        my $p = run $*EXECUTABLE.absolute, $file.Str, :out, :err, :%env;
        my $out = $p.out.slurp(:close);
        my $err = $p.err.slurp(:close);
        if $p.exitcode != 0 {
            @fails.push: "seed $round-seed: lane {$lane.key} exit {$p.exitcode}: {short $err}";
            return;
        }
        %said{$lane.key} = $out.lines.map({ my ($k, $v) = .split("\t", 2); $k => $v // '' }).Hash;
    }
    for %said<generic>.keys.sort({ .Int // $_ }) -> $id {
        for <hand one kernels> -> $lane {
            $compared++;
            my $want = %said<generic>{$id};
            my $got  = %said{$lane}{$id} // 'nothing';
            next if $got eq $want;
            @fails.push: "seed $round-seed case $id: {%source{$id} // $id}\n"
                       ~ "      generic and $lane differ: {first-difference($want, $got)}";
        }
    }
    for <fma-list fma-dot> -> $id {
        @fails.push: "seed $round-seed $id: want 0e0, got %said<kernels>{$id}" if %said<kernels>{$id} ne '0e0';
    }
    $file.unlink unless $keep;
}

my $start = now;
my $n = 0;
my $base-seed = $seed // (now.Rat * 1000).Int % 2**31;
loop {
    my $s = $base-seed + $n;
    say "# round {$n + 1}, seed $s";
    one-round($s);
    $n++;
    last if $rounds.defined && $n >= $rounds;
    last if !$rounds.defined && now - $start >= $seconds;
    last if @fails >= 20;
}
if $keep { say "# the programs are in $dir" } else { try $dir.rmdir }

say "# $n rounds, $compared answers compared";
if @fails {
    say "not ok - $_" for @fails.head(20);
    say "# ... and {@fails - 20} more" if @fails > 20;
    say 'FAIL';
    exit 1;
}
say 'PASS';
