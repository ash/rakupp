# Exports through `sub EXPORT`, so a build cannot read the names ahead.
my sub shout($s) { $s.uc ~ '!' }
my sub after($s, $t) { "after:$s/$t" }
my sub flip($s) { "my-flip($s)" }
sub EXPORT(*@names) {
    my %all = '&shout' => &shout, '&after' => &after, '&flip' => &flip;
    Map.new: @names ?? (%all{@names.map('&' ~ *)}:p) !! %all
}
