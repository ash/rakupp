# Regression: `$promise.Supply` emitted the Promise, at once, and never quit
# for a broken one (#414). The siblings are in
# t/siblings/families/a-promise-s-supply-is-its-result.txt.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got eqv $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.raku} vs {$want.raku}" }
}

# each wait is bounded, so that one that hangs fails instead
sub soon(&code) {
    my $p = start { code() };
    await Promise.anyof($p, Promise.in(20));
    $p.status ~~ Kept ?? $p.result !! "no answer: {$p.status}"
}

my $p = Promise.new;
$p.keep: 42;
ck soon({ my @g; react { whenever $p.Supply { @g.push: $_ } }; @g.join(',') }), '42', 'whenever over a kept one';
ck soon({ await $p.Supply }), 42, 'await';
ck soon({ Promise.kept((1, 2)).Supply.list.elems }), 1, 'a list is one value';
ck soon({ await Promise.in(.05).then({ 8 }).Supply }), 8, 'a pending one is waited for';

my $quit = Promise.new;
(start { die "broken" }).Supply.tap: { $quit.keep('value') }, quit => { $quit.keep('quit ' ~ .message) };
ck soon({ $quit.result }), 'quit broken', 'a broken one quits';

ck soon({ await supply { whenever Promise.allof(Promise.in(.05)) { emit $_ } } }), True,
    'a supply block waits for a combined promise';

say $fails ?? "$fails FAILED" !! 'PASS';
exit $fails ?? 1 !! 0;
