// A grammar's rule table, kept between parses.
//
// Collecting the rules of a grammar that composes many roles costs more than
// parsing a short text with them (DSL::Entity::Geographics: more than half of
// a parse), and gives the same table until a rule changes. So the table is
// kept on the grammar's ClassInfo with a key of all it was built from, and a
// parse whose key is the same takes it as it is.
//
// Two things keep a later parse from seeing what it should not:
//   - the table is const from the moment it is handed out, and holds nothing a
//     parse finds out. Memo, captures, compiled bodies and scopes are the
//     GrammarMatcher's, which is made anew for each parse;
//   - the key is compared on every parse. Nobody has to remember to drop a
//     table: the containers it reads change their stamp when they change
//     (Stamped.h), and the walk over the parents is part of the key.
//
// RAKUPP_GRAMMAR_TABLE_CHECK=FILE builds the table afresh at every hit, stops
// the program if the kept one differs, and appends the number of hits to FILE.
#include "GrammarTable.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>

namespace rakupp {

uint64_t nextStamp() { static std::atomic<uint64_t> n{0}; return ++n; }

namespace {
// Everything buildTable reads, in the order it walks: for each class its
// stamps, its scope and how many parents follow. A null is an entry too, so
// two different hierarchies cannot come out alike.
void classKey(const ClassInfo* c, std::vector<uint64_t>& key) {
    if (!c) { key.push_back(~uint64_t(0)); return; }
    key.push_back(c->ruleStamp());
    key.push_back((uint64_t)(uintptr_t)c->declEnv.get());
    key.push_back(c->extraParents.size());
    classKey(c->parent.get(), key);
    for (auto& p : c->extraParents) classKey(p.get(), key);
}

std::shared_ptr<GrammarTable> buildTable(const ClassInfo* g, const StampedMap<std::string>& lexical,
                                         const StampedMap<std::string>& lexicalKind) {
    auto t = std::make_shared<GrammarTable>();
    // Rule names in DECLARATION order, so proto candidates keep source order:
    // the final LTM tie-break (S05: earliest-declared wins on an equal-length,
    // equal-specificity match). A std::map would give alphabetical order and
    // silently mis-rank ties.
    std::vector<std::string> declOrder;
    std::set<std::string> declSeen;
    std::map<Env*, int> homeIdx;
    auto homeOf = [&](const std::shared_ptr<Env>& e) -> int {
        if (!e) return 0;
        auto it = homeIdx.find(e.get());
        if (it != homeIdx.end()) return it->second;
        t->homes.push_back(e);
        return homeIdx[e.get()] = (int)t->homes.size() - 1;
    };
    // MOST DERIVED FIRST. Within one grammar the earliest declaration wins an LTM
    // tie; ACROSS inheritance (and role composition, which puts the composed role
    // in the parent slot) the derived declaration wins, exactly as method
    // resolution does. Walking the base first made a base candidate outrank the
    // derived one on every tie — `token h100:sym<General>` beat
    // `token h100:sym<Spanish>` on the same text, so the General ACTION ran and
    // Lingua::NumericWordForms read "ciento sesenta y tres" as 63.
    std::function<void(const ClassInfo*)> collect = [&](const ClassInfo* c) {
        if (!c) return;
        for (auto& r : c->rules) {
            if (t->rules.count(r.first)) continue; // a more-derived declaration already won
            GrammarRule rule;
            rule.pattern = grammarArrayAtoms(r.second);
            rule.kind = c->ruleKind.count(r.first) ? c->ruleKind.at(r.first) : "token";
            auto hit = c->ruleHome.find(r.first);
            rule.home = homeOf(hit != c->ruleHome.end() ? hit->second : c->declEnv);
            auto pit = c->ruleParams.find(r.first);
            if (pit != c->ruleParams.end()) rule.params = pit->second;
            // `multi rule expr(0)`: attach the literal-value candidates of this
            // name, in declaration order, so a call can dispatch on its argument
            // values before binding the generic candidate's parameters.
            if (const std::vector<std::string>* lc = c->findRuleLitCands(r.first)) {
                for (auto& key : *lc) {
                    auto pt = c->findRule(key);
                    auto ar = c->ruleLitArgs.find(key);
                    if (!pt || ar == c->ruleLitArgs.end()) continue;
                    GrammarRule::Lit lit;
                    lit.args = ar->second;
                    lit.pattern = grammarArrayAtoms(*pt);
                    auto ki = c->ruleKind.find(key);
                    lit.kind = ki != c->ruleKind.end() ? ki->second : rule.kind;
                    rule.lits.push_back(std::move(lit));
                }
                rule.litOnly = c->ruleLitOnly.count(r.first) > 0;
            }
            t->rules[r.first] = std::move(rule);
        }
        for (auto& nm : c->ruleOrder) if (declSeen.insert(nm).second) declOrder.push_back(nm);
        collect(c->parent.get());
        // `class G does A does B` puts A in the parent slot and B (and every
        // further role) in extraParents — which nothing here ever walked, so a
        // SECOND sibling role's rules simply did not exist in the grammar.
        // DSL::Shared composes three roles into every grammar and lost two.
        for (auto& p : c->extraParents) collect(p.get());
    };
    collect(g);
    // `<name>` where the grammar chain declares no such rule but a LEXICAL
    // `my regex/token/rule name {…}` is in scope: Rakudo resolves the subrule
    // to the lexical routine. Getopt::Long keeps its shared `rule name`
    // OUTSIDE the grammar and parses every option spec through it — without
    // this the subrule matched nothing and no spec ever parsed. Grammar rules
    // win on a name clash (checked first), same shadowing as the plain-regex
    // resolver's.
    for (auto& kv : lexical) {
        if (t->rules.count(kv.first)) continue;
        GrammarRule rule;
        rule.pattern = grammarArrayAtoms(kv.second);
        auto kit = lexicalKind.find(kv.first);
        rule.kind = (kit != lexicalKind.end() && !kit->second.empty()) ? kit->second : "regex";
        t->rules[kv.first] = std::move(rule);
    }
    // Safety net: any rule not seen via ruleOrder still gets ranked (append in map order).
    for (auto& r : t->rules) if (declSeen.insert(r.first).second) declOrder.push_back(r.first);

    // Register protoregex candidates: `element:<null>` / `element:sym<x>` is a
    // candidate of proto `element`; matching `<element>` tries them all (LTM).
    for (auto& nm : declOrder) {
        size_t c = nm.find(":sym<");
        if (c == std::string::npos) c = nm.find(":sym\xC2\xAB"); // :sym«…»
        if (c == std::string::npos) c = nm.find(":<");
        // a PLAIN adverb candidate — `token match:character-class { … }` — is a
        // proto member too (IO::Glob's whole matcher is built from these); any
        // `name:key` where key is a bare identifier counts, parens excluded
        // (`:foo('x')` carries an argument, not a candidate tag)
        if (c == std::string::npos) {
            size_t p2 = nm.find(':');
            if (p2 != std::string::npos && p2 > 0 && p2 + 1 < nm.size() &&
                (ascii::isalpha((unsigned char)nm[p2 + 1]) || nm[p2 + 1] == '_') &&
                nm.find('(', p2) == std::string::npos &&
                nm.find('<', p2) == std::string::npos)
                c = p2;
        }
        if (c != std::string::npos && c > 0) t->protos[nm.substr(0, c)].push_back(nm);
    }

    if (grammarFastMode()) {
        std::string p;
        for (auto& r : t->rules) {
            p += r.first; p += '\x1f';
            p += r.second.kind; p += '\x1f';
            p += r.second.pattern; p += '\x1f';
            for (auto& pm : r.second.params) { p += pm; p += '\x1d'; }
            for (auto& lc : r.second.lits) {
                p += '\x1c';
                for (auto& la : lc.args) { p += la; p += '\x1d'; }
                p += lc.kind; p += '\x1d'; p += lc.pattern;
            }
            p += r.second.litOnly ? "\x1e!" : "\x1e";
        }
        t->print = std::make_shared<const std::string>(std::move(p));
    }
    return t;
}

// --- the check (RAKUPP_GRAMMAR_TABLE_CHECK) ----------------------------------
const char* const g_tableCheck = [] {
    const char* p = std::getenv("RAKUPP_GRAMMAR_TABLE_CHECK");
    return p && *p ? p : nullptr;
}();

struct CheckCount {
    std::atomic<long> hits{0}, built{0};
    void append(const std::string& line) {
        if (std::FILE* f = std::fopen(g_tableCheck, "a")) { std::fwrite(line.data(), 1, line.size(), f); std::fclose(f); }
    }
    ~CheckCount() {
        if (g_tableCheck && built)
            append("built=" + std::to_string(built) + "\thits=" + std::to_string(hits) + "\n");
    }
};
CheckCount& checkCount() { static CheckCount c; return c; }

const char* differs(const GrammarTable& a, const GrammarTable& b) {
    if (a.homes != b.homes) return "homes";
    if (a.protos != b.protos) return "protos";
    if (a.rules.size() != b.rules.size()) return "rule names";
    for (auto i = a.rules.begin(), j = b.rules.begin(); i != a.rules.end(); ++i, ++j) {
        const GrammarRule &x = i->second, &y = j->second;
        if (i->first != j->first) return "rule names";
        if (x.pattern != y.pattern || x.kind != y.kind || x.params != y.params || x.home != y.home ||
            x.litOnly != y.litOnly || x.lits.size() != y.lits.size()) return i->first.c_str();
        for (size_t k = 0; k < x.lits.size(); k++)
            if (x.lits[k].args != y.lits[k].args || x.lits[k].pattern != y.lits[k].pattern || x.lits[k].kind != y.lits[k].kind)
                return i->first.c_str();
    }
    if ((a.print == nullptr) != (b.print == nullptr) || (a.print && *a.print != *b.print)) return "print";
    return nullptr;
}
} // namespace

std::shared_ptr<const GrammarTable> grammarTableFor(ClassInfo* g, const StampedMap<std::string>& lexical,
                                                    const StampedMap<std::string>& lexicalKind) {
    std::vector<uint64_t> key{lexical.stamp(), lexicalKind.stamp()};
    classKey(g, key);
    std::shared_ptr<const GrammarTable> kept = std::atomic_load(&g->grammarTable);
    if (kept && kept->key == key) {
        if (g_tableCheck) {
            checkCount().hits++;
            if (const char* what = differs(*kept, *buildTable(g, lexical, lexicalKind))) {
                const std::string msg = "stale grammar table: " + g->name + ": " + what + "\n";
                checkCount().append(msg);
                std::fputs(msg.c_str(), stderr);
                std::abort();
            }
        }
        return kept;
    }
    auto t = buildTable(g, lexical, lexicalKind);
    t->key = std::move(key);
    if (g_tableCheck) checkCount().built++;
    kept = std::move(t);
    std::atomic_store(&g->grammarTable, kept);
    return kept;
}

} // namespace rakupp
