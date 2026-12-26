unit module FileOf;
our sub foo is export { 1 }
our &blk is export = -> $x { $x };
class K is export { method m { 1 }; submethod s { } }
multi sub mm(Int) is export { 1 }
multi sub mm(Str) is export { 2 }
sub frame-of-me is export { callframe(0).file }
sub annotated is export { callframe(0).annotations<file> }
sub frame-of-caller is export { callframe(1).file }
sub in-backtrace is export { Backtrace.new.list.map(*.file).grep(*.contains('FileOf')).head }
sub const is export { $?FILE }
sub dies is export { die "x" }
