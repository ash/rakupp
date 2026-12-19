proto MAIN(|) { * }

multi MAIN('inverse-laplace', Bool :$protocol-version!) { say 'protocol:1' }
multi MAIN('inverse-laplace', Str:D $input) { say "input:$input" }
multi MAIN('inverse-laplace', Str:U $input) { say "undefined:{$input.^name}" }

multi MAIN() {
    MAIN('inverse-laplace', Str);
    MAIN('inverse-laplace', 'sample.dat');
    MAIN('inverse-laplace', :protocol-version);
    MAIN('constant', 'sample.dat');
    say 'PASS';
}

multi MAIN('constant', Str $input) { say "ordinary:$input" }
multi MAIN('constant', Str $input where { True }) { say "chosen:$input" }
multi MAIN('reject', Int $input where { False }) { say "rejected:$input" }

multi MAIN('size', Str :SymbSize(:$size) where { $_.Rat >= 0 } = '1.0') { say "size:$size" }

sub valid-label(Str $label --> Bool) { $label.starts-with('data-') }
multi MAIN('label', Str $label where { valid-label($_) }) { say "label:$label" }
