unit module Wants;
use Mine;
sub wants is export { Block.new.who }
sub ret(--> Block) is export { mk() }
