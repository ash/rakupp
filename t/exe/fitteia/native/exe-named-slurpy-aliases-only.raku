sub options(Str :outer(:middle(:$inner)) = 'default', *%extra) {
    die "wrong alias selection" unless $inner eq 'value';
    die "wrong remaining named arguments" unless %extra.keys.sort.join(',') eq 'extra,outer';
}
options(:inner<value>, :outer<unused>, :extra);
say 'PASS';
