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
    std::vector<std::string> types;           // classes, roles and grammars, by whole name
    std::set<std::string> quoteWords;         // `sub tr … is export`
    std::vector<std::string> uses;            // the modules it uses, in order
    std::vector<std::string> terms;           // `sub term:<name>`
    struct Op { std::string cat, name, decl; bool multi; };   // decl: signature and traits
    std::vector<Op> ops;                      // in the order they are registered
    std::vector<std::string> sigilless;       // constants, and the members of exported enums
    std::vector<std::string> declTypes;       // …and the enums
};

// The scan of `src`, made by `read` the first time this text is met.
std::shared_ptr<const ModuleScan> moduleScanOf(const std::string& src,
                                               std::shared_ptr<const ModuleScan> (*read)(const std::string&));
}
