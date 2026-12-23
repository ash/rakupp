unit module Issue350Checker;

sub check-core-types(&handler) is export {
    (&handler ~~ Block, &handler ~~ Code)
}

sub accept-core-types(Block $block, Code $code) is export { True }
