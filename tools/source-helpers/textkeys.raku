#!/usr/bin/env rakupp
# Text as a key at run time: a count per source file that may only go down.
#
#   rakupp tools/source-helpers/textkeys.raku            # check; exit 1 when a file is over
#   rakupp tools/source-helpers/textkeys.raku --record   # write the ceilings file
#   rakupp tools/source-helpers/textkeys.raku --list     # every line counted
#   rakupp tools/source-helpers/textkeys.raku --root=DIR
#
# The interpreter decides many things by looking a name up in a table of
# strings: is this method one that takes its list as it is, is this operator a
# set operator, is this type name a native one. Each lookup hashes or compares
# text the parser already had in its hands. The performance review of
# 2026-12-12 found four such tables among the ten most expensive functions of
# an ordinary program and counted the tables themselves
# (docs/dev/findings/PERF-REVIEW-2026-12-12.md, Y1). The fix is the same every
# time: resolve the name once, at parse time or on first use, to a number, a
# flag on the node or a pointer.
#
# Not every table is on a hot path, and no script can tell which is. What a
# script can do is keep the number from growing while the hot ones are taken
# out: it counts, per hand-written file under src/, the definitions of a
# static set or map keyed by std::string or std::string_view
#
#     static const std::set<std::string> kNames = {…};
#     static std::unordered_map<std::string, int> cache;
#
# and compares the count with the file's ceiling in textkeys.txt. A new table
# fails the check. That is the point: the author either keys it by something
# resolved earlier, or raises the ceiling with --record and says in the commit
# why this lookup is not on a path that runs per operation. A file that lost
# tables is reported, so the ceilings follow the code down.

my $root = $*PROGRAM.parent.parent.parent;
my $record = False;
my $list   = False;
for @*ARGS {
    if /^ '--root=' (.+) $/ { $root = (~$0).IO }
    elsif $_ eq '--record'  { $record = True }
    elsif $_ eq '--list'    { $list = True }
    else { note "unknown option: $_"; exit 2 }
}
my $CEILINGS = $*PROGRAM.parent.add('textkeys.txt');

sub generated(IO::Path $f --> Bool) {
    so $f.basename ~~ /^ ['unicode_' .* | 'JsRuntimeSrc.cpp' | 'raku_docs_index_gen.cpp'] $/
}

my %count;
for $root.add('src').dir.grep({ .extension eq 'cpp' | 'h' && !generated($_) }).sort(*.basename) -> $f {
    my $n = 0;
    for $f.lines.kv -> $i, $line {
        next unless $line.contains('static') && $line.contains('<std::string');
        next unless $line ~~ / 'static' \s+ [ [ 'const' | 'thread_local' | 'inline' ] \s+ ]*
                               'std::' 'unordered_'? [ 'set' | 'map' ] '<std::string' '_view'? <[,>]> /;
        $n++;
        say "src/{$f.basename}:{$i + 1}: {$line.trim.substr(0, 110)}" if $list;
    }
    %count{$f.basename} = $n if $n;
}
my $total = %count.values.sum;

if $record {
    my @out =
        "# Static sets and maps keyed by text, per source file: a ceiling each.",
        "# tools/source-helpers/textkeys.raku checks it and --record rewrites it.",
        "# A count may go down at any time; one that goes up is explained in the",
        "# commit that records it.",
        "total $total",
        |%count.sort(*.key).map({ "{.key} {.value}" });
    $CEILINGS.spurt(@out.join("\n") ~ "\n");
    say "textkeys: recorded $total tables in {%count.elems} files";
    exit 0;
}
exit 0 if $list;

unless $CEILINGS.e {
    note "textkeys: no ceilings file ({$CEILINGS.basename}); --record writes it";
    exit 2;
}
my %ceil;
for $CEILINGS.lines.grep({ .chars && !.starts-with('#') }) {
    my ($name, $n) = .words;
    %ceil{$name} = +$n;
}
my @over;
my @under;
for %count.sort(*.key) {
    my $c = %ceil{.key} // 0;
    @over.push:  "over: src/{.key} has {.value} static sets or maps keyed by text, its ceiling is $c" if .value > $c;
    @under.push: "{.key} {.value} of $c" if .value < $c;
}
for %ceil.keys.grep({ $_ ne 'total' && !%count{$_} }).sort { @under.push: "$_ 0 of %ceil{$_}" }
say "textkeys: $total static sets and maps keyed by text in {%count.elems} files (ceiling {%ceil<total> // '?'})";
say "  $_" for @over;
say "  note: under its ceiling, record to tighten: {@under.join(', ')}" if @under;
if @over {
    say "textkeys: {@over.elems} over. Key the lookup by something resolved earlier (a number, a flag on the "
      ~ "node, a pointer), or raise the ceiling with --record and say in the commit why it is off the hot path.";
    exit 1;
}
say "textkeys: OK";
