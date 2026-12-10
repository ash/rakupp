# Regression (#320): a role's stubbed PRIVATE method is not a requirement.
# `class Math::Matrix does Math::Matrix::Util` died at the class declaration,
# "Method '!clone-rows' must be implemented by Math::Matrix because it is
# required by roles", for a private stub the class never implements and
# nothing calls. Rakudo requires a role's public stubs only: a private one
# composes like any private method, and calling it is what dies, X::StubCode.
# The neighbours are in t/siblings/families/private-stub-in-role.txt.
# Contract: exit 0 + last line PASS.
my @fail;

sub died-as(&code) { my $t = ''; try { code; CATCH { default { $t = .^name } } }; $t }

# the reported shape: some of the role's private stubs implemented, one not
role Util {
    method !rows       { ... }
    method !clone-rows { ... }
    method count { self!rows.elems }
    method copy  { self!clone-rows }
}
class Matrix does Util {
    has @!rows is built;
    method !rows { @!rows }
}
my $m = Matrix.new(rows => [1, 2, 3]);
@fail.push('implemented')   unless $m.count == 3;
@fail.push('stub-call')     unless died-as({ $m.copy }) eq 'X::StubCode';

# every way a role reaches a type
role R { method !priv { ... }; method pub { 'pub' }; method call { self!priv } }
class Also { also does R }
@fail.push('also-does')     unless Also.new.pub eq 'pub' && died-as({ Also.new.call }) eq 'X::StubCode';
role Outer does R { }
class ViaRole does Outer { }
@fail.push('role-does-role') unless ViaRole.new.pub eq 'pub' && died-as({ ViaRole.new.call }) eq 'X::StubCode';
@fail.push('pun')           unless R.new.pub eq 'pub' && died-as({ R.new.call }) eq 'X::StubCode';
my $mixed = 42 but R;
@fail.push('but')           unless $mixed.pub eq 'pub' && died-as({ $mixed.call }) eq 'X::StubCode';

# a private method is not inherited, so a parent's does not answer for the stub
class Base { method !priv { 'base' } }
class Child is Base does R { }
@fail.push('parent-private') unless died-as({ Child.new.call }) eq 'X::StubCode';

# another role's real private method takes the stub's place, in either order
role Impl { method !foo { 'p' } }
role Stub { method !foo { ... }; method bar { self!foo } }
class ImplFirst does Impl does Stub { }
class StubFirst does Stub does Impl { }
@fail.push('impl-then-stub') unless ImplFirst.new.bar eq 'p';
@fail.push('stub-then-impl') unless StubFirst.new.bar eq 'p';

# a PUBLIC stub is still required, and a private method of its name does not cover it
@fail.push('public-required')
    unless died-as({ EVAL 'role PR { method !p { ... }; method q { ... } }; class PC does PR { }' }) eq 'X::Comp::AdHoc';
@fail.push('private-not-public')
    unless died-as({ EVAL 'role QR { method q { ... } }; class QC does QR { method !q { 1 } }' }) eq 'X::Comp::AdHoc';

if @fail { note "FAILED: @fail[]"; say 'FAIL' } else { say 'PASS' }
