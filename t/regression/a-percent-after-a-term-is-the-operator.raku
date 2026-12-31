# Regression (issue #410): `4%π` was "Variable '%π' is not declared" and
# `True&True` "Undefined routine 'True'". A `%` or `&` in front of a name is the
# operator where a term has just ended (src/Lexer.cpp infixAfterTerm, 2026-12-30).
# Expectations checked against Rakudo 2026.12.

my $fails = 0;
sub ck($got, $want, $desc) {
    if $got.gist eq $want { say "ok - $desc" }
    else { $fails++; say "FAIL: $desc — {$got.gist} vs $want" }
}
my \x = 7;
my \y = 4;
my $a = 9;
my %h = k => 9;
sub nine { 9 }
sub four { 4 }
sub elems-of(%x) { %x.elems }
sub called(&x) { x() }

ck 4%π < 1, 'True', 'a number and a term';
ck (True&True).gist, 'all(True, True)', 'an enum value';
ck x%y, '3', 'two names';
ck x %y, '3', 'with a space in front';
ck $a%y, '1', 'a variable';
ck %h<k>%y, '1', 'an element';
ck %h<<k>>%y, '1', 'an element by <<k>>';
ck %h<<k>> / 3, '3', '… divided';
ck nine()%four(), '1', 'two calls';
ck 9.Int%y, '1', 'a method';
ck (1..5).map(*%y).join(' '), '1 2 3 0 1', 'a Whatever';
ck elems-of(%h), '1', 'a hash as an argument';
ck (elems-of %h), '1', '… of a listop';
ck (called &nine), '9', 'a routine as one';
ck ([+] %h.values), '9', 'a hash that a reduction takes';
ck (1, 2).map(-> $n, *%o { $n + %o.elems }).join(' '), '1 2', 'a slurpy in a pointy argument';
my $none = (\my %later)<k>;
ck %later.elems, '0', 'a hash declared behind a backslash';
my Int() %typed;
ck %typed.elems, '0', 'a typed hash';

say $fails ?? "FAILED $fails" !! 'PASS';
exit $fails ?? 1 !! 0;
