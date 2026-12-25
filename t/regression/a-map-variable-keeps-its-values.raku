# `my %args is Map = w => <A B>` keeps a list as a list, so an attribute or an
# array filled from it has two items (Locale::Dates).
sub check($got, $want, $what) { unless $got eqv $want { say "FAIL: $what: got {$got.raku}, want {$want.raku}"; exit 1 } }
class S { has @.w; has &.use is required }
my %m is Map = w => <A B>, n => [1, 2], use => { 5 };
check %m<w>.raku, '("A", "B")', 'a list';
check %m<n>.raku, '[1, 2]', 'an array';
my @x = %m<w>;
check @x.elems, 2, 'into an array';
check S.new(|%m).w.elems, 2, 'into an attribute';
my %h = w => <A B>;
my %c is Map = %h;
check %c<w>.raku, '$("A", "B")', 'what a hash holds is in a container';
try %m<z> = 1;
check $!.defined, True, 'no store after the first';
# …and a required `&.use` is named with its sigil (Scientist)
try S.new;
check $!.message, "The attribute '&!use' is required, but you did not provide a value for it.", 'the sigil';
say 'PASS';
