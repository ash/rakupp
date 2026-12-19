# A topical for selects one branch per iteration, with the original topic.
my @parts;
for '/a/./b/../c'.split('/') {
    when '' | '.' { }
    when '..' { @parts.pop if @parts }
    default { @parts.push: $_ }
}
die @parts.raku unless @parts eqv ['a', 'c'];

my @seen;
sub finish() { succeed 'finished' }
for 1..4 {
    when 1 { @seen.push('first'); finish(); @seen.push('unreachable') }
    when 1|2 { @seen.push('second'); next }
    when 3 { @seen.push('third') }
    default { @seen.push('other') }
}
die @seen.raku unless @seen eqv ['first', 'second', 'third', 'other'];
say 'PASS';
