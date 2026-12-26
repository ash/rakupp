unit class User1;
use Enum1;
sub kind($g) is export { given $g { when wkbPoint {
    'p' }
  when wkbLine { 'l' } } }
