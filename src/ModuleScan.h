#pragma once
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace rakupp {

// What one module's source text declares that matters to a file that uses it
// (Parser::readModuleText). Of the text alone, and const once made: every file
// that uses the module, on any thread, is handed the same one.
struct ModuleScan {
    std::vector<std::string> wordInfixSubs;   // `sub div`: a routine named like a word infix
    std::vector<std::string> capSubs;         // `sub Foo`
    std::vector<std::string> subs;            // every `sub name`: a routine wants a term, so `name - 1` gives it -1
    std::vector<std::string> types;           // classes, roles and grammars, by whole name
    std::set<std::string> quoteWords;         // `sub tr … is export`
    std::vector<std::string> uses;            // the modules it uses, in order
    std::vector<std::string> terms;           // `sub term:<name>`
    struct Op { std::string cat, name, decl; bool multi; };   // decl: signature and traits
    std::vector<Op> ops;                      // in the order they are registered
    std::vector<std::string> sigilless;       // constants, and the members of exported enums
    std::vector<std::string> declTypes;       // …and the enums
    // What it hands on of the names it imports itself. Nothing, unless it has
    // an export mechanism besides `is export`; Named: those its text mentions
    // (`sub EXPORT { Map.new('&tr' => &tr) }`); All: it copies a stash
    // (`Other::EXPORT::DEFAULT::.pairs`), and the text does not say what is in it.
    enum class HandsOn { Nothing, Named, All } handsOn = HandsOn::Nothing;
    std::string text;                         // Named: the source, to look a name up in
    bool mentionsSub(const std::string& name) const;   // `&name`, as a whole word
    bool mentions(const std::string& name) const { return text.find(name) != std::string::npos; }
};

// The scan of `src`, made by `read` the first time this text is met.
std::shared_ptr<const ModuleScan> moduleScanOf(const std::string& src,
                                               std::shared_ptr<const ModuleScan> (*read)(const std::string&));
}
