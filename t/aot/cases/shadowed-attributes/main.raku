use lib $?FILE.IO.parent.add('lib');
use Shadow;
#aot-expect: bundled
class Grandchild is Child {
    has $!x = "G";
    method gx { $!x }             #aot: native
    method set-g($v) { $!x = $v } #aot: native
}
my $c = Child.new;
$c.set-p("p");
say $c.px, $c.cx, $c.kept.(), $c.through;
say $c.push(3), " ", $c.cl;
$c.writer.("w");
say $c.px, $c.cx;
my $g = Grandchild.new;
$g.set-g("g");
$g.writer.("q");
say $g.px, $g.cx, $g.gx, $g.kept.(), $g.through;
