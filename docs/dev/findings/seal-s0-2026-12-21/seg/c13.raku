my @squares = (1 .. 200_000).map(* ** 2).grep(* %% 3); say @squares.elems;
