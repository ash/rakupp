use lib $?FILE.IO.parent.add('lib');
use Issue350Checker;
use Issue350Namesakes;

die "importer lost its Block class" unless Block.^name eq 'Issue350Namesakes::Block';
die "importer lost its Code class" unless Code.^name eq 'Issue350Namesakes::Code';

my &handler = -> $value { $value };
my ($block, $code) = check-core-types(&handler);
die "separate module's type checks: Block=$block, Code=$code" unless $block && $code;
die "separate module rejected a core-typed argument" unless accept-core-types(&handler, &handler);

say 'PASS';
