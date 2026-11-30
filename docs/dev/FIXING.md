# Fixing an issue — the class, not the case

An issue reports one program. The bug is usually wider than the program. An
audit on 2026-11-27 found that 34 of 40 recent issue fixes did what the issue
asked and left a close neighbour of the reported case wrong
([findings/LOCAL-FIXES-2026-11-27.md](findings/LOCAL-FIXES-2026-11-27.md)).
This page is the rule that came out of it. It applies to every fix that
changes behaviour, whoever writes it.

## The five steps

**1. Name the class before writing the fix.** One sentence that does not
mention the reported program.

| the report | the class |
|---|---|
| "`Buf.new` on my class named `Buf` runs the built-in" | a user's method beats a built-in arm of the same name |
| "`[ h() ]` does not spread the Hash `h` returns" | one non-itemized Iterable in `[ ]` spreads, whatever expression produced it |
| "`$*KERNEL.nosuch` does not die" | a Systemic object is an object of its class, not a hash |

If the sentence cannot be written, the cause is not understood yet.

**2. Write the sibling probes first.** A sibling is the same behaviour
reached another way. Walk the axes; most fixes have siblings on three or four.

| axis | ask |
|---|---|
| spelling | method form, sub form, operator, meta-operator, `do`, parens, a variable in place of a literal |
| family | the other methods, operators or hooks that do the same kind of thing (`min`/`max`/`minmax`, `new`/`allocate`) |
| declarator | `my`, `our`, `has`, `state`, `constant`; sub, method, multi; a parameter |
| type | List, Array, Seq, Hash, Set, Buf, a native array; a type object and an instance; an undefined value |
| argument shape | none, one, several; named and positional; a Junction; a type held in a variable |
| quote kind | `'…'` and `"…"` are different nodes here; `‘…’`, `｢…｣` |
| tier | `--exe`, `--exe -O`, `--cnp`, `--jit` |

Put the probes in a family file, `t/siblings/families/NAME.txt`. The header
says what was fixed, the commit and the class. Then ask Rakudo:

```bash
build/rakupp t/siblings/run.raku --reference=/path/to/rakudo NAME
```

**3. Fix at the place every sibling passes through.** If the fix is a new
condition beside a shared routine (a list of method names, a test on the kind
of AST node, one declarator's code path), the siblings that do not match the
condition are still wrong. Move the fix into the routine. When that is not
possible, say why in the commit message.

Two forms to prefer:

- Test a property of the value, not the shape of the source. "Is this value
  itemized?", not "is this node a call?".
- Make the general behaviour the default and let the exception opt out. A
  mechanism each member must opt in to covers only the members that were
  reported.

**4. Run the gate, and list what is left on purpose.**

```bash
build/rakupp t/siblings/run.raku
```

A sibling that still diverges after the fix goes on `t/siblings/known.txt` in
the same commit:

```bash
build/rakupp t/siblings/run.raku --accept NAME
```

The commit message names the siblings that were left and why. A sibling that
is left by decision is a line in a file; one left by omission is the next
issue.

A fix that makes listed probes agree takes them off the list:

```bash
build/rakupp t/siblings/run.raku --prune
```

**4a. The compiled tiers answer the same, or refuse.** A fix in the
interpreter is half a fix when compiled code has a copy of the routine.
The same probes run as binaries, compared with the interpreter:

```bash
build/rakupp t/siblings/run.raku --tier=exe NAME
```

```bash
build/rakupp t/siblings/run.raku --tier=exe-O NAME
```

A probe the compiler hands to the interpreter (`bundled`) is fine. One it
compiles and answers differently is fixed in the same commit, refused in
the compiler (`src/codegen/Refusals.cpp`), or listed with `--tier=exe
--accept NAME` and named in the commit message.

**5. A comment says what must stay true.** On a new arm or shortcut, the
comment states the condition under which the code is right ("only for a plain
core type: no user class of the name, no added method"). The issue number, the
module that prompted it and the timing it bought go in the commit message.

## A shortcut is a fix too

A fast path in front of the general code must answer exactly what the general
code answers. Its siblings are the ways user code can change that answer: a
method added to a built-in type or wrapped, a user operator, a class or
constant of the same name, a mixin, a subclass, the race detector. Probe each
one with the shortcut's own program, and probe once with an argument the
shortcut rejects, to see the general code's answer beside it.

In the code, a shortcut does not spell this test itself. It asks
[`src/Pristine.h`](../../src/Pristine.h): `pristine()` when nothing may be
ignored, `pristineBut(…)` with a named waiver when something may, plus
`Interpreter::coreNameTaken(name)` for a type object. A hand-written
`builtinExt_.empty()` fails `tools/source-helpers/guards.raku`.

## What the gate compares

Standard output, the exit status and the type of the exception a run died
with. Not the wording of an error. The references in `t/siblings/expected/`
are Rakudo's answers, committed, so the gate needs no Rakudo to run.
[`t/siblings/run.raku`](../../t/siblings/run.raku) documents the file formats.
