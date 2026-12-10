unit module EvInside;
sub inside is export { EVAL 'use EvOps; 2 * 3 ⊞ 4' }
