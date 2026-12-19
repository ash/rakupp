sub guarded(Bool $fail) {
    CATCH { when /expected/ { say 'handled' } }
    die 'expected failure' if $fail;
    42
}

sub inner() {
    CATCH { when /different/ { say 'wrong handler' } }
    die 'pass to the outer handler';
}

sub outer() {
    CATCH { default { say .message } }
    inner();
    say 'unreachable';
}

say guarded(False);
say guarded(True).^name;
outer();
say (do {
    CATCH { default { say .message } }
    die 'caught inside do';
    42
}).^name;
say 'PASS';
