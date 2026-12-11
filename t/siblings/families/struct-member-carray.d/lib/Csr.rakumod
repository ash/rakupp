# Structs in native memory whose members are C arrays, as a C library hands them out:
# the arrays are calloc'ed, so the struct's members are bare pointers with no length.
unit module Csr;
use NativeCall;

sub calloc(size_t, size_t --> Pointer) is native { * }

class M is repr('CStruct') is export {
    has CArray[num64] $.values;
    has CArray[int32] $.cols;
    has CArray[uint8] $.bytes;
    has CArray[int64] $.wide;
    has CArray[num32] $.singles;
    has int32 $.n;
    submethod BUILD(:$n = 8) {
        $!values  := nativecast(CArray[num64], calloc($n, 8));
        $!cols    := nativecast(CArray[int32], calloc($n, 4));
        $!bytes   := nativecast(CArray[uint8], calloc($n, 1));
        $!wide    := nativecast(CArray[int64], calloc($n, 8));
        $!singles := nativecast(CArray[num32], calloc($n, 4));
        $!n = $n;
    }
    method fill { for ^$!n -> $i { self.values[$i] = ($i / 4).Num; self.cols[$i] = $i * 3 }; self }
    method sum  { my $t = 0e0; for ^$!n -> $i { $t += self.values[$i] * self.cols[$i] }; $t }
}

# a member that was never set: a NULL pointer
class Unset is repr('CStruct') is export {
    has CArray[int32] $.cols;
    has int32 $.n;
}

# a method of the member's name answers instead of the member
class Shadow is repr('CStruct') is export {
    has CArray[int32] $!cols;
    has int32 $.n;
    submethod BUILD { $!cols := nativecast(CArray[int32], calloc(4, 4)) }
    method cols { [7, 8, 9] }
    method native-second { $!cols[1] }
}

class Holder is export { has $.m }
