unit module Checker;
sub check(&h) is export { say &h ~~ Block; say &h ~~ Code }
sub typed(Block $b) is export { 'typed ok' }
sub today is export { Date.new(2026,1,2).Str }
sub later is export { EVAL 'Block.^name' }
