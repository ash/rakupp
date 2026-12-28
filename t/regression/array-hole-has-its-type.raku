# `my Int @a; @a[2] = 1; @a.shift` answered (Any), where `@a[0]` answers (Int).
use Test;
plan 9;
{ my Int @a; @a[2] = 1; ok @a.shift === Int, '.shift of a hole'; is @a.elems, 2, '…takes it off' }
{ my Int @a; @a[2] = 1; @a.pop; ok @a.pop === Int, '.pop of a hole' }
{ my Int @a; @a[2] = 1; ok shift(@a) === Int, 'shift(@a)'; pop(@a); ok pop(@a) === Int, 'pop(@a)' }
{ my @a is default(7); @a[1] = 1; is shift(@a), 7, 'shift(@a) of an array with a default' }
{ my @a; @a[1] = 1; ok @a.shift === Any, 'an untyped array has Any' }
{ my Int @a; @a[1] = 1; my Int $x = @a.shift; ok $x === Int, 'what was taken fits a variable of the type' }
{ my @a = [1, 2], 3; is @a.shift.elems, 2, 'an element that is there is itself' }
