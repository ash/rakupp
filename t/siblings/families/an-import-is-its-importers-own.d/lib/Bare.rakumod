unit module Bare;
sub sees($n) is export { ::($n) ~~ Failure ?? 'no' !! 'yes' }
sub evals($c) is export { (try EVAL $c) // 'refused' }
