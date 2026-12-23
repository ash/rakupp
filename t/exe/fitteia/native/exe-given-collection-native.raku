sub kept() { ['host', 8142] }

my @output;
given 'outer' {
    with kept() -> @settings {
        @output.push: @settings.join(':');
        @output.push: $_;
    }
    my $value = do with {ip => 'loopback'} -> %settings {
        %settings<ip>
    };
    @output.push: $value;
    with Array { @output.push: 'unexpected' }
    else -> @settings { @output.push: @settings.^name }
}
say @output.join('|');
say 'PASS' if @output.join('|') eq 'host:8142|outer|loopback|Array';
