# Exports through `sub EXPORT`, whose names the build cannot read ahead.
my sub shout($s) { $s.uc ~ '!' }
my sub after($s, $t) { "after:$s/$t" }
my sub uc($s) { "my-uc($s)" }
sub EXPORT(*@names) {
    my %all = '&shout' => &shout, '&after' => &after, '&uc' => &uc;
    Map.new: @names ?? (%all{@names.map('&' ~ *)}:p) !! %all
}
