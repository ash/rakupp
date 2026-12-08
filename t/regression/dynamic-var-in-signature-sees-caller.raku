# Issue #312: `sub f(:$a = ($*X // 'unset')) { $a }` answered 'unset' when its
# caller had `my $*X = 'set'`, while the same read in the body found it. A
# signature binds before the call puts the caller's frame on the dynamic chain.
# The class: what a signature evaluates for a call — a default, a `where` as it
# binds or as a multi candidate is scored, an attribute's default at `.new` —
# sees the caller's dynamics; and a `$*x` it reads is the body's read, for the
# post-declaration check, not the enclosing block's.
# Siblings: t/siblings/families/dynamic-in-signature.txt.
#
# Contract: exit 0 + last line PASS.
my @fail;
sub check($got, $want, $what) { @fail.push("$what: got {$got.raku} want {$want.raku}") unless $got eqv $want }

sub named(:$a = ($*X // 'unset')) { $a }
sub pos($a = ($*X // 'unset')) { $a }
sub arr(:@a = (@*A // ())) { @a.elems }
sub wh($v where { $v eq $*X }) { 'ok' }
multi mw($v where $*X) { 'yes' }
multi mw($v) { 'no' }
class C { method m(:$a = $*X) { $a }; has $.attr = $*X }
{
    my $*X = 'set';
    my @*A = 1, 2, 3;
    check named(), 'set', 'a named default';
    check pos(), 'set', 'a positional default';
    check arr(), 3, 'an array default';
    check wh('set'), 'ok', 'a where clause';
    my &h = &named;
    check h(), 'set', 'a call through a & variable';
    check C.m, 'set', 'a method default';
    check C.new.attr, 'set', 'an attribute default';
}
{ my $*X = True;  check mw(1), 'yes', 'a multi where, passing' }
{ my $*X = False; check mw(1), 'no',  'a multi where, failing' }
sub near(:$a = $*X) { $a }
sub mid { my $*X = 'near'; near() }
{ my $*X = 'far'; check mid(), 'near', 'the nearest caller wins' }
check (try EVAL 'sub pd($a = $*X) { my $*X = 1; $a }; 1') // $!.^name, 'X::Dynamic::Postdeclaration',
      'a default reading $*X is the body\'s read';
check (EVAL 'sub lt(:$a = ($*X // "none")) { $a }; my $*X = "later"; lt()'), 'later',
      'an outer my $*X after the signature is fine';

if @fail { .say for @fail; say "FAIL" } else { say "PASS" }
