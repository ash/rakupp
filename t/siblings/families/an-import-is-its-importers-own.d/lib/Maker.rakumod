unit module Maker;
use Shape;
sub make(--> Block) is export { Block.new(w => 3) }
sub width(Block $b) is export { $b.w }
