use RakuppDynExport <shout after flip>;
unit module RakuppClosureImports;
sub pointy() is export { -> $s { shout($s) } }
sub in-map() is export { <a b>.map({ shout($_) }).join(',') }
sub operator-name() is export { -> $s { after($s, 'a') } }
sub shadowed-builtin($s) is export { flip($s) }
sub shadowed-builtin-closure() is export { -> $s { flip($s) } }
