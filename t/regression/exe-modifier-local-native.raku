sub aliases(Bool $load) {
    my %aliases = (model => 'line') if $load;
    %aliases<second> = 'fit';
    %aliases.keys.sort.join(',')
}

my $name = 'ignored' if False;
my @names = <first second.rakutest>.map({
    my $test = "$_.rakutest" unless .contains(/rakutest/);
    $test // $_
});
say aliases(True);
say aliases(False);
say @names.join(',');
say 'PASS' if !$name.defined && aliases(True) eq 'model,second'
    && aliases(False) eq 'second'
    && @names.join(',') eq 'first.rakutest,second.rakutest';
