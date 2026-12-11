# The smallest slang there is: an identifier may end in `?` (Slang::Piersing's
# token, without its `!`). Registered through `$*LANG.define_slang` directly,
# and the same token under Rakudo's legacy grammar and under Raku::Grammar.
my role Wink::Grammar {
    token identifier { <.ident> [ <.apostrophe> <.ident> ]* '?'? }
}

sub EXPORT() {
    my $LANG := $*LANG;
    $LANG.define_slang('MAIN', $LANG.slang_grammar('MAIN').^mixin(Wink::Grammar), $LANG.slang_actions('MAIN'));
    Map.new
}
