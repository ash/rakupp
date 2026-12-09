#pragma once
#include "Regex.h"
#include "Value.h"

namespace rakupp {
// The rule table of grammar `g`: the one its last parse used when nothing it
// was built from has changed since, else a new one. `lexical` and `lexicalKind`
// are the `my regex NAME` in scope (Interpreter::namedRegex_).
std::shared_ptr<const GrammarTable> grammarTableFor(ClassInfo* g, const StampedMap<std::string>& lexical,
                                                    const StampedMap<std::string>& lexicalKind);
// `@array` atoms of a rule body as the blocks the matcher evaluates
// (InterpreterRegex.cpp). Of the text alone: a table keeps the answer.
std::string grammarArrayAtoms(const std::string& pat);
}
