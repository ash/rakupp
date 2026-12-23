unit module Vars;
our $shared is export = 1;
our @list is export = 1, 2;
constant LIMIT is export = 10;
enum Hue is export <Red Green>;
subset Small of Int is export where * < 5;
sub bump is export { $shared++; @list.push(9); $shared }
sub seen is export { $shared, @list.elems }
