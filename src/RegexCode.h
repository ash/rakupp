#pragma once
// RegexCode.h — running the code written inside a regex (RegexCode.cpp)
#include "Interpreter.h"
#include "InterpreterParts.h"
#include "KeptCode.h"
#include "Regex.h"
#include <set>

namespace rakupp {

// One match call's runs of its code: whose subject it is, and what they leave.
struct RxCodeRun {
    const std::string& subject;
    std::shared_ptr<std::string>& orig;   // the subject, as its Matches share it (made here when still null)
    long selfFrom = -1;                   // where `self` began, when that is not where the match began
    Interpreter::RxStates states;
};

// What a `make` gave, as the engine carries it (MState::made), and the Match's
inline std::shared_ptr<const void> rxMade(PRef<Value> v) { return std::make_shared<PRef<Value>>(std::move(v)); }
inline void giveMade(Value& m, const std::shared_ptr<const void>& made) {
    if (made) m.setPairVal(*static_cast<const PRef<Value>*>(made.get()));
}

// Where the engine stood when it came to the code.
struct RxCodeAt {
    long from, to;
    const GrammarHooks::NamedMap& named;
    const std::vector<std::pair<long, long>>& caps;
    const RxCursorCaps* cc;   // …with every occurrence of each capture, when it offers them
};

namespace RxWants { enum : unsigned { Code = 1, Pattern = 2, Test = 4, Count = 8 }; }

// The regex one method call — a `.contains`, a `.comb`, a `.split` — searches
// its subject with, as `~~` would match it: the code in it runs, and a
// `<name>` calls the `my token name` in scope.
struct CallRegex {
    CallRegex(Interpreter& I, const std::string& subject, const std::string& pattern);
    CallRegex(const CallRegex&) = delete;
    CallRegex& operator=(const CallRegex&) = delete;
    bool search(long pos, RxMatch& m);           // the next match from `pos` on
    bool span(long pos, long& from, long& to);   // …of which the span is all that is wanted
    Value match(const RxMatch& m);               // the Match of the one just found
private:
    Interpreter& I;
    const std::string& subj;
    std::shared_ptr<std::string> orig;
    std::shared_ptr<const Regex> re;
    GrammarHooks hooks;
    const GrammarHooks* use = nullptr;
    RxCodeRun run;
    std::set<std::string> lexNames;
    SubResolver resolver;
    LexRegexLookup lookup;
};

} // namespace rakupp
