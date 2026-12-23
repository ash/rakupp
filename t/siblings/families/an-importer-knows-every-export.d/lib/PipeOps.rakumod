unit module PipeOps;
sub infix:«|>»($a, $b) is export { "$a |> $b" }
sub infix:«<|»($a, $b) is export { "$a <| $b" }
sub infix:<|+|>($a, $b) is export { "$a |+| $b" }
sub infix:«<+>»($a, $b) is export { "$a <+> $b" }
sub infix:<%%%>($a, $b) is export { "$a %%% $b" }
sub infix:<=~~>($a, $b) is export { "$a =~~ $b" }
sub infix:«>>>»($a, $b) is export { "$a >>> $b" }
sub infix:['<+->']($a, $b) is export { "$a <+-> $b" }
sub infix:["=>>"]($a, $b) is export { "$a =>> $b" }
sub prefix:«|>»($a) is export { "pre $a" }
sub prefix:<|+|>($a) is export { "plus $a" }
sub postfix:<!>($a) is export { [*] 1..$a }
sub postfix:«<|»($a) is export { "post $a" }
