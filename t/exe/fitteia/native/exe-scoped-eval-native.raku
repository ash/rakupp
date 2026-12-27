# Embedded source registration has to be declared in a native executable.
use lib $?FILE.IO.parent.add('lib').Str;

sub answer() {
    require RakuppScopedEval <&evaluated>;
    evaluated()
}

die 'evaluation failed' unless answer() == 42;
say 'PASS';
