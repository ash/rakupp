#pragma once
// --rat=num | check | fat: a program's Rats as Nums, the run that says where
// its Rats come from, and Rats that stay exact.
//
// Raku's decimal literals and its Int / Int are exact Rats, and one Rat makes
// everything it meets a Rat. A numeric program written the ordinary way
// (`my $h = 1 / $n`) therefore runs on Rats throughout, many times slower than
// the same program on Nums. This is the switch for it, and the report that
// shows whether a program needs it.
//
//   RAKUPP_RAT=num     Each unit's tree is rewritten once, in memory, before
//                      any of it runs: a decimal literal becomes a Num, and a
//                      division gets a Num operand, so two Ints give a Num.
//                      Nothing is written back: the source and the parsed-module
//                      cache stay as they were. A unit that names Rat (a `Rat`
//                      type, `.nude`, `.numerator`, …) is left as written, and
//                      so are the modules built into the binary. What such a
//                      unit declared a Rat stays one: its `Rat` parameters,
//                      attributes and variables take a Num as `Rat(Num)` does.
//   RAKUPP_RAT=check   The program runs as written while the stores into its
//                      scalars and the results of its divisions are recorded;
//                      the report on stderr lists where Rats were made, which
//                      variables held them, and what `num` would change.
//
//   RAKUPP_RAT=fat     The opposite direction. A Rat whose denominator passes
//                      64 bits becomes a Num; with this it becomes a FatRat,
//                      so a computation that starts exact stays exact. It is
//                      Raku's own `$*RAT-OVERFLOW = FatRat`, as the default
//                      for the whole run; a program that sets the variable
//                      itself is obeyed where it does.
//
// `$*RAT-OVERFLOW` itself is honoured with or without the flag: Num (the
// default), FatRat, Failure, Exception or CX::Warn, as Rakudo reads it.
//
// The flag `--rat=VALUE` sets the variable (main.cpp), as `--color` does, so
// the engine reads one answer and a child process hears it too. `--rat=compare`
// is the CLI's alone: it runs the program both ways and compares.
#include <atomic>
#include <string>

namespace rakupp {
struct Program;
struct Assign;
struct Value;
class Interpreter;

namespace ratnum {

enum class Mode : unsigned char { Off, Num, Check, Fat };
Mode mode();   // RAKUPP_RAT, read once

// `RAT-OVERFLOW` is spelled somewhere in what this process has lexed or read
// from a cache. Until it is, and without --rat=fat, nothing can have said what
// an overflowing Rat becomes, and the spill to a Num stays the two instructions
// it was: no dynamic variable is looked for. Set by the Lexer and by the AST
// reader, neither of which links the runtime, hence a variable of the header.
inline std::atomic<bool> overflowNamed{false};
inline bool overflowAsked() { return overflowNamed.load(std::memory_order_relaxed) || mode() == Mode::Fat; }
// What a Rat whose denominator has passed 64 bits becomes, by `$*RAT-OVERFLOW`:
// `rat` is the exact value. Called only where overflowAsked().
Value overflowed(Value rat);

// True while a `check` run records. Read on hot paths (a store, a kernel's
// entry), so it is a plain bool, set before the first statement runs.
extern bool recording;

// A unit's tree has arrived, from the parser or from the cache, and nothing
// of it has run. `file` is the path its source was read from, or the name
// `-e` code goes by.
void onUnit(Program& prog, const std::string& name, const std::string& file);

// The same rewrite for a unit that is being compiled (`--exe`), under `num`
// only: a compiled program has no run to record. `program` is false for a
// module the binary embeds, which is kept or changed without a word.
void compileUnit(Program& prog, const std::string& name, bool program = true);

// evalAssign's hook: true when this store is to be recorded, in which case the
// caller answers with store().
bool enter(const Assign* a);
Value store(Interpreter& I, Assign* a, bool sink);

// Print what the `check` run saw. Does nothing in the other modes.
void report();

} // namespace ratnum
} // namespace rakupp
