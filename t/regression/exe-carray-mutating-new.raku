# Regression (issue #306): under --exe, a routine compiled natively declared
# `my CArray[uint8] $d .= new` from the type's text, a CArray of another
# kind than `CArray[uint8]` names, and NativeCall passed C its element count
# for a pointer: memcpy wrote to address 10 and the binary died of SIGSEGV.
# `.=` on a variable of a parameterized type is now the interpreter's.
#
# t/exe/parity.raku compiles this file and compares the binary with the
# interpreter. Contract: exit 0 + last line PASS. Runs unchanged under Rakudo.
use NativeCall;
sub memcpy(CArray[uint8], Blob, size_t) returns Pointer is native { * }

my @fail;
sub ck($got, $want, $what) { @fail.push("$what: got {$got.raku}") unless $got eqv $want }

sub copy-in() {
    my CArray[uint8] $d .= new;
    $d[9] = 0;
    memcpy($d, "hi".encode, 2);
    ($d[0], $d[1], $d[2])
}
ck copy-in(), (104, 105, 0), 'memcpy writes into the CArray a routine made with .=';

sub made() { my CArray[int32] $d .= new(1, 2, 3); $d }
ck made().WHAT === CArray[int32], True, 'it is CArray[int32] itself';
ck made()[2], 3, 'with its values';

sub typed-array() { my Array[Int] $a .= new(1, 2); $a.push(3); $a }
ck typed-array().of, Int, 'Array[Int] .= new keeps its type';

say @fail ?? "FAIL\n" ~ @fail.join("\n") !! 'PASS';
