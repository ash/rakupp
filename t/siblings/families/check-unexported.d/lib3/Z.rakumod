unit module Z;
our $Q = 1;
our @QA = 1, 2;
our %QH = a => 1;
our $EXP is export = 2;
our $TAGGED is export(:extra) = 3;
our sub oursub() { 'o' }
sub lexsub() { 'l' }
sub expsub() is export { 'e' }
sub tagsub() is export(:extra) { 't' }
class Hidden { }
my class MyHidden { }
class Shown is export { }
constant HK = 5;
constant EK is export = 6;
enum HE <ha hb>;
our &code = { 1 };
