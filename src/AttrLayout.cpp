// AttrLayout.cpp — an object's attribute keys, laid out by its class
// (OBJECT-SLOTS-PLAN.md batch 1). See AttrLayout.h.
#include "AttrLayout.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#ifdef _WIN32
#include <process.h>
static long processId() { return (long)_getpid(); }
#else
#include <unistd.h>
static long processId() { return (long)getpid(); }
#endif

namespace rakupp {

bool attrLayoutMatches(const AttrLayout& l, const AttrChainView& chain) {
    if (l.built.size() != chain.n) return false;
    for (size_t i = 0; i < chain.n; i++)
        if (l.built[i].first != chain.at(i) || l.built[i].second != chain.at(i)->attrs.size()) return false;
    return true;
}

std::shared_ptr<const AttrLayout> attrLayoutFor(ClassInfo* ci, const AttrChainView& chain) {
    std::shared_ptr<const AttrLayout> cur = std::atomic_load(&ci->attrLayout);
    if (cur && attrLayoutMatches(*cur, chain)) return cur;
    // built under one lock (rare: once per class version), published atomically:
    // objects of one class are made on worker threads too
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    cur = std::atomic_load(&ci->attrLayout);
    if (cur && attrLayoutMatches(*cur, chain)) return cur;
    auto l = std::make_shared<AttrLayout>();
    for (size_t i = 0; i < chain.n; i++) l->built.emplace_back(chain.at(i), chain.at(i)->attrs.size());
    // runAttrDefaults' walk (eachAttrLevel), each level's attributes in
    // declaration order; a key's place is its first store
    std::set<std::string> have;
    std::string buf;
    eachAttrLevel(chain, [&](size_t lvlIx, size_t) {
        for (auto& at : chain.at(lvlIx)->attrs) {
            const std::string& k = attrStoreKey(chain, lvlIx, at, buf);
            if (have.insert(k).second) l->keys.push_back(k);
        }
    });
    static std::atomic<uint32_t> ids{0};
    l->id = ids.fetch_add(1, std::memory_order_relaxed) + 1;
    for (auto& k : l->keys) l->hashes.push_back(ValueHash::keyHash(k));
    cur = l;
    ci->attrLayoutOwned.push_back(cur);   // (under mu)
    std::atomic_store(&ci->attrLayout, cur);
    ci->attrLayoutHint = cur.get();
    return cur;
}

namespace {
struct ChainOf {   // a class's chain, held
    ClassInfo* buf[8];
    std::vector<ClassInfo*> spill;
    size_t n = 0;
    explicit ChainOf(const ClassInfo* ci) { attrChainOf(const_cast<ClassInfo*>(ci), buf, spill, n); }
    AttrChainView view() const { return {buf, &spill, n}; }
};
}

// (a role mixed into the object is a class of its own, which does it)
static bool isOwner(const ClassInfo* c, const std::string& owner) {
    return c->name == owner || (c->doneRoles.count(owner) && c->name.find("+{") != std::string::npos);
}

const ClassInfo* chainClassNamed(const ClassInfo* ci, const std::string& owner) {
    const ChainOf held(ci);
    for (size_t i = 0; i < held.n; i++)
        if (isOwner(held.view().at(i), owner)) return held.view().at(i);
    return nullptr;
}

int attrsShadowedSlow(const ClassInfo* ci) {
    const ChainOf held(ci);
    const AttrChainView chain = held.view();
    std::map<std::string, size_t> seen;   // a name, and the level that has it
    int r = 0;
    for (size_t i = 0; i < chain.n && r < 2; i++)
        for (auto& a : chain.at(i)->attrs) {
            auto it = seen.emplace(a.name, i);
            if (!it.second) r = std::max(r, it.first->second == i ? 1 : 2);
        }
    return ci->shadowsAttrs = (signed char)r;
}

const ClassAttr* ownAttrIn(const ClassInfo* ci, const std::string& owner, char sigil, std::string_view bare, std::string& buf) {
    const ChainOf held(ci);
    const AttrChainView chain = held.view();
    for (size_t i = 0; i < chain.n; i++) {
        if (!isOwner(chain.at(i), owner)) continue;
        const ClassAttr* found = nullptr;
        for (auto& a : chain.at(i)->attrs)
            if (a.name == bare && (!found || a.sigil == sigil)) found = &a;
        if (!found) return nullptr;
        const std::string& k = attrStoreKey(chain, i, *found, buf);
        if (&k != &buf) buf = k;
        return found;
    }
    return nullptr;
}

// --- the check (RAKUPP_ATTR_LAYOUT_CHECK) ------------------------------------

const char* const g_attrLayoutCheck = [] {
    const char* p = std::getenv("RAKUPP_ATTR_LAYOUT_CHECK");
    return p && *p ? p : nullptr;
}();

namespace {
struct CheckLog {
    std::mutex mu;
    std::set<std::string> seen;   // each distinct line once per process
    long checked = 0, differed = 0;
    // one line per write, appended: every process of a Roast run shares the file
    void append(const std::string& line) {
        if (std::FILE* f = std::fopen(g_attrLayoutCheck, "a")) {
            std::fwrite(line.data(), 1, line.size(), f);
            std::fclose(f);
        }
    }
    ~CheckLog() {
        if (checked)
            append(std::to_string(processId()) + "\tsummary\tchecked=" + std::to_string(checked) +
                   "\tdiffered=" + std::to_string(differed) + "\n");
    }
};
CheckLog& checkLog() { static CheckLog l; return l; }
std::string shown(const std::vector<std::string>& ks) {
    std::string out;
    for (auto& k : ks) {
        if (!out.empty()) out += ",";
        for (char c : k) {
            if (c == '\x01') out += "\\x01";
            else out += c;
        }
    }
    return out;
}
}  // namespace

void attrLayoutCheck(const ObjectData& od, ClassInfo* ci, const AttrChainView& chain, bool wasEmpty) {
    std::shared_ptr<const AttrLayout> layout = attrLayoutFor(ci, chain);
    std::vector<std::string> stored, inLayout;
    bool beyond = false;
    std::set<std::string> lk(layout->keys.begin(), layout->keys.end());
    for (const auto& kv : od.attrs) {
        stored.push_back(kv.first);
        if (lk.count(kv.first)) inLayout.push_back(kv.first);
        else beyond = true;
    }
    // what differs: the table held keys before the walk (nonempty), a layout key
    // was never stored (missing), the layout's keys were stored in another order
    // (order), or a key the layout lacks was stored (beyond)
    std::string kinds;
    auto add = [&](const char* k) { kinds += kinds.empty() ? k : std::string(",") + k; };
    if (!wasEmpty) add("nonempty");
    if (inLayout.size() != layout->keys.size()) add("missing");
    else if (inLayout != layout->keys) add("order");
    if (beyond) add("beyond");
    CheckLog& L = checkLog();
    std::lock_guard<std::mutex> g(L.mu);
    L.checked++;
    if (kinds.empty()) return;
    L.differed++;
    std::string line = kinds + "\t" + ci->name + "\tstored=" + shown(stored) + "\tlayout=" + shown(layout->keys);
    if (!L.seen.insert(line).second) return;
    L.append(std::to_string(processId()) + "\t" + line + "\n");
}

}  // namespace rakupp
