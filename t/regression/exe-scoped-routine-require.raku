# The selected routines are bound after require runs, within this block.
# Both calls use one module activation. Outside the block, abs is the core one.
use lib $?FILE.IO.parent.add('lib').Str;

sub with-module() {
    require RakuppScopedRequire <&abs &scoped-required-answer>;
    say abs(-3);
    say scoped-required-answer();
}

sub deferred-call() {
    my &later = { scoped-required-answer() };
    require RakuppScopedRequire <&scoped-required-answer>;
    return &later;
}

say 'before';
say abs(-3);
with-module();
with-module();
say abs(-3);
my &call = deferred-call();
say call();
say 'PASS';
