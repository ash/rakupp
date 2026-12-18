my %*SUB-MAIN-OPTS = :named-anywhere, :allow-no;
multi MAIN() { }
multi MAIN('fit', Str :fm(:$fit-methods) where { True } = 'default',
           Int :$workers = 0, Bool :$parallel = True, *%extra) {
    say "$fit-methods/$workers/$parallel";
    say %extra.keys.sort.join(',');
}

sub options(Str :outer(:middle(:$inner)) = 'default', *%extra) {
    die "wrong alias selection" unless $inner eq 'value';
    die "wrong remaining named arguments" unless %extra.keys.sort.join(',') eq 'extra,outer';
}
options(:inner<value>, :outer<unused>, :extra);
say 'PASS';
