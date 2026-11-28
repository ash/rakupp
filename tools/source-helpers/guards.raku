#!/usr/bin/env rakupp
# A shortcut asks src/Pristine.h whether user code could answer instead of it.
# This check keeps the hand-written forms from coming back.
#
#   rakupp tools/source-helpers/guards.raku            # check; exit 1 on a finding
#   rakupp tools/source-helpers/guards.raku --root=DIR
#
# Before 2026-11-28 each shortcut spelled its own guard: `builtinExt_.empty()`
# stood in 18 of them with a different set of companions each time, about 25
# more asked nothing, and 22 divergences from Rakudo came out of the gaps
# (docs/dev/findings/LOCAL-FIXES-2026-11-27.md). The rules:
#
#   1. No `builtinExt_.empty()`. A shortcut asks pristine() or pristineBut(…);
#      other code asks touched(Touch::Ext).
#   2. `builtinExt_[…]` is written in one place, Interpreter::extMethodsFor,
#      which arms Touch::Ext. A method added any other way would leave every
#      shortcut answering for the built-in.
#   3. `haveCustomHows_` is set on a line that also arms Touch::Hows.
#
# What it does not check: a value's own tags (rtQueryPlain and its kin), a
# name the program took (Interpreter::coreNameTaken), and the per-spelling
# operator filters. Those are tests a shortcut makes or forgets one by one;
# t/siblings/families/shortcut-guards.txt is where a forgotten one shows.

my $root = $*PROGRAM.parent.parent.parent;
for @*ARGS { if /^ '--root=' (.+) $/ { $root = (~$0).IO } else { note "unknown option: $_"; exit 2 } }

my @findings;
for $root.add('src').dir.grep({ .extension eq 'cpp' | 'h' }).sort(*.basename) -> $f {
    my $name = $f.basename;
    for $f.lines.kv -> $i, $line {
        my $at = "src/$name:{$i + 1}";
        if $line.contains('builtinExt_.empty()') {
            @findings.push: "$at: `builtinExt_.empty()` — ask pristine(), pristineBut(…) or touched(Touch::Ext)";
        }
        if $line.contains('builtinExt_[') && !$line.contains('extMethodsFor(const std::string& type)') {
            @findings.push: "$at: `builtinExt_[…]` — add through extMethodsFor(type), which arms Touch::Ext";
        }
        if $line ~~ / 'haveCustomHows_' \s* [ '=' <!before '='> | '.store' ] / && !$line.contains('touch(Touch::Hows)') {
            @findings.push: "$at: `haveCustomHows_` is set without touch(Touch::Hows)";
        }
    }
}
say "finding: $_" for @findings;
say "guards: {+@findings ?? +@findings ~ ' finding(s)' !! 'OK'}";
exit @findings ?? 1 !! 0;
