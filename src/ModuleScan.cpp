// A module's source is read for what it declares by every file that uses it,
// directly or through another module, and each file has its own Parser: 37
// sources that use one another (DSL::Entity::Geographics) were read 398 times,
// two fifths of the time it took to load them. The answer is kept here.
//
// It is kept under the module's whole text, not its name or path. A name can
// come to mean another file (`use lib`, an install) and a file can be written
// again while the program runs; a text always declares the same things. So
// there is nothing to invalidate.
//
// RAKUPP_MODULE_SCAN_CHECK=FILE reads the text again at every reuse, stops the
// program if the answers differ, and appends the number of reuses to FILE.
#include "ModuleScan.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

namespace rakupp {

namespace {
const char* const g_scanCheck = [] {
    const char* p = std::getenv("RAKUPP_MODULE_SCAN_CHECK");
    return p && *p ? p : nullptr;
}();

struct CheckCount {
    std::atomic<long> read{0}, reused{0};
    void append(const std::string& line) {
        if (std::FILE* f = std::fopen(g_scanCheck, "a")) { std::fwrite(line.data(), 1, line.size(), f); std::fclose(f); }
    }
    ~CheckCount() {
        if (g_scanCheck && read) append("read=" + std::to_string(read) + "\treused=" + std::to_string(reused) + "\n");
    }
};
CheckCount& checkCount() { static CheckCount c; return c; }

const char* differs(const ModuleScan& a, const ModuleScan& b) {
    if (a.wordInfixSubs != b.wordInfixSubs) return "word infix subs";
    if (a.capSubs != b.capSubs) return "capitalised subs";
    if (a.types != b.types) return "types";
    if (a.quoteWords != b.quoteWords) return "quote words";
    if (a.uses != b.uses) return "uses";
    if (a.terms != b.terms) return "terms";
    if (a.sigilless != b.sigilless) return "sigilless names";
    if (a.declTypes != b.declTypes) return "enums";
    if (a.handsOn != b.handsOn || a.text != b.text) return "what it hands on";
    if (a.ops.size() != b.ops.size()) return "operators";
    for (size_t i = 0; i < a.ops.size(); i++)
        if (a.ops[i].cat != b.ops[i].cat || a.ops[i].name != b.ops[i].name || a.ops[i].decl != b.ops[i].decl ||
            a.ops[i].multi != b.ops[i].multi) return "operators";
    return nullptr;
}

// Enough for any program's modules. One that keeps rewriting a module and
// using it again starts over now and then, rather than keeping every version.
constexpr size_t kMaxKept = 1024;
} // namespace

bool ModuleScan::mentionsSub(const std::string& name) const {
    const std::string n = "&" + name;
    for (size_t p = text.find(n); p != std::string::npos; p = text.find(n, p + 1)) {
        const unsigned char c = p + n.size() < text.size() ? (unsigned char)text[p + n.size()] : 0;
        if (!(c >= 0x80 || c == '_' || c == '-' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')))
            return true;
    }
    return false;
}

std::shared_ptr<const ModuleScan> moduleScanOf(const std::string& src,
                                               std::shared_ptr<const ModuleScan> (*read)(const std::string&)) {
    static std::mutex mu;   // (a `start { EVAL 'use M' }` parses on its own thread)
    static std::unordered_map<std::string, std::shared_ptr<const ModuleScan>> kept;
    std::shared_ptr<const ModuleScan> have;
    {
        std::lock_guard<std::mutex> lk(mu);
        auto it = kept.find(src);
        if (it != kept.end()) have = it->second;
    }
    if (have) {
        if (g_scanCheck) {
            checkCount().reused++;
            if (const char* what = differs(*have, *read(src))) {
                const std::string msg = std::string("module scan differs: ") + what + ": " + src.substr(0, 80) + "\n";
                checkCount().append(msg);
                std::fputs(msg.c_str(), stderr);
                std::abort();
            }
        }
        return have;
    }
    // not under the lock: reading an enum's declaration parses it
    have = read(src);
    if (g_scanCheck) checkCount().read++;
    std::lock_guard<std::mutex> lk(mu);
    if (kept.size() >= kMaxKept) kept.clear();
    kept.emplace(src, have);
    return have;
}

} // namespace rakupp
