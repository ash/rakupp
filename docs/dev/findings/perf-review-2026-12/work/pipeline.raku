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
my $mean    = ([+] @adults.map({ $_<score> })) / @adults.elems;
my $oldest  = @people.max({ $_<age> });
my @squares = (1 .. 200_000).map(* ** 2).grep(* %% 3);
my $evens   = (1 .. 200_000).grep(* %% 2).map(* + 1).sum;
say @adults.elems, ' ', @names[*-1], ' ', $mean.round(0.01);
say "$_: {%by-city{$_}.elems}" for %by-city.keys.sort;
say @ranked.map({ "$_<name>=$_<score>" }).join(' ');
say $oldest<age>, ' ', @squares.elems, ' ', $evens;
