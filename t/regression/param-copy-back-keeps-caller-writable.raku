# Regression (issue #313): a Buf parameter the callee changes goes back to the
# caller's variable after the call. It went back with the PARAMETER's readonly
# mark, so the caller's next store into its own variable died with "Cannot
# assign to a readonly variable or a value". Under --exe a native module
# routine that returned the parameter also handed back an emptied Buf (C++
# moved the local out before it was copied back). A named Buf parameter was
# not copied back at all.
#
# t/exe/parity.raku compiles this file and compares the binary with the
# interpreter. Contract: exit 0 + last line PASS. Runs unchanged under Rakudo.
use lib $?FILE.IO.parent.add('lib').Str;
use RakuppCopyBack;

my @fail;
sub ck($got, $want, $what) { @fail.push("$what: got {$got.raku}") unless $got eqv $want }
sub bytes($b) { $b.list.join(',') }

sub append5($b) { $b.append(5); 1 }
my $x = Buf.new(1);
append5($x);
ck bytes($x), '1,5', 'the change comes back';
try { $x = Buf.new(2) }
ck bytes($x), '2', 'and the caller can store into its variable again';

sub typed(Buf $b) { $b.append(5); 1 }
sub in-a-sub() { my Buf $v = Buf.new(1); typed($v); $v = Buf.new(3); bytes($v) }
ck (try in-a-sub()), '3', 'a typed variable in a sub, through a typed parameter';

class C { method m($b) { $b.append(5); 1 } }
my $m = Buf.new(1);
C.m($m);
try { $m = Buf.new(4) }
ck bytes($m), '4', 'through a method';

sub named(:$b) { $b.append(5); 1 }
my $n = Buf.new(1);
named(:b($n));
ck bytes($n), '1,5', 'a named parameter hands the change back too';

sub assigns($b) { $b = Buf.new(9); 1 }
my $r = Buf.new(1);
ck (try assigns($r)), Nil, 'assigning to the parameter itself is still refused';

ck interpreted-caller(), ['1,2,3', '1,2,3', '4', '1,9', '5'],
   'a module routine returning its parameter to an interpreted caller';

say @fail ?? "FAIL\n" ~ @fail.join("\n") !! 'PASS';
