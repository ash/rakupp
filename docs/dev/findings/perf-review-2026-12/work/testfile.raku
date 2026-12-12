# A test file: `use Test`, a plan, and 30,000 checks. The shape of every file in
# Roast and in a module's t/ directory, where the cost is Test's own routines.
use Test;
plan 30000;
for 1 .. 10000 -> $i {
    is $i + 1, $i + 1, "sum $i";
    ok $i > 0, "positive $i";
    is-deeply [$i, $i * 2], [$i, $i * 2], "pair $i";
}
