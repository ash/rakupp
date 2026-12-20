# A functional pipeline over an array of hashes: map, grep, sort, classify,
# reduce with closures. The shape of code written in the style the docs teach.
my @people = (^30_000).map: -> $i {
    %( name => "p$i", age => 18 + ($i * 7) % 60, city => <oslo riga kyiv lima>[$i % 4],
       score => (($i * 104729) % 1000) / 10 )
};
my @adults; for @people { @adults.push($_) if $_<age> >= 30 }; my @names; for @adults { @names.push($_<name>.uc) }; say @names[*-1];
