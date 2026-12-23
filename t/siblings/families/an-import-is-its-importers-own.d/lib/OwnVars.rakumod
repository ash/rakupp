unit module OwnVars;
use Vars;
sub own is export { LIMIT, Green, 3 ~~ Small, 7 ~~ Small, $shared }
sub hue(Hue $h --> Hue) is export { $h }
class Holder is export { has Hue $.h; has Small $.s = 2; method lim { LIMIT } }
