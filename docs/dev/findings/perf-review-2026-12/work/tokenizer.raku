# A hand-written tokenizer and a recursive-descent evaluator for arithmetic:
# regex matching at a position, given/when on token kinds, recursion, arrays of
# pairs. The shape of a small interpreter or a config-file reader.
my $src = (1 .. 1_000).map({ "($_ + 3) * {$_ % 7 + 1} - x$_ / 2" }).join(" + ");

sub tokenize(Str $s) {
    my @t;
    my $pos = 0;
    my $len = $s.chars;
    while $pos < $len {
        my $c = $s.substr($pos, 1);
        if $c eq ' ' { $pos++; next }
        if $c ~~ /\d/ {
            my $m = $s.match(/\d+/, :pos($pos));
            @t.push: 'num' => +$m;
            $pos = $m.to;
        }
        elsif $c ~~ /<[a..z]>/ {
            my $m = $s.match(/\w+/, :pos($pos));
            @t.push: 'id' => ~$m;
            $pos = $m.to;
        }
        else { @t.push: 'op' => $c; $pos++ }
    }
    @t
}

my @tok = tokenize($src);
my $i = 0;
my %env;
sub peek() { $i < @tok.elems ?? @tok[$i] !! ('eof' => '') }
sub take-tok() { @tok[$i++] }
sub primary() {
    my $t = take-tok();
    given $t.key {
        when 'num' { return $t.value }
        when 'id'  { return %env{$t.value} //= $t.value.chars }
        default    { my $v = expr(); take-tok(); return $v }
    }
}
sub term() {
    my $v = primary();
    while peek().key eq 'op' && peek().value eq '*' | '/' {
        my $op = take-tok().value;
        my $r  = primary();
        $v = $op eq '*' ?? $v * $r !! $v / $r;
    }
    $v
}
sub expr() {
    my $v = term();
    while peek().key eq 'op' && peek().value eq '+' | '-' {
        my $op = take-tok().value;
        my $r  = term();
        $v = $op eq '+' ?? $v + $r !! $v - $r;
    }
    $v
}
my $result = expr();
say @tok.elems, ' ', $result.Num.round(0.001), ' ', %env.elems;
