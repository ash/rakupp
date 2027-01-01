#include "AsciiCtype.h"
#include "Regex.h"
#include "LtmNfa.h"
#include "Interpreter.h"   // RakuError: feature-stub throws must escape the ctor

namespace rakupp { bool ltmModeOn(); }
bool rakupp::ltmModeOn() {
    // TRUE LTM IS THE DEFAULT (v3, LTM-PLAN phase 4): `|` alternations and
    // proto dispatch rank by declarative prefix via the NFA. RAKUPP_LTM=0
    // selects the legacy greedy-probe ranker — kept for one release as the
    // escape hatch and bisection tool, then the probe path retires.
    static const bool on = [] {
        const char* e = std::getenv("RAKUPP_LTM");
        return !(e && *e && std::string(e) == "0");
    }();
    return on;
}
#include <iostream>
#include <mutex>
#include <chrono>
#include <map>
#include <cstdint>
#include <memory>
#include <cstring>
#include <cstdlib>
#include "Unicode.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <system_error>
#include <thread>

// Full case folding for :i matching (CaseFolding.txt F-entries, the common
// set): one codepoint may fold to SEVERAL — `ß` folds to "ss", so
// `"Weiß" ~~ m:i/WEISS/` matches. Everything else takes the simple fold
// (lowercase mapping; ς normalises to σ so both sigmas compare equal).
static void foldCpPush(uint32_t cp, std::vector<uint32_t>& out) {
    switch (cp) {
        case 0x00DF: case 0x1E9E: out.push_back('s'); out.push_back('s'); return;   // ß ẞ
        case 0xFB00: out.push_back('f'); out.push_back('f'); return;                // ff-ligature
        case 0xFB01: out.push_back('f'); out.push_back('i'); return;
        case 0xFB02: out.push_back('f'); out.push_back('l'); return;
        case 0xFB03: out.push_back('f'); out.push_back('f'); out.push_back('i'); return;
        case 0xFB04: out.push_back('f'); out.push_back('f'); out.push_back('l'); return;
        case 0xFB05: case 0xFB06: out.push_back('s'); out.push_back('t'); return;
        case 0x0149: out.push_back(0x02BC); out.push_back('n'); return;             // ŉ
        case 0x0130: out.push_back('i'); out.push_back(0x0307); return;             // İ
        case 0x0390: out.push_back(0x03B9); out.push_back(0x0308); out.push_back(0x0301); return; // ΐ
        case 0x03B0: out.push_back(0x03C5); out.push_back(0x0308); out.push_back(0x0301); return; // ΰ
        case 0x03C2: out.push_back(0x03C3); return;                                 // final sigma folds to σ
        default: break;
    }
    for (uint32_t c : rakupp::uniCaseMap(cp, 0)) out.push_back(c);
}

namespace rakupp {

static int32_t namedCp(const std::string& nm); // \c[NAME] resolver (defined below)

// A subrule node's name, resolved in THIS matcher and cached on the node. A
// node can outlive the matcher that first resolved it — a `<{ code }>` pattern
// is compiled once and kept for the interpreter's life, and the next parse's
// matcher is another — so the cache says whose it is (GrammarMatcher::serial).
// One lock for building an alternation's LTM automaton, whichever matcher asks.
static std::mutex& ltmBuildMutex() { static std::mutex m; return m; }

template <class N> static inline void nodeMeta(const N* n, GrammarMatcher& g) {
    if (n->metaOwner != g.serial) { n->metaCache = &g.nameMeta(n->ruleName); n->metaOwner = g.serial; }
}

Regex::Regex(const std::string& pattern, const std::string& flags) : pat_(pattern) {
    for (char f : flags) {
        if (f == 'i') icase_ = true;
        if (f == 's') sigspace_ = true;
        if (f == 'r') ratchet_ = true;
        if (f == 'm') curImark_ = true; // external :ignoremark adverb
        if (f == '5') p5_ = true;       // Perl 5 pattern syntax (:P5/:Perl5)
    }
    // The lexer bakes `m:P5:i/…/` adverbs into the pattern as leading `:name `
    // tokens. A `:P5`/`:Perl5` among them switches the whole pattern to Perl 5
    // syntax, where `:` is a literal — so the adverb run must be consumed HERE,
    // not by skipWs(). Scan without committing; commit only when :P5 was seen
    // (Raku-syntax patterns keep the normal scoped-adverb handling).
    if (!p5_ && !pat_.empty() && pat_[0] == ':') {
        size_t p = 0; bool sawP5 = false, sawI = false;
        while (p < pat_.size() && pat_[p] == ':') {
            size_t j = p + 1;
            if (j < pat_.size() && pat_[j] == '!') j++;
            size_t ns = j;
            while (j < pat_.size() && ascii::isalnum((unsigned char)pat_[j])) j++;
            if (j == ns) break;
            std::string name = pat_.substr(ns, j - ns);
            if (j < pat_.size() && pat_[j] == '(') { // :nth(3)-style argument
                int d = 0;
                while (j < pat_.size()) { char c = pat_[j++]; if (c == '(') d++; else if (c == ')' && --d == 0) break; }
            }
            if (j < pat_.size() && pat_[j] == ' ') j++;
            else if (j < pat_.size()) break; // not the lexer's `:adv ` shape — a pattern colon
            if (name == "P5" || name == "Perl5") sawP5 = true;
            else if (name == "i" || name == "ignorecase") sawI = true;
            p = j;
        }
        if (sawP5) { p5_ = true; pos_ = p; if (sawI) icase_ = true; }
    }
    curIcase_ = icase_;
    curRatchet_ = ratchet_;
    try {
        if (p5_) {
            root_ = p5Alt();
            if (!eof()) throw P5BadPattern{}; // e.g. an unmatched `)`
        } else {
            root_ = parseAlt();
            if (!eof()) ok_ = false; // trailing garbage (e.g. unbalanced)
        }
    } catch (ObsoleteEscape& oe) {
        ok_ = false; obsolete_ = oe.seq;
    } catch (BadEscape& be) {
        ok_ = false; badEscape_ = be.seq;
    } catch (FeatureNotBuilt&) {
        // X::Feature::NotBuilt from a SLIM stub (a \c[NAME] needing the cut
        // name table, a <:Script<…>> needing the cut props table). Folding
        // that into ok_=false would turn "this binary lacks the feature" into
        // a silent no-match — the exact failure mode SLIM-PLAN bans. Every
        // OTHER throw (a bad \c name, ordinary syntax trouble) keeps the
        // established lenient behaviour below.
        throw;
    } catch (...) {
        ok_ = false;
    }
    topCaps_.swap(scopeCaps_);   // whatever the outermost scope collected is `$0 $1 …`
    // Perl 5 numbers every group from one flat counter, nested or not, and its
    // front-end never opened a scope — so there every slot is a top-level one.
    if (p5_) { topCaps_.clear(); for (int i = 0; i < ncaps_; i++) topCaps_.push_back(i); }
    capsFlat_ = (long)topCaps_.size() == (long)ncaps_;
    for (size_t i = 0; capsFlat_ && i < topCaps_.size(); i++) capsFlat_ = topCaps_[i] == (int)i;
    markRepeatedNames();
    if (ok_ && root_) buildPrefilter();
}

// ---- search prefilters (see Regex.h) -----------------------------------------
// Does anything under `n` run code or reach outside the pattern while it is
// being matched? Such an attempt is observable even when it fails.
bool Regex::hasEffects(const Node* n) {
    if (!n) return false;
    switch (n->k) {
        case K::Code: case K::Subrule: case K::VarMatch: case K::CondRef: return true;
        default: break;
    }
    if (!n->repCode.empty()) return true;
    for (auto& c : n->kids) if (hasEffects(c.get())) return true;
    return hasEffects(n->sep.get());
}

// Nothing under `n` asks the interpreter anything (Regex.h, standsAlone). A
// subrule counts only as one of the built-in classes and word tests, called by
// its plain name: builtinRuleMatch answers -2 for a name it does not know.
static long builtinRuleMatch(const std::string& nm, const std::string& s, long pos, long len);
size_t Regex::varNameStart(const std::string& s, size_t i) {
    if (uniIdentCharAt(s, i + 1, true)) return i + 1;
    return i + 2 < s.size() && (s[i + 1] == '*' || s[i + 1] == '.') && uniIdentCharAt(s, i + 2, true) ? i + 2 : 0;
}
bool Regex::aloneNode(const Node* n, bool& rules, bool* code) {
    if (!n) return true;
    if (n->k == K::VarMatch || n->k == K::CondRef) return false;
    if (n->k == K::Code || !n->repCode.empty() || !n->dynCode.empty()) { if (!code) return false; *code = true; }
    if (n->k == K::Subrule) {
        static const std::string one = "a";
        if (n->inlineRx || !n->ruleArgs.empty() || n->ruleName == "~~" ||
            (n->dynCode.empty() && builtinRuleMatch(n->ruleName, one, 0, 1) == -2)) return false;
        rules = true;   // (a `<{ … }>` too: the regex it answers may call a `my token`)
    }
    for (auto& c : n->kids) if (!aloneNode(c.get(), rules, code)) return false;
    return aloneNode(n->sep.get(), rules, code);
}

// The bytes a match of `n` can begin with. `any` = not known (every byte);
// `nullable` = `n` can match without consuming anything, so what follows it
// can supply the first byte too.
void Regex::firstOf(const Node* n, FirstInfo& out) const {
    auto add = [&](unsigned c) { out.set[c >> 5] |= (1u << (c & 31)); };
    auto addHigh = [&] { for (unsigned c = 0x80; c < 256; c++) add(c); };
    switch (n->k) {
        case K::Lit: {
            if (n->lit.empty()) { out.nullable = true; return; }
            if (n->imark) { out.any = true; return; }   // base-codepoint comparison
            unsigned char b = (unsigned char)n->lit[0];
            if (n->icase) {
                // full case folding: a non-ASCII subject character can fold to an
                // ASCII one (the Kelvin sign is `k`), and a non-ASCII literal to anything
                if (b >= 0x80) { out.any = true; return; }
                add((unsigned char)ascii::tolower(b)); add((unsigned char)ascii::toupper(b)); addHigh();
                return;
            }
            add(b);
            return;
        }
        case K::Class: {
            // the per-byte table answers ASCII; every byte >= 0x80 may begin a
            // multibyte member, and a property or a multi-codepoint member is
            // not in the table at all
            // (…and under :ignoremark a member matches by its BASE character —
            // `:m <[\x[e1]]>` takes a plain "a" — which the table does not know)
            if (!n->uprop.empty() || !n->clusterMembers.empty() || n->imark) { out.any = true; return; }
            for (unsigned c = 0; c < 0x80; c++) if (classMatch(n, (char)c)) add(c);
            // a CRLF grapheme may be a member (crlfInClass), and it BEGINS with a
            // CR: `"\r\n" ~~ /^<-[\v]>$/` must not be skipped at its first byte
            add('\r');
            addHigh();
            return;
        }
        case K::Seq: {
            for (auto& kid : n->kids) {
                FirstInfo ki;
                firstOf(kid.get(), ki);
                if (ki.any) { out.any = true; return; }
                for (int i = 0; i < 8; i++) out.set[i] |= ki.set[i];
                if (!ki.nullable) return;
            }
            out.nullable = true;
            return;
        }
        case K::Alt: {
            if (n->kids.empty()) { out.nullable = true; return; }
            for (auto& kid : n->kids) {
                FirstInfo ki;
                firstOf(kid.get(), ki);
                if (ki.any) { out.any = true; return; }
                for (int i = 0; i < 8; i++) out.set[i] |= ki.set[i];
                if (ki.nullable) out.nullable = true;
            }
            return;
        }
        case K::Conj:   // every term matches at the same start: the first one bounds it
            if (n->kids.empty()) { out.nullable = true; return; }
            firstOf(n->kids[0].get(), out);
            return;
        case K::Rep:
            if (n->kids.empty()) { out.nullable = true; return; }
            firstOf(n->kids[0].get(), out);
            if (out.nullable && n->sep) firstOf(n->sep.get(), out);   // an empty item, then the separator
            if (n->min == 0 || !n->repCode.empty()) out.nullable = true;
            return;
        case K::Group:
            if (n->kids.empty()) { out.nullable = true; return; }
            firstOf(n->kids[0].get(), out);
            return;
        case K::CapStart: case K::CapEnd: case K::Nop:
        case K::AnchorStart: case K::AnchorEnd: case K::WBLeft: case K::WBRight:
            out.nullable = true;   // zero-width: what follows begins the match
            return;
        case K::Look:
            if (hasEffects(n)) { out.any = true; return; }
            out.nullable = true;
            return;
        default:   // `.`, code, subrules, interpolation, backreferences
            out.any = true;
            return;
    }
}

// Literals one of which every match of `n` contains, each matched
// case-sensitively and exactly; empty when none is known. Of a sequence's
// terms the most selective set is kept: fewest alternatives, then the
// shortest literal among them longest.
std::vector<std::string> Regex::requiredLits(const Node* n) {
    if (!n) return {};
    auto better = [](const std::vector<std::string>& a, const std::vector<std::string>& b) {
        if (a.empty()) return false;
        if (b.empty()) return true;
        if (a.size() != b.size()) return a.size() < b.size();
        auto shortest = [](const std::vector<std::string>& v) {
            size_t m = SIZE_MAX; for (auto& s : v) m = std::min(m, s.size()); return m;
        };
        return shortest(a) > shortest(b);
    };
    switch (n->k) {
        case K::Lit:
            if (n->icase || n->imark || n->lit.empty()) return {};
            return {n->lit};
        case K::Seq: case K::Conj: {
            std::vector<std::string> best;
            for (auto& kid : n->kids) {
                auto l = requiredLits(kid.get());
                if (better(l, best)) best = std::move(l);
            }
            return best;
        }
        case K::Alt: {   // every branch must promise a literal, or nothing is promised
            std::vector<std::string> all;
            for (auto& kid : n->kids) {
                auto l = requiredLits(kid.get());
                if (l.empty()) return {};
                for (auto& s : l) all.push_back(std::move(s));
            }
            if (all.size() > 8) return {};   // past a handful, scanning for each costs more than it saves
            return all;
        }
        case K::Group: return n->kids.empty() ? std::vector<std::string>{} : requiredLits(n->kids[0].get());
        case K::Rep:
            if (n->min >= 1 && n->repCode.empty() && !n->kids.empty()) return requiredLits(n->kids[0].get());
            return {};
        default: return {};
    }
}

// Is none of the required literals in the subject from `from` on? Then no
// match can start there or later.
bool Regex::reqLitAbsent(const std::string& subject, long from) const {
    if (pfReqLits_.empty() || from > (long)subject.size()) return false;
    const size_t f = (size_t)std::max(0L, from);
    for (auto& l : pfReqLits_)
        if (subject.find(l, f) != std::string::npos) return false;
    return true;
}

void Regex::buildPrefilter() {
    FirstInfo fi;
    firstOf(root_.get(), fi);
    if (!fi.any && !fi.nullable) {
        pfFirstOn_ = true;
        for (int i = 0; i < 8; i++) pfFirst_[i] = fi.set[i];
        int n = 0, b = -1;
        for (int c = 0; c < 256; c++) if (pfStart((unsigned char)c)) { n++; b = c; }
        if (n == 1 && b < 0x80) pfSingle_ = b;
    }
    if (!hasEffects(root_.get())) pfReqLits_ = requiredLits(root_.get());
}

// =====================  Perl 5 pattern syntax (:P5)  =====================
// A second front-end producing the same Node AST the matcher runs. Ported from
// the working parser in showcase/perl/perl.raku, widened to the re_tests
// surface: lookaround, named groups, backrefs, inline (?imsx) modifiers.
// P5 text is char-exact — no skipWs(), no Raku adverbs, `:` is a literal.

static std::string p5Utf8(uint32_t cp) {
    std::string o;
    if (cp < 0x80) o += (char)cp;
    else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
    return o;
}

uint32_t Regex::p5Codepoint() {
    unsigned char c0 = (unsigned char)pat_[pos_];
    int clen = c0 < 0x80 ? 1 : (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
    uint32_t cp = clen == 1 ? c0 : (uint32_t)(c0 & (0xFF >> (clen + 1)));
    for (int i = 1; i < clen && pos_ + i < pat_.size(); i++) cp = (cp << 6) | ((unsigned char)pat_[pos_ + i] & 0x3F);
    pos_ += clen;
    return cp;
}

void Regex::p5SkipX() {
    if (!p5Ext_) return;
    for (;;) {
        while (!eof() && ascii::isspace((unsigned char)peek())) pos_++;
        if (peek() == '#') { while (!eof() && peek() != '\n') pos_++; continue; }
        break;
    }
}

Regex::NodePtr Regex::p5Alt() {
    auto first = p5Seq();
    if (peek() != '|') return first;
    auto alt = std::make_unique<Node>();
    alt->k = K::Alt;
    alt->firstMatch = true; // P5 `|` is leftmost-first, never LTM
    // empty branches stay: /a|/ legitimately matches the empty string
    alt->kids.push_back(std::move(first));
    while (peek() == '|') { pos_++; alt->kids.push_back(p5Seq()); }
    return alt;
}

Regex::NodePtr Regex::p5Seq() {
    auto seq = std::make_unique<Node>();
    seq->k = K::Seq;
    for (;;) {
        p5SkipX();
        if (eof() || peek() == '|') break;
        if (peek() == ')') {
            if (p5Depth_ == 0) throw P5BadPattern{}; // unmatched `)`
            break;
        }
        auto atom = p5Atom();
        if (!atom) continue;                          // (?i) / (?#…) — pure state, no node
        seq->kids.push_back(p5Quant(std::move(atom)));
    }
    if (seq->kids.size() == 1) return std::move(seq->kids[0]);
    return seq;
}

Regex::NodePtr Regex::p5Quant(NodePtr atom) {
    // (?#comments) — and (?x)-mode whitespace — are invisible, so a quantifier
    // BEYOND them still binds this atom: `a(?#xxx){3}` repeats the `a`
    for (;;) {
        p5SkipX();
        if (peek() == '(' && peek(1) == '?' && peek(2) == '#') {
            while (!eof() && peek() != ')') pos_++;
            if (eof()) throw P5BadPattern{};
            pos_++;
            continue;
        }
        break;
    }
    char c = peek();
    long mn = 0, mx = -1;
    if (c == '*') { pos_++; }
    else if (c == '+') { pos_++; mn = 1; }
    else if (c == '?') { pos_++; mx = 1; }
    else if (c == '{') {
        // {n} / {n,} / {n,m} — anything else is a literal `{`, left for the next atom
        size_t j = pos_ + 1; std::string lo, hi; bool comma = false;
        while (j < pat_.size() && ascii::isdigit((unsigned char)pat_[j])) lo += pat_[j++];
        if (j < pat_.size() && pat_[j] == ',') { comma = true; j++; }
        while (j < pat_.size() && ascii::isdigit((unsigned char)pat_[j])) hi += pat_[j++];
        if (j >= pat_.size() || pat_[j] != '}' || lo.empty()) return atom;
        pos_ = j + 1;
        mn = std::stol(lo);
        mx = comma ? (hi.empty() ? -1 : std::stol(hi)) : mn;
    }
    else return atom;
    auto rep = std::make_unique<Node>();
    rep->k = K::Rep; rep->min = mn; rep->max = mx;
    if (peek() == '?') { pos_++; rep->greedy = false; }       // lazy
    else if (peek() == '+') { pos_++; rep->possessive = true; } // possessive (5.10+)
    // NOTE: no listCap — a quantified P5 capture keeps its LAST occurrence,
    // Perl-style, not a Raku list of every occurrence.
    rep->kids.push_back(std::move(atom));
    return rep;
}

// A spliced sub-pattern (see Regex::spliceOf): compile the source with ITS OWN
// front-end and graft the tree in. Pasting the text in instead would reread it
// in the host's syntax — `rx:P5/[a-z]+/` interpolated into a Raku `s///` became
// a group over `a`, `-`, `z` and quietly matched nothing (HTTP::Tinyish builds
// its header-name token that way). Captures are renumbered onto the end of the
// host's, so `$0` keeps meaning what the host wrote.
Regex::NodePtr Regex::parseSplice() {
    if (pat_[pos_ + 1] == 'S') return parseSubSplice(); // the assertion form: a CALL
    size_t span = spliceSpan(pat_, pos_);
    bool p5 = pat_[pos_ + 1] == 'P';
    size_t hdr = pat_.find('\x01', pos_ + 1) + 1;
    std::string src = pat_.substr(hdr, pos_ + span - hdr);
    pos_ += span;
    Regex sub(src, p5 ? "5" : "");
    if (!sub.ok() || !sub.root_) { auto n = std::make_unique<Node>(); n->k = K::Nop; return n; }
    if (sub.ncaps_ > 0) {
        int base = ncaps_;
        std::function<void(Node*)> shift = [&](Node* n) {
            if (n->capIndex >= 0) n->capIndex += base;
            // a numeric backreference names a capture by index too
            if (n->k == K::VarMatch && !n->lit.empty() &&
                n->lit.find_first_not_of("0123456789") == std::string::npos)
                n->lit = std::to_string(std::stoi(n->lit) + base);
            for (auto& k : n->kids) shift(k.get());
            if (n->sep) shift(n->sep.get());
        };
        shift(sub.root_.get());
        for (int i : sub.listCaps_) listCaps_.insert(i + base);
        ncaps_ += sub.ncaps_;
    }
    if (sub.listNames_) {
        if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
        listNames_->insert(sub.listNames_->begin(), sub.listNames_->end());
    }
    // `<~~>` inside the spliced pattern recurses into THAT pattern, not into the
    // host: `my $re = rx/ '(' <~~>* ')' /; "(())" ~~ /^$re$/` must not drag the
    // host's anchors into the recursion.
    {
        const Node* target = sub.root_.get();
        std::function<void(Node*)> scope = [&](Node* n) {
            if (n->k == K::Subrule && n->ruleName == "~~" && !n->recTarget) n->recTarget = target;
            // …and its `<( … )>` marks the INNER match only: `/ $re /` with
            // `$re = / o <( o )> b /` matches "oob" over "foobar"
            if (n->k == K::CapStart || n->k == K::CapEnd) n->k = K::Nop;
            for (auto& k : n->kids) scope(k.get());
            if (n->sep) scope(n->sep.get());
        };
        scope(sub.root_.get());
    }
    return std::move(sub.root_);
}

// `<$var>` / `<alias=$var>` (Regex::subSpliceOf). Unlike a pasted splice this one
// keeps the callee WHOLE and calls it: the sub-pattern gets its own capture frame,
// so `<mymatch=$p>` over `A (\S+) A` fills `$<mymatch>[0]`, and the host's own `$0`
// keeps meaning what the host wrote. Pasting it in instead renumbered the callee's
// groups onto the host, which is how Sparrow6's `<mymatch=$pattern>` reported the
// WHOLE match where Rakudo reports the inner capture.
Regex::NodePtr Regex::parseSubSplice() {
    size_t span = spliceSpan(pat_, pos_);
    size_t hdr = pat_.find('\x01', pos_ + 1) + 1;
    std::string payload = pat_.substr(hdr, pos_ + span - hdr);
    pos_ += span;
    bool p5 = !payload.empty() && payload[0] == 'P';
    if (!payload.empty()) payload.erase(0, 1);
    size_t sep = payload.find('\x1f');
    std::string capName = sep == std::string::npos ? std::string() : payload.substr(0, sep);
    std::string src = sep == std::string::npos ? payload : payload.substr(sep + 1);
    // The CHARACTER-matching adverbs in force here reach into the callee, as they
    // do in Rakudo: `m:i/<$lc>/` matches "ABC". The structural ones (`:s`, ratchet)
    // do not — those belong to the body that wrote them, not to what it calls.
    std::string flags = p5 ? "5" : "";
    if (curIcase_) flags += 'i';
    if (curImark_) flags += 'm';
    inlineSubs_.push_back(std::make_unique<Regex>(src, flags));
    const Regex* sub = inlineSubs_.back().get();
    auto n = std::make_unique<Node>();
    if (!sub->ok() || !sub->root()) { n->k = K::Nop; return n; }
    n->k = K::Subrule; n->icase = curIcase_;
    n->inlineRx = sub;
    n->ruleName = capName;              // the key the call records under ("" = no capture)
    n->ruleCapture = !capName.empty();
    return n;
}

Regex::NodePtr Regex::p5Atom() {
    char c = peek();
    if (c == '\x01' && spliceSpan(pat_, pos_)) return parseSplice();
    if (c == '(') return p5Group();
    if (c == '[') return p5Class();
    if (c == '\\') return p5Escape();
    if (c == '.') {
        pos_++;
        if (p5DotAll_) { auto n = std::make_unique<Node>(); n->k = K::Any; return n; }
        auto n = std::make_unique<Node>();
        n->k = K::Class; n->negate = true; n->ranges.push_back({'\n', '\n'});
        return n;
    }
    if (c == '^') {
        pos_++;
        auto n = std::make_unique<Node>(); n->k = K::AnchorStart;
        n->multiline = p5Multi_;
        n->p5Line = p5Multi_; // P5 (?m)^: line starts only — NOT the void after a final \n
        return n;
    }
    if (c == '$') {
        // `$` is the end anchor unless what follows could only be an (upstream,
        // already-attempted) variable interpolation — a name char. `2(]*)?$\1`
        // anchors mid-pattern (re_tests 1327).
        size_t j = pos_ + 1;
        if (p5Ext_) while (j < pat_.size() && ascii::isspace((unsigned char)pat_[j])) j++;
        if (j >= pat_.size() || !(ascii::isalnum((unsigned char)pat_[j]) || pat_[j] == '_')) {
            pos_++;
            auto n = std::make_unique<Node>(); n->k = K::AnchorEnd; n->multiline = p5Multi_;
            return n;
        }
        pos_++;
        auto n = std::make_unique<Node>(); n->k = K::Lit; n->icase = curIcase_; n->lit = "$";
        return n;
    }
    if (c == '*' || c == '+' || c == '?') throw P5BadPattern{}; // quantifier follows nothing
    // plain literal — one whole codepoint
    auto n = std::make_unique<Node>();
    n->k = K::Lit; n->icase = curIcase_;
    n->lit = p5Utf8(p5Codepoint());
    return n;
}

Regex::NodePtr Regex::p5Group() {
    pos_++; // '('
    bool savedI = curIcase_, savedM = p5Multi_, savedS = p5DotAll_, savedX = p5Ext_;
    auto body = [&](int capIdx, const std::string& capName) -> NodePtr {
        p5Depth_++;
        auto inner = p5Alt();
        p5Depth_--;
        if (peek() != ')') throw P5BadPattern{};
        pos_++;
        curIcase_ = savedI; p5Multi_ = savedM; p5DotAll_ = savedS; p5Ext_ = savedX;
        auto g = std::make_unique<Node>();
        g->k = K::Group; g->capIndex = capIdx; g->capName = capName;
        g->kids.push_back(std::move(inner));
        return g;
    };
    if (peek() != '?') return body(ncaps_++, "");
    pos_++; // '?'
    char d = peek();
    if (d == ':') { pos_++; return body(-1, ""); }
    if (d == '#') { // comment
        while (!eof() && peek() != ')') pos_++;
        if (eof()) throw P5BadPattern{};
        pos_++;
        return nullptr;
    }
    if (d == '{' || (d == '?' && peek(1) == '{')) { // (?{ code }) / (??{ code })
        bool postponed = d == '?';
        pos_ += postponed ? 2 : 1;
        // balanced-brace scan, honouring \-escapes and one nesting level per brace
        std::string code;
        int depth = 1;
        while (!eof()) {
            char c2 = pat_[pos_];
            if (c2 == '\\' && pos_ + 1 < pat_.size()) { code += c2; code += pat_[pos_ + 1]; pos_ += 2; continue; }
            if (c2 == '{') depth++;
            if (c2 == '}' && --depth == 0) break;
            code += c2;
            pos_++;
        }
        if (eof()) throw P5BadPattern{};
        pos_++; // '}'
        if (peek() != ')') throw P5BadPattern{};
        pos_++;
        if (!postponed) return nullptr; // (?{…}): side effects only — a no-op here
        // (??{ … }): the code's result is matched as a pattern. A CONSTANT string
        // (the only shape Roast uses: (??{"(?!)"})) compiles right here; anything
        // dynamic is out of scope.
        size_t a = code.find_first_not_of(" \t"), b = code.find_last_not_of(" \t");
        std::string t = a == std::string::npos ? "" : code.substr(a, b - a + 1);
        if (t.size() >= 2 && (t.front() == '"' || t.front() == '\'') && t.back() == t.front()) {
            Regex sub(t.substr(1, t.size() - 2), "5");
            if (!sub.ok() || sub.ncaps_ > 0) throw P5BadPattern{};
            return std::move(sub.root_);
        }
        throw P5BadPattern{};
    }
    if (d == '(') { // (?(COND)yes|no) — conditional: group N, lookaround, or (?{const})
        pos_++;
        long condGroup = -1;
        NodePtr condPos, condNeg; // assertion conditions: the test, and its negation
        if (ascii::isdigit((unsigned char)peek())) {
            std::string num;
            while (ascii::isdigit((unsigned char)peek())) num += pat_[pos_++];
            if (peek() != ')') throw P5BadPattern{};
            pos_++;
            condGroup = std::stol(num);
        } else if (peek() == '?') {
            // The condition parses TWICE — once straight, once negated — because
            // Node trees have no clone and the desugared form needs both senses.
            size_t condStart = pos_;
            auto parseCond = [&](bool flip) -> NodePtr {
                pos_ = condStart + 1; // past '?'
                char e = peek();
                if (e == '{') { // (?{ const }) — 0 is false, any other constant true
                    pos_++;
                    std::string code;
                    int depth = 1;
                    while (!eof()) {
                        char c2 = pat_[pos_];
                        if (c2 == '\\' && pos_ + 1 < pat_.size()) { code += c2; code += pat_[pos_ + 1]; pos_ += 2; continue; }
                        if (c2 == '{') depth++;
                        if (c2 == '}' && --depth == 0) break;
                        code += c2;
                        pos_++;
                    }
                    if (eof()) throw P5BadPattern{};
                    pos_++;
                    size_t a2 = code.find_first_not_of(" \t");
                    size_t b2 = code.find_last_not_of(" \t");
                    std::string t = a2 == std::string::npos ? "" : code.substr(a2, b2 - a2 + 1);
                    if (t.find_first_not_of("0123456789") != std::string::npos) throw P5BadPattern{}; // dynamic code: out of scope
                    bool truth = !t.empty() && t.find_first_not_of("0") != std::string::npos;
                    if (flip) truth = !truth;
                    auto n = std::make_unique<Node>();
                    if (truth) { n->k = K::Nop; }
                    else { // always-fail: negated lookahead of the empty pattern
                        n->k = K::Look; n->negate = true;
                        auto empty = std::make_unique<Node>(); empty->k = K::Seq;
                        n->kids.push_back(std::move(empty));
                    }
                    if (peek() != ')') throw P5BadPattern{};
                    pos_++;
                    return n;
                }
                bool behind = false, neg = false;
                if (e == '=') pos_++;
                else if (e == '!') { neg = true; pos_++; }
                else if (e == '<' && peek(1) == '=') { behind = true; pos_ += 2; }
                else if (e == '<' && peek(1) == '!') { behind = true; neg = true; pos_ += 2; }
                else throw P5BadPattern{};
                p5Depth_++;
                auto inner = p5Alt();
                p5Depth_--;
                if (peek() != ')') throw P5BadPattern{};
                pos_++;
                auto look = std::make_unique<Node>();
                look->k = K::Look; look->negate = flip ? !neg : neg; look->behind = behind;
                look->kids.push_back(std::move(inner));
                return look;
            };
            condPos = parseCond(false);
            condNeg = parseCond(true); // leaves pos_ right after the condition
        } else throw P5BadPattern{};
        p5Depth_++;
        auto yes = p5Seq();
        NodePtr no;
        if (peek() == '|') { pos_++; no = p5Seq(); }
        p5Depth_--;
        if (peek() != ')') throw P5BadPattern{}; // includes >2 branches
        pos_++;
        curIcase_ = savedI; p5Multi_ = savedM; p5DotAll_ = savedS; p5Ext_ = savedX;
        if (condGroup >= 0) {
            auto cond = std::make_unique<Node>();
            cond->k = K::CondRef; cond->min = condGroup;
            cond->kids.push_back(std::move(yes));
            if (no) cond->kids.push_back(std::move(no));
            return cond;
        }
        // assertion condition — desugar with what the engine has:
        //   Alt||( Seq(COND, yes), Seq(¬COND, no) )
        auto mkSeq = [](NodePtr a, NodePtr b2) {
            auto s = std::make_unique<Node>();
            s->k = K::Seq;
            s->kids.push_back(std::move(a));
            if (b2) s->kids.push_back(std::move(b2));
            return s;
        };
        auto alt = std::make_unique<Node>();
        alt->k = K::Alt; alt->firstMatch = true;
        alt->kids.push_back(mkSeq(std::move(condPos), std::move(yes)));
        alt->kids.push_back(mkSeq(std::move(condNeg), std::move(no)));
        return alt;
    }
    if (d == '=' || d == '!') { // lookahead
        pos_++;
        p5Depth_++;
        auto inner = p5Alt();
        p5Depth_--;
        if (peek() != ')') throw P5BadPattern{};
        pos_++;
        curIcase_ = savedI; p5Multi_ = savedM; p5DotAll_ = savedS; p5Ext_ = savedX;
        auto look = std::make_unique<Node>();
        look->k = K::Look; look->negate = (d == '!'); look->behind = false;
        look->kids.push_back(std::move(inner));
        return look;
    }
    if (d == '<' && (peek(1) == '=' || peek(1) == '!')) { // lookbehind
        char e = peek(1);
        pos_ += 2;
        p5Depth_++;
        auto inner = p5Alt();
        p5Depth_--;
        if (peek() != ')') throw P5BadPattern{};
        pos_++;
        curIcase_ = savedI; p5Multi_ = savedM; p5DotAll_ = savedS; p5Ext_ = savedX;
        auto look = std::make_unique<Node>();
        look->k = K::Look; look->negate = (e == '!'); look->behind = true;
        look->kids.push_back(std::move(inner));
        return look;
    }
    if (d == '<' || d == '\'' || d == 'P') { // named capture: (?<name>…) / (?'name'…) / (?P<name>…)
        char open = d == 'P' ? (pos_++, peek()) : d;
        if (open != '<' && open != '\'') throw P5BadPattern{};
        char close = open == '<' ? '>' : '\'';
        pos_++;
        std::string name;
        while (!eof() && peek() != close) name += pat_[pos_++];
        if (eof() || name.empty()) throw P5BadPattern{}; // (?<>) is a syntax error
        pos_++;
        // Rakudo's m:P5 keeps named groups OUT of the positional numbering —
        // $/[0] is the first UNNAMED group (S05-modifier/Perl_10.t), unlike Perl
        // itself where $1 would be this group.
        return body(-1, name);
    }
    if (d == 'i' || d == 'm' || d == 's' || d == 'x' || d == '-') { // (?imsx-imsx) / (?imsx:…)
        bool on = true;
        while (!eof()) {
            char f = peek();
            if (f == '-') { on = false; pos_++; continue; }
            if (f == 'i') curIcase_ = on;
            else if (f == 'm') p5Multi_ = on;
            else if (f == 's') p5DotAll_ = on;
            else if (f == 'x') p5Ext_ = on;
            else break;
            pos_++;
        }
        if (peek() == ':') { pos_++; return body(-1, ""); } // scoped: (?i:…)
        if (peek() != ')') throw P5BadPattern{};
        pos_++;
        // bare (?i): applies to the END of the enclosing group — undo the
        // body()-style restore by re-saving nothing: state simply stays set.
        return nullptr;
    }
    throw P5BadPattern{};
}

Regex::NodePtr Regex::p5Escape() {
    pos_++; // backslash
    if (eof()) throw P5BadPattern{};
    char e = pat_[pos_++];
    auto mkClass = [&](char flag, bool neg) {
        auto n = std::make_unique<Node>();
        n->k = K::Class; n->icase = curIcase_; n->classFlags = std::string(1, flag); n->negate = neg;
        return n;
    };
    auto mkLit = [&](const std::string& s) {
        auto n = std::make_unique<Node>();
        n->k = K::Lit; n->icase = curIcase_; n->lit = s;
        return n;
    };
    switch (e) {
        case 'd': return mkClass('d', false);
        case 'D': return mkClass('d', true);
        case 'w': return mkClass('w', false);
        case 'W': return mkClass('w', true);
        case 's': return mkClass('s', false);
        case 'S': return mkClass('s', true);
        case 'b': case 'B': { // word boundary — either edge (WBLeft | WBRight)
            auto alt = std::make_unique<Node>();
            alt->k = K::Alt; alt->firstMatch = true;
            auto l = std::make_unique<Node>(); l->k = K::WBLeft;
            auto r = std::make_unique<Node>(); r->k = K::WBRight;
            alt->kids.push_back(std::move(l)); alt->kids.push_back(std::move(r));
            if (e == 'b') return alt;
            auto look = std::make_unique<Node>(); // \B: NOT a boundary — negated zero-width
            look->k = K::Look; look->negate = true; look->behind = false;
            look->kids.push_back(std::move(alt));
            return look;
        }
        case 'A': { auto n = std::make_unique<Node>(); n->k = K::AnchorStart; return n; }
        case 'Z': { auto n = std::make_unique<Node>(); n->k = K::AnchorEnd; return n; } // end or before final \n
        case 'z': { auto n = std::make_unique<Node>(); n->k = K::AnchorEnd; n->absEnd = true; return n; }
        case 'G': { auto n = std::make_unique<Node>(); n->k = K::AnchorStart; return n; } // ≈ \A: anchored at search start
        // `\n` is the LOGICAL newline — LF, CR, CRLF (one grapheme), NEL, VT, FF,
        // LS, PS — not the byte 0x0A: `"a\r\nb" ~~ /a \n b/` holds under Rakudo,
        // and PDF::Grammar's ws-char class counts a CRLF as one of its members
        case 'n': return mkClass('n', false);
        case 'N': return mkClass('n', true);
        case 't': return mkLit("\t");
        case 'r': return mkLit("\r");
        case 'f': return mkLit("\f");
        case 'e': return mkLit("\x1b");
        case 'a': return mkLit("\x07");
        case 'x': { // \xHH / \x{HHHH}
            uint32_t cp = 0;
            if (peek() == '{') {
                pos_++;
                while (!eof() && peek() != '}') { cp = cp * 16 + (ascii::isdigit((unsigned char)peek()) ? peek() - '0' : (ascii::tolower((unsigned char)peek()) - 'a' + 10)); pos_++; }
                if (eof()) throw P5BadPattern{};
                pos_++;
            } else {
                for (int i = 0; i < 2 && ascii::isxdigit((unsigned char)peek()); i++) {
                    cp = cp * 16 + (ascii::isdigit((unsigned char)peek()) ? peek() - '0' : (ascii::tolower((unsigned char)peek()) - 'a' + 10));
                    pos_++;
                }
            }
            return mkLit(p5Utf8(cp));
        }
        case 'c': { // \cX control char
            if (eof()) throw P5BadPattern{};
            char x = pat_[pos_++];
            return mkLit(std::string(1, (char)(ascii::toupper((unsigned char)x) ^ 64)));
        }
        default: break;
    }
    if (e == '0' || (e >= '1' && e <= '9')) {
        if (e == '0') { // octal: \0, \0NN
            uint32_t v = 0; int nd = 0;
            while (nd < 2 && peek() >= '0' && peek() <= '7') { v = v * 8 + (peek() - '0'); pos_++; nd++; }
            return mkLit(v ? p5Utf8(v) : std::string(1, '\0'));
        }
        std::string num(1, e); // backref: \1 → the engine's in-flight $0
        while (ascii::isdigit((unsigned char)peek())) num += pat_[pos_++];
        auto vm = std::make_unique<Node>();
        vm->k = K::VarMatch; vm->icase = curIcase_;
        vm->lit = "$" + std::to_string(std::stol(num) - 1);
        // NOTE: a backref to an unmatched group FAILS (engine default) — modern
        // Perl semantics, and what re_tests 349 (`(a)|\1` vs "x") demands
        return vm;
    }
    // identity escape: \/ \. \\ \+ … — the char itself, one whole codepoint
    pos_--;
    return mkLit(p5Utf8(p5Codepoint()));
}

Regex::NodePtr Regex::p5Class() {
    pos_++; // '['
    bool neg = false;
    if (peek() == '^') { neg = true; pos_++; }
    auto cls = std::make_unique<Node>();
    cls->k = K::Class; cls->icase = curIcase_;
    std::vector<NodePtr> negMembers; // \D-style members: complement classes
    bool first = true;
    auto addCp = [&](uint32_t cp) {
        if (cp < 0x80) cls->ranges.push_back({(unsigned char)cp, (unsigned char)cp});
        else cls->cpRanges.push_back({cp, cp});
    };
    // a class-member escape resolves to a codepoint (-1: it was a flag/complement)
    auto escMember = [&]() -> int32_t {
        char e = pat_[pos_++];
        switch (e) {
            case 'd': cls->classFlags += 'd'; return -1;
            case 'w': cls->classFlags += 'w'; return -1;
            case 's': cls->classFlags += 's'; return -1;
            case 'D': case 'W': case 'S': {
                auto m = std::make_unique<Node>();
                m->k = K::Class; m->icase = curIcase_; m->classFlags = std::string(1, (char)ascii::tolower((unsigned char)e));
                negMembers.push_back(std::move(m));
                return -1;
            }
            // `\n` in a class is the logical newline too: LF (returned), plus CR
            // and NEL as extra members; CRLF is covered by the LF member (NFG)
            case 'n': cls->ranges.push_back({0x0D, 0x0D}); cls->cpRanges.push_back({0x85, 0x85}); return '\n';
            case 't': return '\t';
            case 'r': return '\r';
            case 'f': return '\f';
            case 'e': return 0x1b;
            case 'a': return 0x07;
            case 'b': return 0x08; // inside a class, \b is BACKSPACE
            case 'x': {
                uint32_t cp = 0;
                if (peek() == '{') {
                    pos_++;
                    while (!eof() && peek() != '}') { cp = cp * 16 + (ascii::isdigit((unsigned char)peek()) ? peek() - '0' : (ascii::tolower((unsigned char)peek()) - 'a' + 10)); pos_++; }
                    if (eof()) throw P5BadPattern{};
                    pos_++;
                } else {
                    for (int i = 0; i < 2 && ascii::isxdigit((unsigned char)peek()); i++) {
                        cp = cp * 16 + (ascii::isdigit((unsigned char)peek()) ? peek() - '0' : (ascii::tolower((unsigned char)peek()) - 'a' + 10));
                        pos_++;
                    }
                }
                return (int32_t)cp;
            }
            case 'c': { if (eof()) throw P5BadPattern{}; char x = pat_[pos_++]; return (int32_t)(ascii::toupper((unsigned char)x) ^ 64); }
            case '0': { uint32_t v = 0; int nd = 0; while (nd < 2 && peek() >= '0' && peek() <= '7') { v = v * 8 + (peek() - '0'); pos_++; nd++; } return (int32_t)v; }
            default: pos_--; return (int32_t)p5Codepoint();
        }
    };
    while (!eof() && (peek() != ']' || first)) {
        first = false;
        // POSIX class [:alpha:] — expressed as plain ASCII ranges
        if (peek() == '[' && peek(1) == ':') {
            size_t j = pos_ + 2; bool pneg = false;
            if (j < pat_.size() && pat_[j] == '^') { pneg = true; j++; }
            std::string nm;
            while (j < pat_.size() && ascii::isalpha((unsigned char)pat_[j])) nm += pat_[j++];
            if (j + 1 < pat_.size() && pat_[j] == ':' && pat_[j + 1] == ']') {
                pos_ = j + 2;
                auto tgt = std::make_unique<Node>();
                tgt->k = K::Class; tgt->icase = curIcase_;
                auto& R = tgt->ranges;
                if (nm == "alpha") { R.push_back({'A','Z'}); R.push_back({'a','z'}); }
                else if (nm == "digit") R.push_back({'0','9'});
                else if (nm == "alnum") { R.push_back({'0','9'}); R.push_back({'A','Z'}); R.push_back({'a','z'}); }
                else if (nm == "upper") R.push_back({'A','Z'});
                else if (nm == "lower") R.push_back({'a','z'});
                else if (nm == "space") { R.push_back({'\t','\r'}); R.push_back({' ',' '}); }
                else if (nm == "blank") { R.push_back({'\t','\t'}); R.push_back({' ',' '}); }
                else if (nm == "word") { R.push_back({'0','9'}); R.push_back({'A','Z'}); R.push_back({'a','z'}); R.push_back({'_','_'}); }
                else if (nm == "xdigit") { R.push_back({'0','9'}); R.push_back({'A','F'}); R.push_back({'a','f'}); }
                else if (nm == "punct") { R.push_back({'!','/'}); R.push_back({':','@'}); R.push_back({'[','`'}); R.push_back({'{','~'}); }
                else if (nm == "cntrl") { R.push_back({0,31}); R.push_back({127,127}); }
                else if (nm == "graph") R.push_back({'!','~'});
                else if (nm == "print") R.push_back({' ','~'});
                else if (nm == "ascii") R.push_back({0,127});
                else throw P5BadPattern{};
                if (pneg) { tgt->negate = true; negMembers.push_back(std::move(tgt)); }
                else { for (auto& r : tgt->ranges) cls->ranges.push_back(r); }
                continue;
            }
        }
        int32_t lo;
        if (peek() == '\\') { pos_++; if (eof()) throw P5BadPattern{}; lo = escMember(); }
        else lo = (int32_t)p5Codepoint();
        if (lo < 0) continue; // flag / complement member — no range endpoint
        // range? `a-z`; a trailing `-` (or `-]`) is a literal dash
        if (peek() == '-' && peek(1) != ']' && pos_ + 1 < pat_.size()) {
            pos_++;
            int32_t hi;
            if (peek() == '\\') { pos_++; if (eof()) throw P5BadPattern{}; hi = escMember(); }
            else hi = (int32_t)p5Codepoint();
            if (hi < 0) throw P5BadPattern{}; // [a-\d] is a syntax error
            if (lo < 0x80 && hi < 0x80) cls->ranges.push_back({(unsigned char)lo, (unsigned char)hi});
            else cls->cpRanges.push_back({(uint32_t)lo, (uint32_t)hi});
        }
        else addCp((uint32_t)lo);
    }
    if (eof()) throw P5BadPattern{}; // unterminated class
    pos_++; // ']'
    bool clsEmpty = cls->ranges.empty() && cls->cpRanges.empty() && cls->classFlags.empty();
    if (negMembers.empty()) {
        if (clsEmpty) throw P5BadPattern{};
        cls->negate = neg;
        return cls;
    }
    if (!neg) {
        // [a\D] — union: a | ¬d. Complement members become negated classes; the
        // classCombo Alt is the engine's own composed-class shape.
        for (auto& m : negMembers) m->negate = true;
        if (clsEmpty && negMembers.size() == 1) return std::move(negMembers[0]);
        auto alt = std::make_unique<Node>();
        alt->k = K::Alt; alt->firstMatch = true; alt->classCombo = true;
        if (!clsEmpty) alt->kids.push_back(std::move(cls));
        for (auto& m : negMembers) alt->kids.push_back(std::move(m));
        return alt;
    }
    // [^a\D] — De Morgan: ¬(a ∪ ¬d) = ¬a ∩ d. Conj: all match at the same
    // position, the last one consumes.
    if (clsEmpty && negMembers.size() == 1) return std::move(negMembers[0]); // [^\D] = \d
    auto conj = std::make_unique<Node>();
    conj->k = K::Conj;
    if (!clsEmpty) { cls->negate = true; conj->kids.push_back(std::move(cls)); }
    for (auto& m : negMembers) conj->kids.push_back(std::move(m));
    return conj;
}

// A `#` in a regex opens a comment. An EMBEDDED one — `#`( … )` / `#`[ … ]` /
// `#`{ … }` / `#`< … >` — ends at its closer (pairs nest; a run of N openers
// wants N closers); any other `#` runs to the end of the line. Called with
// pos_ on the `#`; used between atoms (skipWs) and between the members of a
// character class.
void Regex::skipRegexComment() {
    if (peek(1) == '`' && (peek(2) == '(' || peek(2) == '[' || peek(2) == '{' || peek(2) == '<')) {
        char o = peek(2), c = o == '(' ? ')' : o == '[' ? ']' : o == '{' ? '}' : '>';
        pos_ += 2;
        size_t reps = 0; while (peek() == o) { pos_++; reps++; }
        size_t nest = 1;
        while (!eof()) {
            if (peek() == o || peek() == c) {
                char ch = peek(); size_t k = 0;
                while (peek(k) == ch) k++;
                if (k >= reps) { if (ch == o) nest++; else nest--; }
                pos_ += k;
                if (nest == 0) break;
                continue;
            }
            pos_++;
        }
        return;
    }
    while (!eof() && peek() != '\n') pos_++;
}

size_t Regex::declEnd(const std::string& p, size_t i) {
    for (; i < p.size(); i++) {
        char c = p[i];
        if (c == '\\') { i++; continue; }
        if (c == '\'' || c == '"') {
            char q = c;
            for (i++; i < p.size(); i++) { if (p[i] == '\\') { i++; continue; } if (p[i] == q) break; }
            continue;
        }
        if (c == '{') {
            size_t e = codeBlockEnd(p, i);
            if (!e) return 0;
            i = e - 1;
            while (e < p.size() && (p[e] == ' ' || p[e] == '\t' || p[e] == '\r')) e++;
            if (e < p.size() && p[e] == '\n') return e + 1;   // (a `}` that ends its line ends the declaration, as in any code)
            continue;
        }
        if (c == ';') return i + 1;
    }
    return 0;
}
size_t Regex::codeBlockEnd(const std::string& p, size_t i) {
    const size_t n = p.size();
    auto identCh = [](char ch) { return ascii::isalnum((unsigned char)ch) || ch == '_'; };
    int depth = 0;
    for (; i < n; i++) {
        const char c = p[i];
        if (c == '\\') { i++; continue; }
        // a nested regex's character class — `<[…]>`, `<-[…]>`, `<+["']>`, joined
        // by `+`/`-` to more — holds members: a quote or brace in it is no string
        if (c == '<' && i + 1 < n) {
            size_t j = i + 1;
            if (std::strchr("-+?!", p[j]) && j + 1 < n && p[j + 1] == '[') j++;
            if (p[j] == '[') {
                for (;;) {
                    for (j++; j < n && p[j] != ']'; j++) if (p[j] == '\\') j++;
                    if (j >= n) return 0;
                    size_t k = ++j;
                    while (k < n && (p[k] == ' ' || p[k] == '\t')) k++;
                    if (k + 1 < n && (p[k] == '+' || p[k] == '-') && p[k + 1] == '[') { j = k + 1; continue; }
                    break;
                }
                i = j - 1;
                continue;
            }
        }
        // a comment: to the end of the line, or an embedded #`( … ) to its closer
        if (c == '#') {
            if (i + 2 < n && p[i + 1] == '`' && std::strchr("([{<", p[i + 2])) {
                const char o = p[i + 2], cl = o == '(' ? ')' : o == '[' ? ']' : o == '{' ? '}' : '>';
                int nest = 0;
                for (i += 2; i < n; i++) { if (p[i] == o) nest++; else if (p[i] == cl && --nest == 0) break; }
            }
            else while (i < n && p[i] != '\n') i++;
            continue;
        }
        if (size_t e = uniQuoteSpanEnd(p, i)) { i = e - 1; continue; }   // “…” ‘…’ ｢…｣
        if (c == '\'' || c == '"') {
            // `don't` — an apostrophe between letters belongs to the name
            if (c == '\'' && i > 0 && identCh(p[i - 1]) && i + 1 < n &&
                (ascii::isalpha((unsigned char)p[i + 1]) || p[i + 1] == '_')) continue;
            for (i++; i < n && p[i] != c; i++) if (p[i] == '\\') i++;
            if (i >= n) return 0;
            continue;
        }
        if (c == '{') depth++;
        else if (c == '}' && --depth == 0) return i + 1;
    }
    return 0;
}

std::string Regex::takeCodeBlock() {
    // (a block that never closes takes the rest of the pattern, as it always did)
    const size_t e = codeBlockEnd(pat_, pos_);
    std::string code = e ? pat_.substr(pos_ + 1, e - pos_ - 2) : pat_.substr(std::min(pos_ + 1, pat_.size()));
    pos_ = e ? e : pat_.size();
    return code;
}

void Regex::skipWs() {
    for (;;) {
        while (!eof() && ascii::isspace((unsigned char)peek())) pos_++;
        if (peek() == '#') { skipRegexComment(); continue; }
        // inline adverb :i :s :ignorecase — with an optional value: :!i, :0i/:1i, :i(0)/:i(1)
        if (peek() == ':' && (ascii::isalpha((unsigned char)peek(1)) || ascii::isdigit((unsigned char)peek(1)) ||
                              (peek(1) == '!' && ascii::isalpha((unsigned char)peek(2))))) {
            size_t save = pos_;
            pos_++;
            long num = -1; // -1 = no value given (plain :i means on)
            while (ascii::isdigit((unsigned char)peek())) { num = (num < 0 ? 0 : num) * 10 + (peek() - '0'); pos_++; }
            bool neg = peek() == '!';
            if (neg) pos_++;
            std::string adv;
            while (ascii::isalnum((unsigned char)peek())) adv += pat_[pos_++];
            if (peek() == '(') { // :i(0) / :i(1) argument form — DIGITS only, as Rakudo
                // reads it: `:s(\w+)` and `:i($x)` are the adverb, then a group
                size_t p = pos_ + 1;
                while (p < pat_.size() && ascii::isdigit((unsigned char)pat_[p])) p++;
                if (p > pos_ + 1 && p < pat_.size() && pat_[p] == ')') {
                    num = pat_.find_first_not_of('0', pos_ + 1) == p ? 0 : 1;
                    pos_ = p + 1;
                }
            }
            bool on = !neg && num != 0;
            // scoped: applies from here to the end of the enclosing group
            if (adv == "i" || adv == "ignorecase") curIcase_ = on;
            else if (adv == "s" || adv == "sigspace") sigspace_ = on;
            else if (adv == "m" || adv == "ignoremark" || adv == "mm" || adv == "samemark") curImark_ = on;
            else if (adv == "r" || adv == "ratchet") ratchet_ = curRatchet_ = on; // (`:r` fell through and matched a literal `r`; `:ratchet` was accepted and ignored — scoped to the whole pattern here, Rakudo scopes it to the group)
            else if (adv == "g") {}
            else { pos_ = save; break; } // not an adverb we consume; leave it
            continue;
        }
        break;
    }
}

Regex::NodePtr Regex::parseAlt() {
    // A leading/empty branch (`[ | A | B ]` — cosmetic in Raku) must NOT become a
    // zero-width alternative that always wins; drop empty branches.
    auto isEmpty = [](const NodePtr& n) { return n->k == K::Seq && n->kids.empty(); };
    // Positional capture numbering RESTARTS in every alternative, as Raku
    // defines it: in `| (a) '=' (b) | (c) '=' (d) ` the second branch's groups
    // are $0 and $1 too, and an alternation's capture count is the WIDEST branch
    // rather than the sum. Numbering them straight through made a block in the
    // second branch read `$0` as unset and `$2`/`$3` as its own captures. (P5
    // mode numbers straight through and keeps its own parser, p5Alt.)
    int capBase = ncaps_, capWidest = ncaps_;
    // …and the scope bookkeeping restarts with it: each branch numbers its own
    // captures from where the alternation began, and the scope ends up holding
    // the widest branch's, exactly as the slot count does.
    const std::vector<int> scopeBase = scopeCaps_;
    const int localBase = scopeLocal_;
    std::vector<int> scopeWidest = scopeBase;
    int localWidest = localBase;
    auto widen = [&]() {
        if (scopeCaps_.size() > scopeWidest.size()) scopeWidest = scopeCaps_;
        if (scopeLocal_ > localWidest) localWidest = scopeLocal_;
    };
    auto rewind = [&]() { scopeCaps_ = scopeBase; scopeLocal_ = localBase; };
    auto first = parseConj();
    if (peek() != '|') return first;
    capWidest = std::max(capWidest, ncaps_);
    widen();
    // `|` binds tighter than `||`: `a | ab || c` is `[a | ab] || c` — each
    // `||`-separated group is its own LTM alternation, and the groups are tried
    // first-match in order. (One `||` used to make the WHOLE bracket first-match,
    // so `a | ab || c` answered "a" for "ab".)
    std::vector<std::unique_ptr<Node>> groups;
    auto flush = [&](std::unique_ptr<Node> a) {
        if (a->kids.empty()) return;
        if (a->kids.size() == 1) groups.push_back(std::move(a->kids[0]));
        else groups.push_back(std::move(a));
    };
    auto cur = std::make_unique<Node>();
    cur->k = K::Alt; cur->firstMatch = false;
    if (!isEmpty(first)) cur->kids.push_back(std::move(first));
    while (peek() == '|') {
        pos_++;
        if (peek() == '|') { // `||` closes the LTM group
            pos_++;
            flush(std::move(cur));
            cur = std::make_unique<Node>(); cur->k = K::Alt; cur->firstMatch = false;
        }
        ncaps_ = capBase;
        rewind();
        auto branch = parseConj();
        capWidest = std::max(capWidest, ncaps_);
        widen();
        if (!isEmpty(branch)) cur->kids.push_back(std::move(branch));
    }
    flush(std::move(cur));
    ncaps_ = capWidest;
    scopeCaps_ = scopeWidest; scopeLocal_ = localWidest;
    if (groups.size() == 1) return std::move(groups[0]);
    auto alt = std::make_unique<Node>();
    alt->k = K::Alt; alt->firstMatch = true; // the `||` level: sequential
    for (auto& g : groups) alt->kids.push_back(std::move(g));
    return alt;
}

// Conjunction: `A & B` (LTM) / `A && B` (sequential) — every term must match at
// the same start position; the whole match is as long as the LAST term. Binds
// tighter than alternation `|`, looser than concatenation.
Regex::NodePtr Regex::parseConj() {
    auto first = parseSeq();
    { size_t p = pos_; skipWs(); if (peek() != '&') { pos_ = p; return first; } pos_ = p; }
    auto conj = std::make_unique<Node>();
    conj->k = K::Conj;
    conj->kids.push_back(std::move(first));
    for (;;) {
        skipWs();
        if (peek() != '&') break;
        pos_++;
        if (peek() == '&') pos_++; // `&&` matches like `&` for our purposes
        conj->kids.push_back(parseSeq());
    }
    if (conj->kids.size() == 1) return std::move(conj->kids[0]);
    return conj;
}

Regex::NodePtr Regex::parseSeq() {
    auto seq = std::make_unique<Node>();
    seq->k = K::Seq;
    NodePtr goalClose;      // `OPEN ~ CLOSE body` — the goal, appended after the body
    bool goalAfterNext = false; // …which is the ONE atom that follows it
    for (;;) {
        size_t before = pos_;
        skipWs();
        bool hadSpace = pos_ > before;
        char c = peek();
        if (eof() || c == '|' || c == '&' || c == ']' ||
            (c == ')' && peek(1) != '>') ||
            // inside an assertion `>` closes it — but `>>` is the right word
            // boundary, there as anywhere (Rakudo reads `<?before a>>` as an
            // unclosed assertion): `<!before 'end' >> >` (issue #105)
            (assertDepth_ > 0 && c == '>' && peek(1) != '>')) {
            // sigspace: TRAILING whitespace in a rule also matches <.ws> —
            // `rule TOP { \w+ '=' \N* }` accepts the line's trailing newline
            if (sigspace_ && hadSpace && !seq->kids.empty()) {
                auto ws = std::make_unique<Node>();
                ws->k = K::Subrule; ws->ruleName = "ws"; ws->ruleCapture = false;
                seq->kids.push_back(std::move(ws));
            }
            break;
        }
        // goal operator: `A ~ B C` matches `A C B` — bracket-matching sugar whose
        // BODY is the single atom after the goal, NOT the rest of the sequence.
        // `'[' ~ ']' <-[\]\n]>+ <.eol>+` is Config::INI's header: the `]` closes
        // right after the name, and the newline follows the bracket. Deferring
        // the goal to the END of the sequence read it as `[ name \n ]` — the two
        // engines came out exactly inverted, ours matching `[core\n]` and
        // rejecting `[core]\n`.
        if (c == '~' && !seq->kids.empty()) {
            pos_++; skipWs();
            goalClose = parseQuant();       // the goal itself
            goalAfterNext = true;           // …to be appended after ONE more atom
            continue;
        }
        // sigspace (a `rule`): whitespace between atoms matches <.ws> — \s* that
        // may be zero-width only OFF a word-word boundary ('foobar' !~~ /:s foo bar/)
        if (sigspace_ && !seq->kids.empty() && hadSpace) {
            auto ws = std::make_unique<Node>();
            ws->k = K::Subrule; ws->ruleName = "ws"; ws->ruleCapture = false;
            seq->kids.push_back(std::move(ws));
        }
        seq->kids.push_back(parseQuant());
        // The goal closes right after its body — the single atom that follows it,
        // not the rest of the sequence. `'[' ~ ']' <-[\]\n]>+ <.eol>+` (Config::
        // INI's header) is `[ name ] eol+`; closing at the end of the sequence
        // read it as `[ name eol+ ]`, and the two engines came out exactly
        // inverted — ours matching "[core\n]" and rejecting "[core]\n". Appending
        // HERE rather than parsing the body inline keeps the loop's sigspace
        // handling, which a `rule` needs around the body (JSON::Tiny::Grammar's
        // `rule object { '{' ~ '}' <pairlist> }`).
        if (goalAfterNext) { seq->kids.push_back(std::move(goalClose)); goalAfterNext = false; }
    }
    if (goalClose) seq->kids.push_back(std::move(goalClose)); // a goal with no body at all
        // Peephole: adjacent single-char literals with identical flags merge into
    // one Lit node. The fold-aware :i matcher must see a one-to-many case fold
    // (text ß vs pattern SS) inside ONE node — per-char nodes can never match
    // it — and byte-run literal matching is faster besides.
    {
        std::vector<NodePtr> merged;
        for (auto& kd : seq->kids) {
            if (!merged.empty() && kd->k == K::Lit && merged.back()->k == K::Lit &&
                merged.back()->icase == kd->icase && merged.back()->imark == kd->imark &&
                !kd->negate && !merged.back()->negate)
                merged.back()->lit += kd->lit;
            else
                merged.push_back(std::move(kd));
        }
        seq->kids = std::move(merged);
    }
    if (seq->kids.size() == 1) return std::move(seq->kids[0]);
    return seq;
}

// Gather every capturing <subrule> key inside a quantified atom: those captures
// are list-valued in Rakudo even with 0 or 1 occurrences (`<pair>*` gives an
// Array). Zero-width assertions (<?before …>) don't record captures — skip them.
// How many times ONE path through `n` can reach each capture name. Rakudo
// decides a named capture's list-ness declaratively, off the pattern rather
// than off what matched: `<n> [ <n> ]?` against "1" gives a ONE-element list,
// not a lone Match, because a path through the pattern could have reached
// `<n>` twice. Alternatives do not add up — they are separate paths — so
// `<n> | <n>` stays a lone Match. Quantified atoms are marked at parse time by
// collectListNames; this is the other half of the same rule.
// `<alias=rule>` also records under the rule's own name (the dotted
// `<alias=.rule>` opts out) — the capture paths below double it up, so the
// list-ness walks have to count it under both names as well.
bool Regex::aliasAlsoRuleName(const Node* n) {
    return !n->ruleAlias.empty() && !n->aliasDotted && !n->ruleName.empty()
        && n->ruleName != n->ruleAlias && n->ruleName[0] != '&' && n->ruleName[0] != '$';
}

void Regex::countCaptureNames(const Node* n, std::map<std::string, int>& out) {
    if (!n || n->k == K::Look) return;   // zero-width assertions record nothing
    if (n->k == K::Subrule) {
        if (n->ruleCapture && !n->ruleName.empty()) {
            out[n->ruleAlias.empty() ? n->ruleName : n->ruleAlias] += 1;
            if (aliasAlsoRuleName(n)) out[n->ruleName] += 1;   // `<tags=td>` fills `$<td>` too
            for (auto& more : n->aliasMore) out[more] += 1;
        }
        return;                                  // a subrule's own captures are its own
    }
    if (n->k == K::Alt || n->k == K::Conj) {
        // separate paths: the count is the WORST branch, never the sum
        for (auto& kd : n->kids) {
            std::map<std::string, int> branch;
            countCaptureNames(kd.get(), branch);
            for (auto& kv : branch) out[kv.first] = std::max(out[kv.first], kv.second);
        }
        return;
    }
    if (n->k == K::Group && !n->capName.empty()) out[n->capName] += 1;
    // A CAPTURE is a scope of its own: the names inside it belong to its Match,
    // and a quantifier around it collates the capture, not them. So
    // `( <pchars> | "/" )*` holds one `<pchars>` per occurrence (Cro::Uri's
    // fragment reads `$_<pchars>.ast` for each), while `( <a> <a> )*` still
    // makes `<a>` a list inside every occurrence.
    if (n->k == K::Group && (n->capIndex >= 0 || !n->capName.empty())) {
        std::map<std::string, int> scope;
        for (auto& kd : n->kids) countCaptureNames(kd.get(), scope);
        for (auto& kv : scope) {
            if (kv.second < 2) continue;
            if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
            listNames_->insert(kv.first);
        }
        return;
    }
    std::map<std::string, int> inner;
    for (auto& kd : n->kids) countCaptureNames(kd.get(), inner);
    // a repeating quantifier makes every name under it reachable twice over
    bool repeats = n->k == K::Rep && (n->max < 0 || n->max > 1);
    for (auto& kv : inner) out[kv.first] += repeats ? kv.second * 2 : kv.second;
}

void Regex::markRepeatedNames() {
    if (!root_) return;
    std::map<std::string, int> counts;
    countCaptureNames(root_.get(), counts);
    for (auto& kv : counts) {
        if (kv.second < 2) continue;
        if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
        listNames_->insert(kv.first);
    }
}

void Regex::localizeCaps(std::vector<std::pair<long, long>>& caps,
                         std::set<int>& listCaps,
                         std::map<int, std::vector<std::pair<long, long>>>& capReps) const {
    if (capsFlat_) return;
    std::vector<std::pair<long, long>> lc(topCaps_.size(), {-1, -1});
    std::set<int> ll;
    std::map<int, std::vector<std::pair<long, long>>> lr;
    for (size_t i = 0; i < topCaps_.size(); i++) {
        int g = topCaps_[i];
        if (g < 0 || g >= (long)caps.size()) continue;
        lc[i] = caps[g];
        if (!listCaps.count(g)) continue;
        ll.insert((int)i);
        auto it = capReps.find(g);
        if (it != capReps.end()) lr[(int)i] = it->second;
    }
    caps.swap(lc); listCaps.swap(ll); capReps.swap(lr);
}

// A called rule reports the captures of ITS OWN body, so the same re-reading the
// whole-match path does applies to every sub-match recorded for it. Costs nothing
// for a body where no capture nests inside another, which is nearly all of them.
using CapRepsPtr = std::shared_ptr<const std::map<int, std::vector<std::pair<long, long>>>>;
static void localizeFrame(const Regex* re, std::vector<std::pair<long, long>>& caps,
                          std::shared_ptr<const std::set<int>>& listCaps, CapRepsPtr& capReps) {
    if (re->capsFlat()) return;
    std::set<int> lc = listCaps ? *listCaps : std::set<int>();
    std::map<int, std::vector<std::pair<long, long>>> lr;
    if (capReps) lr = *capReps;
    re->localizeCaps(caps, lc, lr);
    listCaps = lc.empty() ? nullptr : std::make_shared<const std::set<int>>(std::move(lc));
    capReps  = lr.empty() ? nullptr : std::make_shared<const std::map<int, std::vector<std::pair<long, long>>>>(std::move(lr));
}
static void localizeNode(const Regex* re, ParseNode& pn,
                         const std::vector<std::pair<long, long>>& caps,
                         const std::map<int, std::vector<std::pair<long, long>>>& reps) {
    pn.caps = caps;
    pn.listCaps = re->listCapsPtr();
    if (!reps.empty())
        pn.capReps = std::make_shared<const std::map<int, std::vector<std::pair<long, long>>>>(reps);
    localizeFrame(re, pn.caps, pn.listCaps, pn.capReps);
}

// Does anything inside this subtree CAPTURE — a positional group, a named one,
// or a subrule that binds its name? That is what makes a capture a scope worth
// keeping books for; a capture with nothing but literals under it is its span
// and nothing else, and stays on the cheap path.
bool Regex::subtreeCaptures(const Node* n) {
    if (!n) return false;
    if (n->k == K::Group && (n->capIndex >= 0 || !n->capName.empty())) return true;
    if (n->k == K::Subrule && n->ruleCapture &&
        !(n->ruleAlias.empty() ? n->ruleName : n->ruleAlias).empty()) return true;
    for (auto& kd : n->kids) if (subtreeCaptures(kd.get())) return true;
    return subtreeCaptures(n->sep.get());
}
bool Regex::subtreeMakes(const Node* n) {
    if (!n) return false;
    if (n->k == K::Code && n->runOnly && n->lit.find("make") != std::string::npos) return true;
    for (auto& kd : n->kids) if (subtreeMakes(kd.get())) return true;
    return subtreeMakes(n->sep.get());
}

void Regex::collectListNames(const Node* n) {
    if (!n || n->k == K::Look) return;
    if (n->k == K::Subrule && n->ruleCapture && !n->ruleName.empty()) {
        if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
        listNames_->insert(n->ruleAlias.empty() ? n->ruleName : n->ruleAlias);
        // `<tags=tag-directive>` also records under `tag-directive`, and under a
        // quantifier that copy is an Array exactly as `$<tags>` is. Left a lone
        // Match, YAMLish's `@<tag-directive>».ast` read no directives (#100).
        if (aliasAlsoRuleName(n)) listNames_->insert(n->ruleName);
        for (auto& more : n->aliasMore) listNames_->insert(more);
    }
    // a NAMED group alias is list-valued under a quantifier too:
    // `[\%$<bit>=[..]]+` gives $<bit> = [Match, Match, …] (URI::Encode's decoder)
    if (n->k == K::Group && !n->capName.empty()) {
        if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
        listNames_->insert(n->capName);
    }
    // …and so is a POSITIONAL capture nested inside the quantified atom:
    // `[ (x) ]+` gives $0 = [Match, Match, …], exactly as `(x)+` does. Only the
    // quantified atom ITSELF was being marked, so a capture one level in stayed
    // a lone Match — URI::Escape's decoder reads `$0.flatmap(…)` over
    // `[ '%' (<.xdigit> ** 2) ]+` and got a Match instead of the list, so
    // uri-unescape returned the empty string for every input.
    if (n->k == K::Group && n->capIndex >= 0) {
        const_cast<Node*>(n)->listCap = true;
        listCaps_.insert(n->capIndex);
    }
    // …but the walk stops at a CAPTURE. `( (a) (b) )+` collates the OUTER
    // capture's occurrences, and each of them holds one `(a)` and one `(b)` —
    // the quantifier is not theirs to collate. `[ (a) ]+` has no capture between
    // the quantifier and `(a)`, so there the walk goes through and `$0` is the
    // list, as before.
    if (n->k == K::Group && (n->capIndex >= 0 || !n->capName.empty())) return;
    for (auto& kd : n->kids) collectListNames(kd.get());
}

// sigspace helper: `inner` followed by a non-capturing <.ws> call (the grammar's
// own ws rule, so an overridden ws is honoured just like parseSeq's insertions)
Regex::NodePtr Regex::wsWrap(NodePtr inner) {
    auto seq = std::make_unique<Node>(); seq->k = K::Seq;
    seq->kids.push_back(std::move(inner));
    auto ws = std::make_unique<Node>(); ws->k = K::Subrule; ws->ruleName = "ws"; ws->ruleCapture = false;
    seq->kids.push_back(std::move(ws));
    return seq;
}

Regex::NodePtr Regex::parseQuant() {
    auto atom = parseAtom();
    // a subrule call under :ratchet (as scoped HERE) commits to its first match
    if (atom && atom->k == K::Subrule) atom->noBack = curRatchet_;
    // :ignoremark reaches character classes too (`:m <[ab]>` takes "ä"): mark
    // the class nodes this atom built. A group's contents were marked by their
    // own parseQuant, under the adverbs of THEIR scope, so the walk stops there.
    if (curImark_ && atom) {
        auto mark = [](auto&& self, Node* x) -> void {
            if (x->k == K::Class) x->imark = true;
            if (x->k == K::Group || x->k == K::Rep) return;
            for (auto& kd : x->kids) self(self, kd.get());
        };
        mark(mark, atom.get());
    }
    // In sigspace, whitespace between the atom and its quantifier is Rakudo's cue to
    // apply <.ws> INSIDE the repetition (`<num> +` matches "1 2"); other whitespace is
    // kept so parseSeq can insert the inter-atom <.ws>.
    bool wsBeforeQuant = false;
    if (!sigspace_) skipWs();
    else {
        size_t qsave = pos_;
        skipWs();
        char q = peek();
        if (pos_ > qsave && (q == '*' || q == '+' || q == '?')) wsBeforeQuant = true;
        else if (pos_ > qsave) pos_ = qsave;
    }
    char c = peek();
    long mn = -2, mx = -2;
    // A repetition quantifier (*/+/**) makes a wrapped capture list-valued ($n is
    // an Array of every occurrence); `?` (optional) does not.
    auto markListCap = [&]() {
        if (atom && atom->k == K::Group && atom->capIndex >= 0) {
            atom->listCap = true;
            listCaps_.insert(atom->capIndex);
        }
        collectListNames(atom.get());
    };
    if (c == '*' && peek(1) != '*') { pos_++; mn = 0; mx = -1; markListCap(); }
    else if (c == '+') { pos_++; mn = 1; mx = -1; markListCap(); }
    else if (c == '?') { pos_++; mn = 0; mx = 1; }
    bool ngMod = false; // `**?` / `**:?` — non-greedy bounds ( `!` / `:!` = explicit greed, the default)
    std::string blockBounds; bool haveBlockBounds = false; // `** { … }`
    if (mn == -2 && peek() == '*' && peek(1) == '*') {
        markListCap();
        pos_ += 2; skipWs();
        {   // optional greed/ratchet modifier between `**` and the bounds
            size_t msave = pos_;
            if (peek() == ':') pos_++;
            if (peek() == '?') { ngMod = true; pos_++; }
            else if (peek() == '!') pos_++;
            else if (pos_ != msave && peek() != '{' && !ascii::isdigit((unsigned char)peek())) pos_ = msave; // lone ':' before something else
            skipWs();
        }
        if (peek() == '{') { // `** { … }` — runtime bounds evaluated at match time
            blockBounds = takeCodeBlock();
            haveBlockBounds = true; mn = 0; mx = -1;
        }
        else {
            // a bound may be written in any script's decimal digits (`a**۳`)
            auto digitHere = [&]() -> int {
                unsigned char b0 = (unsigned char)peek();
                if (ascii::isdigit(b0)) { pos_++; return b0 - '0'; }
                if (b0 < 0xC0 || pos_ + 1 >= pat_.size()) return -1;
                uint32_t cp; size_t len;
                if (b0 < 0xE0) { cp = b0 & 0x1F; len = 2; }
                else if (b0 < 0xF0) { cp = b0 & 0x0F; len = 3; }
                else { cp = b0 & 0x07; len = 4; }
                if (pos_ + len > pat_.size()) return -1;
                for (size_t k = 1; k < len; k++) cp = (cp << 6) | ((unsigned char)pat_[pos_ + k] & 0x3F);
                int d = uniDigitValue(cp);
                if (d >= 0) pos_ += len;
                return d;
            };
            // `**^5` is 0..4, and either end of a range may be exclusive:
            // `**2..^5`, `**1^..4`, `**1^..^5`, `**1^..*`
            bool upToExcl = false;
            if (peek() == '^' && ascii::isdigit((unsigned char)peek(1))) { pos_++; upToExcl = true; }
            long lo = 0; bool haveLo = false;
            // (`_` between two digits is nothing: `a ** 1_0` is ten)
            auto digitSep = [&] { if (peek() == '_' && ascii::isdigit((unsigned char)peek(1))) pos_++; };
            for (int d; (d = digitHere()) >= 0; digitSep()) { lo = lo * 10 + d; haveLo = true; }
            mn = haveLo ? lo : 0;
            if (upToExcl) { mx = lo - 1; mn = 0; }
            else {
                bool exLo = false;
                if (peek() == '^' && peek(1) == '.' && peek(2) == '.') { pos_++; exLo = true; }
                if (peek() == '.' && peek(1) == '.') {
                    pos_ += 2;
                    bool exHi = false;
                    if (peek() == '^') { pos_++; exHi = true; }
                    if (peek() == '*' || peek() == 'I') { pos_++; mx = -1; }
                    else { long hi = 0; for (int d; (d = digitHere()) >= 0; digitSep()) hi = hi * 10 + d; mx = exHi ? hi - 1 : hi; }
                    if (exLo) mn++;
                } else {
                    mx = mn;
                }
            }
        }
    }
    if (mn == -2) {
        // `( ab || abc ): de` — a `:` straight after an atom commits to its
        // first match (no backtracking INTO it): a possessive {1,1}
        if (atom && peek() == ':' && peek(1) != ':' && peek(1) != '!' && peek(1) != '?' &&
            !isalpha((unsigned char)peek(1)) && (atom->k == K::Group || atom->k == K::Alt || atom->k == K::Seq)) {
            pos_++;
            auto rep = std::make_unique<Node>();
            rep->k = K::Rep; rep->min = 1; rep->max = 1; rep->possessive = true;
            rep->kids.push_back(std::move(atom));
            return rep;
        }
        // Under :ratchet a group holding an ALTERNATION commits to the branch it
        // took — `:r [ab | a] b` does not come back for `a` — unless `:!` after
        // it asks for backtracking. (Quantifiers already ratchet at match time.)
        // So does one whose inside turned ratchet OFF: `:r [ :!r <a> ] b` backs
        // into `<a>` only for what is inside the brackets.
        if (curRatchet_ && atom && (atom->k == K::Group || atom->k == K::Alt)) {
            if (peek() == ':' && peek(1) == '!') { pos_ += 2; return atom; }
            const Node* inner = atom.get();
            while (inner->k == K::Group && inner->kids.size() == 1) inner = inner->kids[0].get();
            auto backCall = [](auto&& self, const Node* x) -> bool {
                if (x->k == K::Subrule && !x->noBack) return true;
                for (auto& kd : x->kids) if (self(self, kd.get())) return true;
                return false;
            };
            if (inner->k == K::Alt || backCall(backCall, atom.get())) {
                auto rep = std::make_unique<Node>();
                rep->k = K::Rep; rep->min = 1; rep->max = 1; rep->possessive = true;
                rep->kids.push_back(std::move(atom));
                return rep;
            }
        }
        return atom; // no quantifier
    }
    auto rep = std::make_unique<Node>();
    rep->k = K::Rep; rep->min = mn; rep->max = mx; rep->greedy = !ngMod;
    if (haveBlockBounds) rep->repCode = blockBounds;
    // Quantifier modifier: `?` frugal, `!` greedy, `:` ratchet (possessive). Each may
    // also be spelled with a leading colon — `a*:?` is frugal, `a*:!` greedy, and a
    // bare `a*:` is the ratchet. Consuming the `:` without looking at what follows
    // turned `xa*:!` into a possessive `a*` followed by a literal `!`.
    // After `** { … }` there is none: its modifier goes before the braces.
    const size_t modAt = pos_;   // (an explicit modifier moves past here)
    if (!haveBlockBounds) {
        if (peek() == '?') { rep->greedy = false; pos_++; }
        else if (peek() == '+' || peek() == '!') { pos_++; rep->forceBack = true; }   // explicit greedy
        else if (peek() == ':') {
            pos_++;
            if (peek() == '?') { rep->greedy = false; pos_++; }
            else if (peek() == '!') { pos_++; rep->forceBack = true; }
            else rep->possessive = true;                   // `a*:` — no backtracking into it
        }
    }
    const bool explicitMod = pos_ != modAt;
    // Sigspace with whitespace before the quantifier: <.ws> joins each iteration —
    // `rule { <num> + }` matches "1 2" (Rakudo: the space distributes into the repetition).
    rep->kids.push_back(wsBeforeQuant ? wsWrap(std::move(atom)) : std::move(atom));
    // separator quantifier:  X+ % Y  (Y between items)  /  X+ %% Y  (trailing Y allowed)
    size_t sepSave = pos_;
    skipWs();
    // in a `rule`, whitespace after a quantifier is significant unless a `%` separator
    // follows — restore it so parseSeq can insert the inter-atom `\s*`.
    // `X+ %<h>=( … )` is not a separator: `%<name>=` (or `%name=`) right
    // after a quantifier opens a HASH alias of its own (S05-capture/hash.t's
    // `%<first>=( … )+ %<last>=( … )+`) — a separator has no `=` after it.
    auto hashAliasAhead = [&]() {
        size_t q = pos_ + 1;
        if (q < pat_.size() && pat_[q] == '<') {
            q = pat_.find('>', q);
            if (q == std::string::npos) return false;
            q++;
        }
        else {
            size_t b = q;
            while (q < pat_.size() && (isalnum((unsigned char)pat_[q]) || pat_[q] == '_' || pat_[q] == '-')) q++;
            if (q == b) return false;
        }
        while (q < pat_.size() && (pat_[q] == ' ' || pat_[q] == '\t')) q++;
        return q < pat_.size() && pat_[q] == '=' && (q + 1 >= pat_.size() || pat_[q + 1] != '=');
    };
    const bool aliasNext = peek() == '%' && hashAliasAhead();
    // In a `rule`, a quantifier with no modifier of its own that is FOLLOWED by
    // significant whitespace backtracks (Rakudo): `rule { <word>? <val> }`
    // matches "FALSE" — the optional word gives the text back. `<word>?:`
    // keeps its ratchet; a token has no such whitespace.
    const bool plainQuant = !explicitMod;
    if (sigspace_ && plainQuant && pos_ > sepSave && !aliasNext && peek() != '%') rep->forceBack = true;
    if (aliasNext || (sigspace_ && peek() != '%')) pos_ = sepSave;
    if (!aliasNext && peek() == '%') {
        pos_++;
        if (peek() == '%') { pos_++; rep->sepTrail = true; } // %%: trailing separator allowed
        skipWs();
        NodePtr sep = parseAtom();
        // the separator repeats with the atom, so its captures are lists too:
        // `(\w) +% (\W)` over "a;b,c" has `$1` = (";", ",")
        if (sep && rep->max != 1) {
            if (sep->k == K::Group && sep->capIndex >= 0) { sep->listCap = true; listCaps_.insert(sep->capIndex); }
            collectListNames(sep.get());
        }
        // the separator may itself be quantified: `X* %% ['\\' . ]+` (zef's
        // identity value-regex). One level, no nested separators.
        if (peek() == '+' || peek() == '*' || peek() == '?') {
            auto srep = std::make_unique<Node>();
            srep->k = K::Rep;
            srep->min = peek() == '+' ? 1 : 0;
            srep->max = peek() == '?' ? 1 : -1;
            srep->greedy = true;
            pos_++;
            if (peek() == '?') { srep->greedy = false; pos_++; }
            srep->kids.push_back(std::move(sep));
            sep = std::move(srep);
        }
        bool sepSpace = false;
        if (sigspace_) {
            size_t wsSave = pos_;
            skipWs();
            sepSpace = pos_ > wsSave;
            pos_ = wsSave;                       // parseSeq still wants to see it
            // In a `rule`, <.ws> follows the separator only where the SOURCE puts
            // whitespace after it — the separator is a quantified atom like any
            // other, and the same inter-atom rule applies: `<n>+ % ',' }` matches
            // "1, 2", the tight `<n>+ % ','}` does not (oracle 2026.08; we used to
            // wrap unconditionally and matched both). Whitespace BEFORE the
            // separator is allowed only via the iteration unit's trailing <.ws>,
            // i.e. when the quantifier had a leading space — Rakudo matches
            // "1 , 2" with `<num> * % \,` but not with `<num>* % \,`.
            if (sepSpace) sep = wsWrap(std::move(sep));
            if (sepSpace && plainQuant) rep->forceBack = true;   // (as above, past its separator)
        }
        rep->sep = std::move(sep);
        // …and a separated quantifier ALWAYS ends in a <.ws> call, source
        // whitespace or not: Rakudo parses the separator as a quantified atom,
        // whose sigspace treatment emits that call AFTER the repetition. So
        // `rule { <n>+ % ','<[y]> }` matches "1,2 y" and not "1,2y" — the plain
        // `<n>+<[y]>` is the other way round. Where the source did have the
        // whitespace, parseSeq inserts the very same call, so only the tight
        // spelling needs one here.
        if (sigspace_ && !sepSpace) return wsWrap(std::move(rep));
    }
    return rep;
}

static std::string ruleFlag(const std::string& nm); // built-in rule → classMatch flags
bool charClassMatch(char flag, uint32_t cp);        // the POSIX-named classes, over a codepoint
void regexStackCheck();                             // InterpreterCore.cpp: X::Recursion before the stack runs out

Regex::NodePtr Regex::parseAtom() {
    skipWs();
    char c = peek();
    if (c == '\x01' && spliceSpan(pat_, pos_)) return parseSplice(); // an interpolated regex VALUE
    if (c == ')' && peek(1) == '>') { // `)>` — match-capture end (pairs with `<(`)
        pos_ += 2;
        auto n = std::make_unique<Node>(); n->k = K::CapEnd; return n;
    }
    if (c == '{') { // bare code block { … } — execute for side effects, zero-width
        std::string code = takeCodeBlock();   // (`{ $x = '}' }`: a brace in a string is the code's)
        auto cn = std::make_unique<Node>(); cn->k = K::Code; cn->lit = code; cn->runOnly = true; cn->ltmStop = true; return cn;
    }
    // `:my $x [= …];` — a declaration statement, with any of the declarators
    // (`:temp $a = 5;` was read as an adverb and then as literal text): code up
    // to its `;`, whatever the initializer is written with (`<x yy>`, `{a => 1}`)
    if (c == ':' && [&] {
            for (const char* d : {"my", "our", "state", "constant", "temp", "let"}) {
                const size_t n = std::strlen(d);
                if (pat_.compare(pos_ + 1, n, d) == 0 && pos_ + 1 + n < pat_.size() && std::strchr(" \t\n", pat_[pos_ + 1 + n])) return true;
            }
            return false;
        }()) {
        pos_++; // ':'
        std::string code;
        if (const size_t e = declEnd(pat_, pos_)) { code = pat_.substr(pos_, e - 1 - pos_); pos_ = e; }
        else while (!eof() && peek() != '}' && peek() != '>') code += pat_[pos_++];
        if (code.compare(0, 9, "constant ") == 0) code = "my " + code.substr(9);
        auto cn = std::make_unique<Node>(); cn->k = K::Code; cn->lit = code; cn->runOnly = true; return cn;
    }
    if (c == ':') { // ratchet / backtrack-control marker (`:`, `::`, `:!`) — rakupp is greedy: no-op
        pos_++; if (peek() == ':') pos_++; else if (peek() == '!') pos_++;
        auto nop = std::make_unique<Node>(); nop->k = K::Nop; return nop;
    }
    // word-boundary anchors (zero-width): `<<` or `«` = left edge of a word,
    // `>>` or `»` = right edge.  « = U+00AB (C2 AB), » = U+00BB (C2 BB).
    if ((c == '<' && peek(1) == '<') || ((unsigned char)c == 0xC2 && (unsigned char)peek(1) == 0xAB)) {
        pos_ += 2; auto n = std::make_unique<Node>(); n->k = K::WBLeft; return n;
    }
    if ((c == '>' && peek(1) == '>') || ((unsigned char)c == 0xC2 && (unsigned char)peek(1) == 0xBB)) {
        pos_ += 2; auto n = std::make_unique<Node>(); n->k = K::WBRight; return n;
    }
    // `@( … )` — code, not regex source: the interpreter evaluates it before the
    // pattern is compiled, so it is met here only when the SOURCE is read for
    // its syntax (Parser::checkRegexSymbols), and is stepped over whole
    if (c == '@' && peek(1) == '(') {
        pos_++;
        for (int depth = 0; !eof();) { const char p = pat_[pos_++]; if (p == '(') depth++; else if (p == ')' && --depth == 0) break; }
        auto nop = std::make_unique<Node>(); nop->k = K::Nop; return nop;
    }
    // `%bases=( … )+`, `@a=( … )+`, `$x=( … )` — the capture is bound to a
    // VARIABLE of the enclosing scope. Parsed as the `%<name>=` form under a
    // name no `$/` key can have; the match builder writes the variable.
    if ((c == '$' || c == '@' || c == '%') && uniIdentCharAt(pat_, pos_ + 1, true)) {
        size_t q = pos_ + 1;
        while (q < pat_.size()) {
            if (pat_[q] == ':' && q + 2 < pat_.size() && pat_[q + 1] == ':' && uniIdentCharAt(pat_, q + 2, true)) q += 2;
            else if (size_t e = uniIdentEnd(pat_, q, true); e > q) q = e;
            else break;
        }
        size_t e = q;
        while (e < pat_.size() && (pat_[e] == ' ' || pat_[e] == '\t')) e++;
        if (e + 1 < pat_.size() && pat_[e] == '=' && pat_[e + 1] != '=') {
            size_t f = e + 1;
            while (f < pat_.size() && (pat_[f] == ' ' || pat_[f] == '\t')) f++;
            if (f < pat_.size() && (pat_[f] == '(' || pat_[f] == '[')) {
                std::string alias = "\x02" + std::string(1, c) + pat_.substr(pos_ + 1, q - pos_ - 1);
                pat_.replace(pos_, q - pos_, std::string(1, c) + "<" + alias + ">");
            }
        }
    }
    // `@name` — an array, an alternation of its elements. The interpreter
    // splices a non-empty array in before the pattern compiles, so one still
    // here is an EMPTY array, which matches nothing (Rakudo), or the source
    // read for its syntax (Parser::checkRegexSymbols). The name is read as the
    // lexer reads it, through `-` and `::`: read letter by letter, the `-` of
    // `@same-site-opts` (Cro::HTTP::Cookie) was an unquoted metacharacter.
    if (c == '@' && !p5_ && varNameStart(pat_, pos_)) {
        size_t q = varNameStart(pat_, pos_);
        while (q < pat_.size()) {
            if (pat_[q] == ':' && q + 2 < pat_.size() && pat_[q + 1] == ':' && uniIdentCharAt(pat_, q + 2, true)) q += 2;
            else if (size_t e = uniIdentEnd(pat_, q, true); e > q) q = e;
            else break;
        }
        pos_ = q;
        auto n = std::make_unique<Node>();   // always fails: `<!>`
        n->k = K::Look; n->negate = true;
        auto empty = std::make_unique<Node>(); empty->k = K::Seq;
        n->kids.push_back(std::move(empty));
        return n;
    }
    if ((c == '$' || c == '@' || c == '%') && peek(1) == '<') {
        // named capture: $<name>=(...) / $<name>=[...]; `@<name>=…` is list-valued
        // (occurrences → Array); `%<name>=…` is hash-valued (occurrences → Hash keys).
        bool listCap = (c == '@');
        bool hashCap = (c == '%');
        size_t save = pos_;
        pos_ += 2;
        std::string name;
        while (pos_ < pat_.size() && peek() != '>') name += pat_[pos_++];
        if (peek() == '>') pos_++;
        skipWs(); // allow `$<value> = [ … ]` with spaces around `=`
        if (peek() == '=') {
            pos_++;
            skipWs();
            auto child = parseQuant(); // bind the whole quantified atom: `$<v>=.*` = `$<v>=[.*]`
            // `$<lo>=<inner>` is `<lo=inner>`: ONE Match, the subrule's own, under
            // both names — its action runs once and `.made` is there under the
            // alias too. Wrapping it in a capture group made a second Match of
            // the same text, without the `.made`, and built the subtree twice
            // (issue #108). Quantified, it is aliased occurrence by occurrence.
            if (!listCap && !hashCap) {
                Node* sub = child.get();
                if (sub->k == K::Rep && sub->kids.size() == 1) sub = sub->kids[0].get();
                // (`$<k>=<$rx>`, and a `$rx` that is called, record under their one name)
                const bool called = sub->k == K::Subrule && sub->inlineRx && sub->ruleName.empty();
                if (called || (sub->k == K::Subrule && sub->ruleAlias.empty() && !sub->ruleName.empty() &&
                               !sub->inlineRx && sub->dynCode.empty())) {
                    (called ? sub->ruleName : sub->ruleAlias) = name;
                    if (!sub->ruleCapture) { sub->ruleCapture = true; sub->aliasDotted = !called; }
                    if (sub != child.get() && child->max != 1) {
                        if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
                        listNames_->insert(name);
                    }
                    return child;
                }
            }
            // …but a quantified CAPTURE is aliased occurrence by occurrence, as
            // Rakudo reads it: `$<l>=(A)**3` has three `$<l>`, `$<v>=\w+` one
            const bool quantCap = !listCap && !hashCap && child->k == K::Rep && !child->kids.empty() &&
                                  child->kids[0]->k == K::Group && child->kids[0]->capIndex >= 0 &&
                                  child->kids[0]->capName.empty();
            if (quantCap && child->max != 1) listCap = true;
            if (listCap || hashCap || quantCap) { // force the named capture to be list/hash-valued
                if (listCap) {
                    if (!listNames_) listNames_ = std::make_shared<std::set<std::string>>();
                    listNames_->insert(name);
                } else if (hashCap) {
                    if (!hashNames_) hashNames_ = std::make_shared<std::set<std::string>>();
                    hashNames_->insert(name);
                }
                // `@<name>=( … )+` / `%<name>=( … )+` collects EACH iteration: name the
                // inner repeated group so every occurrence collates under the name.
                Node* inner = child.get();
                if (inner->k == K::Rep && !inner->kids.empty() && inner->kids[0]->k == K::Group)
                    inner = inner->kids[0].get();
                if (inner->k == K::Group) {
                    inner->capName = name;
                    // the name takes the parens' capture here too, so the parens
                    // give their number back to the enclosing scope
                    if (inner->capIndex >= 0 && inner->capLocal >= 0) {
                        inner->capLocal = -1;
                        scopeLocal_--;
                        if (!scopeCaps_.empty() && scopeCaps_.back() == inner->capIndex)
                            scopeCaps_.pop_back();
                    }
                    // A HASH alias keeps only the keys — each occurrence's
                    // matched text, with an undefined value — so there is no
                    // per-occurrence Match for an inner capture to hang off and
                    // it stays where it was written. The ARRAY alias does answer
                    // a Match per occurrence, and each one carries what it
                    // matched. Rakudo implements `@<x>=` and agrees:
                    // `@<chars>=( @<spaces>=[\s+] (\S+))+` answers
                    // `@<chars>».<spaces>` and `@<chars>[0][1]` there too
                    // (checked against 2026.08 directly — S05-capture/array-alias.t
                    // itself does not run under Rakudo, it dies compiling with
                    // "QAST::Block with cuid 12 has not appeared"). `%<x>=` it
                    // RESERVES outright — "The use of hash variables in regexes
                    // is reserved" — so for that half S05-capture/hash.t is the
                    // only spec there is, and it reads `$<spaces>` of the same
                    // shape off the whole match.
                    // Its own POSITIONAL captures it does keep: an occurrence
                    // with inner parens is keyed by the first of them and
                    // valued by the second (`%<h>=((.)(.))+` over "bcxy" is
                    // {b => c, x => y}), which S05-capture/hash.t spells out.
                    if (hashCap) {
                        inner->nestNames = false;
                        inner->scopeKey.clear();
                    }
                    return child;
                }
            }
            auto g = std::make_unique<Node>();
            g->k = K::Group; g->capIndex = -1; g->capName = name;
            {   // `$<a>=( … )` opens a capture, and a capture scopes what is
                // matched inside it: it hangs off `$<a>` rather than off the
                // enclosing match. The bracket form `$<a>=[ … ]` does not
                // capture, so its contents stay where they were written.
                Node* inner = child.get();
                if (inner->k == K::Rep && !inner->kids.empty()) inner = inner->kids[0].get();
                g->nestNames = inner->k == K::Group && inner->capIndex >= 0;
                if (g->nestNames) {
                    // The NAME took the parens' capture, so the parens take no
                    // number: `$<x>=(a) (b)` makes `(b)` $0, not $1. The scope
                    // the parens opened is this named capture's scope, so its
                    // children keep the numbers they were given inside it.
                    g->scopeCaps.swap(inner->scopeCaps);
                    inner->capLocal = -1;
                    inner->nestNames = false;
                    scopeLocal_--;               // give back the number the parens took
                    if (!scopeCaps_.empty() && scopeCaps_.back() == inner->capIndex)
                        scopeCaps_.pop_back();
                }
            }
            g->kids.push_back(std::move(child));
            return g;
        }
        // `$<name>` with no `=` is a BACKREFERENCE to the named capture: match its
        // already-captured text literally, WITHOUT creating a new capture. XML close
        // tags rely on this — `token element { '<' <name> … '</' $<name> '>' }` — and
        // without it `<name>` would be captured twice (the tag name doubled).
        if (c == '$' && !name.empty()) {
            auto vm = std::make_unique<Node>();
            vm->k = K::VarMatch; vm->lit = "$<" + name + ">";
            return vm;
        }
        pos_ = save; // not a named capture (e.g. @<name>/%<name> without =)
    }
    if (c == '(') {
        pos_++;
        int idx = ncaps_++;
        bool savedI = curIcase_, savedS = sigspace_, savedM = curImark_, savedR = curRatchet_;
        // This capture takes the next number in the scope it stands in, and then
        // OPENS a scope of its own: whatever it captures inside is numbered from
        // 0 again and hangs off this match, not off the enclosing one.
        int local = scopeLocal_++;
        scopeCaps_.push_back(idx);
        int savedLocal = scopeLocal_;
        std::vector<int> savedScope;
        savedScope.swap(scopeCaps_);
        scopeLocal_ = 0;
        auto child = parseAlt();
        curIcase_ = savedI; sigspace_ = savedS; curImark_ = savedM; curRatchet_ = savedR;
        if (peek() == ')') pos_++;
        auto g = std::make_unique<Node>();
        g->k = K::Group; g->capIndex = idx; g->capLocal = local;
        g->scopeCaps.swap(scopeCaps_);
        scopeCaps_.swap(savedScope);
        scopeLocal_ = savedLocal;
        g->kids.push_back(std::move(child));
        // Only a capture with something captured inside it pays for the scope
        // bookkeeping; a leaf capture is just its span, as it always was.
        g->nestNames = !g->scopeCaps.empty() || subtreeCaptures(g->kids[0].get()) || subtreeMakes(g->kids[0].get());
        if (g->nestNames) g->scopeKey = "\x01" + std::to_string(idx);
        return g;
    }
    if (c == '[') {
        pos_++;
        bool savedI = curIcase_, savedS = sigspace_, savedM = curImark_, savedR = curRatchet_;
        auto child = parseAlt();
        curIcase_ = savedI; sigspace_ = savedS; curImark_ = savedM; curRatchet_ = savedR;
        if (peek() == ']') pos_++;
        auto g = std::make_unique<Node>();
        g->k = K::Group; g->capIndex = -1;
        g->kids.push_back(std::move(child));
        return g;
    }
    if (c == '<') {
        pos_++;
        if (peek() == '(') { pos_++; auto n = std::make_unique<Node>(); n->k = K::CapStart; return n; } // <( match-capture start
        // `<before …>` / `<after …>` with no `?`: the same lookaround as
        // `<?before …>`, but CAPTURING — `$<before>` is the (empty) match.
        // `<.before …>` is the same lookaround capturing nothing, as `<?before …>`.
        for (const char* w : {"before", "after"}) {
            size_t n = std::strlen(w);
            const bool dotted = peek() == '.';
            const size_t at = pos_ + (dotted ? 1 : 0);
            if (pat_.compare(at, n, w) != 0 || at + n >= pat_.size()) continue;
            char a = pat_[at + n];
            if (a != ' ' && a != '\n' && a != '\t' && a != '\r') continue;
            pos_ = at + n; skipWs();
            bool savedAdvI = curIcase_, savedAdvS = sigspace_, savedAdvM = curImark_;
            assertDepth_++;
            auto child = parseAlt();
            curIcase_ = savedAdvI; sigspace_ = savedAdvS; curImark_ = savedAdvM;
            assertDepth_--;
            skipWs();
            if (peek() == '>') pos_++;
            auto look = std::make_unique<Node>();
            look->k = K::Look; look->behind = (w[0] == 'a');
            look->kids.push_back(std::move(child));
            if (dotted) return look;
            auto g = std::make_unique<Node>();
            g->k = K::Group; g->capIndex = -1; g->capName = w;
            g->kids.push_back(std::move(look));
            return g;
        }
        // `<|w>` — a zero-width WORD boundary: either edge, i.e. `<<` or `>>`.
        // (`<?|w>`/`<!|w>` route through the assertion reader below.)
        if (peek() == '|' && peek(1) == 'w' && peek(2) == '>') {
            pos_ += 3;
            auto alt = std::make_unique<Node>(); alt->k = K::Alt; alt->firstMatch = true;
            auto l = std::make_unique<Node>(); l->k = K::WBLeft;
            auto r = std::make_unique<Node>(); r->k = K::WBRight;
            alt->kids.push_back(std::move(l)); alt->kids.push_back(std::move(r));
            return alt;
        }
        // Enumerated string alternation: `< + - >` / `< foo bar >` (a LEADING space after
        // `<` signals the quoted-word-list form) matches any of the literal words, longest first.
        if (peek() == ' ' || peek() == '\t') {
            std::vector<std::string> words;
            // a backslash escapes the next character, so `< == \< \> >` holds the
            // words `==`, `<` and `>` — only an unescaped `>` ends the list
            auto sep = [&](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
            while (!eof() && peek() != '>') {
                while (!eof() && sep(peek())) pos_++;
                if (eof() || peek() == '>') break;
                std::string w;
                while (!eof() && !sep(peek()) && peek() != '>') {
                    if (peek() == '\\' && pos_ + 1 < pat_.size()) { pos_++; w += pat_[pos_++]; continue; }
                    w += pat_[pos_++];
                }
                if (!w.empty()) words.push_back(w);
            }
            if (peek() == '>') pos_++;
            std::stable_sort(words.begin(), words.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
            auto alt = std::make_unique<Node>(); alt->k = K::Alt;
            for (auto& w : words) { // each word is ONE Lit: the :i fold matcher needs whole spans
                auto n = std::make_unique<Node>(); n->k = K::Lit; n->icase = curIcase_; n->imark = curImark_;
                n->lit = w; alt->kids.push_back(std::move(n));
            }
            return alt;
        }
        auto node = std::make_unique<Node>();
        node->k = K::Class; node->icase = curIcase_;
        // char class, possibly composed: `[..]`, `-[..]`, `+[..]`, `<+alpha>`, `<+[A]+alpha>`.
        // (A bare `<-name>` is the negated-subrule branch further down, not this.)
        // `<-space-[\"]>`, `<-d -[\\] -[\x00..\x1F]>`: a leading NEGATED name, a
        // built-in class or a rule of the grammar, that goes on to compose with a
        // bracket, next to it or after more names. The negated-subrule branch below
        // chains `-name`/`+name` but has no bracket member, so that is read here.
        // A bare `<-space>` (no bracket to follow) keeps the old path.
        auto negFlagComposes = [&]() -> bool {
            if (peek() != '-') return false;
            size_t q = pos_ + 1;
            auto blanks = [&]() { while (q < pat_.size() && std::strchr(" \t\n\r", pat_[q])) q++; };
            for (;;) {
                blanks();
                const size_t from = q;
                while (q < pat_.size() && (ascii::isalnum((unsigned char)pat_[q]) || pat_[q] == '_' ||
                                           (pat_[q] == '-' && q > from && q + 1 < pat_.size() &&
                                            (ascii::isalnum((unsigned char)pat_[q + 1]) || pat_[q + 1] == '_'))))
                    q++;
                if (q == from) return false;
                blanks();
                if (q < pat_.size() && pat_[q] == '[') return true;
                if (q >= pat_.size() || (pat_[q] != '+' && pat_[q] != '-')) return false;
                q++;
                blanks();
                if (q < pat_.size() && pat_[q] == '[') return true;
            }
        };
        // `<- [a..z]>` — whitespace is insignificant in a regex, so a blank may sit
        // between the sign and the bracket. Requiring them adjacent meant `<- [x]>`
        // was not recognised as a character class at all and fell through to the
        // assertion branches, where it matched empty at every BYTE position
        // (URI::Escape writes `<- [\-._~A..Za..z0..9]>`, so nothing was escaped).
        auto signThenBracket = [&]() -> bool {
            if (peek() != '+' && peek() != '-') return false;
            size_t q = pos_ + 1;
            while (q < pat_.size() && (pat_[q] == ' ' || pat_[q] == '\t')) q++;
            return q < pat_.size() && pat_[q] == '[';
        };
        // `<+ xdigit - lower >` — blanks after the sign are insignificant too
        auto plusThenName = [&]() -> bool {
            if (peek() != '+') return false;
            size_t q = pos_ + 1;
            while (q < pat_.size() && (pat_[q] == ' ' || pat_[q] == '\t')) q++;
            return q < pat_.size() && (ascii::isalpha((unsigned char)pat_[q]) || pat_[q] == '_' ||
                                       pat_[q] == '.' || pat_[q] == ':');
        };
        // A composed class — `[..]`, `-[..]`, `+[..]`, `+name`, `-name` members —
        // up to and including its closing `>`. Also what `<?[a] - [b]>` and
        // `<![\w] - [\d _]>` assert on (S05-metasyntax/charset.t): a lookaround
        // over a composed class, not over its first bracket alone.
        auto parseComposedClass = [&]() -> NodePtr {
            auto node = std::make_unique<Node>();
            node->k = K::Class; node->icase = curIcase_;
            node->negate = false;
            bool first = true;
            // USER-token parts (`<[\-+.] +uri-alpha +digit>` in the RFC 3986 grammar)
            // can't fold into class flags — collect them and build a composite:
            //   [ <!minus1> <!-subtracted-bracket> [ base-class | <plus1> | <plus2> ] ]
            std::vector<std::string> plusSubs, minusSubs;
            std::string negFirst;   // `<-rule …>`: the base is any character the rule does not match
            // `+:Prop` / `-:Prop` members, kept as Unicode properties
            std::vector<std::string> plusProps, minusProps;
            std::unique_ptr<Node> negBracket; // `- [..]` after the first member: a subtraction
            // `<-[ab]+[b]>` re-admits `b`: under a NEGATED base a `+member` unions with
            // the complement, it does not join the set being complemented. Collect those
            // members separately and offer them as an alternative.
            std::unique_ptr<Node> posExtra;
            auto posExtraNode = [&]() {
                if (!posExtra) { posExtra = std::make_unique<Node>(); posExtra->k = K::Class; posExtra->icase = curIcase_; }
                return posExtra.get();
            };
            for (;;) {
                while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r') pos_++; // blanks between members / before '>'
                if (peek() == '#') { skipRegexComment(); continue; } // `<[f] #`[why] + [o]>`: a comment between members
                // (a leading `:Prop` / `:!Prop` is the first member, unsigned: `<:!L - [\#]>`)
                if (!(peek() == '[' || peek() == '+' || peek() == '-' || (first && peek() == ':'))) break;
                char op = '+';
                if (peek() == ':') {}
                else if (peek() == '+') { pos_++; op = '+'; }
                else if (peek() == '-') { pos_++; op = '-'; }
                while (peek() == ' ' || peek() == '\t') pos_++; // `<+tok - [x]>` — blanks after the op
                if (peek() == '[') {
                    pos_++;
                    if (op == '-' && first) { node->negate = true; parseClassBodyMember(node.get()); }
                    else if (op == '-') { // `<+unenc-pchar - [:]>` — subtracted bracket
                        if (!negBracket) { negBracket = std::make_unique<Node>(); negBracket->k = K::Class; negBracket->icase = curIcase_; }
                        parseClassBodyMember(negBracket.get());
                    }
                    else if (node->negate || !negFirst.empty()) parseClassBodyMember(posExtraNode());
                    else parseClassBodyMember(node.get());
                }
                else { // +rule / -rule member (builtin, unicode property, or USER token)
                    while (peek() == ' ' || peek() == '\t') pos_++;
                    if (peek() == '.') pos_++;
                    // a '-' directly between ident chars is part of a KEBAB-CASE name
                    // (`+uri-alpha`); a standalone '-' (spaced, or before '[') is the
                    // subtraction operator
                    std::string nm;
                    while (!eof()) {
                        char pc = peek();
                        if (pc == '>' || pc == '+' || pc == '[') break;
                        if (pc == '-') {
                            char nx = peek(1);
                            bool prevIdent = !nm.empty() &&
                                (ascii::isalnum((unsigned char)nm.back()) || nm.back() == '_');
                            if (!prevIdent || !(ascii::isalnum((unsigned char)nx) || nx == '_')) break;
                        }
                        nm += pat_[pos_++];
                    }
                    size_t a = nm.find_first_not_of(" \t"), b = nm.find_last_not_of(" \t");
                    if (a != std::string::npos) nm = nm.substr(a, b - a + 1);
                    std::string fl = ruleFlag(nm);
                    // unicode-property part (`+:N +:S` in uri-alphanum): approximate
                    // the common ones; unsupported ones drop (ASCII-liberal is fine)
                    // A `+:Prop` member is a real Unicode property, matched
                    // codepoint-wise by the same machinery a standalone `<:Prop>`
                    // uses. Approximating :N as "digit" and :L as "alpha" and
                    // DROPPING every other property silently is what made
                    // `<+uri-alpha +:N +:S>` reject a snowman: :S was thrown away,
                    // so URI could not parse `http://host/echo2/☃`.
                    std::string uprop;
                    if (fl.empty() && !nm.empty() && nm[0] == ':' && nm.size() > 1)
                        uprop = nm.substr(1);
                    if (!uprop.empty()) {
                        if (op == '+') plusProps.push_back(uprop);
                        else minusProps.push_back(uprop);
                    }
                    else if (!fl.empty()) {
                        if (op == '-' && first) { node->negate = true; node->classFlags += fl; }
                        else if (op == '-') node->negClassFlags += fl;
                        else if (node->negate || !negFirst.empty()) posExtraNode()->classFlags += fl;
                        else node->classFlags += fl;
                    }
                    else if (!nm.empty() && nm[0] != ':' && op == '-' && first) negFirst = nm;
                    else if (!nm.empty() && nm[0] != ':')
                        (op == '+' ? plusSubs : minusSubs).push_back(nm); // user-defined token part
                }
                first = false;
                if (eof()) break;
            }
            if (peek() == '>') pos_++;
            if (plusSubs.empty() && minusSubs.empty() && plusProps.empty() && minusProps.empty() && negFirst.empty() && !negBracket && !posExtra) return node; // plain class (fast path)
            auto mkSub = [&](const std::string& rn) {
                auto s = std::make_unique<Node>();
                s->k = K::Subrule; s->ruleName = rn; s->ruleCapture = false; s->icase = curIcase_;
                return s;
            };
            auto mkNegLook = [&](std::unique_ptr<Node> inner) {
                auto look = std::make_unique<Node>();
                look->k = K::Look; look->negate = true; look->behind = false;
                look->kids.push_back(std::move(inner));
                return look;
            };
            auto mkProp = [&](const std::string& pr) {
                auto n = std::make_unique<Node>();
                n->k = K::Class; n->icase = curIcase_; n->uprop = pr;
                if (!pr.empty() && pr[0] == '!') { n->negate = true; n->uprop = pr.substr(1); }   // `:!L`
                return n;
            };
            auto seq = std::make_unique<Node>(); seq->k = K::Seq;
            for (auto& ms : minusSubs) seq->kids.push_back(mkNegLook(mkSub(ms)));
            for (auto& mp : minusProps) seq->kids.push_back(mkNegLook(mkProp(mp)));
            if (negBracket) seq->kids.push_back(mkNegLook(std::move(negBracket)));
            if (!negFirst.empty()) {   // (what `+member`s add is there whatever the rule says)
                auto fall = std::make_unique<Node>(); fall->k = K::Seq;
                fall->kids.push_back(mkNegLook(mkSub(negFirst)));
                if (!node->negClassFlags.empty()) {
                    auto nc = std::make_unique<Node>();
                    nc->k = K::Class; nc->icase = curIcase_; nc->classFlags = node->negClassFlags;
                    fall->kids.push_back(mkNegLook(std::move(nc)));
                }
                auto any = std::make_unique<Node>(); any->k = K::Any;
                fall->kids.push_back(std::move(any));
                node = std::move(fall);
            }
            bool haveBase = node->k == K::Seq || node->negate || !node->ranges.empty() || !node->cpRanges.empty() || !node->classFlags.empty() ||
                            !node->clusterMembers.empty();
            // a subtracted built-in (`- lower`) with no base class to carry it
            if (!haveBase && !node->negClassFlags.empty()) {
                auto nc = std::make_unique<Node>();
                nc->k = K::Class; nc->icase = curIcase_; nc->classFlags = node->negClassFlags;
                seq->kids.push_back(mkNegLook(std::move(nc)));
            }
            if (plusSubs.empty() && plusProps.empty() && !posExtra) seq->kids.push_back(std::move(node));
            else {
                auto altN = std::make_unique<Node>(); altN->k = K::Alt; altN->firstMatch = true; altN->classCombo = true;
                if (posExtra) altN->kids.push_back(std::move(posExtra)); // union members win over the complement
                if (haveBase) altN->kids.push_back(std::move(node));
                for (auto& ps : plusSubs) altN->kids.push_back(mkSub(ps));
                for (auto& pp : plusProps) altN->kids.push_back(mkProp(pp));
                seq->kids.push_back(std::move(altN));
            }
            return seq;
        };
        // `<:!L - [ \# \: ]>` — a Unicode property composed with more members
        auto propComposes = [&]() -> bool {
            if (peek() != ':') return false;
            size_t q = pos_ + 1;
            if (q < pat_.size() && pat_[q] == '!') q++;
            size_t st = q;
            while (q < pat_.size() && (ascii::isalnum((unsigned char)pat_[q]) || pat_[q] == '_')) q++;
            if (q == st) return false;
            while (q < pat_.size() && (pat_[q] == ' ' || pat_[q] == '\t')) q++;
            return q < pat_.size() && (pat_[q] == '+' || pat_[q] == '-');
        };
        if (peek() == '[' || signThenBracket() || plusThenName() ||
            negFlagComposes() || propComposes())
            return parseComposedClass();
        else if (peek() == '-' && [&]{
                     // Whitespace is insignificant in a regex, so a blank may sit
                     // between the sign and the name: `<- print>` is `<-print>`.
                     // Without this it fell past every branch to a generic
                     // assertion that matched EMPTY at each position, so
                     // `$str.subst(/<- print>/, …, :g)` substituted between every
                     // character instead of nowhere — CSS::Writer escapes
                     // unprintables that way and put an escape before each letter
                     // of "Hello World!".
                     size_t q = pos_ + 1;
                     while (q < pat_.size() && (pat_[q] == ' ' || pat_[q] == '\t')) q++;
                     return q < pat_.size() && (ascii::isalpha((unsigned char)pat_[q]) ||
                                                pat_[q] == '.' || pat_[q] == '_'); }()) {
            // <-name> — negated subrule char class: one char NOT matched by rule `name`.
            // Equivalent to `[ <!name> . ]`. COMPOSABLE with further set terms:
            // `<-restricted +name-sep>` (zef's identity grammar) is
            //   [ <name-sep> | <!restricted> . ]
            // — each `+rule` adds a positive alternative, each `-rule` another
            // negative lookahead on the fallback any-char branch.
            pos_++;                                       // '-'
            while (peek() == ' ' || peek() == '\t') pos_++;  // …and any blank after it
            if (peek() == '.') pos_++;
            auto readName = [&]() {
                std::string nm;
                while (!eof() && (ascii::isalnum((unsigned char)peek()) || peek() == '-' || peek() == '_' || peek() == ':' || peek() == '.')) {
                    // a '-' is part of a kebab-case name only between ident chars
                    if (peek() == '-' && !(ascii::isalnum((unsigned char)peek(1)) || peek(1) == '_')) break;
                    nm += pat_[pos_++];
                }
                return nm;
            };
            std::vector<std::string> negs{readName()};
            std::vector<std::string> poss;
            std::string args;
            if (peek() == '(') { int d = 1; pos_++; while (!eof() && d > 0) { char x = pat_[pos_++]; if (x == '(') d++; else if (x == ')') { d--; if (!d) break; } args += x; } }
            for (;;) {
                while (!eof() && (peek() == ' ' || peek() == '\t')) pos_++;
                if (peek() == '+' && (ascii::isalpha((unsigned char)peek(1)) || peek(1) == '_')) { pos_++; poss.push_back(readName()); }
                else if (peek() == '-' && (ascii::isalpha((unsigned char)peek(1)) || peek(1) == '_')) { pos_++; negs.push_back(readName()); }
                else break;
            }
            if (peek() == '>') pos_++;
            auto mkSubN = [&](const std::string& n, bool cap) {
                auto s = std::make_unique<Node>();
                s->k = K::Subrule; s->ruleName = n; s->ruleCapture = cap; s->icase = curIcase_;
                if (n == negs[0]) s->ruleArgs = args;
                return s;
            };
            auto fall = std::make_unique<Node>(); fall->k = K::Seq; // <!neg1> <!neg2> … .
            for (auto& n : negs) {
                auto look = std::make_unique<Node>();
                look->k = K::Look; look->negate = true; look->behind = false;
                look->kids.push_back(mkSubN(n, false));
                fall->kids.push_back(std::move(look));
            }
            auto any = std::make_unique<Node>(); any->k = K::Any;
            fall->kids.push_back(std::move(any));
            if (poss.empty()) return fall;
            auto altN = std::make_unique<Node>(); altN->k = K::Alt; altN->firstMatch = true; altN->classCombo = true;
            for (auto& p : poss) altN->kids.push_back(mkSubN(p, false)); // positives first: '::' beats not-':'
            altN->kids.push_back(std::move(fall));
            return altN;
        }
        else if (peek() == '?' || peek() == '!') {
            // zero-width assertion: <?before P> / <!before P> / <?after P> / <!after P>
            // / <?rule> / <![...]> ; a code assertion <?{ … }> stays lenient (no-op).
            bool neg = (peek() == '!');
            pos_++; skipWs();
            if (peek() == '{') { // code assertion <?{ code }> / <!{ code }> — evaluated via the interpreter hook
                // the code is Raku: a `#` comment runs to the end of the line,
                // braces inside it included (Template::Mustache's linetag
                // assertion is three lines of commentary and one expression),
                // and a brace in a string is the string's (codeBlockEnd)
                std::string code = takeCodeBlock();
                if (peek() == '>') pos_++;
                auto cn = std::make_unique<Node>(); cn->k = K::Code; cn->lit = code; cn->negate = neg;
                return cn;
            }
            bool behind = false;
            bool lookKw = false; // an explicit `before`/`after` keyword was consumed
            bool savedAdvI = curIcase_, savedAdvS = sigspace_, savedAdvM = curImark_; // adverbs inside an assertion are scoped to it
            // `before`/`after` may be followed by any whitespace (space, newline, tab),
            // not just a literal space — the inner pattern can start on the next line.
            auto kw = [&](const char* w, size_t n) {
                if (pat_.compare(pos_, n, w) != 0) return false;
                char after = pos_ + n < pat_.size() ? pat_[pos_ + n] : '\0';
                return after == ' ' || after == '\n' || after == '\t' || after == '\r';
            };
            if (kw("before", 6)) { pos_ += 6; skipWs(); lookKw = true; }
            else if (kw("after", 5)) { pos_ += 5; behind = true; skipWs(); lookKw = true; }
            else if (ascii::isalpha((unsigned char)peek()) || peek() == '_' || peek() == '.') {
                // <?name> / <!name(args)> — zero-width subrule assertion (not a pattern lookahead)
                if (peek() == '.') pos_++;
                std::string nm; while (!eof() && peek() != '>' && peek() != '(') nm += pat_[pos_++];
                std::string args;
                if (peek() == '(') { int d = 1; pos_++; while (!eof() && d > 0) { char x = pat_[pos_++]; if (x == '(') d++; else if (x == ')') { d--; if (!d) break; } args += x; } }
                if (peek() == '>') pos_++;
                auto sub = std::make_unique<Node>();
                sub->k = K::Subrule; sub->ruleName = nm; sub->ruleArgs = args; sub->ruleCapture = false; sub->icase = curIcase_;
                auto look = std::make_unique<Node>();
                look->k = K::Look; look->negate = neg; look->behind = false;
                look->kids.push_back(std::move(sub));
                return look;
            }
            else if (peek() == ':') {
                // <?:prop> / <!:prop> — zero-width Unicode-property assertion (balance
                // an inner value like <!:bc<L>>). Wrap a Class{uprop} in a lookahead.
                pos_++; // ':'
                std::string nm; int adepth = 0;
                while (!eof() && (peek() != '>' || adepth > 0)) {
                    char ch = peek(); if (ch == '<') adepth++; else if (ch == '>') adepth--;
                    nm += pat_[pos_++];
                }
                if (peek() == '>') pos_++;
                auto cls = std::make_unique<Node>(); cls->k = K::Class; cls->icase = curIcase_; cls->uprop = nm;
                auto look = std::make_unique<Node>();
                look->k = K::Look; look->negate = neg; look->behind = false;
                look->kids.push_back(std::move(cls));
                return look;
            }
            // <![...]> / <?[...]> — a class assertion: the inner is a CHARACTER CLASS,
            // not a group (a quote member like <!["]> must not open a string literal).
            // Only the keyword-less form is a class: after an explicit `before`/`after`
            // the bracket is an ordinary non-capturing group (`<?before [ 'a' ]* 'b'>`).
            if (!behind && !lookKw && (peek() == '[' || signThenBracket())) {
                auto cls = parseComposedClass();   // (its `>` included)
                auto look = std::make_unique<Node>();
                look->k = K::Look; look->negate = neg; look->behind = false;
                look->kids.push_back(std::move(cls));
                return look;
            }
            assertDepth_++;
            auto child = parseAlt();
            curIcase_ = savedAdvI; sigspace_ = savedAdvS; curImark_ = savedAdvM;
            assertDepth_--;
            skipWs();
            if (peek() == '>') pos_++;
            auto look = std::make_unique<Node>();
            look->k = K::Look; look->negate = neg; look->behind = behind;
            look->kids.push_back(std::move(child));
            return look;
        }
        else if (peek() == '{') {
            // `<{ code }>` — the block runs at MATCH TIME and its result is the
            // pattern (GrammarHooks::dynRule). Balanced on braces, not angles:
            // the code may well contain a `>` (`<{ $n > 1 ?? 'x' !! 'y' }>`).
            // This was a zero-width no-op that never ran the block, so a header
            // check like `/^ 'SPOZ2 ' <{FORMAT-VERSION}> \n/` passed against any
            // version at all (issue #81).
            std::string code = takeCodeBlock();
            skipWs();
            if (peek() == '>') pos_++;
            auto n = std::make_unique<Node>();
            n->k = K::Subrule; n->dynCode = code; n->ruleCapture = false;
            n->icase = curIcase_; n->imark = curImark_;
            return n;
        }
        else if (peek() == '&') {
            // `<&name>` / `<&name(args)>` — a call to the lexical regex `&name`
            // that records nothing (the `&` spelling never captures). Read as the
            // non-capturing subrule call it is; it too used to be a no-op.
            pos_++;                                   // the '&'
            std::string nm;   // (a `::` belongs to a long name: `<&Foo::bar>`)
            while (!eof() && peek() != '>' && peek() != '(' &&
                   !(peek() == ':' && peek(1) != ':' && (nm.empty() || nm.back() != ':'))) nm += pat_[pos_++];
            std::string args;
            if (peek() == '(') { int d = 1; pos_++; while (!eof() && d > 0) { char x = pat_[pos_++]; if (x == '(') d++; else if (x == ')') { d--; if (!d) break; } args += x; } }
            else if (peek() == ':') {                 // `<&name: args>` — the colon spelling
                pos_++;
                char q = 0;
                while (!eof() && (q || peek() != '>')) {
                    char x = pat_[pos_++];
                    if (q) { if (x == q) q = 0; } else if (x == '\'' || x == '"') q = x;
                    args += x;
                }
                size_t b = args.find_first_not_of(" \t\n");
                args = b == std::string::npos ? std::string() : args.substr(b);
            }
            if (peek() == '>') pos_++;
            auto sr = std::make_unique<Node>();
            sr->k = K::Subrule; sr->ruleName = nm; sr->ruleArgs = args; sr->ruleCapture = false; sr->icase = curIcase_;
            return sr;
        } else {
            // `<name=[…]>` — a NAMED CAPTURE of an inline character class, not an
            // alias for a rule called "[…]". DateTime::Grammar writes a numeric
            // timezone offset as `<sign=[+-]> <hour=.D2>`, and reading the class
            // as a rule name made every offset-bearing RFC-3339 timestamp fail.
            {
                size_t j = pos_;
                while (j < pat_.size() && (ascii::isalnum((unsigned char)pat_[j]) ||
                                           pat_[j] == '_' || pat_[j] == '-')) j++;
                if (j > pos_ && j < pat_.size() && pat_[j] == '=' &&
                    (pat_[j + 1] == '[' ||
                     ((pat_[j + 1] == '-' || pat_[j + 1] == '+') && pat_[j + 2] == '['))) {
                    std::string alias = pat_.substr(pos_, j - pos_);
                    pos_ = j + 1;                       // past `name=`
                    auto cls = std::make_unique<Node>();
                    cls->k = K::Class; cls->icase = curIcase_;
                    if (peek() == '-') { pos_++; cls->negate = true; }
                    else if (peek() == '+') pos_++;
                    pos_++;                              // '['
                    parseClassBodyMember(cls.get());
                    if (peek() == '>') pos_++;
                    auto g = std::make_unique<Node>();
                    g->k = K::Group; g->capIndex = -1; g->capName = alias;
                    g->kids.push_back(std::move(cls));
                    return g;
                }
                // `<name=:Letter>` / `<name=:!Letter>` / `<name=-:Letter>` — the same
                // for a Unicode-property class: read `<:Letter>` as ever, captured
                if (j > pos_ && j + 2 < pat_.size() && pat_[j] == '=' &&
                    ((pat_[j + 1] == ':' && pat_[j + 2] != ':') || (pat_[j + 1] == '-' && pat_[j + 2] == ':')) &&
                    pos_ > 0 && pat_[pos_ - 1] == '<') {
                    std::string alias = pat_.substr(pos_, j - pos_);
                    pat_.erase(pos_, j + 1 - pos_);     // `<name=:P>` → `<:P>`
                    pos_--;                              // back onto the '<'
                    auto cls = parseAtom();
                    auto g = std::make_unique<Node>();
                    g->k = K::Group; g->capIndex = -1; g->capName = alias;
                    g->kids.push_back(std::move(cls));
                    return g;
                }
            }
            // named char class or subrule; balance inner <…> so a property value
            // like `<:bc<L>>` (property `bc`, value `L`) reads as one unit.
            // An argument list is Raku, not regex: its `a => 1` must not close
            // the assertion, so inside `( … )` only the parens (and quotes) count.
            std::string name;
            int adepth = 0, pdepth = 0; char aq = 0;
            while (!eof() && (peek() != '>' || adepth > 0 || pdepth > 0)) {
                char ch = peek();
                if (aq) { if (ch == aq) aq = 0; }
                else if (pdepth > 0 && (ch == '\'' || ch == '"')) aq = ch;
                else if (ch == '(') pdepth++;
                else if (ch == ')') { if (pdepth > 0) pdepth--; }
                else if (pdepth > 0) {}
                else if (ch == '<') adepth++;
                else if (ch == '>') adepth--;
                name += pat_[pos_++];
            }
            if (peek() == '>') pos_++;
            // a leading `.` (<.space>) means a non-capturing call; strip it for the
            // built-in class check so `<.space>` also resolves to `\s`.
            bool dotless = !name.empty() && name[0] == '.';
            if (dotless) name = name.substr(1);
            // `<.&name>` — the dot adds nothing to the `&` call, which never captures
            if (dotless && name.size() > 1 && name[0] == '&') name = name.substr(1);
            // `<-:Prop>` — inverted Unicode property (a char NOT having Prop).
            if (name.size() > 1 && name[0] == '-' && name[1] == ':') { node->negate = true; name = name.substr(1); }
            // Unicode property class: <:Nd> <:L> <:Alpha> <:!Upper> (codepoint-aware)
            if (!name.empty() && (name[0] == ':' || (name[0] == '!' && name.size() > 1 && name[1] == ':'))) {
                std::string p = name;
                if (p[0] == '!') { node->negate = true; p = p.substr(1); }
                p = p.substr(1); // drop ':'
                if (!p.empty() && p[0] == '!') { node->negate = !node->negate; p = p.substr(1); }
                // `<:NumericValue(0 ^..^ 1)>` / `<:name(/LATIN/)>` — the property's
                // VALUE is smartmatched against the argument, which is Raku: one
                // character, then a code assertion about it (its `$/` is the cursor)
                size_t lp = p.find('(');
                if (lp != std::string::npos && lp > 0 && p.back() == ')') {
                    std::string prop = p.substr(0, lp), arg = p.substr(lp + 1, p.size() - lp - 2);
                    std::string norm;
                    for (char ch : prop) if (ascii::isalnum((unsigned char)ch)) norm += (char)ascii::tolower((unsigned char)ch);
                    std::string of = norm == "name" || norm == "na" ? ".uniname"
                                   : norm == "numericvalue" || norm == "nv" ? ".unival"
                                   : ".uniprop('" + prop + "')";
                    auto seq = std::make_unique<Node>(); seq->k = K::Seq;
                    auto any = std::make_unique<Node>(); any->k = K::Any;
                    auto code = std::make_unique<Node>(); code->k = K::Code; code->negate = node->negate;
                    code->lit = "$/.orig.substr($/.pos - 1, 1)" + of + " ~~ (" + arg + ")";
                    seq->kids.push_back(std::move(any));
                    seq->kids.push_back(std::move(code));
                    return seq;
                }
                node->uprop = p;
                return node;
            }
            // Built-in char-class names (<digit>, <alpha>, <blank>, …) are NOT
            // decided here. They used to compile straight to a Class node, which
            // settled the question before any grammar existed — so a grammar's own
            // `token blank { \h* \n }` was silently ignored and the built-in
            // horizontal-whitespace class answered instead. Rakudo resolves the
            // other way: the grammar's definition wins and the built-in is only a
            // fallback for names nothing defines.
            //
            // So every one of them takes the subrule path below, exactly as the
            // dotted form <.blank> already did, and the decision moves to where the
            // grammar is actually in scope:
            //   - in a grammar   nameMeta() sets builtinClass only `if (!rule)`
            //                    (the same reasoning <ws> has always had), and
            //                    matchSubMeta keeps the one-byte class test
            //   - a plain regex  has no grammar, so builtinRuleMatch answers —
            //                    `/<alpha>/` keeps working, and a lexical
            //                    `my regex digit {…}` now shadows it, which the
            //                    compile-time path could not see either
            // Capture is unchanged: the undotted form still fills $<digit>, now via
            // the subrule's own capKey rather than a named Group wrapped round a
            // Class node.
            {
                // subrule call <name> / <.name> / <name=other>
                auto sr = std::make_unique<Node>();
                sr->k = K::Subrule;
                sr->ruleCapture = !dotless; // <.name> is a non-capturing call
                std::string nm = name;
                auto eq = nm.find('=');
                if (eq != std::string::npos && eq < nm.find('(')) { // not the `=>` of an argument
                    sr->ruleAlias = nm.substr(0, eq); nm = nm.substr(eq + 1); // <alias=rule>
                    // <a=b=rule> — every name in the chain gets the same Match
                    for (size_t e2 = nm.find('='); e2 != std::string::npos && e2 < nm.find('(') &&
                         e2 > 0 && (ascii::isalpha((unsigned char)nm[0]) || nm[0] == '_'); e2 = nm.find('=')) {
                        sr->aliasMore.push_back(nm.substr(0, e2));
                        nm = nm.substr(e2 + 1);
                    }
                    // <alias=.rule> — the dot only suppresses the RULE-NAME capture;
                    // the alias still captures (Cro::MediaType: `<attribute=.token>`)
                    if (!nm.empty() && nm[0] == '.') { nm = nm.substr(1); sr->aliasDotted = true; }
                    // <alias=&rule> — the callee is named as a CODE object (a lexical
                    // `my regex R`). It resolves by the bare name, and only the alias
                    // captures: `&R` is not a name `$<…>` could ever be asked for.
                    else if (!nm.empty() && nm[0] == '&') { nm = nm.substr(1); sr->aliasDotted = true; }
                }
                // the colon spelling <name: 2, 3> — the rest is the argument list
                {
                    size_t cp = nm.find(':');
                    while (cp != std::string::npos && cp + 1 < nm.size() && nm[cp + 1] == ':')
                        cp = nm.find(':', cp + 2);
                    if (cp != std::string::npos && cp > 0 && cp + 1 < nm.size() &&
                        std::isspace((unsigned char)nm[cp + 1]) && nm.find('(') > cp) {
                        std::string a = nm.substr(cp + 1);
                        size_t b = a.find_first_not_of(" \t\n");
                        sr->ruleArgs = b == std::string::npos ? std::string() : a.substr(b);
                        nm = nm.substr(0, cp);
                        sr->ruleName = nm; sr->icase = curIcase_;
                        return sr;
                    }
                }
                // `<name regex>` — the text after the blank is an ARGUMENT (a regex
                // passed to the method), so the call is to `name`: `<a aa>` is a
                // call to a method `a` (X::Method::NotFound when there is none),
                // not to something named "a aa"
                {
                    size_t sp = nm.find_first_of(" \t\n");
                    if (sp != std::string::npos && sp > 0 && nm.find('(') > sp &&
                        (ascii::isalpha((unsigned char)nm[0]) || nm[0] == '_'))
                        nm = nm.substr(0, sp);
                }
                // `<name:>` — the colon form with no arguments at all
                if (nm.size() > 1 && nm.back() == ':' && nm[nm.size() - 2] != ':') nm.pop_back();
                // parameterised call <name($x, '')> — peel off the argument list
                auto lp = nm.find('(');
                if (lp != std::string::npos && nm.back() == ')') {
                    sr->ruleArgs = nm.substr(lp + 1, nm.size() - lp - 2);
                    nm = nm.substr(0, lp);
                }
                sr->ruleName = nm; sr->icase = curIcase_;
                return sr;
            }
        }
        // (unreachable: every `<...>` branch above returns after eating its own `>`)
    }
    // `‘…’` / `‚…’` / `‚…‘` / `“…”` / `„…”` / `｢…｣` — the Unicode quotes are
    // literals too, like their ASCII spellings (no escapes are read inside).
    // They nest on their own opener: `｢a ｢b｣ c｣` matches `a ｢b｣ c`.
    if ((unsigned char)c == 0xE2 || (unsigned char)c == 0xEF) {
        if (const size_t end = uniQuoteSpanEnd(pat_, pos_)) {   // just past the closer
            std::string lit = pat_.substr(pos_ + 3, end - 3 - pos_ - 3);
            pos_ = end;
            auto n = std::make_unique<Node>(); n->k = K::Lit; n->icase = curIcase_; n->imark = curImark_;
            n->lit = lit;
            return n;
        }
    }
    if (c == '\'' || c == '"') {
        char q = c;
        pos_++;
        auto seq = std::make_unique<Node>(); seq->k = K::Seq;
        std::string lit;
        // a quoted multi-char literal is ONE Lit node: the fold-aware :i matcher
        // must see one-to-many case folds (text ß vs pattern SS) inside a single
        // node — per-char Lits could never match them (m:i/'WEISS'/ vs Weiß).
        // Quantifiers are unaffected: they bind the returned atom whole.
        auto flush = [&]() {
            if (lit.empty()) return;
            auto n = std::make_unique<Node>(); n->k = K::Lit; n->icase = curIcase_; n->imark = curImark_;
            n->lit = lit; seq->kids.push_back(std::move(n));
            lit.clear();
        };
        while (!eof() && peek() != q) {
            if (peek() == '\\' && pos_ + 1 < pat_.size()) {
                pos_++; char e = pat_[pos_++];
                // A SINGLE-quoted literal has exactly two escapes, `\\` and `\'`;
                // everything else keeps its backslash, so `'\n'` is backslash-then-n
                // and `'\u'` is backslash-then-u. Applying the double-quoted rules to
                // both spellings silently ATE the backslash — which is why
                // JSON::Tiny's `<utf16_codepoint>+ % '\u'` never saw its separator
                // and decoded each half of a surrogate pair on its own.
                if (q == '\'') {
                    if (e == '\\' || e == '\'') lit += e;
                    else { lit += '\\'; lit += e; }
                }
                else if ((e == 'x' || e == 'o') &&
                         (peek() == '[' || ascii::isalnum((unsigned char)peek()))) {
                    // "\x41" / "\x[263a]" / "\o[17]" inside a DOUBLE-quoted span
                    // decode exactly as they do in a qq string — HTTP::MediaType's
                    // grammar writes its SP/HTAB/DQUOTE rules as `"\x20"` literals
                    int base = e == 'x' ? 16 : 8;
                    auto emitCp = [&](long cp) {
                        if (cp < 0) return;
                        uint32_t u = (uint32_t)cp;
                        if (u < 0x80) lit += (char)u;
                        else if (u < 0x800) { lit += (char)(0xC0 | (u >> 6)); lit += (char)(0x80 | (u & 0x3F)); }
                        else if (u < 0x10000) { lit += (char)(0xE0 | (u >> 12)); lit += (char)(0x80 | ((u >> 6) & 0x3F)); lit += (char)(0x80 | (u & 0x3F)); }
                        else { lit += (char)(0xF0 | (u >> 18)); lit += (char)(0x80 | ((u >> 12) & 0x3F)); lit += (char)(0x80 | ((u >> 6) & 0x3F)); lit += (char)(0x80 | (u & 0x3F)); }
                    };
                    if (peek() == '[') {
                        pos_++;
                        std::string body;
                        while (!eof() && peek() != ']') body += pat_[pos_++];
                        if (peek() == ']') pos_++;
                        size_t p = 0;
                        while (p <= body.size()) {
                            size_t comma = body.find(',', p);
                            std::string tok = body.substr(p, comma == std::string::npos ? std::string::npos : comma - p);
                            size_t a2 = tok.find_first_not_of(" \t"), b2 = tok.find_last_not_of(" \t");
                            if (a2 != std::string::npos)
                                emitCp(std::strtol(tok.substr(a2, b2 - a2 + 1).c_str(), nullptr, base));
                            if (comma == std::string::npos) break;
                            p = comma + 1;
                        }
                    } else {
                        std::string digits;
                        auto isd = [&](char ch) { return base == 16 ? ascii::isxdigit((unsigned char)ch) != 0 : (ch >= '0' && ch <= '7'); };
                        while (!eof() && isd(peek())) digits += pat_[pos_++];
                        emitCp(std::strtol(digits.c_str(), nullptr, base));
                    }
                }
                else if (e == 'c' && peek() == '[') {
                    // "\c[LATIN CAPITAL LETTER A]" / "\c[10]" — a character named
                    // or numbered, the same spelling a qq string takes. A comma
                    // separates several.
                    pos_++;
                    std::string body;
                    while (!eof() && peek() != ']') body += pat_[pos_++];
                    if (peek() == ']') pos_++;
                    size_t p2 = 0;
                    while (p2 <= body.size()) {
                        size_t comma = body.find(',', p2);
                        std::string tok = body.substr(p2, comma == std::string::npos ? std::string::npos : comma - p2);
                        size_t a2 = tok.find_first_not_of(" \t"), b2 = tok.find_last_not_of(" \t");
                        if (a2 != std::string::npos) {
                            tok = tok.substr(a2, b2 - a2 + 1);
                            long cp = namedCp(tok);   // (a decimal, a name in any case, an abbreviation)
                            if (cp >= 0) lit += cpToU8((uint32_t)cp);
                        }
                        if (comma == std::string::npos) break;
                        p2 = comma + 1;
                    }
                }
                // The control escapes a qq string takes, which a quoted span in a
                // regex takes too. `\b` is the one that bites: it is BACKSPACE
                // here, not a word boundary (Raku spells that `<|w>`), and leaving
                // it to `default` made it the letter `b` — so String::CamelCase's
                // wordsplit, whose alternation contains a literal "\b", split
                // "year_bbs" on every b and answered ("year", "s").
                else switch (e) { case 'n': lit += '\n'; break; case 't': lit += '\t'; break;
                             case 'r': lit += '\r'; break; case '0': lit += '\0'; break;
                             case 'b': lit += '\b'; break; case 'e': lit += '\x1B'; break;
                             case 'f': lit += '\f'; break; case 'a': lit += '\a'; break;
                             default: lit += e; }
            } else if (q == '"' && peek() == '{') {
                // "…{EXPR}…" inside a double-quoted regex literal evaluates at
                // match time and matches the result's Str literally, exactly as
                // a qq string interpolates — Test::Output writes
                // /^ "warning!{$nl}" $/ and Rakudo matches it
                // (a string in the block is text: its braces do not count, `{'a}b'}`)
                std::string expr = takeCodeBlock();
                flush();
                auto vm = std::make_unique<Node>(); vm->k = K::VarMatch; vm->lit = expr;
                vm->icase = curIcase_; vm->imark = curImark_;   // `:i "{NAME}"` folds like the text around it
                seq->kids.push_back(std::move(vm));
            } else if (q == '"' && peek() == '$' &&
                       (ascii::isdigit((unsigned char)peek(1)) || uniIdentCharAt(pat_, pos_ + 1, true))) {
                // "$0" / "$var" inside a double-quoted regex literal matches the
                // value at match time (in-flight capture or scope variable)
                pos_++;
                std::string var = "$";
                while (!eof()) {
                    char p = peek();
                    if (ascii::isalnum((unsigned char)p) || p == '_') { var += p; pos_++; }
                    else if (p == '-' && (ascii::isalnum((unsigned char)peek(1)) || peek(1) == '_' ||
                                  ((unsigned char)peek(1) >= 0x80 && uniIdentCharAt(pat_, pos_ + 1, true)))) { var += p; pos_++; }   // (`$é-ü`)
                    else if (size_t L = (unsigned char)p >= 0x80 && !ascii::isdigit((unsigned char)var[1])
                                            ? uniIdentCharAt(pat_, pos_) : 0) { var.append(pat_, pos_, L); pos_ += L; }
                    else break;
                }
                flush();
                auto vm = std::make_unique<Node>(); vm->k = K::VarMatch; vm->lit = var;
                if (!ascii::isdigit((unsigned char)var[1])) { vm->icase = curIcase_; vm->imark = curImark_; }   // (a backreference stays exact)
                seq->kids.push_back(std::move(vm));
            } else lit += pat_[pos_++];
        }
        if (peek() == q) pos_++;
        // An EXPLICIT empty literal `''` is a real zero-width atom, not "nothing
        // parsed". Returning an empty Seq made it indistinguishable from a
        // cosmetic empty branch, and parseAlt drops those — so `[ '' || 'zz' ]`
        // lost its first alternative and never matched the empty string. URI
        // spells its Scheme subset `/^ [ '' || <…::scheme> ] $/`.
        if (seq->kids.empty() && lit.empty()) {
            auto n = std::make_unique<Node>(); n->k = K::Lit;
            n->icase = curIcase_; n->imark = curImark_; n->lit = "";
            return n;
        }
        if (seq->kids.empty() && lit.size() == 1) { auto n = std::make_unique<Node>(); n->k = K::Lit; n->icase = curIcase_; n->imark = curImark_; n->lit = lit; return n; }
        flush();
        if (seq->kids.size() == 1) return std::move(seq->kids[0]);
        return seq;
    }
    if (c == '.') { pos_++; auto n = std::make_unique<Node>(); n->k = K::Any; return n; }
    if (c == '^') { pos_++; auto n = std::make_unique<Node>(); n->k = K::AnchorStart; if (peek() == '^') { pos_++; n->multiline = true; } return n; }
    if (c == '$') {
        // Numbered capture alias `$N=(...)`: the group captures into position N,
        // and auto-numbering continues from N+1 (`(.)(.)$7=(.)(.)` → $0 $1 $7 $8).
        {
            int j = 1; std::string num;
            while (ascii::isdigit((unsigned char)peek(j))) { num += peek(j); j++; }
            // `$N=.` / `$N=<foo>` alias a bare (quantified) atom the same way
            const bool paren = peek(j + 1) == '(';
            if (!num.empty() && num.size() < 9 && peek(j) == '=' && peek(j + 1) != '=' && peek(j + 1) != '\0') {
                int idx = std::atoi(num.c_str());
                for (int t = 0; t < j + (paren ? 2 : 1); t++) pos_++; // consume `$N=(` / `$N=`
                bool savedI = curIcase_, savedS = sigspace_, savedM = curImark_;
                // `$N=( … )` says which number it takes; it is a capture like any
                // other otherwise, so it opens a scope and its slot goes to
                // position N of the enclosing one.
                int savedLocal = scopeLocal_;
                std::vector<int> savedScope;
                savedScope.swap(scopeCaps_);
                scopeLocal_ = 0;
                auto child = paren ? parseAlt() : parseQuant();
                curIcase_ = savedI; sigspace_ = savedS; curImark_ = savedM;
                if (paren && peek() == ')') pos_++;
                auto g = std::make_unique<Node>();
                g->k = K::Group; g->capIndex = idx; g->capLocal = idx;
                g->scopeCaps.swap(scopeCaps_);
                scopeCaps_.swap(savedScope);
                scopeLocal_ = savedLocal > idx + 1 ? savedLocal : idx + 1;
                while ((int)scopeCaps_.size() < idx) scopeCaps_.push_back(-1);
                if ((int)scopeCaps_.size() == idx) scopeCaps_.push_back(idx);
                else scopeCaps_[idx] = idx;
                g->kids.push_back(std::move(child));
                g->nestNames = !g->scopeCaps.empty() || subtreeCaptures(g->kids[0].get()) || subtreeMakes(g->kids[0].get());
                if (g->nestNames) g->scopeKey = "\x01" + std::to_string(idx);
                if (idx + 1 > ncaps_) ncaps_ = idx + 1; // auto-numbering resumes after N
                return g;
            }
        }
        // end anchor only when not an interpolation/backref. A following '$'
        // means the `$$` end-of-line anchor (its own second char isn't a var).
        char nx = peek(1);
        // `>` closes an assertion, so `<?before $>` is the END ANCHOR inside a
        // lookahead — not a variable named `$>`. `}` closes an embedded block the
        // same way.
        if (nx == '\0' || nx == ')' || nx == ']' || nx == '|' || nx == '$' || nx == '>' ||
            nx == '}' || ascii::isspace((unsigned char)nx)) {
            pos_++;
            auto n = std::make_unique<Node>(); n->k = K::AnchorEnd;
            // `$$` = end of any LINE. Raku's `$` is the ABSOLUTE end of the
            // string — unlike Perl 5's, it does not also match before a final
            // newline (`"abc\ndef\n" ~~ /def$/` is False).
            if (peek() == '$') { pos_++; n->multiline = true; }
            else n->absEnd = true;
            return n;
        }
        // `$( … )` — an arbitrary expression, matched as its Str. The identifier
        // scan below takes letters only, so `$(` left the atom as a bare "$" and
        // the parenthesis went on to parse as a GROUP: the pattern silently
        // matched something else rather than failing, which is the worst way for
        // this to go wrong. `$( … )` is valid Raku on its own, so the whole text
        // is handed to the same hook that evaluates `$var`.
        if (nx == '(') {
            std::string expr = "$";
            pos_++;                                   // the '$'
            int depth = 0;
            while (!eof()) {
                char p = pat_[pos_++];
                expr += p;
                if (p == '(') depth++;
                else if (p == ')' && --depth == 0) break;
            }
            auto vm = std::make_unique<Node>(); vm->k = K::VarMatch; vm->lit = expr;
            vm->icase = curIcase_; vm->imark = curImark_;
            return vm;
        }
        // $var — match the variable's current Str value literally at match time
        pos_++;
        std::string var = "$";
        // `$*name` — a DYNAMIC variable, never the end anchor quantified
        // (Template::Mustache's `/$*LEFT '>' … $*RIGHT/`; a grammar's `:my $*Q`)
        // …and `$.name`, the attribute's accessor
        if (!p5_ && (peek() == '*' || peek() == '.') && uniIdentCharAt(pat_, pos_ + 1, true)) var += pat_[pos_++];
        const size_t nameAt = var.size();
        while (!eof()) {
            char p = peek();
            if (ascii::isalnum((unsigned char)p) || p == '_') { var += p; pos_++; }
            else if (p == '-' && (ascii::isalnum((unsigned char)peek(1)) || peek(1) == '_' ||
                                  ((unsigned char)peek(1) >= 0x80 && uniIdentCharAt(pat_, pos_ + 1, true)))) { var += p; pos_++; }   // (`$é-ü`)
            // `$M::s` — a package's variable is one name (not `$M`, `::`, `s`)
            else if (p == ':' && peek(1) == ':' && var.size() > nameAt && !ascii::isdigit((unsigned char)var[nameAt]) &&
                     uniIdentCharAt(pat_, pos_ + 2, true)) { var += "::"; pos_ += 2; }
            // a name beyond ASCII (`$é`, `$𝐯x`), which a digit cannot start
            // (`$١` is a capture, below) and a capture number does not run into
            // (`(a)$0é` is `$0`, then the letter)
            else if (size_t L = (unsigned char)p >= 0x80 && !ascii::isdigit((unsigned char)var[nameAt])
                                    ? uniIdentCharAt(pat_, pos_, var.size() == nameAt) : 0) {
                var.append(pat_, pos_, L); pos_ += L;
            }
            else break;
        }
        // `$٠` — a capture number in any script's decimal digits is that number
        while (var.find_first_not_of("$0123456789") == std::string::npos && (unsigned char)peek() >= 0xC0) {
            unsigned char b0 = (unsigned char)peek();
            size_t L = b0 >= 0xF0 ? 4 : b0 >= 0xE0 ? 3 : 2;
            if (pos_ + L > pat_.size()) break;
            uint32_t cp = b0 & (0xFF >> (L + 1));
            for (size_t k = 1; k < L; k++) cp = (cp << 6) | ((unsigned char)pat_[pos_ + k] & 0x3F);
            int dv = uniDigitValue(cp);
            if (dv < 0) break;
            var += (char)('0' + dv); pos_ += L;
        }
        auto vm = std::make_unique<Node>(); vm->k = K::VarMatch;
        // `$0` is a backreference to THIS SCOPE's first capture, the same `$0`
        // the finished match answers there: inside `( (\w) $0 )` it is the
        // `(\w)` beside it, not the pattern's own first capture. Resolve it to
        // that capture's flat slot now — a forward reference (nothing captured
        // under that number yet) keeps the number and simply does not match.
        size_t d = 1;
        while (d < var.size() && ascii::isdigit((unsigned char)var[d])) d++;
        if (!p5_ && d > 1 && d == var.size()) {
            size_t local = (size_t)std::stoul(var.substr(1));
            if (local < scopeCaps_.size() && scopeCaps_[local] >= 0)
                var = "$" + std::to_string(scopeCaps_[local]);
        }
        // `:i $x` / `:m $x` match the value as they match a literal; a
        // backreference stays exact under them, as in Rakudo (`m:i/(a) $0/`
        // does not match "aA")
        else if (d == 1) { vm->icase = curIcase_; vm->imark = curImark_; }
        vm->lit = var; return vm;
    }
    if (c == '\\') {
        pos_++;
        char e = peek(); pos_++;
        auto n = std::make_unique<Node>();
        if (e == 'd' || e == 'w' || e == 's') { n->k = K::Class; n->icase = curIcase_; n->classFlags = std::string(1, e); return n; }
        if (e == 'D' || e == 'W' || e == 'S') { n->k = K::Class; n->icase = curIcase_; n->classFlags = std::string(1, (char)ascii::tolower(e)); n->negate = true; return n; }
        // \N — any char except a logical newline (\n, \r). \h/\v — horizontal/vertical
        // whitespace (and \H/\V their negations).
        if (e == 'N') { n->k = K::Class; n->icase = curIcase_; n->negate = true; n->classFlags = "n"; return n; } // the complement of \n — the LOGICAL newline (this arm was LF/CR only and shadowed the flag form)
        if (e == 'h' || e == 'H') { // horizontal whitespace is \t, space and Unicode Zs — NBSP and U+3000 included (they were \H)
            n->k = K::Class; n->icase = curIcase_; n->negate = (e=='H'); n->ranges.push_back({' ',' '}); n->ranges.push_back({'\t','\t'});
            n->cpRanges.push_back({0xA0, 0xA0}); n->cpRanges.push_back({0x1680, 0x1680}); n->cpRanges.push_back({0x2000, 0x200A});
            n->cpRanges.push_back({0x202F, 0x202F}); n->cpRanges.push_back({0x205F, 0x205F}); n->cpRanges.push_back({0x3000, 0x3000});
            return n;
        }
        // \T \R \F \E — one char that is NOT a tab / return / formfeed / escape char
        if (e == 'T' || e == 'R' || e == 'F' || e == 'E') {
            char lc = e == 'T' ? '\t' : e == 'R' ? '\r' : e == 'F' ? '\f' : '\x1b';
            n->k = K::Class; n->icase = curIcase_; n->negate = true;
            n->ranges.push_back({(unsigned char)lc, (unsigned char)lc}); return n;
        }
        // retired Perl 5 metachars die at compile time (Rakudo: X::Obsolete)
        if (e == 'A' || e == 'Z' || e == 'z' || e == 'G' || e == 'p' || e == 'P' ||
            e == 'L' || e == 'U' || e == 'Q' || (e >= '1' && e <= '9'))
            throw ObsoleteEscape{std::string("\\") + e};
        if (e == 'v' || e == 'V') { // vertical whitespace includes NEL, LS and PS
            n->k = K::Class; n->icase = curIcase_; n->negate = (e=='V'); n->ranges.push_back({'\n','\n'}); n->ranges.push_back({'\r','\r'}); n->ranges.push_back({'\f','\f'}); n->ranges.push_back({'\v','\v'});
            n->cpRanges.push_back({0x85, 0x85}); n->cpRanges.push_back({0x2028, 0x2029});
            n->crlfIn = 1;   // a STANDALONE \v takes the CR LF grapheme (inside <[…]> it does not)
            return n;
        }
        // \X[HH] / \O[OO] / \C[NAME] — match ONE codepoint that is NOT the given one(s).
        if ((e == 'X' || e == 'O' || e == 'C') && (peek() == '[' || (e != 'C' && ascii::isalnum((unsigned char)peek())))) {
            char le = (char)ascii::tolower((unsigned char)e);
            auto cpOf = [&](std::string t) -> int32_t {
                size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
                if (a == std::string::npos) return -1; t = t.substr(a, b - a + 1);
                if (le == 'x') return (int32_t)std::strtol(t.c_str(), nullptr, 16);
                if (le == 'o') return (int32_t)std::strtol(t.c_str(), nullptr, 8);
                return namedCp(t);
            };
            n->k = K::Class; n->icase = curIcase_; n->negate = true;
            auto addCp = [&](const std::string& t) { int32_t cp = cpOf(t); if (cp >= 0) n->cpRanges.push_back({(uint32_t)cp, (uint32_t)cp}); };
            if (peek() == '[') {
                pos_++; std::string body; while (!eof() && peek() != ']') body += pat_[pos_++]; if (peek() == ']') pos_++;
                for (size_t s = 0; s <= body.size(); ) { size_t cm = body.find(',', s); addCp(body.substr(s, cm == std::string::npos ? std::string::npos : cm - s)); if (cm == std::string::npos) break; s = cm + 1; }
            } else { std::string d; while (!eof() && ascii::isalnum((unsigned char)peek())) d += pat_[pos_++]; addCp(d); }
            return n;
        }
        if ((e == 'x' || e == 'o' || e == 'c') && (peek() == '[' || (e != 'c' && ascii::isalnum((unsigned char)peek()))
                                                                 || (e == 'c' && ascii::isdigit((unsigned char)peek())))) {
            // \xHH / \x[HH] / \o[OO] / \c[NAME] / \c[A, B] / \cDDD (decimal) — codepoint literal(s)
            auto encode = [](uint32_t cp) -> std::string { // minimal UTF-8 encoder
                std::string o;
                if (cp < 0x80) o += (char)cp;
                else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
                else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
                return o;
            };
            auto cpOf = [&](std::string t) -> int32_t {
                size_t a = t.find_first_not_of(" \t"), b = t.find_last_not_of(" \t");
                if (a == std::string::npos) return -1; t = t.substr(a, b - a + 1);
                if (e == 'x') return (int32_t)std::strtol(t.c_str(), nullptr, 16);
                if (e == 'o') return (int32_t)std::strtol(t.c_str(), nullptr, 8);
                return namedCp(t);
            };
            // `\c[A, COMBINING B]` is ONE literal — the codepoints may well make a
            // single grapheme, which a match cannot stop in the middle of
            auto seq = std::make_unique<Node>(); seq->k = K::Seq;
            auto addCp = [&](const std::string& t) {
                int32_t cp = cpOf(t);
                if (cp < 0) return;
                if (seq->kids.empty()) {
                    auto lit = std::make_unique<Node>(); lit->k = K::Lit; lit->icase = curIcase_; lit->imark = curImark_;
                    seq->kids.push_back(std::move(lit));
                }
                seq->kids[0]->lit += encode((uint32_t)cp);
            };
            if (peek() == '[') {
                pos_++; std::string body; while (!eof() && peek() != ']') body += pat_[pos_++]; if (peek() == ']') pos_++;
                for (size_t s = 0; s <= body.size(); ) { size_t cm = body.find(',', s); addCp(body.substr(s, cm == std::string::npos ? std::string::npos : cm - s)); if (cm == std::string::npos) break; s = cm + 1; }
            } else if (e == 'c') { std::string d; while (!eof() && ascii::isdigit((unsigned char)peek())) d += pat_[pos_++]; addCp(d); } // \c65 — decimal only
            else { std::string d; while (!eof() && ascii::isalnum((unsigned char)peek())) d += pat_[pos_++]; addCp(d); }
            if (seq->kids.empty()) { seq->k = K::Nop; return seq; }
            if (seq->kids.size() == 1) return std::move(seq->kids[0]);
            return seq;
        }
        n->k = K::Lit; n->icase = curIcase_; n->imark = curImark_;
        switch (e) {
            case 'n': n->k = K::Class; n->classFlags = "n"; break;   // the logical newline (see mkClass 'n')
            case 'N': n->k = K::Class; n->classFlags = "n"; n->negate = true; break;
            case 't': n->lit = "\t"; break;
            case 'r':
                n->lit = "\r";
                // `\r\n` — the two METACHARS fuse into the CR LF grapheme; a
                // quantified `\n+` is an atom of its own and does not
                if (peek() == '\\' && pos_ + 1 < pat_.size() && pat_[pos_ + 1] == 'n' &&
                    !(pos_ + 2 < pat_.size() && std::strchr("*+?", pat_[pos_ + 2]) && pat_[pos_ + 2] != '\0')) {
                    pos_ += 2;
                    n->lit = "\r\n";
                }
                break;
            case 'e': n->lit = "\x1b"; break;
            case 'f': n->lit = "\f"; break;
            case '0': n->lit = std::string(1, '\0'); break;
            default:
                // Rakudo: a compile error ("Unrecognized backslash sequence") — this
                // arm matched the LETTER, so `/\y/` matched "y" and `/\b/` "b"
                if (ascii::isalnum((unsigned char)e)) throw BadEscape{std::string("\\") + e};
                n->lit = std::string(1, e);
                // (a character beyond ASCII is escaped whole: `\€`, `\…`)
                if ((unsigned char)e >= 0xC0) while (pos_ < pat_.size() && ((unsigned char)pat_[pos_] & 0xC0) == 0x80) n->lit += pat_[pos_++];
                break;
        }
        return n;
    }
    // plain literal char — the whole GRAPHEME: an atom is a character, so a
    // quantifier after `ö` repeats the ö, not the last byte of its encoding
    // (`"fööx" ~~ /fö+/` matched "fö", and `:m ö+` could not match "oo")
    auto n = std::make_unique<Node>();
    n->k = K::Lit; n->icase = curIcase_; n->imark = curImark_;
    size_t e = (unsigned char)c >= 0xC0 ? uniClusterEndUtf8(pat_, pos_, pat_.size()) : pos_ + 1;
    if (e <= pos_) e = pos_ + 1;
    n->lit = pat_.substr(pos_, e - pos_);
    pos_ = e;
    noteUnquoted(n->lit);
    return n;
}

// The atom just read is a character matched as itself. A word character may
// be (a letter, a mark, a digit, `_`, in any script); anything else is no regex
// syntax and Rakudo wants it quoted: `/a,b/`, `/a-b/`, a `€`. The FIRST one is
// kept, with whether more of the pattern follows, for the parser to refuse
// when it compiles the source (Parser::checkRegexSymbols): every regex is read
// here, a `/…/`, a token, `s///`, the inside of `<?before …>`, so this is the
// one place that knows. A regex built at run time is matched as it was.
void Regex::noteUnquoted(const std::string& ch) {
    if (!unquoted_.empty() || ch.empty()) return;
    const unsigned char c = (unsigned char)ch[0];
    if (c < 0x80) {
        if (ascii::isalnum(c) || c == '_' || c == ' ' || c == '\t' || c == '\n' || c == '\r') return;
        // A character that IS regex syntax and stands here for another reason
        // (a quantifier with nothing to quantify, a stray closer) has an error
        // of its own. What is left is `,` `-` `=` `;` `!` `/` a backtick, and a
        // `@` that starts no variable.
        if (std::strchr("\\.^$|&()[]{}<>*+?:#'\"~%", c)) return;
        if (c == '@' && pos_ < pat_.size() && (ascii::isalpha((unsigned char)pat_[pos_]) || (unsigned char)pat_[pos_] >= 0x80 ||
                                               std::strchr("_($<*.!@", pat_[pos_]))) return;
    } else {
        uint32_t cp = c >= 0xF0 ? (c & 0x07) : c >= 0xE0 ? (c & 0x0F) : (c & 0x1F);
        const size_t n = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        for (size_t k = 1; k < n && k < ch.size(); k++) cp = (cp << 6) | ((unsigned char)ch[k] & 0x3F);
        const bool space = cp == 0x85 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) ||
                           cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000;
        if (space || uniIdContinue(cp)) return;
    }
    unquoted_ = ch;
    size_t k = pos_;
    while (k < pat_.size() && std::strchr(" \t\n\r", pat_[k])) k++;
    unquotedFollowed_ = k < pat_.size();
}

// member: parse "<[ ... ]>" inner content (after the '[') into ranges/flags
std::string mapCase(const std::string& s, int kind, int tcMode);   // Builtins.cpp

void Regex::parseClassBodyMember(Node* node) {
    // The ENUMERATED members of this bracket, in order, each with where it
    // would go on its own (0 = the byteset `ranges`, 1 = `cpRanges`). Adjacent
    // ones that form ONE grapheme are one member (NFG: `<[ a \x[308] ]>` holds
    // "ä", not an a and a combining mark; `<[\x0D\x0A]>` holds "\r\n"), which
    // only the whole sequence can tell — so they are collected and flushed at
    // the `]`. Ranges and flag escapes go straight in and do not interrupt it.
    std::vector<std::pair<uint32_t, uint8_t>> ent;
    while (!eof() && peek() != ']') {
        if (ascii::isspace((unsigned char)peek())) { pos_++; continue; }
        if (peek() == '\\') {
            pos_++; char e = peek(); pos_++;
            // \d \w \s — and their NEGATED uppercase spellings, which are a
            // positive member meaning "anything this class does not match".
            // `<[\S]>` matched the literal letter S, so Net::HTTP::URL's
            // `token path { <+[\S] -[?#]>* }` matched nothing and the module
            // would not load. classFlags has carried "uppercase = negated" in
            // its declaration all along and LtmNfa already reads it that way;
            // only the two matchers below had never been taught.
            if (e == 'd' || e == 'w' || e == 's' ||
                e == 'D' || e == 'W' || e == 'S') node->classFlags += e;
            else if (e == 'N') node->classFlags += 'N';   // \N — not a logical newline
            // `\n` is the LOGICAL newline inside a class exactly as it is outside
            // one — LF, VT, FF, CR, NEL, LS, PS (the 'n' flag, charClassCp). As
            // plain LF it left CR out, and PDF::Grammar's whitespace token
            // `<[ \x20 \x0A \x0 \t \f \n ]>` stopped at every carriage return.
            else if (e == 'n') node->classFlags += 'n';
            else if (e == 't') ent.push_back({'\t', 0});
            else if (e == 'r') ent.push_back({'\r', 0});
            // the other single-letter escapes (they used to fall to the "escaped
            // punctuation" arm and match the LETTER: `<-[\h\v]>` admitted a space)
            else if (e == 'h') { // horizontal whitespace: \t, space, and Unicode Zs
                node->ranges.push_back({' ', ' '}); node->ranges.push_back({'\t', '\t'});
                node->cpRanges.push_back({0xA0, 0xA0}); node->cpRanges.push_back({0x1680, 0x1680});
                node->cpRanges.push_back({0x2000, 0x200A}); node->cpRanges.push_back({0x202F, 0x202F});
                node->cpRanges.push_back({0x205F, 0x205F}); node->cpRanges.push_back({0x3000, 0x3000});
            }
            // vertical whitespace (LF CR FF VT NEL LS PS) and its negation — FLAGS,
            // so the CR LF grapheme is judged as Rakudo does (crlfInClass)
            else if (e == 'v' || e == 'V') node->classFlags += e;
            else if (e == 'H') node->classFlags += 'B';   // not horizontal whitespace: \h is :Zs ∪ tab
            else if (e == 'e') ent.push_back({0x1B, 0});
            else if (e == 'f') ent.push_back({'\f', 0});
            else if (e == 'a') ent.push_back({0x07, 0});
            else if (e == 'b') ent.push_back({0x08, 0});
            else if (e == 'B') { // anything but backspace
                node->ranges.push_back({0x00, 0x07}); node->ranges.push_back({0x09, 0x7F});
                node->cpRanges.push_back({0x80, 0x10FFFF});
            }
            else if (e == '0') ent.push_back({0, 0});
            else if (e == 'x' || e == 'X' || e == 'o' || e == 'O' || e == 'c' || e == 'C') {
                // codepoint escapes in a class: \x[HH]/\xHH, \o[OO], \c[NAME,…]; uppercase
                // (\X/\O/\C) negate the whole class. Codepoints go to cpRanges (any size).
                bool neg = (e == 'X' || e == 'O' || e == 'C');
                char le = (char)ascii::tolower((unsigned char)e);
                std::vector<std::string> toks;
                if (peek() == '[') {
                    pos_++; std::string body; while (!eof() && peek() != ']') body += pat_[pos_++]; if (peek() == ']') pos_++;
                    for (size_t s = 0; s <= body.size(); ) { size_t cm = body.find(',', s); toks.push_back(body.substr(s, cm == std::string::npos ? std::string::npos : cm - s)); if (cm == std::string::npos) break; s = cm + 1; }
                } else if (le != 'c') {
                    std::string d; while (!eof() && ascii::isalnum((unsigned char)peek())) d += pat_[pos_++]; toks.push_back(d);
                } else if (ascii::isdigit((unsigned char)peek())) { // \c32 — bare decimal codepoint
                    std::string d; while (!eof() && ascii::isdigit((unsigned char)peek())) d += pat_[pos_++]; toks.push_back(d);
                }
                // an escaped RANGE endpoint: `\x21..\xFF` (Cro::HTTP header
                // field-content) / `\c32..\c126` (JSON::Tiny) / `\x21..z` —
                // consume `..` and the second endpoint
                int32_t loCp = -1; // single token: candidate low endpoint of a range
                if (toks.size() == 1 && !toks[0].empty()) {
                    size_t la = toks[0].find_first_not_of(" \t"), lb = toks[0].find_last_not_of(" \t");
                    std::string lt = la == std::string::npos ? "" : toks[0].substr(la, lb - la + 1);
                    if (le != 'c') loCp = (int32_t)std::strtol(lt.c_str(), nullptr, le == 'x' ? 16 : 8);
                    else if (!lt.empty() && ascii::isdigit((unsigned char)lt[0])) loCp = (int32_t)std::strtol(lt.c_str(), nullptr, 10);
                    else if (!lt.empty()) loCp = namedCp(lt); // `\c[LATIN…A]..\c[LATIN…Z]` — named endpoints range too
                }
                if (loCp >= 0) { // …the same for an escaped endpoint (`\x41 .. \x5A`)
                    size_t afterEsc = pos_;
                    while (ascii::isspace((unsigned char)peek())) pos_++;
                    if (!(peek() == '.' && peek(1) == '.')) pos_ = afterEsc;
                }
                if (loCp >= 0 && peek() == '.' && peek(1) == '.') {
                    uint32_t lo = (uint32_t)loCp;
                    pos_ += 2;
                    while (ascii::isspace((unsigned char)peek())) pos_++;
                    int32_t hi = -1;
                    if (peek() == '\\') {
                        pos_++; char e2 = (char)ascii::tolower((unsigned char)peek()); pos_++;
                        if (e2 == 'x' || e2 == 'o' || e2 == 'c') {
                            std::string d;
                            if (peek() == '[') { pos_++; while (!eof() && peek() != ']') d += pat_[pos_++]; if (peek() == ']') pos_++; }
                            else while (!eof() && (e2 == 'c' ? ascii::isdigit((unsigned char)peek()) : ascii::isalnum((unsigned char)peek()))) d += pat_[pos_++];
                            hi = e2 == 'c' ? namedCp(d) : (int32_t)std::strtol(d.c_str(), nullptr, e2 == 'x' ? 16 : 8);
                        }
                    } else if (!eof()) hi = (int32_t)(unsigned char)pat_[pos_++];
                    if (hi >= 0) {
                        if (lo < 0x80 && hi < 0x80) node->ranges.push_back({(unsigned char)lo, (unsigned char)hi});
                        else node->cpRanges.push_back({lo, (uint32_t)hi});
                        if (neg) node->negate = !node->negate;
                        continue;
                    }
                }
                // Collect the escape's codepoints, then split into GRAPHEMES: a single
                // `\c[A, COMBINING…]` names one multi-codepoint grapheme (one class member),
                // whereas `\c[FF, LF]` names two separate graphemes (two members).
                std::vector<uint32_t> cps;
                for (auto& tk : toks) {
                    size_t a = tk.find_first_not_of(" \t"), b = tk.find_last_not_of(" \t");
                    if (a == std::string::npos) continue;
                    std::string t = tk.substr(a, b - a + 1);
                    int32_t cp = le == 'x' ? (int32_t)std::strtol(t.c_str(), nullptr, 16)
                               : le == 'o' ? (int32_t)std::strtol(t.c_str(), nullptr, 8) : namedCp(t);
                    if (cp >= 0) cps.push_back((uint32_t)cp);
                }
                // (a `\c[A, COMBINING…]` naming one multi-codepoint grapheme is
                // one member, `\c[FF, LF]` two: the flush below decides, over
                // the whole bracket)
                for (uint32_t cp : cps) ent.push_back({cp, 1});
                if (neg) node->negate = !node->negate;
            }
            else {
                // A simple escaped punctuation char — `\]`, `\)`, `\~`, `\!` — is
                // a literal, and may START A RANGE: `<[ \]..\~ ]>` is `]`..`~`, as
                // in CSS::Grammar's stringchar-regular class. Without this the `..`
                // fell through as two literal dots and the range collapsed to the
                // two endpoints plus a stray `.` (so "hi" matched nothing).
                uint32_t lo = (unsigned char)e;
                size_t afterLo = pos_;
                while (ascii::isspace((unsigned char)peek())) pos_++;
                if (!(peek() == '.' && peek(1) == '.')) pos_ = afterLo;
                if (peek() == '.' && peek(1) == '.') {
                    pos_ += 2;
                    while (ascii::isspace((unsigned char)peek())) pos_++;
                    uint32_t hi;
                    if (peek() == '\\') { // a second escaped endpoint (`\]..\~`)
                        pos_++; hi = (unsigned char)pat_[pos_++];
                    } else { // a plain (possibly multibyte) endpoint
                        unsigned char c0 = (unsigned char)pat_[pos_++];
                        if (c0 < 0x80) hi = c0;
                        else {
                            int clen = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
                            hi = (uint32_t)(c0 & (0xFF >> (clen + 1)));
                            for (int i = 1; i < clen && !eof(); i++) hi = (hi << 6) | ((unsigned char)pat_[pos_++] & 0x3F);
                        }
                    }
                    if (lo < 0x80 && hi < 0x80) node->ranges.push_back({(unsigned char)lo, (unsigned char)hi});
                    else node->cpRanges.push_back({lo, hi});
                }
                else ent.push_back({(unsigned char)e, 0}); // \: \# \- etc → literal
            }
            continue;
        }
        // A literal member may be a multibyte UTF-8 codepoint (e.g. <[é]>);
        // read the whole codepoint so it isn't stored as two stray lead/cont bytes.
        auto readCp = [&]() -> uint32_t {
            unsigned char c0 = (unsigned char)pat_[pos_++];
            if (c0 < 0x80) return c0;
            int clen = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
            uint32_t cp = (uint32_t)(c0 & (0xFF >> (clen + 1)));
            for (int i = 1; i < clen && !eof(); i++) cp = (cp << 6) | ((unsigned char)pat_[pos_++] & 0x3F);
            return cp;
        };
        uint32_t lo = readCp();
        // Whitespace inside a character class is insignificant, RANGES included:
        // `<[ a .. z ]>` is `<[a..z]>`. Looking for the `..` without skipping it
        // made the spaced-out spelling three literal members (a, ., z).
        size_t afterLo = pos_;
        while (ascii::isspace((unsigned char)peek())) pos_++;
        if (!(peek() == '.' && peek(1) == '.')) pos_ = afterLo;
        if (peek() == '.' && peek(1) == '.') {
            pos_ += 2;
            while (ascii::isspace((unsigned char)peek())) pos_++;
            uint32_t hi = readCp();
            if (lo < 0x80 && hi < 0x80) node->ranges.push_back({(unsigned char)lo, (unsigned char)hi});
            else node->cpRanges.push_back({lo, hi}); // any endpoint ≥ 0x80 → codepoint range
        } else if (lo < 0x80) {
            ent.push_back({lo, 0});
        } else {
            ent.push_back({lo, 1}); // non-ASCII literal → codepoint, not raw bytes
        }
    }
    // --- flush the enumerated members, assembled into graphemes
    auto enc1 = [](uint32_t cp) -> std::string {
        std::string o;
        if (cp < 0x80) o += (char)cp;
        else if (cp < 0x800) { o += (char)(0xC0 | (cp >> 6)); o += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += (char)(0xE0 | (cp >> 12)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        else { o += (char)(0xF0 | (cp >> 18)); o += (char)(0x80 | ((cp >> 12) & 0x3F)); o += (char)(0x80 | ((cp >> 6) & 0x3F)); o += (char)(0x80 | (cp & 0x3F)); }
        return o;
    };
    auto pushOne = [&](uint32_t cp, uint8_t dest) {
        if (dest == 0 && cp < 0x80) node->ranges.push_back({(unsigned char)cp, (unsigned char)cp});
        else node->cpRanges.push_back({cp, cp});
    };
    // what :i must fold: every member, as UTF-8 (the byteset folds ASCII by
    // itself, but a class that also holds a codepoint member is matched by the
    // codepoint arm, which does not: `:i <[ M é ]>` must take "m")
    std::vector<std::string> fold;
    bool assembles = false;   // nothing below U+0300 and no CR can join another
    for (auto& e : ent) if (e.first == 0x0D || e.first >= 0x300) { assembles = true; break; }
    if (!assembles) {
        for (auto& e : ent) {
            pushOne(e.first, e.second);
            if (node->icase) fold.push_back(enc1(e.first));
        }
    }
    else {
        std::vector<uint32_t> cps;
        for (auto& e : ent) cps.push_back(e.first);
        auto starts = uniGraphemeStarts(cps);
        for (size_t gi = 0; gi < starts.size(); gi++) {
            const size_t gb = starts[gi], ge = gi + 1 < starts.size() ? starts[gi + 1] : cps.size();
            if (ge - gb == 1) {
                pushOne(cps[gb], ent[gb].second);
                if (node->icase) fold.push_back(enc1(cps[gb]));
                continue;
            }
            // a multi-codepoint grapheme: one member, in the NFC every subject
            // string is in ("a\x[308]" is "ä", U+E4)
            std::vector<uint32_t> g(cps.begin() + (long)gb, cps.begin() + (long)ge);
            std::vector<uint32_t> nfc = uniNormalize(g, 1);
            std::string mem;
            for (uint32_t c : nfc) mem += enc1(c);
            if (nfc.size() == 1) node->cpRanges.push_back({nfc[0], nfc[0]});
            else node->clusterMembers.push_back(mem);
            if (node->icase) fold.push_back(mem);
        }
    }
    // :i over enumerated members: each one's single-grapheme case forms (fold,
    // upper, lower, title) are members too — `:i <[ \x[4D] ]>` takes "m",
    // `:i <[ ǆ ]>` takes "ǅ", `:i:m <[ \x[C0] ]>` reaches à. A form of several
    // graphemes (ß → SS) is not one member and stays out.
    if (node->icase && !fold.empty()) {
        std::set<std::string> have(fold.begin(), fold.end());
        for (const std::string& m : fold) {
            if (m.size() == 1) {   // ASCII: the other case, no allocation-heavy mapping
                const unsigned char c = (unsigned char)m[0];
                const unsigned char o = ascii::isupper(c) ? (unsigned char)ascii::tolower(c)
                                      : ascii::islower(c) ? (unsigned char)ascii::toupper(c) : c;
                if (o != c && have.insert(std::string(1, (char)o)).second) pushOne(o, 0);
                continue;
            }
            static const int kinds[4][2] = {{3, 0}, {1, 0}, {0, 0}, {0, 1}};
            for (auto& kd : kinds) {
                std::string r = mapCase(m, kd[0], kd[1]);
                if (r.empty() || have.count(r)) continue;
                if ((size_t)uniClusterEndUtf8(r, 0, r.size()) != r.size()) continue;   // one grapheme only
                have.insert(r);
                std::vector<uint32_t> rc;
                for (size_t i = 0; i < r.size(); ) {
                    unsigned char c0 = (unsigned char)r[i];
                    int clen = c0 < 0x80 ? 1 : (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
                    uint32_t cp = c0 < 0x80 ? c0 : (uint32_t)(c0 & (0xFF >> (clen + 1)));
                    for (int k = 1; k < clen && i + (size_t)k < r.size(); k++) cp = (cp << 6) | ((unsigned char)r[i + (size_t)k] & 0x3F);
                    rc.push_back(cp);
                    i += (size_t)clen;
                }
                if (rc.size() == 1) pushOne(rc[0], rc[0] < 0x80 ? 0 : 1);
                else node->clusterMembers.push_back(r);
            }
        }
    }
    if (peek() == ']') pos_++;
}

// POSIX-ish built-in regex rules (<alpha>, <digit>, <ident>, <ws>, …) as char
// matchers. Returns the new position after matching, -1 if it IS a built-in but
// doesn't match here, or -2 if `nm` is not a built-in rule at all.
static long builtinRuleMatch(const std::string& nm, const std::string& s, long pos, long len) {
    if (nm == "ws") { // <!ww> \s* — zero-width only OFF a word-word boundary
        long p = pos;
        while (p < len && ascii::isspace((unsigned char)s[p])) p++;
        auto wordAt = [&](long i) { return i >= 0 && i < len && (ascii::isalnum((unsigned char)s[i]) || s[i] == '_'); };
        if (p == pos && wordAt(pos - 1) && wordAt(pos)) return -1; // between two word chars: needs real space
        return p;
    }
    // One codepoint of `s` at `p`, and where it ends. ASCII stays one byte.
    auto cpAt = [&](long p, long* end) -> uint32_t {
        unsigned char c0 = (unsigned char)s[p];
        if (c0 < 0x80) {   // (an ASCII base with marks after it is one grapheme: consume it all;
                           //  so is CR LF, which `<space>` and `<cntrl>` take whole, as `\s` does)
            *end = (p + 1 < len && ((unsigned char)s[p + 1] >= 0x80 || (c0 == '\r' && s[p + 1] == '\n')))
                       ? (long)uniClusterEndUtf8(s, p, len) : p + 1;
            return c0;
        }
        if (c0 < 0xC0) { *end = p + 1; return c0; } // stray continuation byte: never a class member
        int clen = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
        uint32_t cp = (uint32_t)(c0 & (0xFF >> (clen + 1)));
        for (int i = 1; i < clen && p + i < len; i++) cp = (cp << 6) | ((unsigned char)s[p + i] & 0x3F);
        *end = (long)uniClusterEndUtf8(s, p, len); // NFG: consume the whole grapheme
        return cp;
    };
    // `<ident>`: one alpha (which includes '_') then alnum — Unicode throughout,
    // so `aö1_` is a single identifier the way Rakudo reads it.
    if (nm == "ident") {
        if (pos >= len) return -1;
        long e = pos;
        if (!charClassMatch('a', cpAt(pos, &e))) return -1;
        long p = e;
        while (p < len) {
            long e2 = p;
            uint32_t cp = cpAt(p, &e2);
            if (!(charClassMatch('a', cp) || charClassMatch('d', cp))) break;
            p = e2;
        }
        return p;
    }
    // `<same>` — between two occurrences of the same character
    if (nm == "same") {
        if (pos <= 0 || pos >= len) return -1;
        long b = pos - 1;
        while (b > 0 && ((unsigned char)s[b] & 0xC0) == 0x80) b--;
        long w = pos - b;
        return (pos + w <= len && s.compare(b, w, s, pos, w) == 0) ? pos : -1;
    }
    // The two zero-width word assertions. Without them `<wb>`/`<ww>` fell through
    // to "unknown rule" and matched the empty string EVERYWHERE, which is silently
    // wrong rather than loudly missing.
    if (nm == "wb" || nm == "ww") {
        auto word = [&](long i) { // i starts a codepoint
            if (i < 0 || i >= len) return false;
            long e = i;
            return charClassMatch('w', cpAt(i, &e));
        };
        long prev = pos - 1; // step back over continuation bytes to the lead byte
        while (prev > 0 && ((unsigned char)s[prev] & 0xC0) == 0x80) prev--;
        bool before = pos > 0 && word(prev), after = word(pos);
        if (nm == "ww") return (before && after) ? pos : -1;
        return (before != after) ? pos : -1;
    }
    std::string flags = ruleFlag(nm);
    if (flags.empty() || nm == "word" || nm == "ws") return -2;
    if (pos >= len) return -1;
    // the middle of a character is not the start of one: a UTF-8 continuation
    // byte (Å is C3 85) must not read as U+0085
    if (((unsigned char)s[pos] & 0xC0) == 0x80) return -1;
    long end = pos;
    uint32_t cp = cpAt(pos, &end);
    for (char f : flags) if (charClassMatch(f, cp)) return end; // `alnum` is alpha ∪ digit
    return -1;
}

// Built-in rule name → classMatch flag(s), for `<+alpha>` charset composition ("" = none).
static std::string ruleFlag(const std::string& nm) {
    if (nm == "alpha") return "a"; if (nm == "digit") return "d";
    if (nm == "space") return "s"; if (nm == "blank") return "b";
    if (nm == "alnum") return "ad"; if (nm == "upper") return "u";
    if (nm == "lower") return "l"; if (nm == "xdigit") return "x";
    if (nm == "word") return "w"; if (nm == "punct") return "p";
    if (nm == "cntrl") return "k"; if (nm == "graph") return "g";
    if (nm == "print") return "r";
    return "";
}

// Word char for the `<<`/`>>` boundary anchors — matches \w (ASCII alnum + _),
// plus any multibyte lead/continuation byte so boundaries land around Unicode words.
static bool isWordChar(const std::string& s, long i) {
    if (i < 0 || i >= (long)s.size()) return false;
    unsigned char c = (unsigned char)s[i];
    return ascii::isalnum(c) || c == '_' || c >= 0x80;
}

// Unicode whitespace codepoints beyond ASCII (for \s / \S on multibyte input).
static bool isUnicodeSpace(uint32_t cp) {
    switch (cp) {
        case 0x85: case 0xA0: case 0x1680:
        case 0x2000: case 0x2001: case 0x2002: case 0x2003: case 0x2004:
        case 0x2005: case 0x2006: case 0x2007: case 0x2008: case 0x2009: case 0x200A:
        case 0x2028: case 0x2029: case 0x202F: case 0x205F: case 0x3000:
            return true;
        default: return cp <= 0x20 && (cp == 0x20 || (cp >= 0x09 && cp <= 0x0D));
    }
}

// The POSIX-NAMED character classes — `<alpha>`, `<+digit>`, `\d` — ONE definition
// over a CODEPOINT, shared by the three places that used to spell them out
// separately: the rule form (`<alpha>`), the ASCII byteset a class node compiles
// to, and the multibyte arm of a class match. They are Unicode, and they are NOT
// <ctype.h>'s: Rakudo's `<alpha>` is :L plus '_', `<punct>` is :P alone (so '+',
// '$' and '|' are OUT — they are symbols), `<graph>` is alnum ∪ punct, and
// `<print>` is everything that is not :Cc. Derived character by character from
// Rakudo; t/regression/builtin-char-class-rules.raku holds the table.
//
// They were byte tests, so any grammar reading non-ASCII text stopped at the
// first accented letter: URI's RFC-3986 grammar routes every path character
// through `<alpha>`, and `URI.new("http://test.de/ö")` threw "Could not parse".
// The flag letters are ruleFlag()'s, below.
static bool charClassCp(char flag, uint32_t cp) {
    switch (flag) {
        case 'a': return cp == '_' || uniMatchesProp(cp, "L");
        case 'd': return uniMatchesProp(cp, "Nd");
        // \w is <alnum>, which is <alpha> ∪ <digit> — :Nd only. `²` (No) and `Ⅰ`
        // (Nl) are NOT word characters, though both are :N.
        case 'w': return cp == '_' || uniMatchesProp(cp, "L") || uniMatchesProp(cp, "Nd");
        case 's': return isUnicodeSpace(cp);
        // the logical newline — and `\v` in a class, the same set (the two part
        // only on the CR LF grapheme: see crlfInClass)
        case 'n': case 'v': return cp == 0x0A || cp == 0x0B || cp == 0x0C || cp == 0x0D ||
                                   cp == 0x85 || cp == 0x2028 || cp == 0x2029;
        case 'u': return uniMatchesProp(cp, "Lu");
        case 'l': return uniMatchesProp(cp, "Ll");
        case 'p': return uniMatchesProp(cp, "P");
        case 'k': return uniMatchesProp(cp, "Cc");
        case 'b': return cp == '\t' || uniMatchesProp(cp, "Zs");
        case 'x': return cp < 0x80 && ascii::isxdigit((unsigned char)cp);
        case 'g': return charClassCp('w', cp) || uniMatchesProp(cp, "P"); // alnum ∪ punct
        case 'r': return !uniMatchesProp(cp, "Cc");
    }
    return false;
}

// Same predicate, with ASCII answered from a table built once — uniMatchesProp
// walks a name chain and a category lookup, and this runs per input position in
// a grammar's inner loop.
static const char CC_FLAGS[] = "adwsulpkbxgr";
namespace {
struct AsciiCC {
    uint16_t bits[128] = {};
    signed char slot[256];
    AsciiCC() {
        for (int i = 0; i < 256; i++) slot[i] = -1;
        for (int i = 0; CC_FLAGS[i]; i++) slot[(unsigned char)CC_FLAGS[i]] = (signed char)i;
        for (uint32_t c = 0; c < 128; c++)
            for (int i = 0; CC_FLAGS[i]; i++)
                if (charClassCp(CC_FLAGS[i], c)) bits[c] |= (uint16_t)(1u << i);
    }
};
const AsciiCC& asciiCC() { static const AsciiCC T; return T; }
} // namespace
bool charClassMatch(char flag, uint32_t cp) {
    if (cp < 128) {
        const AsciiCC& T = asciiCC();
        signed char b = T.slot[(unsigned char)flag];
        // …and a flag the ASCII table does not carry (`\n`, the logical newline)
        // is not "no member": it is simply not precomputed, so ask directly.
        // Answering false here made `<[ \x0A \n ]>` miss every carriage return —
        // the table is only a cache, never the definition.
        if (b < 0) return charClassCp(flag, cp);
        return (T.bits[cp] >> b) & 1;
    }
    return charClassCp(flag, cp);
}

bool Regex::classMatch(const Node* n, char ch) const {
    // The per-byte result (ranges + flags + icase + negate) is pure per node —
    // build a 256-bit table on first use, then every test is one bit probe.
    if (!n->bytesetReady.load(std::memory_order_acquire)) {
        // BYTES, not codepoints: 0x80–0xFF here are UTF-8 lead/continuation bytes,
        // never characters — a multibyte codepoint is decoded and tested whole in
        // the K::Class arm below, so the table must leave those bits clear or a
        // class would match half a character. The flags are resolved to one mask
        // up front — this build runs once per compiled node, but a regex literal
        // in a loop is recompiled per iteration, so it is still a hot path.
        const AsciiCC& T = asciiCC();
        uint16_t posMask = 0, negMask = 0;
        for (char f : n->classFlags)    { signed char b = T.slot[(unsigned char)f]; if (b >= 0) posMask |= (uint16_t)(1u << b); }
        for (char f : n->negClassFlags) { signed char b = T.slot[(unsigned char)f]; if (b >= 0) negMask |= (uint16_t)(1u << b); }
        auto test = [&](unsigned char c) -> bool {
            bool pos = false;
            for (auto& r : n->ranges) if (c >= r.first && c <= r.second) { pos = true; break; }
            // ASCII-range codepoint entries (\c[LF], \x0A, …) participate too
            if (!pos) for (auto& r : n->cpRanges) if (c >= r.first && c <= r.second) { pos = true; break; }
            if (!pos && c < 0x80 && (T.bits[c] & posMask)) pos = true;
            // a flag the ASCII table does not carry (`\n`, the logical newline)
            // is tested directly, byte by byte
            if (!pos) for (char f : n->classFlags) {
                if (ascii::isupper((unsigned char)f)) {      // negated member: in when the class is NOT
                    if (!charClassCp((char)ascii::tolower((unsigned char)f), c)) { pos = true; break; }
                } else if (T.slot[(unsigned char)f] < 0 && charClassCp(f, c)) { pos = true; break; }
            }
            return pos;
        };
        auto subtracted = [&](unsigned char c) -> bool {
            if (c < 0x80 && (T.bits[c] & negMask)) return true;
            for (char f : n->negClassFlags)
                if (T.slot[(unsigned char)f] < 0 && charClassCp(f, c)) return true;
            return false;
        };
        for (int i = 0; i < 8; i++) n->byteset[i] = 0;
        for (int v = 0; v < 256; v++) {
            unsigned char c = (unsigned char)v;
            bool in = test(c);
            // :i folds the LITERAL members only — a named one (`+upper`) keeps
            // its meaning: `m:i/<+upper -[A]>/` does not match a lowercase z
            if (!in && n->icase) {
                auto lit = [&](unsigned char x) {
                    for (auto& r : n->ranges) if (x >= r.first && x <= r.second) return true;
                    for (auto& r : n->cpRanges) if (x >= r.first && x <= r.second) return true;
                    return false;
                };
                in = lit((unsigned char)ascii::tolower(c)) || lit((unsigned char)ascii::toupper(c));
            }
            // The class is (base, negated if `<-…>`) MINUS every `-member`: the
            // subtraction applies to the FINAL set, not to the base. Subtracting
            // first made `<-[\"]-space>` match a space — it is not in the base, so
            // the negation let it back in.
            if (n->negate) in = !in;
            if (in && subtracted(c)) in = false;
            if (in) n->byteset[v >> 5] |= (1u << (v & 31));
        }
        // release-publish AFTER the words are written: an acquire reader that
        // sees true also sees the finished table. Two threads may build it
        // concurrently — the words are idempotent, |= of the same bits.
        n->bytesetReady.store(true, std::memory_order_release);
    }
    unsigned char c = (unsigned char)ch;
    return (n->byteset[c >> 5] >> (c & 31)) & 1;
}


// …and that one character is a LITERAL, not a class: LTM breaks a tie on the
// leading-literal length, where a literal outranks an open class.
bool Regex::rootIsSingleLiteral() const {
    return ok_ && root_ && root_->k == K::Lit && !root_->icase && !root_->imark &&
           root_->lit.size() == 1;
}

bool Regex::rootIsSingleChar() const {
    if (!ok_ || !root_) return false;
    const Node* n = root_.get();
    if (n->k == K::Class) {
        // a codepoint entry past 0xFF can match a MULTI-BYTE char — the one-byte
        // fast path can't represent that (nor can a negated class, which must
        // accept arbitrary non-members)
        for (auto& r : n->cpRanges) if (r.second > 0xFF) return false;
        if (n->negate && !n->cpRanges.empty()) return false;
        if (!n->clusterMembers.empty()) return false;   // a multi-codepoint member ("\r\n", "ä" as NFD)
        return n->uprop.empty();
    }
    if (n->k == K::Lit) return !n->icase && !n->imark && n->lit.size() == 1;
    return n->k == K::Any;
}

long Regex::trySingleChar(const std::string& s, long pos) const {
    if (pos >= (long)s.size()) return -1;
    // MULTIBYTE input: this path answers from a one-BYTE table, and a Unicode
    // class member (`<+alnum>`) or a negated class spans the whole character —
    // -2 tells the caller to run the real matcher instead. Deciding it here from
    // the byte alone matched one third of an `ö` and left the grammar mid-character.
    if ((unsigned char)s[pos] >= 0x80) return -2;
    // …and an ASCII base with combining marks after it is one grapheme (b̈):
    // the one-byte answer would split it
    if (pos + 1 < (long)s.size() && (unsigned char)s[pos + 1] >= 0x80) return -2;
    const Node* n = root_.get();
    if (n->k == K::Any) return s[pos] == '\r' ? -2 : pos + 1; // `.` matches a newline too; a CR may start a CRLF grapheme — the real arm decides
    if (n->k == K::Lit) return s[pos] == n->lit[0] ? pos + 1 : -1;
    // NFG: a CRLF is one grapheme, a class member exactly when LF is, and a
    // match takes both bytes (the K::Class arm's rule — this leaf path is what
    // a one-class token like PDF::Grammar's `ws-char` runs through as a subrule)
    if (s[pos] == '\r' && pos + 1 < (long)s.size() && s[pos + 1] == '\n')
        return classMatch(n, '\n') ? pos + 2 : -1;
    return classMatch(n, s[pos]) ? pos + 1 : -1; // Class
}

// The lexical-subrule lookup for this thread's current search (LexRegexScope),
// how deep a width computation has followed it (a token may call itself), and
// whether the last width relied on it — such a width depends on the scope the
// search ran in, so it is not cached on the lookbehind node.
static thread_local const LexRegexLookup* tlLexLookup = nullptr;
static thread_local int tlLexDepth = 0;
static thread_local bool tlWidthUsedLex = false;
LexRegexScope::LexRegexScope(const LexRegexLookup* f) : saved(tlLexLookup) { tlLexLookup = f; }
LexRegexScope::~LexRegexScope() { tlLexLookup = saved; }

Regex::RxWidth Regex::nodeWidth(const Node* n, MState& st) const {
    const long UNB = -1, CAP = 1000000000;
    // bounded sums and products; any unbounded term makes the whole unbounded
    auto add = [&](long a, long b) { return (a < 0 || b < 0 || a + b > CAP) ? UNB : a + b; };
    auto mul = [&](long a, long m) { return (a < 0 || m < 0 || (m > 0 && a > CAP / m)) ? UNB : a * m; };
    auto most = [&](long a, long b) { return (a < 0 || b < 0) ? UNB : std::max(a, b); };
    switch (n->k) {
        case K::Lit: { // each codepoint of the literal is at most one character of the input…
            long cps = 0;
            for (unsigned char c : n->lit) if ((c & 0xC0) != 0x80) cps++;
            if (n->icase) cps *= 3; // …or, under :i, up to three: full folding maps ﬃ to "ffi"
            return {(long)n->lit.size(), n->imark ? UNB : (long)n->lit.size(), cps}; // :ignoremark may consume trailing marks
        }
        case K::Any: return {1, 4, 1}; // `.` consumes a whole grapheme — up to 4 bytes per codepoint
        case K::Class:
            // anything that can match beyond ASCII decodes whole codepoints (up to
            // 4 bytes): uprop, cp ranges, cluster members, negation, and the
            // codepoint-capable flags. The width is only a lookbehind scan bound,
            // so widening is safe; understating it made `<?after \w>` fail after
            // a multibyte char (the scan probed only pos-1, a continuation byte).
            if (!n->uprop.empty() || !n->cpRanges.empty() || !n->clusterMembers.empty() ||
                n->negate || !n->negClassFlags.empty() ||
                n->classFlags.find_first_of("swadulp") != std::string::npos) return {1, 4, 1};
            return {1, 1, 1};
        case K::Seq: {
            RxWidth w{0, 0, 0};
            for (auto& kd : n->kids) {
                auto k = nodeWidth(kd.get(), st);
                w.lo += k.lo; w.hi = add(w.hi, k.hi); w.chars = add(w.chars, k.chars);
            }
            return w;
        }
        case K::Alt: {
            if (n->kids.empty()) return {0, 0, 0};
            RxWidth w{-1, 0, 0};
            for (auto& kd : n->kids) {
                auto k = nodeWidth(kd.get(), st);
                w.lo = w.lo < 0 ? k.lo : std::min(w.lo, k.lo);
                w.hi = most(w.hi, k.hi); w.chars = most(w.chars, k.chars);
            }
            return w;
        }
        case K::Rep: {
            auto k = nodeWidth(n->kids[0].get(), st);
            long mn = n->min > 0 ? n->min : 0;
            long mx = n->repCode.empty() ? n->max : UNB;   // a runtime count is unbounded
            RxWidth w{k.lo * mn, mul(k.hi, mx), mul(k.chars, mx)};
            if (n->sep) {
                auto ws = nodeWidth(n->sep.get(), st);
                if (mn > 1) w.lo += ws.lo * (mn - 1);
                if (mx > 1) { w.hi = add(w.hi, mul(ws.hi, mx - 1)); w.chars = add(w.chars, mul(ws.chars, mx - 1)); }
            }
            return w;
        }
        case K::Conj: // the match is as long as the last term (all share the start)
            return n->kids.empty() ? RxWidth{0, 0, 0} : nodeWidth(n->kids.back().get(), st);
        case K::CondRef: { // either branch may run (a missing `no` branch is zero-width)
            auto wy = nodeWidth(n->kids[0].get(), st);
            auto wn = n->kids.size() > 1 ? nodeWidth(n->kids[1].get(), st) : RxWidth{0, 0, 0};
            return {std::min(wy.lo, wn.lo), most(wy.hi, wn.hi), most(wy.chars, wn.chars)};
        }
        case K::Group: return nodeWidth(n->kids[0].get(), st);
        case K::AnchorStart: case K::AnchorEnd: case K::WBLeft: case K::WBRight:
        case K::Nop: case K::Code: case K::Look: case K::CapStart: case K::CapEnd:
            return {0, 0, 0};
        case K::Subrule:
            if (n->inlineRx || !n->dynCode.empty()) return {0, UNB, UNB}; // a CALLED pattern: any width
            if (st.grammar) {
                nodeMeta(n, *st.grammar);
                // one CHARACTER, whose UTF-8 encoding is 1..n bytes — this is only
                // used to bound a lookbehind window, so an open upper bound is a
                // wider scan, never a wrong answer (`<ident>` shares the class
                // table but is a whole word)
                if (n->metaCache->singleChar || !n->metaCache->builtinClass.empty())
                    return {1, UNB, n->ruleName == "ident" ? UNB : 1};
            }
            // A lexical `my token`/`my regex`: as wide as its own pattern, when the
            // caller can say what that is. Followed a few calls deep at most — a
            // token that calls itself is unbounded, which is only a wider scan.
            else if (st.lexNames && st.lexNames->count(n->ruleName)) {
                if (tlLexLookup && tlLexDepth < 8) {
                    if (auto sub = (*tlLexLookup)(n->ruleName)) {
                        tlWidthUsedLex = true;
                        ++tlLexDepth;
                        RxWidth w = sub->ok() && sub->root() ? sub->nodeWidth(sub->root(), st) : RxWidth{0, UNB, UNB};
                        --tlLexDepth;
                        return w;
                    }
                }
                return {0, UNB, UNB};
            }
            // …and outside a grammar the built-in classes answer one character
            // too, as builtinRuleMatch matches them, unless a `my regex` shadows one
            else if (!(st.lexNames && st.lexNames->count(n->ruleName)) &&
                     n->ruleName != "word" && !ruleFlag(n->ruleName).empty())
                return {1, UNB, 1};
            return {0, UNB, UNB};
        case K::VarMatch: return {0, UNB, UNB};
    }
    return {0, UNB, UNB};
}

// Where a match spanning at most `chars` characters and ending at `pos` can
// start, at the earliest — a lookbehind's window when its byte width is open.
// Only CR LF joins two ASCII characters into one grapheme; everything else a
// grapheme can hold besides its one base (prepends, combining marks, ZWJ,
// variation selectors) is non-ASCII. So each character back is at most a run
// of non-ASCII bytes plus one ASCII base, and one more non-ASCII run covers
// the prepends of the last. A whole run is taken where a finer walk could
// stop inside it: this is a bound, and wider is only slower, never wrong.
static long charsBack(const std::string& s, long pos, long chars) {
    auto nonAscii = [&](long p) { return p > 0 && (unsigned char)s[p - 1] >= 0x80; };
    long p = pos;
    for (long c = 0; c < chars && p > 0; c++) {
        while (nonAscii(p)) p--;
        if (p > 0) {
            p--;                                              // the ASCII base
            if (s[p] == '\n' && p > 0 && s[p - 1] == '\r') p--; // CR LF is one character
        }
    }
    while (nonAscii(p)) p--;
    return p;
}

static const GrammarHooks::ParamMap kNoParams; // shared empty map for hook calls

// Does a literal that ends at `e` end on a GRAPHEME boundary? A match cannot
// stop inside a character: `/X/` does not match the X of "X\x[36B]\x[20DD]",
// which is one synthetic grapheme. Only a following non-ASCII byte can extend
// the cluster, so ASCII text never pays for the lookup.
static bool endsGrapheme(const std::string& s, long e, long len) {
    // CR LF is ONE grapheme: a literal ending on its CR has split it
    if (e > 0 && e < len && s[e] == '\n' && s[e - 1] == '\r') return false;
    // (nor can a character below U+0300 — lead bytes C2..CB: no mark lives there)
    if (e <= 0 || e >= len || (unsigned char)s[e] < 0x80 ||
        ((unsigned char)s[e] >= 0xC2 && (unsigned char)s[e] <= 0xCB)) return true;
    long b = e - 1;
    while (b > 0 && ((unsigned char)s[b] & 0xC0) == 0x80) b--;
    return (long)uniClusterEndUtf8(s, (size_t)b, (size_t)len) <= e;
}

// Is the CR LF grapheme a member of class node `n` (before its negation)?
// Rakudo answers by the class's FLAGS alone: `\n` and `\s` take it, `\v`
// inside brackets does not, a negated flag (`\D`, `\V`, `\H`) does unless it
// negates a newline or a space; an enumerated codepoint (`<[\x0A]>`,
// `<[\x0A..\x0D]>`) never equals a two-codepoint grapheme. A standalone `\v`
// is the exception, forced by crlfIn.
static bool crlfInClass(signed char crlfIn, const std::string& classFlags) {
    if (crlfIn >= 0) return crlfIn == 1;
    for (char f : classFlags) {
        const char lo = (char)ascii::tolower((unsigned char)f);
        const bool hit = lo == 'n' || lo == 's';
        if (f != lo ? !hit : hit) return true;
    }
    return false;
}

bool Regex::matchNode(const Node* n, MState& st, long pos, const FnRef& k) const {
    // Step budget: bounds catastrophic backtracking and unbounded CPS recursion.
    // ~8M steps is far beyond any real match on a short subject yet trips in well
    // under a second on patterns like /[a*]* b/ against a long non-matching
    // string. It grows with the subject, 16 steps a byte (MState::stepLimit): a
    // fixed 8M made a match over 400,000 records of 20 bytes fail as no match
    // at all (#250).
    if (++st.steps > st.stepLimit) throw StepLimitExceeded{};
    long len = (long)st.s.size();
    switch (n->k) {
        case K::Nop: return k(pos);
        // `<(` / `)>`: zero-width, mark the .Str start / end — and a mark on a path
        // that is backtracked over is taken back (`foo <( 123 [ <( xyz ]?` is "123")
        case K::CapStart: { long c0 = st.capFrom; st.capFrom = pos; if (k(pos)) return true; st.capFrom = c0; return false; }
        case K::CapEnd:   { long c0 = st.capTo;   st.capTo   = pos; if (k(pos)) return true; st.capTo   = c0; return false; }
        case K::Look: {
            // zero-width assertion — match the inner in an isolated capture state
            const Node* child = n->kids.empty() ? nullptr : n->kids[0].get();
            if (!child) return k(pos);
            bool m = false;
            if (!n->behind) {
                MState sub{st.s, std::vector<std::pair<long, long>>(ncaps_, {-1, -1}), {}, {}, st.resolver, st.grammar};
                sub.hooks = st.hooks; sub.startPos = pos; // propagate hooks so embedded {code}/$var work
                m = matchNode(child, sub, pos, [](long) { return true; });
            } else {
                // A lookbehind inner can only match ending at `pos` if it starts within
                // its own width of it — bound the scan window (O(width), not O(pos)).
                // A width that read a lexical token's pattern belongs to this
                // search's scope (another scope's `<sp>` may be wider), so it is
                // computed afresh rather than cached on the node.
                long lookMin = n->lookMin, lookMax = n->lookMax, lookChars = n->lookChars;
                if (!n->lookWidthReady) {
                    tlWidthUsedLex = false;
                    auto w = nodeWidth(child, st);
                    lookMin = w.lo; lookMax = w.hi; lookChars = w.chars;
                    if (!tlWidthUsedLex) {
                        n->lookMin = w.lo; n->lookMax = w.hi; n->lookChars = w.chars; n->lookWidthReady = true;
                    }
                }
                long hi = pos - lookMin;
                long lo = lookMax >= 0 ? pos - lookMax
                        : lookChars >= 0 ? charsBack(st.s, pos, lookChars) : 0;
                if (lo < 0) lo = 0;
                for (long j = hi; j >= lo && !m; j--) {
                    MState sub{st.s, std::vector<std::pair<long, long>>(ncaps_, {-1, -1}), {}, {}, st.resolver, st.grammar};
                    sub.hooks = st.hooks; sub.startPos = j;
                    if (matchNode(child, sub, j, [&](long e) { return e == pos; })) m = true;
                }
            }
            return (m != n->negate) ? k(pos) : false; // zero-width; negate flips
        }
        case K::Subrule: {
            // `<a=b=rule>`: the call records itself under `a` (and `rule`) as any
            // `<a=rule>` does; this files that same capture — one alias id, so one
            // Match and one action run — under each further name before going on.
            if (!n->aliasMore.empty() && st.aliasMoreDone != n && !n->ruleAlias.empty()) {
                const std::string& key = n->ruleAlias;
                auto filed = [&](long p) -> bool {
                    st.aliasMoreDone = nullptr;
                    auto it = st.children.find(key);
                    if (it == st.children.end() || it->second.empty()) return k(p);
                    if (!it->second.back().aliasId) it->second.back().aliasId = newAliasId();
                    ParseNode copy = it->second.back();
                    std::pair<long, long> span = {copy.from, copy.to};
                    auto spanIt = st.named.find(key);
                    if (spanIt != st.named.end()) span = spanIt->second;
                    std::vector<std::pair<bool, std::pair<long, long>>> saved;
                    for (auto& more : n->aliasMore) {
                        auto had = st.named.find(more);
                        saved.push_back({had != st.named.end(), had != st.named.end() ? had->second : std::pair<long, long>{-1, -1}});
                        st.named[more] = span;
                        st.children[more].push_back(copy);
                    }
                    if (k(p)) return true;
                    for (size_t i = n->aliasMore.size(); i-- > 0; ) {
                        const std::string& more = n->aliasMore[i];
                        auto& v = st.children[more];
                        v.pop_back();
                        if (v.empty()) st.children.erase(more);
                        if (saved[i].first) st.named[more] = saved[i].second; else st.named.erase(more);
                    }
                    return false;
                };
                st.aliasMoreDone = n;
                bool ok = matchNode(n, st, pos, filed);
                st.aliasMoreDone = nullptr;
                return ok;
            }
            st.aliasMoreDone = nullptr;
            // `<$var>` / `<alias=$var>` — an interpolated pattern, compiled with its
            // own front-end and CALLED here (its captures are its own).
            if (n->inlineRx) return matchInlineSub(n, n->inlineRx, st, pos, k);
            // `<{ code }>` — the block decides the pattern NOW, with the match so
            // far as its cursor, and the answer is called exactly like `<$var>`.
            // With no hook wired (a bare Regex nobody armed) the assertion FAILS
            // rather than passing: a pattern that depends on it must not match by
            // accident, which is what the issue-#81 header check did.
            if (!n->dynCode.empty()) {
                if (!st.hooks || !st.hooks->dynRule) return false;
                std::string flags;
                if (n->icase) flags += 'i';
                if (n->imark) flags += 'm';
                const auto& params = st.grammar ? st.grammar->currentParams() : kNoParams;
                if (st.grammar) st.grammar->codeFrame = {&st, nullptr, st.startPos};
                const bool reads = rxReadsMatch(n->dynCode);
                const RxCursor cur = reads ? cursorOf(this, st, pos) : RxCursor();
                RxCursorHold hold(cur, reads);
                const Regex* re = st.hooks->dynRule(n->dynCode, st.startPos, pos, st.named, st.caps, params, flags);
                return re ? matchInlineSub(n, re, st, pos, k) : false;
            }
            // Grammar path: backtrackable — thread `k` through the callee. The name→meta
            // resolution is cached on the node, for this matcher (nodeMeta).
            if (st.grammar) {
                nodeMeta(n, *st.grammar);
                if (!n->ruleArgs.empty()) st.rx = this;
                if (n->noBack)
                    return st.grammar->matchSubCommitted(*n->metaCache, n->ruleName, n->ruleArgs,
                                            n->ruleCapture ? (n->ruleAlias.empty() ? n->ruleName : n->ruleAlias) : std::string(),
                                            st, pos, k,
                                            /*alsoBareName=*/n->ruleCapture && !n->ruleAlias.empty() && !n->aliasDotted);
                return st.grammar->matchSubMeta(*n->metaCache, n->ruleName, n->ruleArgs,
                                            n->ruleCapture ? (n->ruleAlias.empty() ? n->ruleName : n->ruleAlias) : std::string(),
                                            st, pos, k,
                                            /*alsoBareName=*/n->ruleCapture && !n->ruleAlias.empty() && !n->aliasDotted);
            }
            // `<alias=rule>` OUTSIDE a grammar records under the ALIAS — and, exactly
            // as in one, also under the rule name: `<w=alpha>` fills `$<w>` and
            // `$<alpha>` both. The opt-outs `<w=.alpha>` and `<w=&R>` record under
            // the alias alone. All of them are Rakudo's readings; the plain path used
            // the RULE name as the only key, so `$<w>` was simply absent and
            // `<mymatch=&R>` filed its match under the unaskable name `&R`.
            const std::string& capKey = n->ruleAlias.empty() ? n->ruleName : n->ruleAlias;
            const bool alsoRuleName = !n->ruleAlias.empty() && !n->aliasDotted &&
                                      !n->ruleName.empty() && n->ruleName != capKey;
            // `<~~>` — recurse into the pattern this node was written in (the
            // whole regex, or the sub-pattern it was spliced in from). This is
            // how a balanced-bracket matcher is written without naming a rule.
            if (n->ruleName == "~~") {
                const Node* target = n->recTarget ? n->recTarget : root_.get();
                if (!target || target == n) return false;   // nothing to recurse into
                return matchNode(target, st, pos, k);
            }
            // a bare `<before>` / `<after>` has nothing to look for: the call is
            // short of its pattern argument, as in Rakudo
            if ((n->ruleName == "before" || n->ruleName == "after") && n->ruleArgs.empty() &&
                !(st.lexNames && st.lexNames->count(n->ruleName)))
                throw RakuError{Value::typeObj("X::AdHoc"), "Too few positionals passed; expected 2 or 3 arguments but got 1"};
            // <at(N)> — zero-width position assertion: current offset must equal N.
            if (n->ruleName == "at") {
                // (an argument that is no number literal — `<at($n)>` — is code,
                // read when the match comes to it)
                const std::string& ra = n->ruleArgs;
                const size_t d0 = ra.find_first_not_of(" \t");
                const bool literal = d0 != std::string::npos && (ascii::isdigit((unsigned char)ra[d0]) || ra[d0] == '-');
                long target = literal || !st.hooks || !st.hooks->str
                    ? std::strtol(ra.c_str(), nullptr, 10)
                    : std::strtol(st.hooks->str(ra, st.named, st.grammar ? st.grammar->currentParams() : kNoParams).c_str(), nullptr, 10);
                return (pos == target) ? k(pos) : false;
            }
            // built-in char-class rules (<.alpha>, <ident>, <ws>, …) resolve here and
            // take precedence over an interpreter resolver that doesn't define them —
            // UNLESS a lexical `my regex NAME {…}` shadows the built-in.
            if (!(st.lexNames && st.lexNames->count(n->ruleName))) {
                long e = builtinRuleMatch(n->ruleName, st.s, pos, len);
                if (e >= 0) {
                    if (n->ruleCapture && !capKey.empty()) { // record $<name> for a capturing built-in
                        const std::string& rn = n->ruleName;
                        auto saved = st.named.count(capKey) ? st.named[capKey] : std::pair<long, long>{-1, -1};
                        bool had = st.named.count(capKey);
                        bool had2 = alsoRuleName && st.named.count(rn);
                        auto saved2 = had2 ? st.named[rn] : std::pair<long, long>{-1, -1};
                        st.named[capKey] = {pos, e};
                        ParseNode leaf; leaf.name = rn; leaf.from = pos; leaf.to = e;
                        if (alsoRuleName) { leaf.aliasId = newAliasId(); st.named[rn] = {pos, e}; st.children[rn].push_back(leaf); }
                        st.children[capKey].push_back(std::move(leaf)); // <alpha>+ collates into a list
                        if (k(e)) return true;
                        st.children[capKey].pop_back(); if (st.children[capKey].empty()) st.children.erase(capKey);
                        if (had) st.named[capKey] = saved; else st.named.erase(capKey);
                        if (alsoRuleName) {
                            st.children[rn].pop_back(); if (st.children[rn].empty()) st.children.erase(rn);
                            if (had2) st.named[rn] = saved2; else st.named.erase(rn);
                        }
                        return false;
                    }
                    return k(e);
                }
                if (e == -1) return false;
            }
            // a lexical `my regex` is backtrackable: thread `k` through its body
            // (GrammarHooks::lexCallee) rather than taking its first match
            // (not under :ratchet, where a call commits to its first match)
            if (st.hooks && st.hooks->lexCallee && n->ruleArgs.empty() && !n->noBack)
                if (auto callee = st.hooks->lexCallee(n->ruleName))
                    return matchInlineSub(n, callee.get(), st, pos, k, &capKey,
                                          alsoRuleName ? &n->ruleName : nullptr);
            if (!st.resolver) return k(pos); // unknown subrule, no resolver: lenient zero-width
            RxMatch sub;
            // pass a parameterised call's args to the resolver, encoded after \x1f
            std::string call = n->ruleArgs.empty() ? n->ruleName : (n->ruleName + "\x1f" + n->ruleArgs);
            {
                const bool reads = !n->ruleArgs.empty() && rxReadsMatch(n->ruleArgs);
                const RxCursor cur = reads ? cursorOf(this, st, pos) : RxCursor();
                RxCursorHold hold(cur, reads);
                if (!(*st.resolver)(call, st.s, pos, sub)) return false;
            }
            if (n->ruleCapture && !capKey.empty()) {
                const std::string& rn = n->ruleName;
                auto savedN = st.named.count(capKey) ? st.named[capKey] : std::pair<long,long>{-1,-1};
                bool had = st.named.count(capKey);
                bool had2 = alsoRuleName && st.named.count(rn);
                auto savedN2 = had2 ? st.named[rn] : std::pair<long,long>{-1,-1};
                st.named[capKey] = {sub.from, sub.to};
                ParseNode leaf; leaf.name = rn; leaf.from = sub.from; leaf.to = sub.to;
                for (auto& kv : sub.named) leaf.named[kv.first] = kv.second;
                leaf.made = sub.made;
                leaf.caps = sub.caps;   // the resolver already reported the callee's own `$0 $1 …`
                // …and the sub-match TREE. A `my regex` whose body captures through
                // subrules records children, not just named spans; dropping them left
                // `$<ps>.hash` empty, so URI::Path could not find which of
                // path-absolute/path-rootless/path-empty had matched and every
                // mutated path came back as the empty string.
                if (!sub.children.empty())
                    leaf.kids = std::make_shared<const ChildMap>(sub.children);
                if (sub.listNames) leaf.listNames = sub.listNames;
                if (!sub.listCaps.empty())
                    leaf.listCaps = std::make_shared<const std::set<int>>(sub.listCaps);
                if (alsoRuleName) { leaf.aliasId = newAliasId(); st.named[rn] = {sub.from, sub.to}; st.children[rn].push_back(leaf); }
                st.children[capKey].push_back(std::move(leaf)); // collates repeated calls into a list
                if (k(sub.to)) return true;
                st.children[capKey].pop_back(); if (st.children[capKey].empty()) st.children.erase(capKey);
                if (had) st.named[capKey] = savedN; else st.named.erase(capKey);
                if (alsoRuleName) {
                    st.children[rn].pop_back(); if (st.children[rn].empty()) st.children.erase(rn);
                    if (had2) st.named[rn] = savedN2; else st.named.erase(rn);
                }
                return false;
            }
            return k(sub.to);
        }
        case K::Lit: {
            // :ignoremark — each literal codepoint matches an input grapheme whose BASE
            // codepoint is the same (combining marks and NFC composition ignored: `a`
            // matches both "a\x[308]" and precomposed "ä"), consuming the input grapheme
            // whole. A literal holding byte FRAGMENTS of a codepoint keeps exact matching.
            if (n->imark && !n->lit.empty()) {
                auto declen = [](unsigned char c) -> int {
                    return c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xe ? 3 : (c >> 3) == 0x1e ? 4 : 1;
                };
                bool wholeCps = (unsigned char)n->lit[0] < 0x80 || (unsigned char)n->lit[0] >= 0xC0;
                for (size_t i = 0; wholeCps && i < n->lit.size();) {
                    unsigned char c = (unsigned char)n->lit[i];
                    if (c >= 0x80 && c < 0xC0) { wholeCps = false; break; }
                    size_t cl = (size_t)declen(c);
                    if (i + cl > n->lit.size()) { wholeCps = false; break; }
                    i += cl;
                }
                if (wholeCps) {
                    auto decode = [&](const std::string& s, long p, int& cl) -> uint32_t {
                        unsigned char c0 = (unsigned char)s[p];
                        cl = declen(c0);
                        uint32_t cp = c0 < 0x80 ? c0 : (uint32_t)(c0 & (0xFF >> (cl + 1)));
                        for (int i = 1; i < cl && p + i < (long)s.size(); i++) cp = (cp << 6) | ((unsigned char)s[p + i] & 0x3F);
                        return cp;
                    };
                    auto baseCp = [](uint32_t cp) -> uint32_t {
                        if (cp < 0x80) return cp;
                        for (uint32_t c : uniNormalize({cp}, 0)) // NFD, first starter = the base
                            if (uniCombiningClass(c) == 0) return c;
                        return cp;
                    };
                    long ip = pos;
                    for (size_t i = 0; i < n->lit.size();) {
                        if (ip >= len) return false;
                        unsigned char c0 = (unsigned char)st.s[ip];
                        if (c0 >= 0x80 && c0 < 0xC0) return false; // mid-codepoint
                        int lcl = 0, scl = 0;
                        uint32_t lb = baseCp(decode(n->lit, (long)i, lcl));
                        uint32_t sb = decode(st.s, ip, scl);
                        // A grapheme led by PREPEND marks (U+0600 …) is based on its
                        // first codepoint that is neither a Prepend nor a mark — the
                        // `a` of "\c[ARABIC NUMBER SIGN]a". One made of nothing
                        // else (a degenerate) keeps its first codepoint.
                        {
                            long ge = (long)uniClusterEndUtf8(st.s, ip, len);
                            if (ge > ip + scl && sb >= 0x80) {
                                auto isPrepend = [](uint32_t c) {  // `X a` is ONE cluster only after a Prepend X
                                    std::string t = p5Utf8(c) + "a";
                                    return uniClusterEndUtf8(t, 0, t.size()) == t.size();
                                };
                                if (isPrepend(sb))
                                    for (long q = ip + scl; q < ge;) {
                                        int ql = 0; uint32_t qc = decode(st.s, q, ql);
                                        if (ql <= 0) break;
                                        if (!isPrepend(qc) && !uniMatchesProp(qc, "M")) { sb = qc; break; }
                                        q += ql;
                                    }
                            }
                        }
                        sb = baseCp(sb);
                        if (lb != sb && !(n->icase && uniSimpleFold(lb) == uniSimpleFold(sb))) return false;
                        // the literal steps a GRAPHEME too: its own marks are ignored
                        // as the input's are (`m:m/ w̲x /` matches "wx" and "w̲x")
                        i = uniClusterEndUtf8(n->lit, i, n->lit.size());
                        ip = (long)uniClusterEndUtf8(st.s, ip, len);
                    }
                    // literal-prefix bookkeeping (LTM tie-break), same as the other Lit exits
                    if (st.litPrefix < 0) st.litPrefix = st.startPos;
                    if (st.litPrefix == pos) st.litPrefix = ip;
                    return k(ip);
                }
            }
            // :i with non-ASCII on either side takes the FOLD-AWARE path: both
            // streams expand through full case folding, so a one-to-many fold
            // (ß → ss) matches across codepoint boundaries. A fold that would
            // end mid-expansion fails (a match cannot split ß in half).
            if (n->icase) {
                bool needFold = false;
                for (unsigned char c : n->lit) if (c >= 0x80) { needFold = true; break; }
                if (!needFold)
                    for (long j = pos; j < len && j < pos + (long)n->lit.size() + 4; j++)
                        if ((unsigned char)st.s[j] >= 0x80) { needFold = true; break; }
                if (needFold) {
                    auto dec = [](const std::string& str, long p, int& cl) -> uint32_t {
                        unsigned char c0 = (unsigned char)str[p];
                        if (c0 < 0x80) { cl = 1; return c0; }
                        cl = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xE ? 3 : 4;
                        uint32_t cp = c0 & (0xFF >> (cl + 1));
                        for (int i2 = 1; i2 < cl && p + i2 < (long)str.size(); i2++) cp = (cp << 6) | ((unsigned char)str[p + i2] & 0x3F);
                        return cp;
                    };
                    std::vector<uint32_t> la, sa;
                    size_t li = 0, si = 0, i = 0;
                    long ip = pos;
                    for (;;) {
                        if (li == la.size()) {
                            if (i >= n->lit.size()) break;
                            la.clear(); li = 0; int cl;
                            foldCpPush(dec(n->lit, (long)i, cl), la);
                            i += (size_t)cl;
                        }
                        if (si == sa.size()) {
                            if (ip >= len) return false;
                            unsigned char c0 = (unsigned char)st.s[ip];
                            if (c0 >= 0x80 && c0 < 0xC0) return false; // mid-codepoint
                            sa.clear(); si = 0; int cl;
                            foldCpPush(dec(st.s, ip, cl), sa);
                            ip += cl;
                        }
                        if (la[li] != sa[si]) return false;
                        ++li; ++si;
                    }
                    if (si != sa.size()) return false; // literal ended inside a fold
                    if (!endsGrapheme(st.s, ip, len)) return false;
                    if (st.litPrefix < 0) st.litPrefix = st.startPos;
                    if (st.litPrefix == pos) st.litPrefix = ip;
                    return k(ip);
                }
            }
            long m = (long)n->lit.size();
            if (pos + m > len) return false;
            for (long j = 0; j < m; j++) {
                char a = st.s[pos + j], b = n->lit[j];
                if (a != b && !(n->icase && ascii::tolower((unsigned char)a) == ascii::tolower((unsigned char)b))) return false;
            }
            if (!endsGrapheme(st.s, pos + m, len)) return false;
            // extend the leading literal run (LTM specificity) while still contiguous from startPos
            if (st.litPrefix < 0) st.litPrefix = st.startPos;
            if (st.litPrefix == pos) st.litPrefix = pos + m;
            return k(pos + m);
        }
        case K::Any: {
            if (pos >= len) return false;
            unsigned char c0 = (unsigned char)st.s[pos]; // `.` matches one whole GRAPHEME (NFG), not one codepoint
            if (c0 >= 0x80 && c0 < 0xC0) return false;   // mid-codepoint continuation byte
            return k((long)uniClusterEndUtf8(st.s, pos, len));
        }
        case K::Class:
            if (pos >= len) return false;
            // `<-[]>` — the complement of NOTHING is no class at all: it fails,
            // like `<!>` (Rakudo)
            if (n->negate && n->ranges.empty() && n->cpRanges.empty() && n->clusterMembers.empty() &&
                n->classFlags.empty() && n->negClassFlags.empty() && n->uprop.empty()) return false;
            // NFG: the CR LF grapheme is one character, and only a class's FLAGS
            // can take it — never an enumerated codepoint (crlfInClass)
            if (st.s[pos] == '\r' && pos + 1 < len && st.s[pos + 1] == '\n' && n->uprop.empty() && !n->imark) {
                bool in = crlfInClass(n->crlfIn, n->classFlags);
                if (n->negate) in = !in;
                for (char f : n->negClassFlags) if (f == 'n' || f == 's') in = false;   // `-[\n]` subtracts it
                return in ? k(pos + 2) : false;
            }
            // :ignoremark — the class tests the input grapheme's BASE character
            // (its first NFD starter) and consumes the grapheme whole, as a
            // literal does. Only an ASCII base is handled here; anything else
            // falls through to the exact test below.
            // A member written WITH a mark counts by its base too: `:m <[á]>` takes "a".
            if (n->imark && ((unsigned char)st.s[pos] >= 0xC0 || !n->cpRanges.empty() || !n->clusterMembers.empty() ||
                             (pos + 1 < len && (unsigned char)st.s[pos + 1] >= 0x80))) {
                unsigned char c0 = (unsigned char)st.s[pos];
                if (c0 >= 0x80 && c0 < 0xC0) return false;
                int clen = c0 < 0x80 ? 1 : (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
                uint32_t cp = c0 < 0x80 ? c0 : (uint32_t)(c0 & (0xFF >> (clen + 1)));
                for (int i = 1; i < clen && pos + i < (long)len; i++) cp = (cp << 6) | ((unsigned char)st.s[pos + i] & 0x3F);
                auto baseOf = [](uint32_t c0p) -> uint32_t {
                    if (c0p < 0x80) return c0p;
                    for (uint32_t c : uniNormalize({c0p}, 0)) if (uniCombiningClass(c) == 0) return c;
                    return c0p;
                };
                uint32_t base = baseOf(cp);
                long gEnd = (long)uniClusterEndUtf8(st.s, pos, len);
                if (base < 0x80 && (gEnd > pos + 1 || !n->cpRanges.empty() || !n->clusterMembers.empty())) {
                    bool in;
                    if (!n->uprop.empty()) in = uniMatchesProp(base, n->uprop) != n->negate;
                    else {
                        bool raw = classMatch(n, (char)base) != n->negate;   // membership before `<-…>`
                        for (auto& r : n->cpRanges)
                            if (!raw && r.first == r.second && r.first >= 0x80 && baseOf(r.first) == base) raw = true;
                        // …and a multi-codepoint member by ITS base ("\r\n" by CR)
                        for (auto& cm : n->clusterMembers)
                            if (!raw && !cm.empty() && baseOf((unsigned char)cm[0] < 0x80 ? (unsigned char)cm[0] : [&] {
                                    unsigned char b0 = (unsigned char)cm[0];
                                    int cl = (b0 >> 5) == 0x6 ? 2 : (b0 >> 4) == 0xe ? 3 : (b0 >> 3) == 0x1e ? 4 : 1;
                                    uint32_t c = (uint32_t)(b0 & (0xFF >> (cl + 1)));
                                    for (int q = 1; q < cl && (size_t)q < cm.size(); q++) c = (c << 6) | ((unsigned char)cm[(size_t)q] & 0x3F);
                                    return c; }()) == base)
                                raw = true;
                        in = raw != n->negate;
                    }
                    return in ? k(gEnd) : false;
                }
            }
            if (!n->cpRanges.empty() || !n->clusterMembers.empty()) { // codepoint / grapheme char class
                unsigned char c0 = (unsigned char)st.s[pos];
                if (c0 >= 0x80 && c0 < 0xC0) return false;
                int clen = c0 < 0x80 ? 1 : (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
                uint32_t cp = (c0 < 0x80 || clen == 1) ? c0 : (uint32_t)(c0 & (0xFF >> (clen + 1)));
                for (int i = 1; i < clen && pos + i < (long)len; i++) cp = (cp << 6) | ((unsigned char)st.s[pos + i] & 0x3F);
                // NFG: a class member is a whole grapheme. A multi-codepoint input grapheme
                // matches only a multi-cp member with the exact same codepoints; a single-cp
                // grapheme matches the codepoint ranges.
                long gEnd = (long)uniClusterEndUtf8(st.s, pos, len);
                bool single = (gEnd == pos + clen);
                // the CRLF grapheme is a member exactly when LF is (Rakudo:
                // `<[\n]>` and `<[\x0A]>`-style classes take it, `<[\r]>` does not)
                if (!single && gEnd == pos + 2 && c0 == '\r' && st.s[pos + 1] == '\n') { single = true; cp = 0x0A; }
                bool in = false;
                for (auto& mem : n->clusterMembers)                 // whole-grapheme members
                    if ((long)mem.size() == gEnd - pos && st.s.compare(pos, mem.size(), mem) == 0) { in = true; break; }
                if (!in && single) {
                    for (auto& r : n->cpRanges) if (cp >= r.first && cp <= r.second) { in = true; break; }
                    if (!in) for (auto& r : n->ranges) if (cp >= r.first && cp <= r.second) { in = true; break; } // mixed class
                }
                // …and the FLAG members (`\d`, `\s`, `\w`, `\n`), which this arm
                // dropped entirely. A class carrying any codepoint escape comes
                // here, so `<[ \x41 \d ]>` matched no digit and PDF::Grammar's
                // `<[ \x20 \x0A \x0 \t \f \n ]>` no carriage return. A flag tests
                // the base codepoint and consumes the whole grapheme, as it does
                // in the multibyte arm below.
                if (!in) for (char f : n->classFlags)
                    if (ascii::isupper((unsigned char)f)   // `\D` member: in when NOT a digit
                            ? !charClassMatch((char)ascii::tolower((unsigned char)f), cp)
                            : charClassMatch(f, cp)) { in = true; break; }
                bool subtractedCp = false;
                for (char f : n->negClassFlags) if (charClassMatch(f, cp)) { subtractedCp = true; break; }
                if (n->negate) in = !in;
                if (subtractedCp) in = false;   // `-member` subtracts from the FINAL set
                if (!in) return false;
                return k(gEnd);
            }
            if (!n->uprop.empty()) { // Unicode property class: decode one codepoint
                unsigned char c0 = (unsigned char)st.s[pos];
                if (c0 >= 0x80 && c0 < 0xC0) return false; // mid-codepoint continuation byte: no match here
                int clen = c0 < 0x80 ? 1 : (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
                uint32_t cp = (c0 < 0x80 || clen == 1) ? c0 : (uint32_t)(c0 & (0xFF >> (clen + 1)));
                for (int i = 1; i < clen && pos + i < (long)len; i++) cp = (cp << 6) | ((unsigned char)st.s[pos + i] & 0x3F);
                bool m = uniMatchesProp(cp, n->uprop);
                if (n->negate) m = !m;
                if (!m) return false;
                return k((long)uniClusterEndUtf8(st.s, pos, len)); // NFG: consume the whole grapheme
            }
            // The byteset table covers bytes 0x00–0xFF only; a multibyte codepoint
            // must be tested and consumed whole, or a negated class like <-[x]>
            // matches a lone UTF-8 lead byte and splits the codepoint. Decode the
            // full codepoint and test class membership at codepoint granularity.
            {
                unsigned char c0 = (unsigned char)st.s[pos];
                if (c0 >= 0x80) {
                    if (c0 < 0xC0) return false; // bare continuation byte: not a codepoint start
                    int clen = (c0 >> 5) == 0x6 ? 2 : (c0 >> 4) == 0xe ? 3 : (c0 >> 3) == 0x1e ? 4 : 1;
                    uint32_t cp = (uint32_t)(c0 & (0xFF >> (clen + 1)));
                    for (int i = 1; i < clen && pos + i < (long)len; i++) cp = (cp << 6) | ((unsigned char)st.s[pos + i] & 0x3F);
                    auto flagHitCp = [](char f, uint32_t c) -> bool { return charClassMatch(f, c); };
                    bool in = false;
                    for (auto& r : n->ranges)   if (cp >= r.first && cp <= r.second) { in = true; break; }
                    if (!in) for (auto& r : n->cpRanges) if (cp >= r.first && cp <= r.second) { in = true; break; }
                    if (!in) for (char f : n->classFlags)
                        if (ascii::isupper((unsigned char)f)
                                ? !flagHitCp((char)ascii::tolower((unsigned char)f), cp)
                                : flagHitCp(f, cp)) { in = true; break; }
                    bool subtractedCp = false;
                    for (char f : n->negClassFlags) if (flagHitCp(f, cp)) { subtractedCp = true; break; }
                    // enumerated (range) members are whole-grapheme; property/flag members
                    // test the base and consume the cluster. A multi-codepoint grapheme can
                    // only satisfy a range member when negated.
                    long gEnd = (long)uniClusterEndUtf8(st.s, pos, len);
                    bool hasFlag = !n->classFlags.empty() || !n->negClassFlags.empty();
                    if (!hasFlag && gEnd != pos + clen) in = false; // multi-cp grapheme vs a pure range class
                    if (n->negate) in = !in;
                    if (subtractedCp) in = false;   // `-member` subtracts from the FINAL set
                    if (!in) return false;
                    return k(gEnd);
                }
            }
            // NFG: "\r\n" is ONE grapheme. It is a member of a class exactly when
            // the LF is (`<[\n]>`, `\s`, `\n` match it; `<[\r]>` does not —
            // Rakudo-verified), and a match consumes both bytes.
            if (st.s[pos] == '\r' && pos + 1 < len && st.s[pos + 1] == '\n') {
                if (!classMatch(n, '\n')) return false;
                return k(pos + 2);
            }
            // NFG: an ASCII base with combining marks after it (`b\x[308]`, b̈)
            // is ONE grapheme, handled by the multibyte arm's rule: an
            // enumerated member never equals it (`<[abc]>` does not take b̈), a
            // flag member (\w, \d, \N …) tests the base, and a match consumes
            // the whole cluster (6.c A03 01-misc.t, `/<[abc]>/` over "b̈b̈")
            if (pos + 1 < len && (unsigned char)st.s[pos + 1] >= 0x80) {
                const long gEnd = (long)uniClusterEndUtf8(st.s, pos, len);
                if (gEnd > pos + 1) {
                    const unsigned char c = (unsigned char)st.s[pos];
                    bool in = false;
                    for (char f : n->classFlags)
                        if (ascii::isupper((unsigned char)f) ? !charClassMatch((char)ascii::tolower((unsigned char)f), c)
                                                             : charClassMatch(f, c)) { in = true; break; }
                    bool subtracted = false;
                    for (char f : n->negClassFlags) if (charClassMatch(f, c)) { subtracted = true; break; }
                    if (n->negate) in = !in;
                    if (subtracted) in = false;
                    return in ? k(gEnd) : false;
                }
            }
            if (!classMatch(n, st.s[pos])) return false;
            return k(pos + 1);
        case K::AnchorStart:
            // `^^` (multiline): start of any line. `^`: start of the string only.
            // p5Line — P5's (?m)^ — is `^^` minus the position after a FINAL newline.
            if (n->p5Line) return (pos == 0 || (pos < len && st.s[pos - 1] == '\n')) ? k(pos) : false;
            // `^^` does not match in the void after a FINAL newline (Rakudo; the p5Line arm above had it)
            if (n->multiline ? (pos == 0 || (pos < len && st.s[pos - 1] == '\n')) : (pos == 0)) return k(pos);
            return false;
        case K::AnchorEnd:
            // `$$` (multiline): end of any line. `$`: end of string (or just before a final
            // newline). P5 `\z` (absEnd): the absolute end, a trailing newline doesn't count.
            if (n->absEnd) return pos == len ? k(pos) : false;
            // `$$` matches before every newline, and at the very end only when no newline precedes it
            if (n->multiline ? ((pos < len && st.s[pos] == '\n') || (pos == len && (len == 0 || st.s[len - 1] != '\n')))
                             : (pos == len || (pos + 1 == len && st.s[pos] == '\n'))) return k(pos);
            return false;
        case K::WBLeft: {
            // `<<` / `«` — left word boundary: non-word (or start) on the left, word char on the right.
            bool prevW = pos > 0 && isWordChar(st.s, pos - 1);
            bool curW  = pos < (long)len && isWordChar(st.s, pos);
            if (!prevW && curW) return k(pos);
            return false;
        }
        case K::WBRight: {
            // `>>` / `»` — right word boundary: word char on the left, non-word (or end) on the right.
            bool prevW = pos > 0 && isWordChar(st.s, pos - 1);
            bool curW  = pos < (long)len && isWordChar(st.s, pos);
            if (prevW && !curW) return k(pos);
            return false;
        }
        case K::Seq: {
            auto go = [&](auto&& self, size_t i, long p) -> bool {
                if (i == n->kids.size()) return k(p);
                auto cont = [&, i](long np) { return self(self, i + 1, np); };
                return matchNode(n->kids[i].get(), st, p, cont);
            };
            return go(go, 0, pos);
        }
        case K::Conj: {
            // Every term must match at the SAME start `pos`. Earlier terms need only
            // succeed (any end); the LAST term carries the real continuation, so the
            // overall match ends where it ends. Backtracks across all terms.
            auto go = [&](auto&& self, size_t i) -> bool {
                if (i + 1 == n->kids.size())
                    return matchNode(n->kids[i].get(), st, pos, k);
                auto cont = [&, i](long) { return self(self, i + 1); };
                return matchNode(n->kids[i].get(), st, pos, cont);
            };
            return n->kids.empty() ? k(pos) : go(go, 0);
        }
        case K::Code: { // <?{…}>/<!{…}> assertion, or `:my …`/bare `{…}` side-effect (runOnly)
            const auto& params = st.grammar ? st.grammar->currentParams() : kNoParams;
            if (n->runOnly) { // execute for side effects, zero-width, always pass
                if (n->ltmStop && st.firstCode < 0) st.firstCode = pos; // a bare code block ends the LTM declarative prefix
                if (st.probing) return k(pos); // ranking measures; it does not run the program
                // an EMPTY `{}` does nothing but end the prefix: nothing to run
                if (n->lit.find_first_not_of(" \t\n\r") == std::string::npos) return k(pos);
                // Hand the block the cursor's OCCURRENCE LISTS as well as the flat
                // spans, so a repeated name reads inside `{…}` with the same shape
                // it will have when the match finishes rather than collapsing to
                // its last occurrence.
                if (st.grammar) st.grammar->codeFrame = {&st, nullptr, st.startPos};
                if (st.hooks && st.hooks->runCursor) {
                    RxCursorCaps cc;
                    cc.children = &st.children;
                    cc.capReps = &st.capReps;
                    cc.listCaps = listCapsPtr();
                    cc.listNames = listNamesPtr();
                    cc.block = n->ltmStop;
                    cc.made = &st.made;
                    if (st.probeAbove && st.grammar && n->lit.find("make") != std::string::npos) {
                        // A probe's `make` is what a memoised match of this rule will
                        // carry, so it has to be the real one: where it cannot be —
                        // it reads what an action made, and none has run, or it
                        // dies — it is a stand-in, as an assertion is below.
                        const bool reads = st.hooks->onRule && readsMade(n->lit);
                        try { if (!reads) { st.hooks->runCursor(n->lit, st.startPos, pos, st.named, st.caps, cc, params); return k(pos); } }
                        catch (const RakuError&) {}
                        st.grammar->probeMethodHits_++;
                        if (pos > st.grammar->probeMethodPos_) st.grammar->probeMethodPos_ = pos;
                        return k(pos);
                    }
                    st.hooks->runCursor(n->lit, st.startPos, pos, st.named, st.caps, cc, params);
                }
                else if (st.hooks && st.hooks->runCaps) st.hooks->runCaps(n->lit, st.startPos, pos, st.named, st.caps, params);
                else if (st.hooks && st.hooks->run) st.hooks->run(n->lit, st.startPos, pos, st.named, params);
                return k(pos);
            }
            // A probe fires no action, so an assertion that reads one's result
            // (Template::Mustache's `<tag> <?{ $<tag>.made<type> ~~ none(…) }>`)
            // has no answer while measuring: it is a stand-in there, as a skipped
            // method is. The branch still ranks, and the token around it is not
            // memoised on the probe's word (which was Nil's).
            if ((st.probing || st.probeAbove) && st.grammar && readsMade(n->lit)) {
                st.grammar->probeMethodHits_++;
                if (pos > st.grammar->probeMethodPos_) st.grammar->probeMethodPos_ = pos;
                return k(pos);
            }
            bool ok;
            if (st.grammar) st.grammar->codeFrame = {&st, nullptr, st.startPos};
            if (st.hooks && st.hooks->assertPassCursor) {
                RxCursorCaps cc;
                cc.children = &st.children;
                cc.capReps = &st.capReps;
                cc.listCaps = listCapsPtr();
                cc.listNames = listNamesPtr();
                cc.made = &st.made;
                ok = st.hooks->assertPassCursor(n->lit, st.startPos, pos, st.named, st.caps, cc, params);
            }
            else ok = (st.hooks && st.hooks->assertPassCaps)
                          ? st.hooks->assertPassCaps(n->lit, st.startPos, pos, st.named, st.caps, params)
                    : (st.hooks && st.hooks->assertPass)
                          ? st.hooks->assertPass(n->lit, st.startPos, pos, st.named, params) : true;
            if (n->negate) ok = !ok;
            return ok ? k(pos) : false;
        }
        case K::CondRef: { // P5 (?(N)yes|no): which branch depends on group N having matched
            long ci = n->min - 1;
            bool set = ci >= 0 && ci < (long)st.caps.size() && st.caps[ci].first >= 0;
            const Node* br = set ? n->kids[0].get() : (n->kids.size() > 1 ? n->kids[1].get() : nullptr);
            return br ? matchNode(br, st, pos, k) : k(pos);
        }
        case K::VarMatch: { // `$var` in a pattern — match the variable's current Str value literally
            // `$<name>` named backreference: match the in-flight named capture's text
            // literally (no new capture). Used by XML close-tag matching.
            if (n->lit.size() > 3 && n->lit[1] == '<' && n->lit.back() == '>') {
                std::string nm = n->lit.substr(2, n->lit.size() - 3);
                auto it = st.named.find(nm);
                if (it == st.named.end() || it->second.first < 0) return false;
                long cb = it->second.first, ce = it->second.second, clen = ce - cb;
                if (clen < 0 || pos + clen > (long)st.s.size()) return false;
                if (st.s.compare(pos, clen, st.s, cb, clen) != 0) return false;
                return k(pos + clen);
            }
            // `$0`/`$1` backreference: the IN-FLIGHT capture of this same match
            // (`(.) $0*` matches a run of the captured character)
            if (n->lit.size() > 1 && ascii::isdigit((unsigned char)n->lit[1])) {
                long ci = n->lit.size() < 19 ? std::stol(n->lit.substr(1)) : -1;
                // a capture under a quantifier is every occurrence: `(\w)+ $0`
                // matches what they matched TOGETHER, so over "aaaaa" the `+`
                // gives back until two a's are followed by "aa" (as Rakudo)
                if (ci >= 0 && listCaps_.count((int)ci)) {
                    auto rit = st.capReps.find((int)ci);
                    if (rit != st.capReps.end() && rit->second.size() > 1) {
                        std::string want;
                        for (auto& o : rit->second)
                            if (o.first >= 0 && o.second >= o.first) want.append(st.s, (size_t)o.first, (size_t)(o.second - o.first));
                        if (pos + (long)want.size() > (long)st.s.size()) return false;
                        if (st.s.compare(pos, want.size(), want) != 0) return false;
                        return k(pos + (long)want.size());
                    }
                }
                if (ci >= 0 && ci < (long)st.caps.size() && st.caps[ci].first >= 0) {
                    long cb = st.caps[ci].first, ce = st.caps[ci].second;
                    long clen = ce - cb;
                    if (clen < 0) return false;
                    if (pos + clen > (long)st.s.size()) return false;
                    if (n->icase) { // (?i) backref (P5): ASCII case-blind comparison
                        for (long i = 0; i < clen; i++)
                            if (ascii::tolower((unsigned char)st.s[pos + i]) != ascii::tolower((unsigned char)st.s[cb + i]))
                                return false;
                    }
                    else if (st.s.compare(pos, clen, st.s, cb, clen) != 0) return false;
                    return k(pos + clen);
                }
                return false; // that group hasn't captured yet
            }
            if (!st.hooks || !st.hooks->str) return false;
            const auto& params = st.grammar ? st.grammar->currentParams() : kNoParams;
            if (st.grammar) st.grammar->codeFrame = {&st, nullptr, st.startPos};
            const bool reads = rxReadsMatch(n->lit);
            const RxCursor cur = reads ? cursorOf(this, st, pos) : RxCursor();
            std::string v;
            { RxCursorHold hold(cur, reads); v = st.hooks->str(n->lit, st.named, params); }
            // `:i $x` / `:m "{…}"` — the value matches as a literal written there
            // would, through the same fold-aware matcher (ß against SS). A
            // variable is no part of the declarative prefix, so the literal-run
            // bookkeeping that matcher keeps is put back before going on.
            if (n->icase || n->imark) {
                Node ln; ln.k = K::Lit; ln.lit = std::move(v); ln.icase = n->icase; ln.imark = n->imark;
                const long lp0 = st.litPrefix;
                auto after = [&](long e) { st.litPrefix = lp0; return k(e); };
                return matchNode(&ln, st, pos, after);
            }
            if (pos + (long)v.size() > (long)st.s.size()) return false;
            if (st.s.compare(pos, v.size(), v) != 0) return false;
            return k(pos + (long)v.size());
        }
        case K::Alt: {
            if (n->firstMatch) { // `||` — try branches in order, first that satisfies k wins
                long cf0 = st.capFrom, ct0 = st.capTo, fc0 = st.firstCode, lp0 = st.litPrefix;
                for (auto& kid : n->kids) {
                    if (matchNode(kid.get(), st, pos, k)) return true;
                    st.capFrom = cf0; st.capTo = ct0; st.firstCode = fc0; // roll back a failed branch's <( )> / firstCode
                    st.litPrefix = lp0; // …and its literal-prefix bookkeeping (LTM tie-break)
                }
                return false;
            }
            // `|` — longest-token match, two selectable rankers during the v3
            // rollout (LTM-PLAN.md phase 2):
            //
            // RAKUPP_LTM=1 — TRUE LTM: rank by each branch's DECLARATIVE
            // PREFIX via the LtmNfa (one linear scan, no user code, no
            // backtracking), then commit branches in that order with the real
            // engine. Branches whose prefix cannot match the input are not
            // candidates at all; empty-prefix branches rank last but are
            // tried, per S05.
            static const bool ltmMode = ltmModeOn();
            if (ltmMode) {
                LtmNfa* nfa = nullptr;
                LtmExpand ectx;
                ectx.hooks = st.hooks;
                if (st.grammar) st.grammar->ltmExpand(ectx);
                {
                    std::lock_guard<std::mutex> lk(ltmBuildMutex());
                    if (guest_ && st.grammar) {
                        // (this matcher's rules, not those of whichever met the pattern first)
                        auto& slot = st.grammar->guestNfa_[n];
                        if (!slot) slot = LtmNfa::buildForAlt(*this, n, &ectx);
                        nfa = slot.get();
                    }
                    else {
                    if (n->ltmNfa && !n->ltmNfa->stillValid(st.hooks))
                        n->ltmNfa.reset(); // a named rule was re-declared: rebuild
                    if (!n->ltmNfa) n->ltmNfa = LtmNfa::buildForAlt(*this, n, &ectx);
                    nfa = n->ltmNfa.get();
                    }
                }
                if (nfa && !nfa->anyModelGap()) {
                    auto ranked = nfa->rank(st.s, pos);
                    static const bool rankDump = std::getenv("RAKUPP_LTM_RANKDUMP") != nullptr;
                    if (rankDump) {
                        fprintf(stderr, "[rank] pos=%ld kids=%zu:", pos, n->kids.size());
                        for (auto& r : ranked) fprintf(stderr, " b%d end=%ld lit=%ld", r.branch, r.prefixEnd, r.litPrefix);
                        fprintf(stderr, "\n");
                    }
                    for (auto& r : ranked)
                        if (matchNode(n->kids[r.branch].get(), st, pos, k)) return true;
                    return false;
                }
                // fall through to the probe when the NFA could not build OR
                // some branch's prefix ended at a construct the model does
                // not cover yet (subrule expansion is phase 3) — a hybrid,
                // so RAKUPP_LTM=1 is never LESS correct than the probe
            }
            // Default (probe) path: rank by each branch's greedy full-match
            // end. True LTM needs each branch's set of reachable ends;
            // enumerating them (a trivial `return false` continuation) explodes
            // combinatorially on recursive grammars. So probe each branch ONCE for its
            // greedy end (cheap, single descent), snapshotting interpreter side-effects,
            // then commit branches in longest-end-first order with the real continuation.
            // The commit re-runs the winning branch so its captures are singular/live.
            std::shared_ptr<void> snap = (st.hooks && st.hooks->saveState) ? st.hooks->saveState() : nullptr;
            // The probe's `return true` continuation makes capture-setting nodes KEEP their
            // captures; snapshot the match-state containers so probing doesn't leak captures
            // into the commit (which would duplicate them into Arrays).
            auto savedCaps = st.caps; auto savedNamed = st.named;
            auto savedChildren = st.children;
            auto savedReps = st.capReps;
            long savedCapFrom = st.capFrom, savedCapTo = st.capTo, savedFirstCode = st.firstCode, savedLitPrefix = st.litPrefix;
            std::vector<std::pair<long, size_t>> order; // (greedy end, branch index)
            // a branch that reached a skipped method ranks by where it reached
            // it (GrammarMatcher::probeMethodHits_); the outer probe, if any,
            // still sees the furthest such position afterwards
            GrammarMatcher* gmP = st.grammar;
            const long outerMethodPos = gmP ? gmP->probeMethodPos_ : -1;
            long furthestMethodPos = outerMethodPos;
            st.probing++; // …and no user code runs while we are only measuring
            for (size_t i = 0; i < n->kids.size(); i++) {
                long e0 = -1;
                long hits0 = gmP ? gmP->probeMethodHits_ : 0;
                if (gmP) gmP->probeMethodPos_ = -1;
                matchNode(n->kids[i].get(), st, pos, [&](long e) { e0 = e; return true; });
                if (e0 >= 0) order.push_back({e0, i});
                else if (gmP && gmP->probeMethodHits_ != hits0 && gmP->probeMethodPos_ >= pos)
                    order.push_back({gmP->probeMethodPos_, i});
                if (gmP && gmP->probeMethodPos_ > furthestMethodPos) furthestMethodPos = gmP->probeMethodPos_;
            }
            if (gmP) gmP->probeMethodPos_ = furthestMethodPos;
            st.probing--;
            st.caps = std::move(savedCaps); st.named = std::move(savedNamed);
            st.children = std::move(savedChildren);
            st.capReps = std::move(savedReps);
            st.capFrom = savedCapFrom; st.capTo = savedCapTo; st.firstCode = savedFirstCode; st.litPrefix = savedLitPrefix;
            if (snap && st.hooks->restoreState) st.hooks->restoreState(snap);
            std::stable_sort(order.begin(), order.end(),
                             [](const auto& a, const auto& b) { return a.first > b.first; });
            // ---- LTM phase-1 harness (RAKUPP_LTM_DEBUG=1): rank the same
            // branches with the declarative-prefix NFA and report ORDER
            // disagreements with the probe. The probe's answer still decides —
            // this block changes no behavior; it exists to classify every
            // disagreement against the Rakudo oracle before phase 2 wires the
            // NFA in for real (LTM-PLAN.md).
            static const bool ltmDebug = std::getenv("RAKUPP_LTM_DEBUG") != nullptr;
            if (ltmDebug) {
                static std::mutex ltmBuildM;
                LtmNfa* nfa = nullptr;
                LtmExpand ectx;
                ectx.hooks = st.hooks;
                if (st.grammar) st.grammar->ltmExpand(ectx);
                {
                    std::lock_guard<std::mutex> lk(ltmBuildM);
                    if (n->ltmNfa && !n->ltmNfa->stillValid(st.hooks))
                        n->ltmNfa.reset();
                    if (!n->ltmNfa) n->ltmNfa = LtmNfa::buildForAlt(*this, n, &ectx);
                    nfa = n->ltmNfa.get();
                }
                if (nfa) {
                    auto ranked = nfa->rank(st.s, pos);
                    bool differ = ranked.size() != order.size();
                    if (!differ)
                        for (size_t i = 0; i < ranked.size(); i++)
                            if (ranked[i].branch != (int)order[i].second) { differ = true; break; }
                    if (differ) {
                        std::string a, b;
                        for (auto& o : order)  a += std::to_string(o.second) + "@" + std::to_string(o.first) + " ";
                        for (auto& r : ranked) b += std::to_string(r.branch) + "@" + std::to_string(r.prefixEnd) + " ";
                        std::string pv = pat_.size() > 60 ? pat_.substr(0, 60) + "…" : pat_;
                        std::string sv = st.s.size() > 40 ? st.s.substr(0, 40) + "…" : st.s;
                        std::cerr << "[LTM] /" << pv << "/ on \"" << sv << "\" pos " << pos
                                  << "  probe: " << a << " nfa: " << b << "\n";
                    }
                }
            }
            for (auto& pr : order) {
                if (matchNode(n->kids[pr.second].get(), st, pos, k)) return true;
            }
            return false;
        }
        case K::Rep: {
            const Node* child = n->kids[0].get();
            const Node* sep = n->sep.get(); // separator for `X+ % Y` (null if none)
            long mn = n->min, mx = n->max; bool greedy = n->greedy;
            if (!n->repCode.empty() && st.hooks && st.hooks->range) { // `** { … }` runtime bounds
                const auto& params = st.grammar ? st.grammar->currentParams() : kNoParams;
                if (st.grammar) st.grammar->codeFrame = {&st, nullptr, st.startPos};
                const bool reads = rxReadsMatch(n->repCode);
                const RxCursor cur = reads ? cursorOf(this, st, pos) : RxCursor();
                RxCursorHold hold(cur, reads);
                auto rng = st.hooks->range(n->repCode, st.named, params); mn = rng.first; mx = rng.second;
            }
            // FAST PATH: a run of one plain character class (`\w+`, `<[a..z]>**5`,
            // `\d*`) with no separator. Count the run directly, then hand the
            // continuation each length the generic path would try, in its order:
            // only the longest when possessive, longest first when greedy,
            // shortest first when frugal. One table probe per character instead
            // of a matchNode call and a continuation frame. It decides only
            // positions where a character is one ASCII byte — the byte is not
            // `\r` (CRLF is one grapheme) and the next is ASCII, so no combining
            // mark joins it — and hands the whole repetition back otherwise.
            if (!sep && n->repCode.empty() && child->k == K::Class && !child->imark &&
                child->uprop.empty() && child->cpRanges.empty() && child->clusterMembers.empty() &&
                !(child->negate && child->ranges.empty() && child->classFlags.empty() &&
                  child->negClassFlags.empty())) {
                const long slen = (long)st.s.size();
                long run = 0;
                bool decided = true;
                for (long q = pos; mx < 0 || run < mx; q++) {
                    if (q >= slen) break;
                    unsigned char c = (unsigned char)st.s[q];
                    if (c >= 0x80 || c == '\r' || (q + 1 < slen && (unsigned char)st.s[q + 1] >= 0x80)) {
                        decided = false;
                        break;
                    }
                    if (!classMatch(child, (char)c)) break;
                    run++;
                }
                if (decided) {
                    if (run < mn) return false;
                    if (greedy && !n->forceBack && (ratchet_ || n->possessive)) return k(pos + run);
                    if (greedy) {
                        for (long i = run; i >= mn; i--) if (k(pos + i)) return true;
                        return false;
                    }
                    for (long i = mn; i <= run; i++) if (k(pos + i)) return true;
                    return false;
                }
            }
            auto rep = [&](auto&& self, long count, long p) -> bool {
                // match one more `child`, preceded by `sep` on all but the first iteration
                auto matchOne = [&](long q, const FnRef& kk) -> bool {
                    if (count > 0 && sep) {
                        auto viaSep = [&](long sp) { return matchNode(child, st, sp, kk); };
                        return matchNode(sep, st, q, viaSep);
                    }
                    return matchNode(child, st, q, kk);
                };
                // `%%`: after the last item, an optional trailing separator may be
                // consumed — try the continuation with it first (greedy), then without
                auto finish = [&](long q, long itemCount) -> bool {
                    if (sep && n->sepTrail && itemCount > 0) {
                        auto viaK = [&](long sp) { return k(sp); };
                        if (matchNode(sep, st, q, viaK)) return true;
                    }
                    return k(q);
                };
                if (greedy && !n->forceBack && (ratchet_ || n->possessive)) {
                    // possessive: grab as many children as possible (each at its greedy
                    // longest), then commit — never give any back. This is `:ratchet`
                    // token semantics, and it kills exponential partition backtracking.
                    // Apply the separator on every iteration after the first (matchOne's
                    // own `count` check can't be used — it stays fixed at the outer count).
                    //
                    // The grabs' continuation returns true, so each capture they
                    // make STAYS — nothing unwinds it if the continuation below
                    // fails. Left alone, a `||` branch that failed after
                    // `<m>?` handed its `$<m>` to the branch that won, as an extra
                    // list element (issue #98). Mark the capture state first and
                    // put it back on failure.
                    signed char capt = n->repCaptures.load(std::memory_order_relaxed);
                    if (capt < 0) {
                        capt = (subtreeCaptures(child) || subtreeCaptures(sep)) ? 1 : 0;
                        n->repCaptures.store(capt, std::memory_order_relaxed);
                    }
                    struct CapMark {
                        std::vector<std::pair<long, long>> caps;
                        GrammarHooks::NamedMap named;
                        std::vector<std::pair<std::string, size_t>> kids;
                        std::map<int, std::vector<std::pair<long, long>>> reps;
                    };
                    auto takeMark = [&](CapMark& m) {
                        m.caps = st.caps; m.named = st.named; m.reps = st.capReps;
                        m.kids.clear(); m.kids.reserve(st.children.size());
                        for (auto& ce : st.children) m.kids.emplace_back(ce.first, ce.second.size());
                    };
                    auto restoreMark = [&](CapMark& m) {
                        st.caps = std::move(m.caps); st.named = std::move(m.named);
                        st.capReps = std::move(m.reps);
                        // occurrences only ever go on at the END of a name's list,
                        // so cutting each list back to its marked length (and
                        // dropping names that were not there) is an exact undo
                        size_t j = 0;
                        for (auto it = st.children.begin(); it != st.children.end(); ) {
                            while (j < m.kids.size() && m.kids[j].first < it->first) j++;
                            if (j < m.kids.size() && m.kids[j].first == it->first) {
                                it->second.resize(m.kids[j].second);
                                ++it;
                            }
                            else it = st.children.erase(it);
                        }
                    };
                    CapMark mark;
                    if (capt) takeMark(mark);
                    auto unwind = [&]() { if (capt) restoreMark(mark); };
                    int sepCapt = -1;
                    long cnt = count, q = p;
                    while (mx < 0 || cnt < mx) {
                        long np = -1;
                        auto grab = [&](long r) { np = r; return true; };
                        if (cnt > 0 && sep) {
                            // commit the separator at its first (greedy) end even if the
                            // child then fails — matches the pre-FnRef behavior exactly…
                            // but what a separator with no item after it CAPTURED is
                            // not kept: `<w>+ %% <op>` then `<op>?` over "a~b~" has
                            // two ops, not the trailing one twice
                            // (a light mark — the growing lists by LENGTH — taken only
                            // when the separator itself can capture)
                            if (sepCapt < 0) sepCapt = subtreeCaptures(sep) ? 1 : 0;
                            std::vector<std::pair<long, long>> sCaps;
                            GrammarHooks::NamedMap sNamed;
                            std::vector<std::pair<int, size_t>> sReps;
                            std::vector<std::pair<std::string, size_t>> sKids;
                            if (sepCapt) {
                                sCaps = st.caps; sNamed = st.named;
                                for (auto& r : st.capReps) sReps.emplace_back(r.first, r.second.size());
                                for (auto& ce : st.children) sKids.emplace_back(ce.first, ce.second.size());
                            }
                            auto viaSep = [&](long sp) { matchNode(child, st, sp, grab); return true; };
                            matchNode(sep, st, q, viaSep);
                            if (np < 0 && sepCapt) {
                                st.caps = std::move(sCaps); st.named = std::move(sNamed);
                                for (auto it = st.capReps.begin(); it != st.capReps.end(); ) {
                                    auto f = std::find_if(sReps.begin(), sReps.end(),
                                                          [&](const auto& r) { return r.first == it->first; });
                                    if (f == sReps.end()) it = st.capReps.erase(it);
                                    else { it->second.resize(f->second); ++it; }
                                }
                                size_t j = 0;
                                for (auto it = st.children.begin(); it != st.children.end(); ) {
                                    while (j < sKids.size() && sKids[j].first < it->first) j++;
                                    if (j < sKids.size() && sKids[j].first == it->first) { it->second.resize(sKids[j].second); ++it; }
                                    else it = st.children.erase(it);
                                }
                            }
                        } else
                            matchNode(child, st, q, grab);
                        if (np < 0) break;
                        // an EMPTY item still is one — `:r [ $ || x ]` matched once —
                        // and every further one would match empty the same way. Under
                        // a BOUNDED quantifier Rakudo repeats it to the maximum, each
                        // capture recorded: `<same> ** 2..4` is four (rakudo#4752)
                        if (np == q && mx >= 0) { cnt++; continue; }
                        // (a first empty item before a SEPARATOR ends nothing: `<v>* % ','`
                        // over ",a" is an empty item, then "a")
                        if (np == q && sep && cnt == 0) { cnt++; continue; }
                        if (np == q) { if (!sep && cnt < mn) cnt = mn; break; }
                        q = np; cnt++;
                    }
                    if (cnt >= mn && finish(q, cnt)) return true;
                    unwind();
                    return false;
                }
                // A run of one atom (Lit/Any/Class, no separator) in a loop: the
                // recursion below spends a C++ stack frame per repetition, which
                // overflowed on long runs — `/\d+/` over a few million chars, and
                // `.*? 'Hello'` with the Hello 500,000 characters on (#250). An
                // atom matches exactly one way per position, so iterating is the
                // same search: greedy tries what follows longest first (out of
                // line, for its buffer of stops), frugal after 0, 1, 2, … atoms.
                const bool atom = !sep && (child->k == K::Lit || child->k == K::Any || child->k == K::Class);
                if (atom && greedy) return repAtomGreedy(n, mn, mx, count, p, st, k);
                if (atom) {
                    for (long q = p, c = count;; ) {
                        if (c >= mn && k(q)) return true;
                        if (mx >= 0 && c >= mx) return false;
                        long np = -1;
                        matchNode(child, st, q, [&](long r) { np = r; return true; });
                        if (np < 0) return false;
                        if (np == q && (mx < 0 || p5_))                    // as `more` below
                            return p5_ && c + 1 >= mn && k(np);
                        q = np; c++;
                    }
                }
                // Past the 256th iteration of any other run, the search goes on
                // in a loop over an explicit stack of iterations (repDeep): the
                // recursion below costs several C++ frames an iteration, and a
                // million records overflowed even the main thread's 1 GiB (#250).
                constexpr long kDeepRep = 256;
                if (count == kDeepRep) return repDeep(n, mn, mx, count, p, st, k);
                if (greedy) {
                    if (mx < 0 || count < mx) {
                        auto more = [&](long np) {
                            // (a zero-width iteration under a BOUNDED quantifier is one
                            // more, as Rakudo counts them: `<same> ** 2..4`, rakudo#4752;
                            // so is a first one with a separator to come)
                            if (np != p || (mx >= 0 && !p5_) || (sep && count == 0)) return self(self, count + 1, np);
                            // zero-width child match: Perl admits it as ONE final
                            // iteration — `(]*)?\1` participates with an empty
                            // capture (re_tests 1327). Raku rejects it under `*` and `+`.
                            return p5_ && count + 1 >= mn && finish(np, count + 1);
                        };
                        if (matchOne(p, more)) return true;
                    }
                    if (count >= mn) return finish(p, count);
                    return false;
                } else {
                    if (count >= mn && finish(p, count)) return true;
                    if (mx < 0 || count < mx) {
                        auto more = [&](long np) {
                            if (np != p || (mx >= 0 && !p5_) || (sep && count == 0)) return self(self, count + 1, np);
                            return p5_ && count + 1 >= mn && finish(np, count + 1);
                        };
                        return matchOne(p, more);
                    }
                    return false;
                }
            };
            return rep(rep, 0, pos);
        }
        case K::Group: {
            const Node* child = n->kids[0].get();
            int ci = n->capIndex;
            // An unnamed capture that captured something of its own records
            // itself under its synthetic key, so one code path scopes both kinds.
            const std::string& cn = n->capName.empty() ? n->scopeKey : n->capName;
            const bool synth = n->capName.empty();
            // For a capture-scoping group: how many occurrences each name had on
            // the way IN. Anything past that count when the child is done was
            // matched inside this group and belongs to it.
            std::vector<std::pair<std::string, size_t>> pre;
            if (n->nestNames && !cn.empty()) {
                pre.reserve(st.children.size());
                for (auto& ce : st.children) pre.emplace_back(ce.first, ce.second.size());
            }
            // (a `make` in it is its own: `$0.made`, not `$/.made`)
            std::shared_ptr<const void> around;
            if (n->nestNames) around.swap(st.made);
            const bool matched = matchNode(child, st, pos, [&](long np) -> bool {
                const std::shared_ptr<const void> own = n->nestNames ? std::exchange(st.made, around) : nullptr;
                std::pair<long,long> savedC{-1,-1}, savedN{-1,-1}; bool hadN = false;
                // what this group took out of the enclosing scope, kept so a
                // backtrack over it puts everything back exactly as it was
                std::vector<std::pair<std::string, std::vector<ParseNode>>> taken;
                std::vector<std::pair<std::string, std::pair<long, long>>> takenNamed;
                if (ci >= 0 && ci < (long)st.caps.size()) { savedC = st.caps[ci]; st.caps[ci] = {pos, np}; }
                // a capture under a repetition quantifier collates every occurrence
                // into a list (`(\d)+` → $0 is an Array), matching Rakudo
                if (n->listCap && ci >= 0) st.capReps[ci].push_back({pos, np});
                if (!cn.empty()) {
                    // A synthetic key stands for a NUMBER, so it never joins the
                    // named captures — only the child map, which presentation
                    // reads back by `capLocal`.
                    if (!synth) {
                        hadN = st.named.count(cn); if (hadN) savedN = st.named[cn]; st.named[cn] = {pos, np};
                    }
                    // also collate the occurrence (empty name = plain capture, not a rule),
                    // so a capture repeated under a quantifier yields a list like Rakudo's
                    ParseNode leaf; leaf.from = pos; leaf.to = np;
                    leaf.capLocal = n->capLocal; leaf.made = own;
                    // This capture's OWN positional children, in its own numbering:
                    // the spans are already in the flat slots, which stay as they
                    // are — nothing reads them for presentation but this.
                    if (!n->scopeCaps.empty()) {
                        leaf.caps.assign(n->scopeCaps.size(), {-1, -1});
                        std::set<int> lcaps;
                        std::map<int, std::vector<std::pair<long, long>>> lreps;
                        for (size_t i = 0; i < n->scopeCaps.size(); i++) {
                            int g = n->scopeCaps[i];
                            if (g < 0 || g >= (long)st.caps.size()) continue;
                            leaf.caps[i] = st.caps[g];
                            if (!listCaps_.count(g)) continue;
                            lcaps.insert((int)i);            // `( (a)+ )` — the inner is a list
                            auto rit = st.capReps.find(g);
                            if (rit != st.capReps.end()) lreps[(int)i] = rit->second;
                        }
                        if (!lcaps.empty()) {
                            leaf.listCaps = std::make_shared<const std::set<int>>(std::move(lcaps));
                            leaf.capReps = std::make_shared<const std::map<int, std::vector<std::pair<long, long>>>>(std::move(lreps));
                        }
                    }
                    // A capture-scoping group takes the names matched inside it
                    // out of the enclosing match and hangs them off itself —
                    // `$<header>=( $<lang>=… )` answers `$<header><lang>`, and
                    // nothing at the top level (Rakudo's shape; reading the
                    // header's own parameters off the header is what every
                    // document weaver does with such a pattern).
                    if (n->nestNames) {
                        auto preCount = [&](const std::string& nm) -> size_t {
                            for (auto& p : pre) if (p.first == nm) return p.second;
                            return 0;
                        };
                        std::shared_ptr<ChildMap> kids;
                        for (size_t i = 0; i < st.children.size(); ) {
                            auto ent = st.children.begin() + i;
                            size_t b = preCount(ent->first);
                            if (ent->first == cn || ent->second.size() <= b) { i++; continue; }
                            if (!kids) kids = std::make_shared<ChildMap>();
                            std::vector<ParseNode> mine(ent->second.begin() + b, ent->second.end());
                            leaf.named[ent->first] = {mine.back().from, mine.back().to};
                            for (auto& one : mine) (*kids)[ent->first].push_back(one);
                            taken.push_back({ent->first, std::move(mine)});
                            ent->second.resize(b);
                            auto nit = st.named.find(ent->first);
                            if (nit != st.named.end()) {
                                takenNamed.push_back({ent->first, nit->second});
                                // an occurrence from BEFORE this group survives, and
                                // the top-level span goes back to it
                                if (b) nit->second = {ent->second.back().from, ent->second.back().to};
                                else st.named.erase(nit);
                            }
                            if (b) { i++; continue; }
                            st.children.erase(ent);
                        }
                        if (kids) { leaf.kids = kids; leaf.listNames = listNames_; }
                    }
                    // `$<value>=<value-sq>` — a named group wrapping a SUBRULE keeps that
                    // subrule's own tree, so `$<value><val>` still reaches inside. A bare
                    // span would drop it: XML's attribute rule captures single-quoted
                    // values exactly this way.
                    // The wrapped subrule recorded its own node over exactly this span;
                    // find it by span rather than by walking the AST, which the sigspace
                    // forms wrap in a Seq.
                    // (Not for a capture-scoping group: there the subrule is a CHILD of
                    // the capture — `$<params><rule>` — which the pass above put in place.)
                    // (Nor for a BRACKET group, `$<x>=[<al>]`: the subrule there is the
                    // ENCLOSING match's, and `$<x>` is a plain span — Rakudo's shape.)
                    const Node* bc = child;   // (through a `[…]:` ratchet's one-time wrapper)
                    while (bc && (bc->k == K::Rep || bc->k == K::Seq) && bc->kids.size() == 1 &&
                           (bc->k == K::Seq || (bc->min == 1 && bc->max == 1))) bc = bc->kids[0].get();
                    const bool bracketAlias = bc && bc->k == K::Group && bc->capIndex < 0 && bc->capName.empty();
                    if (!n->nestNames && !bracketAlias) for (auto& ce : st.children) {
                        if (ce.first == cn || ce.second.empty()) continue;
                        const ParseNode& sub = ce.second.back();
                        if (sub.from != pos || sub.to != np) continue;
                        if (!sub.kids && sub.named.empty() && sub.caps.empty() && !sub.made) continue;
                        leaf.name = cn;   // it stands for a rule now, not a bare span
                        leaf.kids = sub.kids; leaf.made = sub.made;
                        leaf.named = sub.named;
                        leaf.caps = sub.caps;
                        leaf.listNames = sub.listNames;
                        break;
                    }
                    st.children[cn].push_back(std::move(leaf));
                }
                if (k(np)) return true;
                if (ci >= 0 && ci < (long)st.caps.size()) st.caps[ci] = savedC;
                if (n->listCap && ci >= 0) {
                    auto it = st.capReps.find(ci);
                    if (it != st.capReps.end()) { it->second.pop_back(); if (it->second.empty()) st.capReps.erase(it); }
                }
                if (!cn.empty()) {
                    if (!synth) { if (hadN) st.named[cn] = savedN; else st.named.erase(cn); }
                    st.children[cn].pop_back();
                    if (st.children[cn].empty()) st.children.erase(cn);
                    // …and everything this group scoped out goes back where it was
                    for (auto& t : taken)
                        for (auto& one : t.second) st.children[t.first].push_back(one);
                    for (auto& t : takenNamed) st.named[t.first] = t.second;
                }
                if (n->nestNames) st.made = own;
                return false;
            });
            if (!matched && n->nestNames) st.made = std::move(around);
            return matched;
        }
    }
    return false;
}

// A greedy run of one atom (Lit/Any/Class, no separator) for matchNode's `rep`:
// grab as far as it goes, keeping the position after each atom, then try what
// follows longest first. Out of line, so its buffer of stops is not in every
// frame of the recursion that calls it. The buffer holds the common short run
// with ZERO heap allocation (the regex hot path is many tiny matches); only a
// long run spills to the heap.
[[gnu::noinline]]
bool Regex::repAtomGreedy(const Node* n, long mn, long mx, long count, long p,
                          MState& st, const FnRef& k) const {
    const Node* child = n->kids[0].get();
    constexpr int INLINE = 512;
    long inlineStops[INLINE];
    int ni = 0;
    std::vector<long> spill;
    inlineStops[ni++] = p;
    long q = p, c = count;
    while (mx < 0 || c < mx) {
        long np = -1;
        matchNode(child, st, q, [&](long r) { np = r; return true; });
        if (np < 0 || np == q) break; // no more / zero-width
        q = np; c++;
        if (ni < INLINE) inlineStops[ni++] = q; else spill.push_back(q);
    }
    long nStops = ni + (long)spill.size();
    for (long i = nStops - 1; i >= 0; i--) { // greedy: longest first
        long posAt = i < ni ? inlineStops[i] : spill[i - ni];
        if (count + i >= mn && k(posAt)) return true;
    }
    return false;
}

// Can a match of `n` from one position end in one place only? Then a run that
// backtracks into an iteration of it knows, without matching it again, that
// there is no other way. Anything not understood answers no.
bool Regex::singleEnd(const Node* n) const {
    if (!n) return true;
    switch (n->k) {
        case K::Lit: case K::Any: case K::Class: case K::AnchorStart: case K::AnchorEnd:
        case K::WBLeft: case K::WBRight: case K::Nop: case K::Look: case K::Code:
        case K::CapStart: case K::CapEnd:
            return true;
        case K::Seq: case K::Group:
            for (auto& kd : n->kids) if (!singleEnd(kd.get())) return false;
            return true;
        case K::Rep: // possessive, or a fixed count of something that ends in one place
            if (!n->repCode.empty() || (n->sep && n->sepTrail)) return false;
            if (n->greedy && !n->forceBack && (ratchet_ || n->possessive)) return true;
            return n->min == n->max && singleEnd(n->kids[0].get()) && singleEnd(n->sep.get());
        default: // Alt, Conj, Subrule, VarMatch, CondRef
            return false;
    }
}

// A repetition's run past its kDeepRep-th iteration, for matchNode's `rep`
// (#250). The recursion there spends several C++ frames an iteration, and a
// million records overflowed even the main thread's 1 GiB; from here on the
// same search goes on in a loop over an explicit stack of iterations, in the
// recursion's order. Greedy: one more iteration, each of the child's matches in
// turn, deepest first, and what follows only when no iteration more can match.
// Frugal: what follows first, then one more iteration. A frame is where an
// iteration starts, how many of the child's matches from there have been tried,
// and the capture state on the way in. Going back into a frame asks the child
// for its next match by matching it again and passing over the ones tried —
// unless the child can end in one place only, and has no next match to give.
//
// A frame's capture state is kept as values (the flat slots, the named spans,
// `<( )>`) and as lengths (the occurrence lists, which only grow at their end),
// so going back to a frame undoes exactly what the iterations after it did.
// What the recursion does not undo when it backtracks (the LTM bookkeeping in
// firstCode and litPrefix) is not undone here either.
[[gnu::noinline]]
bool Regex::repDeep(const Node* n, long mn, long mx, long c0, long p0,
                    MState& st, const FnRef& k) const {
    const Node* child = n->kids[0].get();
    const Node* sep = n->sep.get(); // every iteration here is past the first, so it has one
    const bool greedy = n->greedy;
    auto finish = [&](long q, long cnt) -> bool { // `%%`: a trailing separator first
        if (sep && n->sepTrail && cnt > 0) {
            auto viaK = [&](long sp) { return k(sp); };
            if (matchNode(sep, st, q, viaK)) return true;
        }
        return k(q);
    };
    // the end of the alt-th way (from 0) one more iteration matches from q, or -1
    auto nth = [&](long q, long alt) -> long {
        long seen = 0, got = -1;
        auto pick = [&](long r) { if (seen++ < alt) return false; got = r; return true; };
        if (sep) {
            auto viaSep = [&](long sp) { return matchNode(child, st, sp, pick); };
            matchNode(sep, st, q, viaSep);
        } else
            matchNode(child, st, q, pick);
        return got;
    };
    const bool single = singleEnd(child) && singleEnd(sep);
    signed char capt = n->repCaptures.load(std::memory_order_relaxed);
    if (capt < 0) {
        capt = (subtreeCaptures(child) || subtreeCaptures(sep)) ? 1 : 0;
        n->repCaptures.store(capt, std::memory_order_relaxed);
    }
    struct Frame {
        long p, alt; bool done;
        long capFrom, capTo;
        size_t caps, named, reps, kids; // where its marks begin in the books below
    };
    std::vector<Frame> fr;
    std::vector<std::pair<long, long>> bCaps;
    std::vector<std::pair<std::string, std::pair<long, long>>> bNamed;
    std::vector<std::pair<int, size_t>> bReps;
    std::vector<std::pair<std::string, size_t>> bKids;
    // Frugal over a child that ends in one place goes back to no frame but the
    // first, so only the first keeps books.
    const bool books = capt && (greedy || !single);
    auto push = [&](long p) {
        fr.push_back({p, 0, false, st.capFrom, st.capTo, bCaps.size(), bNamed.size(), bReps.size(), bKids.size()});
        if (!books && !(capt && fr.size() == 1)) return;
        bCaps.insert(bCaps.end(), st.caps.begin(), st.caps.end());
        for (auto& e : st.named) bNamed.emplace_back(e.first, e.second);
        for (auto& e : st.capReps) bReps.emplace_back(e.first, e.second.size());
        for (auto& e : st.children) bKids.emplace_back(e.first, e.second.size());
    };
    auto restore = [&](size_t i) {
        const Frame& f = fr[i];
        st.capFrom = f.capFrom; st.capTo = f.capTo;
        if (!capt) return;
        const bool last = i + 1 == fr.size();
        st.caps.assign(bCaps.begin() + (long)f.caps, bCaps.begin() + (long)(last ? bCaps.size() : fr[i + 1].caps));
        st.named.clear();
        for (size_t j = f.named, e = last ? bNamed.size() : fr[i + 1].named; j < e; j++)
            st.named[bNamed[j].first] = bNamed[j].second;
        // a list cut back to its length then; one that was not there, dropped
        size_t j = f.reps, e = last ? bReps.size() : fr[i + 1].reps;
        for (auto it = st.capReps.begin(); it != st.capReps.end(); ) {
            while (j < e && bReps[j].first < it->first) j++;
            if (j < e && bReps[j].first == it->first) { it->second.resize(bReps[j].second); ++it; }
            else it = st.capReps.erase(it);
        }
        j = f.kids; e = last ? bKids.size() : fr[i + 1].kids;
        for (auto it = st.children.begin(); it != st.children.end(); ) {
            while (j < e && bKids[j].first < it->first) j++;
            if (j < e && bKids[j].first == it->first) { it->second.resize(bKids[j].second); ++it; }
            else it = st.children.erase(it);
        }
    };
    auto pop = [&]() {
        const Frame& f = fr.back();
        bCaps.resize(f.caps); bNamed.resize(f.named); bReps.resize(f.reps); bKids.resize(f.kids);
        fr.pop_back();
    };
    push(p0);
    bool dirty = false;       // the state is not that of the frame on top
    bool skipFinish = false;  // the search's first `what follows` was already tried
    // Greedy, over a child that runs no code: first the recursion's own first
    // attempt with no books kept — every iteration's first match, as deep as it
    // goes, then what follows — so a run that matches costs what it did. If
    // what follows fails, the search starts over from the frame on the way in;
    // its first descent is this one, so its first `what follows` is not tried
    // again. (A child that runs code walks once, keeping books.)
    if (greedy && !hasEffects(child) && !hasEffects(sep)) {
        long c = c0, q = p0;
        bool zeroWidth = false;
        while (mx < 0 || c < mx) {
            long np = nth(q, 0);
            if (np < 0) break;
            if (np == q && mx >= 0 && !p5_) { c++; continue; } // (a bounded zero-width run repeats to its max)
            if (np == q) { zeroWidth = true; break; } // (the search below decides)
            q = np; c++;
        }
        if (!zeroWidth && c >= mn) {
            if (finish(q, c)) return true;
            skipFinish = true;
        }
        dirty = c != c0 || zeroWidth;
    }
    if (!greedy && c0 >= mn && finish(p0, c0)) return true;
    for (;;) {
        long c = c0 + (long)fr.size() - 1;
        if (!fr.back().done && (mx < 0 || c < mx)) {
            if (dirty) { restore(fr.size() - 1); dirty = false; }
            long e = nth(fr.back().p, fr.back().alt);
            if (e >= 0) {
                fr.back().alt++;
                if (single) fr.back().done = true;
                // (a zero-width iteration under a BOUNDED quantifier is one more,
                // as Rakudo counts them: rakudo#4752)
                if (e != fr.back().p || (mx >= 0 && !p5_)) {
                    push(e);
                    if (!greedy && c + 1 >= mn && finish(e, c + 1)) return true;
                    continue;
                }
                // a zero-width match under `*` or `+`: Perl admits it as ONE
                // final iteration, Raku never (as `more` in matchNode)
                dirty = true;
                if (p5_ && c + 1 >= mn && finish(e, c + 1)) return true;
                continue;
            }
            fr.back().done = true; // no more ways from here; the child put things back
        }
        if (greedy && c >= mn) {
            if (skipFinish) skipFinish = false;
            else {
                if (dirty) { restore(fr.size() - 1); dirty = false; }
                if (finish(fr.back().p, c)) return true;
            }
        }
        if (fr.size() == 1) {
            if (dirty) restore(0);
            return false;
        }
        pop();
        dirty = true;
    }
}

// Call an inline sub-pattern (`<$var>` / `<alias=$var>`) as a subrule: match it in
// a FRESH frame, then — when the assertion is aliased — record that frame as one
// nested sub-match under the alias before running the caller's continuation. The
// same shape as GrammarMatcher::matchSubMeta's non-ratchet path, minus the rule
// table: `k` is threaded through, so the caller can still backtrack into the callee.
bool Regex::matchInlineSub(const Node* n, const Regex* re, MState& st, long pos, const FnRef& k,
                           const std::string* capKeyOverride, const std::string* alsoName) const {
    regexStackCheck();
    MState sub{st.s, std::vector<std::pair<long, long>>(re->ncaps(), {-1, -1}), {}, {}, st.resolver, st.grammar};
    sub.hooks = st.hooks; sub.lexNames = st.lexNames; sub.curSym = st.curSym;
    sub.startPos = pos; sub.probing = st.probing; sub.probeAbove = st.probeAbove; sub.steps = st.steps;
    // Under a probe the rules the callee calls fire nothing, as anywhere else
    // (the frame is the caller's own level, so it is told about the probe
    // above too). And what they matched is not in the caller's tree unless
    // the call is aliased, so nothing could fire them later from a memo: the
    // rule that made this call is matched again when it is called for real.
    if ((st.probing || st.probeAbove) && st.grammar) st.grammar->probeMethodHits_++;
    const std::string& capKey = capKeyOverride ? *capKeyOverride : n->ruleName;
    auto done = [&](long end) -> bool {
        if (!n->ruleCapture || capKey.empty()) return k(end);
        // a `<( … )>` inside the callee trims what the SUB-MATCH reports
        long cf = sub.capFrom >= 0 ? sub.capFrom : pos, ct = sub.capTo >= 0 ? sub.capTo : end;
        ParseNode pn; pn.name = capKeyOverride ? n->ruleName : capKey; pn.from = cf; pn.to = ct;
        pn.named = sub.named; pn.made = sub.made;
        if (!sub.children.empty()) pn.kids = std::make_shared<const ChildMap>(sub.children);
        pn.listNames = re->listNamesPtr();
        localizeNode(re, pn, sub.caps, sub.capReps);
        bool had = st.named.count(capKey);
        auto saved = had ? st.named[capKey] : std::pair<long, long>{-1, -1};
        // `<alias=rule>` records under the rule name too (see the resolver path)
        bool had2 = alsoName && st.named.count(*alsoName);
        auto saved2 = had2 ? st.named[*alsoName] : std::pair<long, long>{-1, -1};
        if (alsoName) { pn.aliasId = newAliasId(); st.named[*alsoName] = {cf, ct}; st.children[*alsoName].push_back(pn); }
        st.named[capKey] = {cf, ct};
        st.children[capKey].push_back(std::move(pn)); // repeated calls collate into a list
        if (k(end)) return true;
        st.children[capKey].pop_back();               // backtrack: drop this occurrence
        if (st.children[capKey].empty()) st.children.erase(capKey);
        if (had) st.named[capKey] = saved; else st.named.erase(capKey);
        if (alsoName) {
            st.children[*alsoName].pop_back(); if (st.children[*alsoName].empty()) st.children.erase(*alsoName);
            if (had2) st.named[*alsoName] = saved2; else st.named.erase(*alsoName);
        }
        return false;
    };
    // Written under :ratchet (a `token`, a `rule`), the call commits to the
    // callee's first match, as a call of a named rule does: `<{ '\d+' }> \d`
    // in a token does not match "123".
    bool ok;
    if (n->noBack) {
        long first = -1;
        ok = re->matchNode(re->root(), sub, pos, [&](long end) -> bool { first = end; return true; }) && done(first);
    }
    else ok = re->matchNode(re->root(), sub, pos, done);
    // the step budget is the whole match's, not this frame's — and the caller's
    // continuation ran INSIDE the callee's match, so take whichever counted further
    st.steps = std::max(st.steps, sub.steps);
    return ok;
}

bool Regex::search(const std::string& subject, long startPos, RxMatch& out) const {
    return search(subject, startPos, out, nullptr);
}

bool Regex::search(const std::string& subject, long startPos, RxMatch& out, const SubResolver& r,
                   const std::set<std::string>* lexNames, const GrammarHooks* hooks) const {
    if (!ok_ || !root_) return false;
    // a literal every match contains, and the subject has none from here on
    if (reqLitAbsent(subject, startPos)) return false;
    // ONE match state for the whole search, reset field by field before each
    // attempt — exactly the state a fresh one starts with. Building (and
    // destroying) it per start position was a quarter of a long scan's time.
    MState st{subject, std::vector<std::pair<long, long>>(ncaps_, {-1, -1}), {}, {}, r ? &r : nullptr, nullptr};
    st.lexNames = lexNames;
    st.hooks = hooks ? hooks : runHooks; // standalone matches may still run {…} blocks
    if (!searchIn(st, startPos, out.from, out.to)) return false;
    out.matched = true;
    out.caps = std::move(st.caps); out.named = std::move(st.named);
    out.children = std::move(st.children); out.capReps = std::move(st.capReps); out.made = std::move(st.made);
    out.listCaps = listCaps_; out.listNames = listNames_; out.hashNames = hashNames_;
    localizeCaps(out.caps, out.listCaps, out.capReps);
    return true;
}

bool Regex::searchSpan(const std::string& subject, long startPos, long& from, long& to) const {
    if (!ok_ || !root_ || reqLitAbsent(subject, startPos)) return false;
    MState st{subject, std::vector<std::pair<long, long>>(ncaps_, {-1, -1}), {}, {}, nullptr, nullptr};
    return searchIn(st, startPos, from, to);
}

bool Regex::searchIn(MState& st, long startPos, long& from, long& to) const {
    const std::string& subject = st.s;
    int64_t budget = 0; // shared across start positions: a whole search is bounded, not each attempt
    // Attempts start on GRAPHEME boundaries: a match never begins inside a
    // character, so `"\c[SYRIAC ABBREVIATION MARK, ARABIC NUMBER SIGN]"` — one
    // grapheme — has no ARABIC NUMBER SIGN to find. ASCII steps by one byte,
    // and so does any character before one that cannot join it (ASCII, or a
    // character below U+0300 — lead bytes C2..CB); a two-byte character below
    // U+0600 is no Prepend either, so it steps whole the same way.
    auto nextStart = [&](long p) -> long {
        long n = (long)subject.size();
        if (p >= n) return p + 1;
        auto free = [&](long q) {
            if (q >= n) return true;
            unsigned char b = (unsigned char)subject[q];
            return b < 0x80 || (b >= 0xC2 && b <= 0xCB);
        };
        unsigned char c = (unsigned char)subject[p];
        if (c < 0x80 && c != '\r' && free(p + 1)) return p + 1;
        if (c >= 0xC2 && c <= 0xD7 && free(p + 2)) return p + 2;
        long e = (long)uniClusterEndUtf8(subject, (size_t)p, (size_t)n);
        return e > p ? e : p + 1;
    };
    const long slen = (long)subject.size();
    bool fresh = true;
    for (long start = startPos; start <= slen; start = nextStart(start)) {
        // positions whose byte cannot begin a match: stepped over, grapheme by
        // grapheme as before, without an attempt (and the end of the subject,
        // which has no byte, cannot begin a non-empty match)
        if (pfFirstOn_) {
            // one possible first byte: memchr jumps to the next one. A hit is
            // taken only where it is certainly a grapheme boundary — after an
            // ASCII character other than a CR before an LF, which nothing
            // joins (no Prepend or CR is ASCII but CR) — and otherwise the
            // stepping below goes on from here, as without the jump.
            if (pfSingle_ >= 0 && start < slen && (unsigned char)subject[start] != (unsigned char)pfSingle_) {
                const void* q = std::memchr(subject.data() + start, pfSingle_, (size_t)(slen - start));
                if (!q) break;
                const long qi = (long)(static_cast<const char*>(q) - subject.data());
                const unsigned char pb = (unsigned char)subject[qi - 1];
                if (pb < 0x80 && !(pb == '\r' && pfSingle_ == '\n')) start = qi;
            }
            while (start < slen && !pfStart((unsigned char)subject[start])) start = nextStart(start);
            if (start >= slen) break;
        }
        if (!fresh) {
            st.caps.assign((size_t)ncaps_, {-1, -1});
            if (!st.named.empty()) st.named.clear();
            if (!st.children.empty()) st.children.clear();
            if (!st.capReps.empty()) st.capReps.clear();
            st.capFrom = st.capTo = -1;
            st.curSym = nullptr;
            st.firstCode = -1;
            st.probing = st.probeAbove = 0;
            st.litPrefix = -1;
            st.aliasMoreDone = nullptr;
        }
        fresh = false;
        st.startPos = start;  // where THIS attempt began — the `$/` a `{…}` block sees
        st.steps = budget;
        long endPos = -1;
        try {
            if (matchNode(root_.get(), st, start, [&](long e) { endPos = e; return true; })) {
                from = st.capFrom >= 0 ? st.capFrom : start; to = st.capTo >= 0 ? st.capTo : endPos;
                return true;
            }
        } catch (const StepLimitExceeded&) { return false; } // pathological pattern: give up (no match)
        budget = st.steps;
    }
    return false;
}

std::vector<RxMatch> Regex::searchExhaustive(const std::string& subject, const SubResolver& r,
                                             const std::set<std::string>* lexNames,
                                             const GrammarHooks* hooks) const {
    std::vector<RxMatch> results;
    if (!ok_ || !root_) return results;
    int64_t budget = 0;
    if (reqLitAbsent(subject, 0)) return results;
    for (long start = 0; start <= (long)subject.size(); start++) {
        if (pfFirstOn_ && (start >= (long)subject.size() || !pfStart((unsigned char)subject[start]))) continue;
        MState st{subject, std::vector<std::pair<long, long>>(ncaps_, {-1, -1}), {}, {}, r ? &r : nullptr, nullptr};
        st.lexNames = lexNames;
        st.hooks = hooks ? hooks : runHooks;
        st.startPos = start;
        st.steps = budget;
        try {
            // A `false`-returning continuation records the match then forces the
            // engine to keep backtracking, so EVERY reachable end is enumerated.
            matchNode(root_.get(), st, start, [&](long e) -> bool {
                RxMatch out;
                out.matched = true; out.from = st.capFrom >= 0 ? st.capFrom : start; out.to = st.capTo >= 0 ? st.capTo : e;
                out.caps = st.caps; out.named = st.named;
                out.children = st.children; out.capReps = st.capReps; out.made = st.made;
                out.listCaps = listCaps_; out.listNames = listNames_; out.hashNames = hashNames_;
                localizeCaps(out.caps, out.listCaps, out.capReps);
                results.push_back(std::move(out));
                return false;
            });
        } catch (const StepLimitExceeded&) { break; }
        budget = st.steps;
    }
    return results;
}

bool Regex::matchAt(const std::string& subject, long pos, RxMatch& out, const SubResolver& r,
                    const std::set<std::string>* lexNames, const GrammarHooks* hooks) const {
    if (!ok_ || !root_) return false;
    MState st{subject, std::vector<std::pair<long, long>>(ncaps_, {-1, -1}), {}, {}, r ? &r : nullptr, nullptr};
    st.lexNames = lexNames;
    st.hooks = hooks ? hooks : runHooks; // a `my regex` subrule still runs its {…} blocks (same as search)
    st.startPos = pos;   // where this anchored attempt begins — the `$/` a block sees
    long endPos = -1;
    try {
        if (matchNode(root_.get(), st, pos, [&](long e) { endPos = e; return true; })) {
            out.matched = true; out.from = st.capFrom >= 0 ? st.capFrom : pos; out.to = st.capTo >= 0 ? st.capTo : endPos;
            out.caps = st.caps; out.named = st.named;
            out.children = st.children; out.capReps = st.capReps; out.made = st.made; out.listCaps = listCaps_; out.listNames = listNames_; out.hashNames = hashNames_;
            localizeCaps(out.caps, out.listCaps, out.capReps);
            return true;
        }
    } catch (const StepLimitExceeded&) { return false; }
    return false;
}

bool rxReadsMatch(const std::string& e) {
    for (size_t i = e.find_first_of("$@%"); i != std::string::npos; i = e.find_first_of("$@%", i + 1)) {
        const unsigned char c = i + 1 < e.size() ? (unsigned char)e[i + 1] : 0;
        if (c == '/' || c == '<' || c == '(' || c == 0xC2 || ascii::isdigit(c)) return true;   // (0xC2 begins `¢` and `«`)
    }
    return false;
}
bool readsMade(const std::string& e) { return e.find(".made") != std::string::npos || e.find(".ast") != std::string::npos; }
const RxCursor*& rxCursor() { static thread_local const RxCursor* c = nullptr; return c; }
RxCursor Regex::cursorOf(const Regex* rx, const MState& st, long pos) {
    RxCursor c;
    c.from = st.startPos; c.to = pos;
    c.named = &st.named; c.caps = &st.caps;
    c.cc.children = &st.children; c.cc.capReps = &st.capReps;
    c.cc.made = const_cast<std::shared_ptr<const void>*>(&st.made);
    if (rx) { c.cc.listCaps = rx->listCapsPtr(); c.cc.listNames = rx->listNamesPtr(); }
    return c;
}

// ---- GrammarMatcher: backtrackable grammar engine ------------------------------

// Resolve a `\c[…]` character name: full Unicode name, common control abbreviation, or number.
static int32_t namedCp(const std::string& nm) {
    // a decimal first: no character's name starts with a digit, and `\c65` /
    // `<[\c32..\c126]>` must not need the name table (--slim cuts it)
    if (!nm.empty() && ascii::isdigit((unsigned char)nm[0])) return (int32_t)uniEscapeNumber(nm);   // (`0x41` too)
    int32_t cp = uniCharByName(nm);
    if (cp >= 0) return cp;
    // names are case-insensitive, as in a string: `/\c[combining ring above]/` (rakudo#5799)
    { std::string up = nm; for (auto& ch : up) ch = (char)ascii::toupper((unsigned char)ch);
      if (up != nm && (cp = uniCharByName(up)) >= 0) return cp; }
    static const std::map<std::string, int> ab = {
        {"NUL",0},{"SOH",1},{"STX",2},{"ETX",3},{"EOT",4},{"ENQ",5},{"ACK",6},{"BEL",7},
        {"BS",8},{"HT",9},{"TAB",9},{"LF",0x0A},{"VT",0x0B},{"FF",0x0C},{"CR",0x0D},
        {"SO",0x0E},{"SI",0x0F},{"ESC",0x1B},{"FS",0x1C},{"GS",0x1D},{"RS",0x1E},{"US",0x1F},
        {"SP",0x20},{"SPACE",0x20},{"DEL",0x7F},{"NEL",0x85},{"NBSP",0xA0},
    };
    auto it = ab.find(nm); if (it != ab.end()) return it->second;
    return -1;
}

static std::string gmQuoteMeta(const std::string& s) {
    std::string out;
    for (char c : s) {
        // whitespace is insignificant in a Raku regex — escape it so substituted
        // values (e.g. a space-valued indent) match literally
        if (c == ' ') { out += "\\ "; continue; }
        if (c == '\t') { out += "\\t"; continue; }
        if (c == '\n') { out += "\\n"; continue; }
        if (c == '\r') { out += "\\r"; continue; }
        if (std::strchr(".?*+^$()[]{}|\\<>-", c)) out += '\\';
        out += c;
    }
    return out;
}

std::string GrammarMatcher::evalArg(const std::string& e0) const {
    std::string e = e0;
    auto l = e.find_first_not_of(" \t"); if (l == std::string::npos) return "";
    auto r = e.find_last_not_of(" \t"); e = e.substr(l, r - l + 1);
    { bool inq = false; char q = 0;
      for (size_t i = 0; i < e.size(); i++) { char c = e[i];
          if (inq) { if (c == q) inq = false; }
          else if (c == '\'' || c == '"') { inq = true; q = c; }
          else if (c == '~') return rxArgStr(evalArg(e.substr(0, i))) + rxArgStr(evalArg(e.substr(i + 1))); } }
    if (e.empty()) return "";
    if (e[0] == '$') {
        if (!scope_.empty()) {
            auto it = scope_.back().find(e);
            // …except the entry rule's parameter bound by `.parse(args => …)`:
            // it has no text here, and the interpreter holds its real value
            if (it != scope_.back().end() && !(scope_.size() == 1 && it->second.empty() && hooks.argVal))
                return it->second;
        }
        // a `:my`/runtime var or an expression — ask the interpreter, which
        // keeps the value's type
        if (hooks.argVal) return hooks.argVal(e, currentParams());
        if (hooks.str) return hooks.str(e, {}, currentParams());
        return "";
    }
    if (e[0] == '\'' || e[0] == '"') {
        size_t i = 1; std::string o;
        for (; i < e.size() && e[i] != e[0]; i++) {
            if (e[i] == '\\' && i + 1 < e.size()) { i++; o += (e[i] == 'n' ? '\n' : e[i] == 't' ? '\t' : e[i]); } else o += e[i]; }
        // (…unless it is one that interpolates)
        const bool plain = e[0] == '\'' || e.find_first_of("$@%&{") == std::string::npos;
        if ((i + 1 >= e.size() && plain) || !hooks.argVal) return o;   // the whole argument is the one literal
    }
    // The cheap literals keep off the interpreter: an integer, True, False.
    {
        size_t d = (e[0] == '-' || e[0] == '+') ? 1 : 0;
        if (d < e.size() && e.find_first_not_of("0123456789_", d) == std::string::npos && ascii::isdigit((unsigned char)e[d])) {
            std::string n; for (char c : e) if (c != '_' && c != '+') n += c;
            return std::string("\x04I") + n;
        }
    }
    if (e == "True" || e == "False" || e == "Bool::True" || e == "Bool::False")
        return std::string("\x04" "B") + (e.find("True") != std::string::npos ? "True" : "False");
    // anything else is Raku code: a number with a point, an expression, a
    // constant, a type name, a call
    if (hooks.argVal) return hooks.argVal(e, currentParams());
    return e; // number / bareword
}

std::vector<std::string> GrammarMatcher::splitArgs(const std::string& s) const {
    std::vector<std::string> out; std::string cur; int depth = 0; bool inq = false; char q = 0;
    for (char c : s) {
        if (inq) { cur += c; if (c == q) inq = false; }
        else if (c == '\'' || c == '"') { inq = true; q = c; cur += c; }
        else if (c == '(' || c == '[' || c == '{') { depth++; cur += c; }
        else if (c == ')' || c == ']' || c == '}') { depth--; cur += c; }
        else if (c == ',' && depth == 0) { out.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty() || !out.empty()) out.push_back(cur);
    return out;
}

const std::map<std::string, std::string>& GrammarMatcher::currentParams() const {
    static const std::map<std::string, std::string> empty;
    if (scope_.empty()) return empty;
    // Dynamic-var params (`token value($*STOPPER = '"')`) are visible to every rule
    // the parameterised rule calls (XML's `char` reads $*STOPPER two frames down) —
    // merge them from outer frames; inner bindings shadow outer, and the current
    // frame's own (lexical) params always win.
    bool outerDyn = false;
    for (size_t i = 0; i + 1 < scope_.size() && !outerDyn; i++)
        for (auto& kv : scope_[i])
            if (kv.first.size() > 1 && kv.first[1] == '*') { outerDyn = true; break; }
    if (!outerDyn) return scope_.back();
    mergedParams_.clear();
    for (auto& frame : scope_)
        for (auto& kv : frame)
            if (&frame == &scope_.back() || (kv.first.size() > 1 && kv.first[1] == '*'))
                mergedParams_[kv.first] = kv.second;
    return mergedParams_;
}

std::string GrammarMatcher::interpParams(const std::string& pat, const std::map<std::string, std::string>& sc) const {
    if (sc.empty()) return pat;
    std::string out; int angle = 0, brace = 0;
    for (size_t i = 0; i < pat.size(); i++) {
        char c = pat[i];
        if (c == '\\' && i + 1 < pat.size()) { out += c; out += pat[i + 1]; i++; continue; }
        if (c == '{') { brace++; out += c; continue; }   // don't substitute inside {…} code blocks
        if (c == '}') { if (brace > 0) brace--; out += c; continue; }
        if (c == '<') { angle++; out += c; continue; }
        if (c == '>') { if (angle > 0) angle--; out += c; continue; }
        if (c == '$' && angle == 0 && brace == 0 && i + 1 < pat.size() && (ascii::isalpha((unsigned char)pat[i + 1]) || pat[i + 1] == '_')) {
            size_t j = i + 1; while (j < pat.size() && (ascii::isalnum((unsigned char)pat[j]) || pat[j] == '_' || pat[j] == '-')) j++;
            auto it = sc.find("$" + pat.substr(i + 1, j - i - 1));
            if (it != sc.end()) { out += gmQuoteMeta(rxArgStr(it->second)); i = j - 1; continue; }
        }
        out += c;
    }
    return out;
}

// Compile a rule for a given call (interpolating parameter values into the body),
// caching by name + evaluated arg VALUES (short) — never by the pattern text, so a
// cache hit costs no pattern-length copies or compares. Returns the bindings to push.
Regex* GrammarMatcher::compiled(const std::string& name, const std::string& argstr,
                                std::map<std::string, std::string>& boundOut) {
    auto it = rules.find(name);
    if (it == rules.end()) return nullptr;
    return compiledFor(it->second, name, argstr, boundOut);
}

Regex* GrammarMatcher::compiledFor(const Rule& rule, const std::string& name, const std::string& argstr,
                                   std::map<std::string, std::string>& boundOut) {
    // `multi rule expr(0)` / `multi token pred(3)`: dispatch on the ARGUMENT
    // VALUES before binding anything. The literal candidate is the base case of
    // a recursive grammar — without it `<expr($p-1)>` descends for ever and the
    // parse never returns (integration/99problems-41-to-50.t, P47).
    if (!rule.lits.empty()) {
        std::vector<std::string> av;
        for (auto& a : splitArgs(argstr)) av.push_back(evalArg(a));
        for (size_t ci = 0; ci < rule.lits.size(); ci++) {
            const Rule::Lit& lc = rule.lits[ci];
            if (lc.args.size() != av.size()) continue;
            bool hit = true;
            for (size_t i = 0; i < av.size() && hit; i++) {
                auto lv = litVal_.find(lc.args[i]);   // a literal is constant: evaluate once
                if (lv == litVal_.end()) lv = litVal_.emplace(lc.args[i], evalArg(lc.args[i])).first;
                hit = lv->second == av[i] || rxArgStr(lv->second) == rxArgStr(av[i]);
            }
            if (!hit) continue;
            std::string ckey = name; ckey += "\x1f#"; ckey += std::to_string(ci);
            auto cit2 = cache_.find(ckey);
            if (cit2 == cache_.end())
                cit2 = cache_.emplace(std::move(ckey), std::make_unique<Regex>(lc.pattern,
                    lc.kind == "rule" ? "sr" : lc.kind == "regex" ? "" : "r")).first;
            return cit2->second.get();
        }
        // no candidate matched and the group has no generic body: Rakudo's multi dispatch
        // dies (`<e(2)>` with only `e(0)` and `e(1)`), it does not fail the subrule
        if (rule.litOnly) {
            std::string sig;
            for (auto& a : av) sig += (sig.empty() ? "" : ", ") + rxArgStr(a);
            throw RakuError{Value::typeObj("X::Multi::NoMatch"), "Cannot resolve caller " + name + "(" + sig + "); none of these signatures matches"};
        }
    }
    std::string key = name;
    // (a body that reads `%_` gets the call's named arguments no parameter took)
    const bool wantsSlurpyHash = rule.pattern.find("%_") != std::string::npos;
    if (!rule.params.empty() || wantsSlurpyHash) {
        // Sort the call's arguments the way a method call would: `name => v`,
        // `:name(v)` / `:name<w>` / `:name` / `:$name` are NAMED and bind the
        // `:$name` parameter of that name; `|[…]` / `|(…)` spread into
        // positionals and `|{…}` into nameds; everything else binds in order.
        std::vector<std::string> args;
        std::map<std::string, std::string> nameds;
        std::function<void(const std::string&, bool)> sortArg = [&](const std::string& a0, bool inHash) {
            auto l = a0.find_first_not_of(" \t\n"); if (l == std::string::npos) return;
            auto r = a0.find_last_not_of(" \t\n");
            std::string a = a0.substr(l, r - l + 1);
            auto identEnd = [&](size_t p) {
                while (p < a.size() && (ascii::isalnum((unsigned char)a[p]) || a[p] == '_' || a[p] == '-')) p++;
                return p;
            };
            if (a.size() > 2 && a[0] == '|' && (a[1] == '[' || a[1] == '(' || a[1] == '{')) {
                char close = a[1] == '[' ? ']' : a[1] == '(' ? ')' : '}';
                if (a.back() == close) {
                    for (auto& e : splitArgs(a.substr(2, a.size() - 3))) sortArg(e, a[1] == '{');
                    return;
                }
            }
            if (a[0] == ':' && a.size() > 1) {
                bool neg = a[1] == '!';
                size_t s = neg ? 2 : 1;
                if (!neg && a[s] == '$') { // `:$x` — named x, valued $x
                    size_t e = identEnd(s + 1);
                    if (e == a.size()) { nameds[a.substr(s + 1)] = a.substr(s); return; }
                }
                size_t e = identEnd(s);
                if (e > s) {
                    std::string nm = a.substr(s, e - s);
                    if (e == a.size()) { nameds[nm] = neg ? "False" : "True"; return; }
                    if (!neg && a[e] == '(' && a.back() == ')') { nameds[nm] = a.substr(e + 1, a.size() - e - 2); return; }
                    if (!neg && a[e] == '<' && a.back() == '>') { nameds[nm] = "'" + a.substr(e + 1, a.size() - e - 2) + "'"; return; }
                }
            }
            {   // `name => v` (the key may be quoted)
                size_t s = 0, e;
                if (a[0] == '\'' || a[0] == '"') { e = a.find(a[0], 1); if (e != std::string::npos) { s = 1; } }
                else e = identEnd(0);
                if (e != std::string::npos && e > s) {
                    size_t f = e + (s ? 1 : 0);
                    while (f < a.size() && (a[f] == ' ' || a[f] == '\t')) f++;
                    if (a.compare(f, 2, "=>") == 0) { nameds[a.substr(s, e - s)] = a.substr(f + 2); return; }
                }
            }
            if (!inHash) args.push_back(a);
        };
        for (auto& a : splitArgs(argstr)) sortArg(a, false);
        size_t pi = 0;
        std::set<std::string> claimed;   // named arguments a parameter took
        for (size_t i = 0; i < rule.params.size(); i++) {
            // a param entry is "NAME" or "NAME\x1fDEFAULT-EXPR" (token value($*STOPPER = '"'));
            // a leading ':' marks a NAMED parameter (`token t(:$a)`)
            std::string pname = rule.params[i], dflt;
            auto dsep = pname.find('\x1f');
            if (dsep != std::string::npos) { dflt = pname.substr(dsep + 1); pname = pname.substr(0, dsep); }
            const std::string* given = nullptr;
            if (!pname.empty() && pname[0] == ':') {
                pname.erase(0, 1);
                size_t b = pname.find_first_not_of("$@%*");
                auto nit = b == std::string::npos ? nameds.end() : nameds.find(pname.substr(b));
                if (nit != nameds.end()) { given = &nit->second; claimed.insert(nit->first); }
            } else if (pi < args.size()) given = &args[pi++];
            std::string v = given ? evalArg(*given)
                          : !dflt.empty()  ? evalArg(dflt) : std::string();
            key += '\x1f'; key += v;
            boundOut[pname] = std::move(v);
        }
        // `%_`: NAME \x1d VALUE \x1e … after a \x03 mark (decoded by the hook's overlay)
        if (wantsSlurpyHash) {
            std::string enc = "\x03";
            for (auto& kv : nameds)
                if (!claimed.count(kv.first)) { enc += kv.first; enc += '\x1d'; enc += evalArg(kv.second); enc += '\x1e'; }
            boundOut["%_"] = std::move(enc);
        }
    }
    auto cit = cache_.find(key);
    if (cit == cache_.end()) {
        const std::string& ipat = rule.params.empty() ? rule.pattern : interpParams(rule.pattern, boundOut);
        cit = cache_.emplace(std::move(key), std::make_unique<Regex>(ipat,
            rule.kind == "rule" ? "sr" : rule.kind == "regex" ? "" : "r")).first; // token/rule ratchet; regex does not
    }
    return cit->second.get();
}

// Match subrule <name(args)> at `pos`, threading `k` through the callee so the
// outer pattern can backtrack into it. `capKey` (empty for <.name>) is where the
// sub-match is recorded in the parent frame.
const GrammarMatcher::NameMeta& GrammarMatcher::nameMeta(const std::string& name) {
    auto it = nameMeta_.find(name);
    if (it != nameMeta_.end()) return it->second;
    NameMeta m;
    auto rit = rules.find(name);
    const Rule* rule = rit != rules.end() ? &rit->second : nullptr;
    m.rule = rule;
    m.ratchet = rule && rule->kind != "regex";
    // A body that declares `:my` gets a fresh dynamic scope per invocation: its vars must be
    // rolled back when the rule exits (dynamic scoping). And any body that touches a dynamic
    // var — declaring `:my` or reading `$*`/`@*`/`%*` (e.g. an indentation `<?{ … == $*IND }>`)
    // — can match differently depending on caller state the packrat key doesn't capture, so
    // it must not be memoised.
    if (rule) {
        const std::string& p = rule->pattern;
        m.scoped = p.find(":my") != std::string::npos;
        m.dynDep = m.scoped || p.find("$*") != std::string::npos
                            || p.find("@*") != std::string::npos
                            || p.find("%*") != std::string::npos;
    }
    m.id = (int)nameMeta_.size();
    // Rules with no params whose whole body is a single-character class (space, break,
    // plainfirst-ish …) get inlined at call sites — they dominate call volume.
    // Every parameterless rule keeps its compiled body in `noArg` so the per-call
    // path never touches the key/cache machinery.
    if (rule && rule->params.empty() && rule->lits.empty()) {
        std::map<std::string, std::string> b;
        m.noArg = compiled(name, "", b);
        // (not when the metaclass must see every call: an inlined rule has none)
        // (…nor when it has an ACTION: an inlined call completes no rule, and `<.q>` fired nothing)
        if (m.ratchet && m.noArg && m.noArg->rootIsSingleChar() && !hooks.viaHow) m.singleChar = m.noArg;
    }
    auto pit = protos.find(name);
    if (pit != protos.end()) m.proto = &pit->second;
    // Neither a rule nor a proto, but the grammar has an ordinary METHOD by this
    // name: the call reaches it (Rakudo dispatches every subrule call as a method
    // call). Asked once per name; a method outranks the built-in classes below,
    // exactly as a user `method alpha` would override the inherited one.
    if (!rule && !m.proto && hooks.hasMethod && hooks.hasMethod(name)) m.isMethod = true;
    if (hooks.viaHow && rule) m.viaHow = true;
    // Only fall back to the built-in <ws> when the grammar hasn't defined its own —
    // a user `token ws { … }` (e.g. to skip comments) must win over the builtin.
    m.isWs = (name == "ws" && !rule && !m.isMethod);
    m.hasAct = hooks.hasAction && hooks.hasAction(name);
    if (!rule && !m.isMethod) { // built-in char-class fallbacks for names the grammar doesn't define
        if (name == "digit") m.builtinClass = "d"; else if (name == "alpha") m.builtinClass = "a";
        else if (name == "alnum" || name == "ident") m.builtinClass = "ad";
        else if (name == "space") m.builtinClass = "s";
        else if (name == "blank") m.builtinClass = "b"; // horizontal ws only
        else if (name == "upper") m.builtinClass = "u"; else if (name == "lower") m.builtinClass = "l";
        else if (name == "xdigit") m.builtinClass = "x";
    }
    return nameMeta_.emplace(name, std::move(m)).first->second;
}

bool GrammarMatcher::matchSub(const std::string& name, const std::string& args, const std::string& capKey,
                              Regex::MState& st, long pos, const FnRef& k) {
    return matchSubMeta(nameMeta(name), name, args, capKey, st, pos, k);
}

bool GrammarMatcher::matchSubCommitted(const GrammarRuleMeta& meta, const std::string& name,
                                       const std::string& args, const std::string& capKey,
                                       Regex::MState& st, long pos, const FnRef& k,
                                       bool alsoBareName) {
    // A token's `<tag>` where `tag` is a `regex` (or a proto of them) took the
    // callee's first answer in Rakudo and failed if what followed did not fit.
    // Threading `k` into the callee let the token pull a LONGER answer out of
    // it instead: Template::Mustache's `token linetag { ^^ (\h*) <tag> \h* \n }`
    // stretched `regex tag:sym<section> { … (\N*?) … }` over `{{#a}}{{line}}`
    // to reach the newline, and the section was named "a}}{{line".
    // (A ratchet callee commits on its own, and a method is never re-entered.)
    if (!meta.proto && (!meta.rule || meta.ratchet)) return matchSubMeta(meta, name, args, capKey, st, pos, k, alsoBareName);
    // The callee records its one completion under capKey (and under the rule
    // name for `<alias=rule>`, as matchSubMeta's record does) and is told that
    // was enough. If the caller's continuation then fails, that recording is
    // ours to roll back.
    const bool alsoRule = alsoBareName && !meta.proto && !capKey.empty() && capKey != name && capKey[0] != '\x01';
    bool hadSpan = !capKey.empty() && st.named.count(capKey);
    auto savedSpan = hadSpan ? st.named[capKey] : std::pair<long, long>{-1, -1};
    bool hadSpan2 = alsoRule && st.named.count(name);
    auto savedSpan2 = hadSpan2 ? st.named[name] : std::pair<long, long>{-1, -1};
    long end = -1;
    if (!matchSubMeta(meta, name, args, capKey, st, pos, [&](long e) { end = e; return true; }, alsoBareName))
        return false;
    if (k(end)) return true;
    if (!capKey.empty()) {
        auto it = st.children.find(capKey);
        if (it != st.children.end()) { it->second.pop_back(); if (it->second.empty()) st.children.erase(it); }
        if (hadSpan) st.named[capKey] = savedSpan; else st.named.erase(capKey);
    }
    if (alsoRule) {
        auto it = st.children.find(name);
        if (it != st.children.end()) { it->second.pop_back(); if (it->second.empty()) st.children.erase(it); }
        if (hadSpan2) st.named[name] = savedSpan2; else st.named.erase(name);
    }
    return false;
}

bool RxCursorCall::hasRule(const std::string& name) const {
    return gm->rules.count(name) || gm->protos.count(name);
}

bool fastCursorRule(GrammarFast* gf, const std::string& name, const std::string& args, long pos, ParseNode& out);
long fastCursorBuiltin(GrammarFast* gf, const std::string& name, long pos);

long RxCursorCall::callBuiltin(const std::string& name, long pos) const {
    if (fast) return fastCursorBuiltin(fast, name, pos);
    return builtinRuleMatch(name, st->s, pos, (long)st->s.size());
}

bool RxCursorCall::callRule(const std::string& name, const std::string& args, long pos, ParseNode& out) {
    // Record under a private key, take the first completion (a method call
    // cannot be backtracked INTO, in Rakudo either), and lift the node out of
    // the caller's frame again — the continuation answered true, so nothing
    // rolled it back for us. The rule's own action fired on completion, its
    // memo entry stands, and its highwater note is in: all as a `<name>` would.
    if (fast) return fastCursorRule(fast, name, args, pos, out);
    static const std::string key = "\x01cursor";
    // the metaclass's find_method answer is calling THIS rule: run its body
    // rather than route the call back through the metaclass (GrammarHooks::viaHow)
    if (gm->hooks.viaHow) gm->directOnce_ = name;
    bool ok = gm->matchSub(name, args, key, *st, pos, [](long) { return true; });
    auto it = st->children.find(key);
    if (it != st->children.end()) {
        if (ok && !it->second.empty()) { out = std::move(it->second.back()); it->second.pop_back(); }
        if (it->second.empty()) st->children.erase(it);
    }
    st->named.erase(key);
    return ok;
}

int GrammarMatcher::ltmResolve(const std::string& name, const void*& regexOut, char& flagOut) {
    const NameMeta& m = nameMeta(name);
    if (m.isWs) return 2;
    if (m.proto) return 5;             // nested proto: LtmExpand::proto unions its candidates
    if (m.isMethod) return 0;          // user code: never part of a declarative prefix
    // (a dynDep body — `:my`, a `$*` read — is NOT refused: dynDep only keeps
    // the packrat cache off. The NFA reads the body's nodes, and each of those
    // is already placed: `:my` is transparent to the prefix, as in Rakudo,
    // `<?{ $*X }>` is code, an interpolated `$*X` ends the prefix. Refusing
    // sent Cro's `arg` proto, whose by-name candidate opens with `:my`, to
    // the probe, which ran by-pos's `|| <.panic>` on `:$m` — #116.)
    if (m.rule) {
        auto* rl = static_cast<const Rule*>(m.rule);
        // `multi rule f(0)`: which candidate runs is decided by the arguments,
        // so the call ends the prefix where it stands, as in Rakudo (`[ <f(0)>
        // | 'ab' ]` on "abcd" is "ab", whatever f(0) matches). As a gap it sent
        // the alternation to the full-match probe, which took "abcd".
        if (!rl->lits.empty()) return 6;
        Regex* body = m.noArg;
        if (!body && !rl->params.empty()) {
            // A parameterized rule's prefix is its body with the parameters
            // left as written: whatever reads one ends the prefix there, the
            // way Rakudo's NFA has it (`token p($n) { $n 'z' }` ranks short,
            // `token parameter(:$allow-named = True) { … }` ranks by its
            // body). As a gap, Cro's `<parameter>` and
            // `<sequence-element('iteration')>` sent the template grammar's
            // protos to the probe (#286).
            auto& slot = cache_[name + "\x1f\x1d" "ltm"];
            if (!slot) slot = std::make_unique<Regex>(rl->pattern,
                rl->kind == "rule" ? "sr" : rl->kind == "regex" ? "" : "r");
            body = slot.get();
        }
        if (!body) {                   // compile-and-cache, same as a first call would
            std::map<std::string, std::string> bound;
            body = compiledFor(*rl, name, "", bound);
        }
        if (!body || !body->ok()) return 0;
        regexOut = body;
        return 1;
    }
    if (m.builtinClass.size() == 1) { flagOut = m.builtinClass[0]; return 3; }
    // the two-letter "ad" names are no single class to the NFA, but both are
    // modelable: <alnum> is exactly \w (<alpha> takes `_`), <ident> is
    // <alpha> \w*. Left a gap, a proto with `':' '$' <identifier>` in one
    // candidate fell back to the probe, which RAN its sibling's `|| <.panic>`
    // (Cro templates: `<.f(:$m)>`, #116).
    if (name == "alnum" && m.builtinClass == "ad") { flagOut = 'w'; return 3; }
    if (name == "ident" && m.builtinClass == "ad") return 4;
    return 0;
}

void GrammarMatcher::ltmExpand(LtmExpand& e) {
    e.grammar = [this](const std::string& nm, const void*& reOut, char& fl) {
        return ltmResolve(nm, reOut, fl);
    };
    e.proto = [this](const std::string& nm, std::vector<const void*>& bodies,
                     std::vector<std::string>& syms) {
        const NameMeta& m = nameMeta(nm);
        return m.proto && ltmProtoCands(*m.proto, bodies, syms);
    };
}

// A proto's candidates as the NFA builder takes them: each one's compiled
// body and its :sym<…> / :sym«…» literal ("" = none). False when any
// candidate cannot be modeled (a method, a `multi rule f(0)` literal
// candidate): the caller
// then has a model gap.
bool GrammarMatcher::ltmProtoCands(const std::vector<std::string>& cands,
                                   std::vector<const void*>& bodies, std::vector<std::string>& syms) {
    for (auto& cand : cands) {
        const void* reOut = nullptr; char fl = 0;
        if (ltmResolve(cand, reOut, fl) != 1) return false;
        bodies.push_back(reOut);
        std::string sym;
        auto sp = cand.find(":sym<");
        if (sp != std::string::npos) {
            auto e = cand.find('>', sp + 5);
            if (e != std::string::npos) sym = cand.substr(sp + 5, e - (sp + 5));
        }
        else {
            sp = cand.find(":sym\xC2\xAB");
            if (sp != std::string::npos) {
                auto e = cand.find("\xC2\xBB", sp + 6);
                if (e != std::string::npos) sym = cand.substr(sp + 6, e - (sp + 6));
            }
        }
        syms.push_back(std::move(sym));
    }
    return true;
}

bool GrammarMatcher::matchSubMeta(const GrammarRuleMeta& meta, const std::string& name,
                                  const std::string& args, const std::string& capKey,
                                  Regex::MState& st, long pos, const FnRef& k,
                                  bool alsoBareName) {
    regexStackCheck();
    // `<sym>` inside a proto candidate (`token alt:sym<foo> { <sym> }`) matches that
    // candidate's sym literal ("foo"), threaded in via st.curSym.
    if (name == "sym" && args.empty()) {
        if (st.curSym && !st.curSym->empty()) {
            const std::string& sv = *st.curSym;
            if (pos + (long)sv.size() <= (long)st.s.size() && st.s.compare(pos, sv.size(), sv) == 0) {
                long np = pos + (long)sv.size();
                if (capKey.empty()) return k(np);
                ParseNode pn; pn.name = name; pn.from = pos; pn.to = np;
                bool hadSpan = st.named.count(capKey); auto savedSpan = hadSpan ? st.named[capKey] : std::pair<long,long>{-1,-1};
                st.named[capKey] = {pos, np};
                st.children[capKey].push_back(std::move(pn));
                if (k(np)) return true;
                st.children[capKey].pop_back();
                if (st.children[capKey].empty()) st.children.erase(capKey);
                if (hadSpan) st.named[capKey] = savedSpan; else st.named.erase(capKey);
                return false;
            }
        }
        noteFail(pos, name);
        return false;
    }
    // If this call is a proto candidate `X:sym<VALUE>`, its body's `<sym>` matches VALUE;
    // otherwise inherit the enclosing candidate's sym (if any).
    std::string candSym; const std::string* symPtr = st.curSym;
    { auto sp = name.find(":sym<");
      if (sp != std::string::npos) { auto e = name.find('>', sp + 5); if (e != std::string::npos) { candSym = name.substr(sp + 5, e - (sp + 5)); symPtr = &candSym; } }
      else { sp = name.find(":sym\xC2\xAB"); // :sym«…»
             if (sp != std::string::npos) { auto e = name.find("\xC2\xBB", sp + 6); if (e != std::string::npos) { candSym = name.substr(sp + 6, e - (sp + 6)); symPtr = &candSym; } } } }
    // protoregex: `<element>` dispatches to its `element:<sym>` candidates, longest wins (LTM)
    if (meta.proto) {
        const auto& cands = *meta.proto;
        // A proto answers with the FIRST candidate, in LTM order, that matches
        // at all. What follows may send the match back INTO that candidate (a
        // `regex` one gives its next answer); it never moves on to the next
        // candidate, as Rakudo's proto hands its caller the one cursor. Must
        // stay true for both rankings below, the NFA's and the probe's.
        // 1: matched and `k` took it. 0: no match here, the next candidate may
        // try. -1: matched, `k` refused every answer it had: the proto fails.
        auto answerWith = [&](const std::string& cand) -> int {
            bool matched = false;
            if (matchSub(cand, args, capKey, st, pos, [&](long e) { matched = true; return k(e); })) return 1;
            return matched ? -1 : 0;
        };
        // RAKUPP_LTM=1: rank candidates with the union NFA over their
        // declarative prefixes — one linear scan, no probe descents, no user
        // code. <sym> inlines as each candidate's literal. Any model gap in
        // any candidate falls the whole proto back to the probe (the same
        // never-less-correct hybrid the Alt site uses). The matcher is
        // per-parse, so the meta-cached NFA cannot go stale.
        if (rakupp::ltmModeOn() && args.empty()) {
            if (!meta.protoNfaTried) {
                meta.protoNfaTried = true;
                std::vector<const void*> bodies;
                std::vector<std::string> syms;
                if (ltmProtoCands(cands, bodies, syms)) {
                    LtmExpand ectx;
                    ectx.hooks = st.hooks;
                    ltmExpand(ectx);
                    auto built = LtmNfa::buildForBranches(bodies, syms, &ectx);
                    if (built && !built->anyModelGap())
                        meta.protoNfa = std::move(built);
                }
            }
            if (meta.protoNfa) {
                auto ranked = meta.protoNfa->rank(st.s, pos);
                for (auto& r : ranked)
                    if (int a = answerWith(cands[r.branch])) return a > 0;
                return false;
            }
        }
        // Longest-token-match ranks candidates by their DECLARATIVE-prefix length — the span
        // matched before the first bare `{…}` code block (which ends the declarative part);
        // a candidate with no code block ranks by its full match. First pass: measure each.
        struct Ranked { long declEnd; long litPrefix; const std::string* cand; };
        std::vector<Ranked> ranked;
        noFire_++;   // measuring only: the winner is matched (and fires) below
        for (auto& cand : cands) {
            candDeclEnd_ = -1; candLitPrefix_ = 0;
            bool hit;
            try { hit = matchSub(cand, args, "", st, pos, [&](long) { return true; }); }
            catch (...) { noFire_--; throw; }
            if (hit && candDeclEnd_ >= 0)
                ranked.push_back({candDeclEnd_, candLitPrefix_, &cand});
        }
        noFire_--;
        // LTM ranking (S05): longest declarative match first; on a tie the more
        // specific candidate — the longer literal prefix (a literal outranks an open
        // char class / subrule) — wins; stable_sort leaves declaration order as the
        // final tiebreak for genuinely equal candidates.
        std::stable_sort(ranked.begin(), ranked.end(), [](const Ranked& a, const Ranked& b) {
            if (a.declEnd != b.declEnd) return a.declEnd > b.declEnd;
            return a.litPrefix > b.litPrefix;
        });
        for (auto& r : ranked)
            if (int a = answerWith(*r.cand)) return a > 0;
        return false;
    }
    // An ordinary METHOD of the grammar (issue #64): call it with the cursor as
    // `self`. A returned Match continues the parse at its end (`self.b`, or
    // `self` for a zero-width pass); anything it throws leaves the parse.
    // …and a RULE of a grammar whose HOW overrides find_method goes the same
    // way, except when an LTM probe measures it, or the HOW's answer is
    // running this very rule's body (directOnce_).
    bool howRoute = false;
    if (meta.viaHow && !st.probing && !st.probeAbove) {
        if (directOnce_ == name) directOnce_.clear();
        else howRoute = true;
    }
    if (meta.isMethod || howRoute) {
        // User code ends the LTM declarative prefix, as a bare `{…}` does — and
        // an Alt RANKING probe measures without running it, exactly as for one.
        if (st.firstCode < 0) st.firstCode = pos;
        if (st.probing || st.probeAbove) {
            probeMethodHits_++;
            if (pos > probeMethodPos_) probeMethodPos_ = pos;
            return k(pos);
        }
        if (!st.hooks || !st.hooks->callMethod) { noteFail(pos, name); return false; }
        RxCursorCall cursor{this, &st};
        codeFrame = {&st, nullptr, st.startPos};
        long end = -1; ParseNode pn;
        const bool reads = rxReadsMatch(args);
        const RxCursor cur = reads ? Regex::cursorOf(st.rx, st, pos) : RxCursor();
        int r;
        { RxCursorHold hold(cur, reads); r = st.hooks->callMethod(name, args, pos, st.named, st.caps, currentParams(), cursor, end, pn); }
        if (r <= 0 || end < pos) { noteFail(pos, name); return false; }
        if (capKey.empty()) return k(end);
        // capturing `<method>`: record what the method matched under the key,
        // the same push/continue/roll-back as every other recorded subrule
        const bool alsoRule = alsoBareName && capKey != name && capKey[0] != '\x01';
        if (pn.name.empty()) pn.name = name;
        const std::string& rn = pn.name;
        bool hadSpan = st.named.count(capKey);
        auto savedSpan = hadSpan ? st.named[capKey] : std::pair<long, long>{-1, -1};
        bool hadSpan2 = alsoRule && st.named.count(rn);
        auto savedSpan2 = hadSpan2 ? st.named[rn] : std::pair<long, long>{-1, -1};
        st.named[capKey] = {pn.from, pn.to};
        if (alsoRule) { pn.aliasId = newAliasId(); st.named[rn] = {pn.from, pn.to}; st.children[rn].push_back(pn); }
        st.children[capKey].push_back(std::move(pn));
        if (k(end)) return true;
        st.children[capKey].pop_back();
        if (st.children[capKey].empty()) st.children.erase(capKey);
        if (hadSpan) st.named[capKey] = savedSpan; else st.named.erase(capKey);
        if (alsoRule) {
            st.children[rn].pop_back();
            if (st.children[rn].empty()) st.children.erase(rn);
            if (hadSpan2) st.named[rn] = savedSpan2; else st.named.erase(rn);
        }
        return false;
    }
    if (meta.isWs) { // built-in <ws>: \s* gated by <!ww> — same matcher as the plain-regex path
        long p = builtinRuleMatch("ws", st.s, pos, (long)st.s.size());
        // …and its action fires as a declared rule's does: `method ws($/)`, and a
        // FALLBACK's "ws" (rakudo#2059). Not for a probe, which only measures.
        if (p >= 0 && meta.hasAct && !st.probing && !st.probeAbove && !noFire_ && st.hooks && st.hooks->onRule) {
            ParseNode fp; fp.name = "ws"; fp.from = pos; fp.to = p;
            st.hooks->onRule(std::move(fp));
        }
        return p < 0 ? false : k(p);
    }
    // built-in rules (<.alpha> …, <ident>) when the grammar doesn't redefine them
    if (!meta.rule) {
        // The SAME matcher the plain-regex path uses. This was a second, byte-wise
        // ASCII copy that also silently lacked punct/cntrl/graph/print — so a
        // grammar's `<alpha>` stopped at the first accented letter while the very
        // same `/<alpha>/` outside a grammar matched it.
        long pend = builtinRuleMatch(name, st.s, pos, (long)st.s.size());
        if (pend == -2) return false; // unknown subrule
        if (pend < 0) { noteFail(pos, name); return false; }
        if (capKey.empty()) return k(pend);
        // A capturing built-in rule inside a GRAMMAR records $<name> too — the
        // plain-regex path already did, this one dropped it, so YAMLish's
        // `x <xdigit>**2` saw an empty `$<xdigit>` and never decoded \xNN.
        ParseNode pn; pn.name = name; pn.from = pos; pn.to = pend;
        bool hadSpan = st.named.count(capKey);
        auto savedSpan = hadSpan ? st.named[capKey] : std::pair<long,long>{-1,-1};
        st.named[capKey] = {pos, pend};
        st.children[capKey].push_back(std::move(pn));
        if (k(pend)) return true;
        st.children[capKey].pop_back();
        if (st.children[capKey].empty()) st.children.erase(capKey);
        if (hadSpan) st.named[capKey] = savedSpan; else st.named.erase(capKey);
        return false;
    }
    // `<alias=rule>` captures under BOTH names in Rakudo: `<tags=tag-directive>`
    // fills `$<tags>` AND `$<tag-directive>`, which is how YAMLish's directives
    // action (`@<tag-directive>».ast`) reads the very captures the grammar aliased.
    // The DOTTED form `<alias=.rule>` is the opt-out — YAMLish's map-entry writes
    // `<key=.element(…)>` next to a real `<element(…)>`, and doubling that up would
    // turn `$<element>` into a two-element list.
    // "\x01…" keys are internal sentinels and never double up.
    const bool alsoRuleName = alsoBareName && !capKey.empty() && capKey != name && capKey[0] != '\x01';

    // Inline single-character rules (space, break, …): a bare char test, no memo/record
    // machinery. These are the overwhelming majority of subrule calls.
    // -3: not a single-char rule at all. -2: a multibyte character is sitting at
    // `pos`, which only the real matcher can decide — fall through to it.
    const long scNp = (meta.singleChar && args.empty()) ? meta.singleChar->trySingleChar(st.s, pos) : -3;
    if (scNp != -3 && scNp != -2) {
        long np = scNp;
        if (np < 0) { noteFail(pos, name); return false; }
        // A proto ranks its candidates by the declarative end this call reports,
        // and the inline path never reported one: a candidate whose whole body is
        // ONE character (PDF::Grammar's `token literal:sym<eol> { \n }`) was
        // dropped from the ranking, so the proto matched nothing at all. Only
        // visible when the union NFA cannot be built — a candidate that calls back
        // into its own proto is a model gap, and PDF::Grammar's literal strings
        // nest exactly that way.
        candDeclEnd_ = np;
        candLitPrefix_ = meta.singleChar->rootIsSingleLiteral() ? np - pos : 0;
        // The call completes the rule, so its action fires now, in order with the rest, as
        // a declared rule's does — a non-capturing one too (`<.q>`, rakudo#2059). A captured
        // leaf is then found fired when the tree is built.
        auto fireInline = [&]() {
            if (meta.hasAct && !st.probing && !st.probeAbove && !noFire_ && st.hooks && st.hooks->onRule) {
                ParseNode fp; fp.name = name; fp.from = pos; fp.to = np;
                st.hooks->onRule(std::move(fp));
            }
        };
        if (capKey.empty()) { fireInline(); return k(np); }
        // capturing <name>: record a leaf node spanning the one char, then continue
        ParseNode pn; pn.name = name; pn.from = pos; pn.to = np;
        bool hadSpan = st.named.count(capKey); auto savedSpan = hadSpan ? st.named[capKey] : std::pair<long,long>{-1,-1};
        bool hadSpan2 = alsoRuleName && st.named.count(name);
        auto savedSpan2 = hadSpan2 ? st.named[name] : std::pair<long,long>{-1,-1};
        st.named[capKey] = {pos, np};
        if (alsoRuleName) { pn.aliasId = newAliasId(); st.named[name] = {pos, np}; st.children[name].push_back(pn); }
        st.children[capKey].push_back(std::move(pn));
        fireInline();
        if (k(np)) return true;
        st.children[capKey].pop_back();
        if (st.children[capKey].empty()) st.children.erase(capKey);
        if (hadSpan) st.named[capKey] = savedSpan; else st.named.erase(capKey);
        if (alsoRuleName) {
            st.children[name].pop_back();
            if (st.children[name].empty()) st.children.erase(name);
            if (hadSpan2) st.named[name] = savedSpan2; else st.named.erase(name);
        }
        return false;
    }
    bool ratchet = meta.ratchet; // token/rule commit + memoize
    // The rule's `*`-twigil dynamics, for the node about to be recorded. A
    // RATCHET rule (every `token` and `rule`) restores the caller's dynamic
    // scope BEFORE it records or fires — see the call below — so on that path
    // the snapshot has to be taken while the scope is still live and carried
    // here. Left null elsewhere, where record() can take it itself.
    std::shared_ptr<const void> dynAtExit;
    std::shared_ptr<const void> madeHere;   // …and what its own code `make`d, for the same node

    // Record a completed sub-match (span + subtree) under `capKey` in the caller frame,
    // then run the caller's continuation `k`; on failure, roll the recording back.
    // `kids` is a frozen subtree — sharing it is O(1), which is what makes memo replays cheap.
    auto record = [&](long end, const std::vector<std::pair<long,long>>& caps,
                      const GrammarHooks::NamedMap& named,
                      std::shared_ptr<const ChildMap> kids,
                      std::shared_ptr<const std::set<std::string>> listNames,
                      std::shared_ptr<const std::set<int>> listCaps = nullptr,
                      std::shared_ptr<const std::map<int, std::vector<std::pair<long,long>>>> capReps = nullptr,
                      long capFrom = -1, long capTo = -1) -> bool {
        if (capKey.empty()) return k(end);
        // `<( … )>` in the rule body trims what the CAPTURE reports; the parse
        // still continues at the real end.
        long cf = capFrom >= 0 ? capFrom : pos, ct = capTo >= 0 ? capTo : end;
        ParseNode pn; pn.name = name; pn.from = cf; pn.to = ct; pn.made = madeHere;
        pn.caps = caps; pn.named = named; pn.kids = std::move(kids);
        pn.listNames = std::move(listNames);
        pn.listCaps = std::move(listCaps); pn.capReps = std::move(capReps);
        // The node's action fires after the rule has exited (or, with no action
        // of its own, once the parse is over), when its dynamic scope has been
        // rolled back, so the scope travels with the node. On the ratchet path the rollback has already happened by
        // now and dynAtExit holds what was live; otherwise take it here, which
        // is still inside the rule (its restore comes after matchNode returns).
        if (dynAtExit) pn.dynScope = dynAtExit;
        else if (dynScopeDepth_ && st.hooks && st.hooks->captureDyn) pn.dynScope = st.hooks->captureDyn();
        bool hadSpan = st.named.count(capKey); auto savedSpan = hadSpan ? st.named[capKey] : std::pair<long, long>{-1, -1};
        bool hadSpan2 = alsoRuleName && st.named.count(name);
        auto savedSpan2 = hadSpan2 ? st.named[name] : std::pair<long, long>{-1, -1};
        st.named[capKey] = {cf, ct};
        if (alsoRuleName) { pn.aliasId = newAliasId(); st.named[name] = {cf, ct}; st.children[name].push_back(pn); } // `<alias=rule>` answers to both
        st.children[capKey].push_back(std::move(pn)); // collate repeated captures into a list
        if (k(end)) return true;
        st.children[capKey].pop_back();               // backtrack: drop this occurrence
        if (st.children[capKey].empty()) st.children.erase(capKey);
        if (hadSpan) st.named[capKey] = savedSpan; else st.named.erase(capKey);
        if (alsoRuleName) {
            st.children[name].pop_back();
            if (st.children[name].empty()) st.children.erase(name);
            if (hadSpan2) st.named[name] = savedSpan2; else st.named.erase(name);
        }
        return false;
    };

    if (ratchet) {
        // This rule's action fires once per completion, and not for one a probe
        // reached: a probe only measures (Rakudo's LTM runs no action either),
        // so the memo entry it leaves fires on its first real replay instead.
        const bool quiet = st.probing || st.probeAbove || noFire_;
        auto fire = [&](MemoEntry& e, std::shared_ptr<const void> dyn) {
            if (quiet || e.fired || !st.hooks || !st.hooks->onRule || !st.hooks->hasAction ||
                !st.hooks->hasAction(name)) return;
            e.fired = true;
            ParseNode fp; fp.name = name;
            fp.from = e.capFrom >= 0 ? e.capFrom : pos;
            fp.to = e.capTo >= 0 ? e.capTo : e.end;
            fp.caps = e.caps; fp.named = e.named; fp.kids = e.kids;
            fp.listNames = e.listNames; fp.listCaps = e.listCaps; fp.capReps = e.capReps;
            fp.dynScope = std::move(dyn); fp.made = e.made;
            st.hooks->onRule(std::move(fp));
        };
        // Packrat: a ratchet token's match at (rule, params, pos) is deterministic. Serve
        // it from the memo when seen before; otherwise run once, committing to the first
        // (greedy/longest) complete match, and cache it. This is what makes recursive LTM
        // grammars run in polynomial rather than exponential time. Build an INTEGER key
        // and probe the memo BEFORE compiling/interpolating — the hot no-arg tokens
        // (space, alnum…) hit here and skip all string work.
        // Dynamic-var-dependent rules skip the memo: their match can depend on caller state
        // ($*IND, …) not in the key, and any `:my` side effects are rolled back on exit.
        bool memoise = !meta.dynDep;
        const bool reads = rxReadsMatch(args);
        const RxCursor cur = reads ? Regex::cursorOf(st.rx, st, pos) : RxCursor();
        uint64_t mkey = (uint64_t)meta.id * 1099511628211ULL + (uint64_t)pos * 131ULL;
        codeFrame = {&st, nullptr, st.startPos};   // (the arguments are the caller's code)
        if (memoise) {
            RxCursorHold hold(cur, reads);
            if (!args.empty()) // fold param VALUES (not text) into the key — they vary by caller scope
                for (auto& a : splitArgs(args)) { for (char c : evalArg(a)) mkey = mkey * 131 + (unsigned char)c; mkey = mkey * 131 + 1; }
            auto mit = memo_.find(mkey);
            if (mit != memo_.end()) {
                if (!mit->second.matched) return false;
                MemoEntry& me = mit->second;
                if (!me.fired && !quiet)
                    fire(me, dynScopeDepth_ && st.hooks && st.hooks->captureDyn ? st.hooks->captureDyn() : nullptr);
                candDeclEnd_ = me.declEnd;
                candLitPrefix_ = me.litPrefix;
                madeHere = me.made;
                return record(me.end, me.caps, me.named, me.kids, me.listNames, me.listCaps, me.capReps,
                              me.capFrom, me.capTo);
            }
        }
        std::map<std::string, std::string> bound;
        Regex* re;
        {
            RxCursorHold hold(cur, reads);
            re = (args.empty() && meta.noArg) ? meta.noArg
               : compiledFor(*static_cast<const Rule*>(meta.rule), name, args, bound);
        }
        if (!re || !re->ok()) { if (memoise) memo_[mkey].matched = false; return false; }
        Regex::MState sub{st.s, std::vector<std::pair<long, long>>(re->ncaps(), {-1, -1}), {}, {}, nullptr, this};
        sub.startPos = pos; sub.hooks = st.hooks; sub.curSym = symPtr;
        sub.probeAbove = st.probing + st.probeAbove;
        scope_.push_back(std::move(bound));
        homes_.push_back(meta.rule ? static_cast<const Rule*>(meta.rule)->home : 0);
        // A `:my` rule opens a fresh dynamic scope: snapshot the interpreter's `:my` vars so
        // the rule's declarations (and shadows) are rolled back when it exits, restoring the
        // caller's bindings — this is what makes indentation-style dedent work.
        std::shared_ptr<void> savedScope = (meta.scoped && st.hooks && st.hooks->saveState)
                                         ? st.hooks->saveState() : nullptr;
        if (savedScope) dynScopeDepth_++;   // a `:my` scope is live for this rule's whole body
        const long methodHits0 = probeMethodHits_;
        MemoEntry me;
        me.listNames = re->listNamesPtr();
        me.listCaps = re->listCapsPtr();
        re->matchNode(re->root(), sub, pos, [&](long end) -> bool {
            me.matched = true; me.end = end;
            me.capFrom = sub.capFrom; me.capTo = sub.capTo; // rule-body `<( … )>`
            me.declEnd = (sub.firstCode >= 0 ? sub.firstCode : end);
            me.litPrefix = (sub.litPrefix >= 0 ? sub.litPrefix - pos : 0);
            me.caps = sub.caps; me.named = sub.named; me.made = sub.made;
            if (!sub.capReps.empty())
                me.capReps = std::make_shared<const std::map<int, std::vector<std::pair<long,long>>>>(std::move(sub.capReps));
            // the frame reports the rule body's OWN `$0 $1 …`
            localizeFrame(re, me.caps, me.listCaps, me.capReps);
            // the frame is committed (ratchet) — freeze its subtree without copying
            me.kids = sub.children.empty() ? nullptr
                    : std::make_shared<const ChildMap>(std::move(sub.children));
            return true; // commit to the first complete match — ratchet never backtracks in
        });
        // BEFORE the restore: this is the last moment the rule's own `:my`
        // dynamics exist, and both the action fired below and the node recorded
        // at the bottom need them (they run when the scope is long gone).
        if (me.matched && dynScopeDepth_ && st.hooks->captureDyn) dynAtExit = st.hooks->captureDyn();
        if (savedScope) { st.hooks->restoreState(savedScope); dynScopeDepth_--; } // rule exited: restore caller's dynamic scope
        scope_.pop_back();
        homes_.pop_back();
        if (!me.matched) noteFail(pos, name); // the RULE failed here (not a continuation)
        // a FRESH completion fires its action method now (memo replays reuse it) —
        // Rakudo fires actions during the match, and a later failure keeps them
        if (me.matched) fire(me, dynAtExit); // dynamics captured above, before the restore
        madeHere = me.made;
        // a probe that skipped a method inside the body measured a stand-in,
        // not the rule's match: it must not answer for the real one later
        if (!memoise || probeMethodHits_ != methodHits0) {
            if (!me.matched) return false;
            candDeclEnd_ = me.declEnd;
            candLitPrefix_ = me.litPrefix;
            return record(me.end, me.caps, me.named, me.kids, me.listNames, me.listCaps, me.capReps,
                              me.capFrom, me.capTo);
        }
        auto& slot = (memo_[mkey] = std::move(me));
        if (!slot.matched) return false;
        candDeclEnd_ = slot.declEnd;
        candLitPrefix_ = slot.litPrefix;
        return record(slot.end, slot.caps, slot.named, slot.kids, slot.listNames, slot.listCaps, slot.capReps,
                      slot.capFrom, slot.capTo);
    }

    // non-ratchet `regex`: thread `k` through so the caller can backtrack into the callee
    std::map<std::string, std::string> bound;
    codeFrame = {&st, nullptr, st.startPos};
    Regex* re;
    {
        const bool reads = rxReadsMatch(args);
        const RxCursor cur = reads ? Regex::cursorOf(st.rx, st, pos) : RxCursor();
        RxCursorHold hold(cur, reads);
        re = (args.empty() && meta.noArg) ? meta.noArg
           : compiledFor(*static_cast<const Rule*>(meta.rule), name, args, bound);
    }
    if (!re || !re->ok()) return false;
    Regex::MState sub{st.s, std::vector<std::pair<long, long>>(re->ncaps(), {-1, -1}), {}, {}, nullptr, this};
    sub.startPos = pos; sub.hooks = st.hooks; sub.curSym = symPtr; // propagate hooks + candidate sym
    sub.probeAbove = st.probing + st.probeAbove;
    scope_.push_back(std::move(bound));
    homes_.push_back(meta.rule ? static_cast<const Rule*>(meta.rule)->home : 0);
    std::shared_ptr<void> savedScope = (meta.scoped && st.hooks && st.hooks->saveState)
                                     ? st.hooks->saveState() : nullptr;   // fresh dynamic scope for `:my`
    if (savedScope) dynScopeDepth_++;
    bool calleeMatched = false; // vs. failing in the CALLER's continuation (G1 highwater)
    bool ok = re->matchNode(re->root(), sub, pos, [&](long end) -> bool {
        calleeMatched = true;
        // The callee has matched; the continuation `k` belongs to the CALLER, so its
        // code blocks must see the caller's params — pop the callee's param frame for
        // the duration of `k` (restore it so backtracking into the callee still works).
        auto calleeScope = std::move(scope_.back()); scope_.pop_back();
        int calleeHome = homes_.back(); homes_.pop_back();
        auto finish = [&](bool r) { scope_.push_back(std::move(calleeScope)); homes_.push_back(calleeHome); return r; };
        candDeclEnd_ = (sub.firstCode >= 0 ? sub.firstCode : end);
        candLitPrefix_ = (sub.litPrefix >= 0 ? sub.litPrefix - pos : 0);
        // non-ratchet: the callee may complete again after backtracking, so its frame
        // stays live — freeze a COPY of the subtree for this completion
        auto kidsCopy = sub.children.empty() ? nullptr : std::make_shared<const ChildMap>(sub.children);
        // fresh completion: fire the action (each re-completion after a backtrack
        // fires again, as Rakudo's non-ratchet regexes do)
        // this completion's captures, re-read as the rule body's own `$0 $1 …`
        std::vector<std::pair<long, long>> myCaps = sub.caps;
        std::shared_ptr<const std::set<int>> myList = re->listCapsPtr();
        CapRepsPtr myReps = sub.capReps.empty() ? nullptr
            : std::make_shared<const std::map<int, std::vector<std::pair<long,long>>>>(sub.capReps);
        localizeFrame(re, myCaps, myList, myReps);
        madeHere = sub.made;
        if (!st.probing && !st.probeAbove && !noFire_ && // (a probe only measures, as above)
            st.hooks && st.hooks->onRule && st.hooks->hasAction && st.hooks->hasAction(name)) {
            ParseNode fp; fp.name = name;
            fp.from = sub.capFrom >= 0 ? sub.capFrom : pos;
            fp.to = sub.capTo >= 0 ? sub.capTo : end;
            fp.caps = myCaps; fp.named = sub.named; fp.kids = kidsCopy; fp.made = sub.made;
            fp.listNames = re->listNamesPtr(); fp.listCaps = myList; fp.capReps = myReps;
            if (dynScopeDepth_ && st.hooks->captureDyn) fp.dynScope = st.hooks->captureDyn(); // still inside the rule
            st.hooks->onRule(std::move(fp));
        }
        return finish(record(end, myCaps, sub.named,
                             kidsCopy,
                             re->listNamesPtr(), myList, myReps,
                             sub.capFrom, sub.capTo)); // rule-body `<( … )>` trims the capture
    });
    if (savedScope) { st.hooks->restoreState(savedScope); dynScopeDepth_--; } // rule exited: restore caller's dynamic scope
    scope_.pop_back();
    homes_.pop_back();
    if (!calleeMatched) noteFail(pos, name); // the rule itself never completed here
    return ok;
}

void GrammarMatcher::reapMemo() {
    if (memo_.empty()) return;
    // See the ~GrammarMatcher comment in Regex.h. Thresholds: a small memo's
    // walk costs less than a thread spawn; the in-flight cap keeps a parse
    // loop from outrunning the reaper (at the cap we destroy inline — the
    // pre-reaper behavior, so degradation is graceful, never unbounded RAM).
    // Destructor recursion depth on the reaper thread = parse-tree depth;
    // the default pthread stack comfortably holds thousands of frames.
    static std::atomic<int> inFlight{0};
    if (memo_.size() < 512 || inFlight.load(std::memory_order_relaxed) >= 4) {
        memo_.clear();
        return;
    }
    // A host without threads cannot defer anything. The single-threaded
    // WebAssembly build is the one that matters: there std::thread's
    // constructor throws std::system_error, nothing here used to catch it, and
    // the escape reached std::terminate — the playground showed a bare
    // `Aborted()` for every parse whose memo passed the threshold above, which
    // is every non-trivial grammar. Clear inline instead: the same work on the
    // same thread, just not deferred.
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
    memo_.clear();
    return;
#else
    auto box = std::make_unique<std::unordered_map<uint64_t, MemoEntry>>(std::move(memo_));
    memo_.clear(); // moved-from state → guaranteed empty for the next parse
    inFlight.fetch_add(1, std::memory_order_relaxed);
    try {
        std::thread([b = std::move(box)]() mutable {
            b.reset();
            inFlight.fetch_sub(1, std::memory_order_relaxed);
        }).detach();
    } catch (const std::system_error&) {
        // The thread never started, so the lambda (and the memo it owned) is
        // already gone with the failed construction; only the counter is ours.
        inFlight.fetch_sub(1, std::memory_order_relaxed);
    }
#endif
}

bool GrammarMatcher::parse(const std::string& input, const std::string& top, bool subparse,
                           ParseNode& out, long& endOut, long startPos) {
    clearMemo(); // packrat memo is valid only within a single input parse
    hwPos = -1; hwRule.clear(); // fresh highwater per parse (G1 diagnostics)
    // A proto rule used as the entry point (`.parse(:rule('lit'))`) dispatches to its
    // candidates with LTM, exactly as a `<lit>` subrule call would.
    // (…and a grammar that finds its rules by itself is asked for this one too)
    if (protos.count(top) || hooks.viaHow) {
        Regex::MState st{input, {}, {}, {}, nullptr, this};
        st.startPos = startPos; st.hooks = &hooks;
        long endPos = -1;
        scope_.push_back({});
        homes_.push_back(0);
        bool ok = matchSubMeta(nameMeta(top), top, "", "\x01proto", st, startPos, [&](long e) {
            if (!subparse && e != (long)input.size()) return false;
            endPos = e; return true;
        });
        scope_.pop_back();
        homes_.pop_back();
        auto it = st.children.find("\x01proto");
        if (!ok || it == st.children.end() || it->second.empty()) return false;
        out = it->second.back();
        out.actualRule = out.name; // preserve the winning candidate for actions/makes
        out.name = top; // the candidate node keeps its own span: a rule-body `<( … )>` trimmed it already
        endOut = endPos;
        return true;
    }
    std::map<std::string, std::string> bound;
    Regex* re = compiled(top, "", bound);
    if (!re || !re->ok()) return false;
    Regex::MState st{input, std::vector<std::pair<long, long>>(re->ncaps(), {-1, -1}), {}, {}, nullptr, this};
    st.startPos = startPos; st.hooks = &hooks; // the match starts at startPos (0 for .parse; a slang seam hands in a byte offset); wire the interpreter hooks
    long endPos = -1;
    scope_.push_back(std::move(bound)); // entry rule's params (defaults included) visible to its code blocks
    { auto ti = rules.find(top); homes_.push_back(ti != rules.end() ? ti->second.home : 0); }
    bool ok = re->matchNode(re->root(), st, startPos, [&](long e) {
        if (!subparse && e != (long)input.size()) return false; // require a full match
        endPos = e; return true;
    });
    scope_.pop_back();
    homes_.pop_back();
    if (!ok) return false;
    // `<( … )>` in the entry rule trims the capture, as it does for every subrule
    // (`.Str` of `token TOP { "0r" <( \w+ }` is "XIV"); matching still ends at endPos.
    out.name = top; out.from = st.capFrom >= 0 ? st.capFrom : startPos; out.to = st.capTo >= 0 ? st.capTo : endPos;
    out.caps = st.caps; out.named = st.named; out.made = st.made;
    out.kids = st.children.empty() ? nullptr : std::make_shared<const ChildMap>(std::move(st.children));
    out.listNames = re->listNamesPtr();
    // …and the POSITIONAL list captures, which only the subrule path carried:
    // a quantified group in the ENTRY rule (`token TOP { ( <normal> | <placeholder> )* }`)
    // reported $0 as its LAST occurrence instead of the list of all of them, so
    // DBDish::Pg's placeholder tokenizer rebuilt every query as the empty string.
    // The rule body's own `$0 $1 …` is its OUTERMOST scope, so a group nested in
    // another group is presented by that group and not here.
    {
        std::set<int> lc = re->listCapsPtr() ? *re->listCapsPtr() : std::set<int>();
        std::map<int, std::vector<std::pair<long, long>>> lr = std::move(st.capReps);
        re->localizeCaps(out.caps, lc, lr);
        if (!lc.empty()) out.listCaps = std::make_shared<const std::set<int>>(std::move(lc));
        if (!lr.empty())
            out.capReps = std::make_shared<const std::map<int, std::vector<std::pair<long, long>>>>(std::move(lr));
    }
    endOut = endPos;
    return true;
}

} // namespace rakupp

// ---- the tree as a JavaScript literal (--target=js) ---------------------------
#include <cstdio>
namespace rakupp {
namespace {
std::string jsQ(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '\\': o += "\\\\"; break;
            case '"': o += "\\\""; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            case 0: o += "\\0"; break;
            default:
                if (c < 0x20 || c == 0x7f) { char b[8]; std::snprintf(b, sizeof b, "\\x%02x", c); o += b; }
                else o += (char)c;
        }
    }
    return o + "\"";
}
}
std::string Regex::toJsTree(const std::function<std::string(const std::string&, const std::string&)>& embed) const {
    static const char* KNAME[] = { "Lit", "Any", "Class", "Seq", "Alt", "Conj", "Rep", "Group", "AnchorStart", "AnchorEnd",
                                   "WBLeft", "WBRight", "Nop", "Subrule", "Look", "Code", "VarMatch", "CapStart", "CapEnd", "CondRef" };
    std::function<std::string(const Node*)> walk = [&](const Node* n) -> std::string {
        if (!n) return "null";
        std::string o = "{k:\"" + std::string(KNAME[(int)n->k]) + "\"";
        auto flag = [&](const char* name, bool v) { if (v) o += std::string(",") + name + ":1"; };
        switch (n->k) {
            case K::Lit: o += ",lit:" + jsQ(n->lit); flag("icase", n->icase); flag("imark", n->imark); break;
            case K::Any: break;
            case K::Class: {
                if (!n->ranges.empty()) { o += ",ranges:["; bool f = true; for (auto& r : n->ranges) { o += (f ? "" : ",") + std::to_string(r.first) + "," + std::to_string(r.second); f = false; } o += "]"; }
                if (!n->cpRanges.empty()) { o += ",cp:["; bool f = true; for (auto& r : n->cpRanges) { o += (f ? "" : ",") + std::to_string(r.first) + "," + std::to_string(r.second); f = false; } o += "]"; }
                if (!n->clusterMembers.empty()) { o += ",clusters:["; bool f = true; for (auto& m : n->clusterMembers) { o += (f ? "" : ",") + jsQ(m); f = false; } o += "]"; }
                if (!n->classFlags.empty()) o += ",flags:" + jsQ(n->classFlags);
                if (!n->negClassFlags.empty()) o += ",negFlags:" + jsQ(n->negClassFlags);
                if (!n->uprop.empty()) o += ",uprop:" + jsQ(n->uprop);
                flag("negate", n->negate); flag("icase", n->icase);
                break;
            }
            case K::Rep:
                o += ",min:" + std::to_string(n->min) + ",max:" + std::to_string(n->max);
                flag("frugal", !n->greedy); flag("possessive", n->possessive); flag("sepTrail", n->sepTrail);
                if (n->sep) o += ",sep:" + walk(n->sep.get());
                if (!n->repCode.empty()) o += ",repCode:" + embed("range", n->repCode);
                break;
            case K::Alt: flag("firstMatch", n->firstMatch); flag("classCombo", n->classCombo); break;
            case K::Group:
                if (n->capIndex >= 0) o += ",cap:" + std::to_string(n->capIndex);
                if (!n->capName.empty()) o += ",capName:" + jsQ(n->capName);
                flag("listCap", n->listCap); flag("nestNames", n->nestNames);
                break;
            case K::AnchorStart: flag("multiline", n->multiline); flag("p5Line", n->p5Line); break;
            case K::AnchorEnd: flag("multiline", n->multiline); flag("absEnd", n->absEnd); break;
            case K::Subrule:
                {
                    std::string rn = n->ruleName; bool litAlt = rn.size() > 1 && rn[0] == '@' && rn[1] == '@';
                    if (litAlt) rn = rn.substr(1);
                    o += ",name:" + jsQ(rn); flag("icase", n->icase); flag("lit", litAlt);
                    if (!rn.empty() && (rn[0] == '$' || rn[0] == '@')) o += ",fn:" + embed("var", rn);   // <$var>: the value is the pattern; a bare @var (lit) is its strings
                }
                if (!n->ruleArgs.empty()) o += ",args:" + jsQ(n->ruleArgs) + ",argsFn:" + embed("args", n->ruleArgs);
                if (!n->ruleAlias.empty()) o += ",alias:" + jsQ(n->ruleAlias);
                flag("aliasDotted", n->aliasDotted); flag("noCapture", !n->ruleCapture);
                if (n->inlineRx) o += ",inline:" + n->inlineRx->toJsTree(embed);
                if (!n->dynCode.empty()) o += ",dyn:1,fn:" + embed("dyn", n->dynCode);   // <{ code }>: the block's value is the pattern
                if (n->recTarget) o += ",rec:1";
                break;
            case K::Look: flag("negate", n->negate); flag("behind", n->behind); break;
            case K::Code: o += ",code:" + jsQ(n->lit) + ",fn:" + embed(n->runOnly ? "run" : "assert", n->lit); flag("runOnly", n->runOnly); flag("ltmStop", n->ltmStop); flag("negate", n->negate); break;   // (`<!{ … }>`: without it the JS matcher read every one as `<?{ … }>`)
            case K::VarMatch: o += ",name:" + jsQ(n->lit) + ",fn:" + embed("var", n->lit); flag("icase", n->icase); flag("imark", n->imark); break;
            case K::CondRef: o += ",lit:" + jsQ(n->lit); break;
            default: break;
        }
        if (!n->kids.empty()) { o += ",kids:["; bool f = true; for (auto& k : n->kids) { o += (f ? "" : ",") + walk(k.get()); f = false; } o += "]"; }
        return o + "}";
    };
    std::string o = "{root:" + walk(root_.get()) + ",ncaps:" + std::to_string(ncaps_);
    if (icase_) o += ",icase:1";
    if (sigspace_) o += ",sigspace:1";
    if (ratchet_) o += ",ratchet:1";
    if (!listCaps_.empty()) { o += ",listCaps:["; bool f = true; for (int i : listCaps_) { o += (f ? "" : ",") + std::to_string(i); f = false; } o += "]"; }
    if (listNames_ && !listNames_->empty()) { o += ",listNames:["; bool f = true; for (auto& nm : *listNames_) { o += (f ? "" : ",") + jsQ(nm); f = false; } o += "]"; }
    if (hashNames_ && !hashNames_->empty()) { o += ",hashNames:["; bool f = true; for (auto& nm : *hashNames_) { o += (f ? "" : ",") + jsQ(nm); f = false; } o += "]"; }
    return o + "}";
}
} // namespace rakupp

#include "GrammarFast.inc"
