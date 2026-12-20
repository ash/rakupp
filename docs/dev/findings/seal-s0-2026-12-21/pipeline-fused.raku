# A functional pipeline over an array of hashes: map, grep, sort, classify,
# reduce with closures. The shape of code written in the style the docs teach.
my @people = (^30_000).map: -> $i {
    %( name => "p$i", age => 18 + ($i * 7) % 60, city => <oslo riga kyiv lima>[$i % 4],
       score => (($i * 104729) % 1000) / 10 )
};
my @adults  = @people.grep({ $_<age> >= 30 });
my @names   = @adults.map({ $_<name>.uc });
my %by-city = @adults.classify({ $_<city> });
my @ranked  = @adults.sort({ $^b<score> <=> $^a<score> }).head(5);
my $total = 0; for @adults { $total += $_<score> }
my $mean    = $total / @adults.elems;
my $oldest  = @people.max({ $_<age> });
my @squares; for 1 .. 200_000 -> $x { my $y = $x ** 2; @squares.push($y) if $y %% 3 }
my $evens = 0; for 1 .. 200_000 -> $x { $evens += $x + 1 if $x %% 2 }
say @adults.elems, ' ', @names[*-1], ' ', $mean.round(0.01);
say "$_: {%by-city{$_}.elems}" for %by-city.keys.sort;
say @ranked.map({ "$_<name>=$_<score>" }).join(' ');
say $oldest<age>, ' ', @squares.elems, ' ', $evens;
