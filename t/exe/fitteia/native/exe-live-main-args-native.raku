my @rest = ('fit', 'signal.dat');
@*ARGS = @rest;
@*ARGS[1] = 'updated.dat';

multi MAIN('fit', Str:D $file) {
    say $file;
    say 'PASS' if $file eq 'updated.dat';
}
