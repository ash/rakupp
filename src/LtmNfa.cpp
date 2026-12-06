// LtmNfa — declarative-prefix NFA builder + ranking runner (phase 1).
// See LtmNfa.h for the concept. The build walks Regex::Node (friend access);
// anything it does not understand conservatively ENDS the prefix, which can
// demote an alternative in the ranking but never break the final match —
// the commit phase still runs the real engine.
#include "AsciiCtype.h"
#include "LtmNfa.h"
#include "Regex.h"
#include "Unicode.h"
#include <algorithm>
#include <cctype>

namespace rakupp {

// ---- UTF-8: decode one codepoint at s[pos]; returns its byte width -------
static int cpAt(const std::string& s, long pos, uint32_t& cp) {
    if (pos < 0 || pos >= (long)s.size()) return 0;
    unsigned char b = (unsigned char)s[pos];
    if (b < 0x80) { cp = b; return 1; }
    int w = (b >= 0xF0) ? 4 : (b >= 0xE0) ? 3 : (b >= 0xC0) ? 2 : 1;
    if (pos + w > (long)s.size()) { cp = b; return 1; }
    static const uint32_t mask[5] = {0, 0x7F, 0x1F, 0x0F, 0x07};
    cp = b & mask[w];
    for (int i = 1; i < w; i++) cp = (cp << 6) | ((unsigned char)s[pos + i] & 0x3F);
    return w;
}

int LtmNfa::addState() {
    states_.push_back({});
    return (int)states_.size() - 1;
}
int LtmNfa::addPred(Pred p) {
    preds_.push_back(p);
    return (int)preds_.size() - 1;
}

// ---- predicate evaluation -------------------------------------------------
// A Class-node predicate re-reads the node's OWN match data — byte ranges,
// codepoint ranges, d/w/s-style flags with uppercase negation, difference
// members, whole-class negation, ASCII :i. (uprop/cluster/imark classes are
// never built into predicates: the builder terminates the prefix on them.)
bool charClassMatch(char flag, uint32_t cp);   // Regex.cpp — the matcher's own class test

// The SAME class test the matcher applies (Unicode-aware: `\w` takes þ, `\d`
// takes ٣, `<+alpha>` takes `_`, `\s` takes NBSP). The prefix automaton must
// agree with the engine: it drops every branch whose prefix it thinks cannot
// match, and an ASCII-only reading dropped `<+alnum> .+` over "þ," and left
// no branch at all (S05-metasyntax/longest-alternative.t).
static bool flagHit(char f, uint32_t c) {
    return charClassMatch(f, c);
}
bool LtmNfa::classMatch(const void* nodeV, uint32_t c) {
    auto* n = static_cast<const Regex::Node*>(nodeV);
    uint32_t probe = c;
    if (n->icase && probe < 128) probe = (uint32_t)ascii::tolower((int)probe);
    bool in = false;
    for (auto& r : n->ranges) {
        uint32_t lo = r.first, hi = r.second;
        if (n->icase) { lo = lo < 128 ? (uint32_t)ascii::tolower((int)lo) : lo;
                        hi = hi < 128 ? (uint32_t)ascii::tolower((int)hi) : hi; }
        if (probe >= lo && probe <= hi) { in = true; break; }
        if (n->icase && c >= r.first && c <= r.second) { in = true; break; }
    }
    if (!in) for (auto& r : n->cpRanges)
        if (c >= r.first && c <= r.second) { in = true; break; }
    if (!in) for (char f : n->classFlags) {
        if (ascii::islower((unsigned char)f) ? flagHit(f, c) : !flagHit((char)ascii::tolower(f), c)) { in = true; break; }
    }
    for (char f : n->negClassFlags)
        if (flagHit((char)ascii::tolower(f), c)) { in = false; break; } // difference members subtract LAST
    return n->negate ? !in : in;
}
bool LtmNfa::predMatch(const Pred& p, uint32_t c) {
    switch (p.kind) {
        case 'L':
            if (c == p.lit) return true;
            if (p.icase && c < 128 && p.lit < 128)
                return ascii::tolower((int)c) == ascii::tolower((int)p.lit);
            return false;
        case 'C': return classMatch(p.node, c);
        case 'M': { // :m literal — compare BASE codepoints (NFD first starter)
            auto base = [](uint32_t cp) -> uint32_t {
                if (cp < 0x80) return cp;
                for (uint32_t b : uniNormalize({cp}, 0))
                    if (uniCombiningClass(b) == 0) return b;
                return cp;
            };
            uint32_t cb = base(c), lb = base(p.lit);
            if (cb == lb) return true;
            if (p.icase && cb < 128 && lb < 128)
                return ascii::tolower((int)cb) == ascii::tolower((int)lb);
            return false;
        }
        case 'k': return c >= 0x80 && uniCombiningClass(c) != 0; // trailing combining mark
        case 'S': return c < 128 && ascii::isspace((int)c);
        case 'F': return flagHit((char)p.lit, c);
        case 'A': default: return true; // `.` matches every codepoint in Raku
    }
}

// ---- construction ----------------------------------------------------------
// Returns the exit state, or -1 when the node TERMINATES the prefix — in
// which case an accept for `branch` has already been recorded at the point
// the prefix reached.
int LtmNfa::buildNode(const void* nv, int from, int branch, int litDepth, int depth) {
    using K = Regex::K;
    auto accept = [&](int st) { // the SPEC's prefix end — a fair ranking point
        if (states_[st].acceptBranch < 0) states_[st].acceptBranch = branch;
        return -1;
    };
    auto acceptGap = [&](int st) { // a MODEL gap — ranking may be unfair here
        anyGap_ = true;
        return accept(st);
    };
    // Budget spent: the prefix ENDS here — an `accept`, not a gap. Two things
    // were wrong when this was a gap. The budget was CUMULATIVE over the whole
    // alternation, so a bushy early branch spent it all and every later branch
    // truncated at its first node; and the gap then demoted the WHOLE
    // alternation to the greedy full-match probe, which ranks by a different
    // rule entirely (longest MATCH, not longest declarative prefix) and so
    // takes the earliest-declared branch on every tie. LaTeX::Grammar (issue
    // #61) needs 22k states to model its `comp` in full: under the old rule its
    // `<atom>` branch — the one whose `'\log'` literal should win — was
    // truncated to nothing and `<func>` took every tie. Truncating is a
    // conservative UNDER-estimate of a prefix: it can demote a branch, but the
    // ranking still tries every candidate and the commit engine still decides.
    if (depth > 200 || states_.size() - branchStart_ > 4000) return accept(from);
    if (!nv) return from;
    auto* n = static_cast<const Regex::Node*>(nv);
    switch (n->k) {
        case K::Nop:
        case K::CapStart:
        case K::CapEnd:
            return from;
        case K::AnchorStart: case K::AnchorEnd:
        case K::WBLeft: case K::WBRight:
            // zero-width: phase 1 treats them as ε — over-permissive for the
            // RANKING only; the commit engine enforces them for real
            return from;
        case K::Lit: {
            int cur = from;
            long i = 0;
            while (i < (long)n->lit.size()) {
                uint32_t cp; int w = cpAt(n->lit, i, cp);
                if (!w) break;
                if (n->icase && cp >= 128) return acceptGap(cur); // non-ASCII folding: not in phase 1
                int nxt = addState();
                states_[nxt].litDepth = ++litDepth;
                Pred p; p.kind = n->imark ? 'M' : 'L'; p.lit = cp; p.icase = n->icase;
                states_[cur].edges.push_back({addPred(p), nxt});
                cur = nxt;
                if (n->imark) {
                    // :m consumes the WHOLE input cluster: base compare above,
                    // then any combining marks — a self-loop mark predicate,
                    // mirroring the commit path's uniClusterEndUtf8 advance
                    Pred mk; mk.kind = 'k';
                    int mi = addPred(mk);
                    states_[cur].edges.push_back({mi, cur});
                }
                i += w;
            }
            return cur;
        }
        case K::Any: case K::Class: {
            // A property class (`<:L>`) ENDS the prefix, as it does in Rakudo's
            // automaton: a fair ranking point, not a model gap. Rakudo 2026.11:
            // `<:L> {} <:L>+ | <[a..z]> <[a..z]>` on "abc" is "ab" (the second
            // branch has the longer prefix, two against none), and with the
            // classes exchanged it is "abc". As a gap it sent every alternation
            // and proto that could reach an identifier written with `<:L>` to
            // the full-match probe.
            if (n->k == K::Class && !n->uprop.empty() && n->clusterMembers.empty() && !n->imark)
                return accept(from);
            if (n->k == K::Class &&
                (!n->uprop.empty() || !n->clusterMembers.empty() || n->imark))
                return acceptGap(from); // needs machinery phase 1 does not model
            int nxt = addState();
            states_[nxt].litDepth = litDepth; // classes do not extend the LITERAL prefix
            Pred p;
            if (n->k == K::Class) { p.kind = 'C'; p.node = nv; }
            else p.kind = 'A';
            states_[from].edges.push_back({addPred(p), nxt});
            return nxt;
        }
        case K::Seq: {
            int cur = from;
            for (auto& kid : n->kids) {
                cur = buildNode(kid.get(), cur, branch, states_[cur].litDepth, depth + 1);
                if (cur < 0) return -1; // terminated inside: accept already placed
            }
            return cur;
        }
        case K::Group:
            return n->kids.empty() ? from
                 : buildNode(n->kids[0].get(), from, branch, litDepth, depth + 1);
        case K::Alt: {
            // `||` is NOT declarative: it ENDS the prefix (S05). Following kid 0
            // instead modelled a string the branch need not match, and the branch
            // was then pruned outright — DBDish::Pg's array grammar spells its
            // escapes `[<-[\\"]> || '\\"' || '\\\\']*`, so `"a\\"b"` matched
            // <quoted-string> perfectly well while ranking dropped it and the
            // whole parse failed. (The parser-synthesized composed-class Alt
            // `<+a +b>` is a one-char UNION, not a `||`, and still unions:
            // modeling it as kid 0 under-matched the prefix and wrongly pruned
            // the branch — longest-alternative.t test 41, the URI grammar's
            // `<[\-+.] +uri_alpha +digit>*`.)
            // …but its FIRST branch does take part (S05-metasyntax/longest-
            // alternative.t: `'foo' | ('food' || 'doof')` over "food" is "food").
            // The prefix may end right here as well, so a branch whose first
            // alternative cannot match is ranked short, never pruned.
            if (n->firstMatch && !n->classCombo) {
                accept(from);
                return n->kids.empty() ? -1 : buildNode(n->kids[0].get(), from, branch, litDepth, depth + 1);
            }
            int join = -1;
            for (auto& kid : n->kids) {
                int e = buildNode(kid.get(), from, branch, litDepth, depth + 1);
                if (e < 0) continue;              // that path's prefix ended inside
                if (join < 0) join = addState();
                states_[e].eps.push_back({join, 0});
                if (states_[join].litDepth < states_[e].litDepth)
                    states_[join].litDepth = states_[e].litDepth;
            }
            return join; // -1 if every path terminated (accepts are placed)
        }
        case K::Conj:
            return acceptGap(from); // `&` — not worth NFA intersection (plan)
        case K::Rep: {
            if (!n->repCode.empty()) return accept(from); // runtime bounds end the prefix
            const Regex::Node* body = n->kids.empty() ? nullptr : n->kids[0].get();
            if (!body) return from;
            long mn = n->min, mx = n->max;
            if (mn > 8) mn = 8;                    // cap the unroll; shorter prefix is safe
            int cur = from;
            for (long i = 0; i < mn; i++) {
                if (i > 0 && n->sep) {
                    cur = buildNode(n->sep.get(), cur, branch, states_[cur].litDepth, depth + 1);
                    if (cur < 0) return -1;
                }
                cur = buildNode(body, cur, branch, states_[cur].litDepth, depth + 1);
                if (cur < 0) return -1;
            }
            // `X* % Y` (min 0) is `[ X [ Y X ]* ]?` — the FIRST element takes
            // NO leading separator. The generic tail below models the whole
            // thing as `(Y X)*`, which says every non-empty list OPENS with a
            // separator; the NFA then rules the branch out the moment it sees
            // an element there, and `|` prunes a branch that plainly matches.
            // `token call { 'f(' <e>* % ',' ')' }` matched `f(1,2)` called
            // directly and not through `<call> | <asg>` — nor even through
            // `<call> | 'zzzz'`, where the other branch cannot match anything,
            // which is what shows it to be pruning and not mis-ranking. The
            // one input that survived was `f()`, the zero-element case the
            // `(Y X)*` shape does model. Rakudo has the same bug (issue #94,
            // roast's S05-metasyntax/proto-token-ltm.t covers `%` with `**2`,
            // `**3..3`, `**1..*`, `?` and `+` — every quantifier but this one);
            // we build the real shape instead.
            //
            // An element whose expansion TERMINATES the prefix (a recursive
            // subrule, a `{…}`) still places its accept at this loop entry,
            // reachable, because the zero-element ε to `join` is added first —
            // that is what a JSON grammar's `<value>* % ','` needs to keep its
            // only viable branch.
            if (n->sep && n->min == 0 && mx != 0) {
                int join = addState();
                states_[cur].eps.push_back({join, 0});         // zero elements
                int first = buildNode(body, cur, branch, states_[cur].litDepth, depth + 1);
                if (first < 0) return join;                    // element ended the prefix
                states_[first].eps.push_back({join, 0});       // exactly one element
                if (states_[join].litDepth < states_[first].litDepth)
                    states_[join].litDepth = states_[first].litDepth;
                if (mx < 0) {                                  // unbounded: one ε-looped `Y X`
                    int e = buildNode(n->sep.get(), first, branch, states_[first].litDepth, depth + 1);
                    if (e >= 0) e = buildNode(body, e, branch, states_[e].litDepth, depth + 1);
                    if (e >= 0) states_[e].eps.push_back({first, 0});
                }
                else {                                         // bounded tail, capped like the unroll
                    long extra = mx - 1; if (extra > 8) extra = 8;
                    int c2 = first;
                    for (long i = 0; i < extra; i++) {
                        c2 = buildNode(n->sep.get(), c2, branch, states_[c2].litDepth, depth + 1);
                        if (c2 < 0) break;
                        c2 = buildNode(body, c2, branch, states_[c2].litDepth, depth + 1);
                        if (c2 < 0) break;
                        states_[c2].eps.push_back({join, 0});
                    }
                }
                return join;
            }
            if (mx < 0) { // unbounded tail: one ε-looped copy (sep included)
                int loopIn = cur;
                int e;
                if (n->sep) {
                    e = buildNode(n->sep.get(), loopIn, branch, states_[loopIn].litDepth, depth + 1);
                    if (e >= 0) e = buildNode(body, e, branch, states_[e].litDepth, depth + 1);
                }
                else e = buildNode(body, loopIn, branch, states_[loopIn].litDepth, depth + 1);
                if (e >= 0) states_[e].eps.push_back({loopIn, 0});
            }
            else if (mx > n->min) { // bounded optional tail, capped like the unroll
                long extra = mx - n->min; if (extra > 8) extra = 8;
                int join = addState();
                states_[cur].eps.push_back({join, 0});
                int c2 = cur;
                for (long i = 0; i < extra; i++) {
                    if (n->sep) {
                        c2 = buildNode(n->sep.get(), c2, branch, states_[c2].litDepth, depth + 1);
                        if (c2 < 0) break;
                    }
                    c2 = buildNode(body, c2, branch, states_[c2].litDepth, depth + 1);
                    if (c2 < 0) break;
                    states_[c2].eps.push_back({join, 0});
                }
                cur = join;
            }
            return cur;
        }
        case K::Code:
            if (n->ltmStop) return accept(from);   // a bare {…} ends the prefix
            // :my declarations AND the <?{…}>/<!{…}> assertions are zero-width
            // and DO NOT terminate LTM (protoregex.t 23-24; oracle: on "aaa",
            // `a <?{1}> .+ | aa` matches "aaa"). ε for the RANKING is
            // over-permissive in the failing-assertion direction, and the
            // commit engine enforces the assertion for real — same contract
            // as anchors.
            return from;
        case K::VarMatch: // a back-reference IS the spec's prefix end
            return accept(from);
        case K::Subrule: { // phase 3: inline the callee's declarative prefix
            // `<{ code }>` — the pattern is decided at match time, so like a
            // back-reference it IS the prefix end
            if (!n->dynCode.empty()) return accept(from);
            // <sym> is the candidate's literal token (proto dispatch)
            if (n->ruleName == "sym" && !curSym_.empty()) {
                int cur = from;
                long i = 0;
                while (i < (long)curSym_.size()) {
                    uint32_t cp; int w = cpAt(curSym_, i, cp);
                    if (!w) break;
                    int nxt = addState();
                    states_[nxt].litDepth = ++litDepth;
                    Pred p; p.kind = 'L'; p.lit = cp;
                    states_[cur].edges.push_back({addPred(p), nxt});
                    cur = nxt;
                    i += w;
                }
                return cur;
            }
            // recursion IS the spec's prefix end (a rule already being
            // expanded ends the prefix there, as in Rakudo)
            for (auto& nm : expandStack_)
                if (nm == n->ruleName) return accept(from);
            if (!buildCtx_ || (!n->ruleArgs.empty() && !buildCtx_->grammar))
                return acceptGap(from); // a lexical call with arguments / no resolution: a gap
            // grammar route first: already-compiled rules, <ws>, builtin classes.
            // A call's ARGUMENTS do not change a grammar rule's prefix (its
            // parameters end it wherever the body reads one), so `<p(1)>` ranks
            // as `<p>` does — Rakudo's NFA, too, inlines the callee.
            if (buildCtx_->grammar) {
                const void* reOut = nullptr; char flag = 0;
                int how = buildCtx_->grammar(n->ruleName, reOut, flag);
                if (!n->ruleArgs.empty() && how != 1 && how != 5 && how != 6) return acceptGap(from);
                // A call of `ws` ends the prefix whoever wrote the rule: the
                // grammar's own `token ws { … }` as much as the built-in one.
                // Rakudo 2026.11: `'ab' | 'a' <.ws> 'b '` on "ab " is "ab"
                // with `token ws { ' '* }` declared, and "ab " when the same
                // rule is called by any other name.
                if (how == 1 && n->ruleName == "ws") return accept(from);
                switch (how) {
                    case 6: return accept(from);   // a multi rule's call: the prefix ends at it
                    case 1: {
                        auto* callee = static_cast<const Regex*>(reOut);
                        expandStack_.push_back(n->ruleName);
                        int e = buildNode(callee->root_.get(), from, branch, litDepth, depth + 1);
                        expandStack_.pop_back();
                        return e; // callee Regex is owned by the matcher, which outlives us
                    }
                    case 2: return accept(from); // the built-in <ws> (see below)
                    case 3: { // single built-in class: one predicate edge
                        int nxt = addState();
                        states_[nxt].litDepth = litDepth;
                        Pred p; p.kind = 'F'; p.lit = (uint32_t)(unsigned char)flag;
                        states_[from].edges.push_back({addPred(p), nxt});
                        return nxt;
                    }
                    case 4: { // the built-in <ident>: <alpha> \w*
                        int nxt = addState();
                        states_[nxt].litDepth = litDepth;
                        Pred a; a.kind = 'F'; a.lit = 'a';
                        Pred w; w.kind = 'F'; w.lit = 'w';
                        states_[from].edges.push_back({addPred(a), nxt});
                        states_[nxt].edges.push_back({addPred(w), nxt});
                        return nxt;
                    }
                    case 5: { // a nested proto: the union of its candidates, as Rakudo's
                        // NFA has it. As a gap it sent the CALLING proto to the
                        // full-match probe, which ran a sibling's `|| <.panic>`:
                        // Cro templates' `<!DOCTYPE html>` died as a "malformed
                        // condition tag" (#286).
                        std::vector<const void*> bodies; std::vector<std::string> syms;
                        if (!buildCtx_->proto || !buildCtx_->proto(n->ruleName, bodies, syms))
                            return acceptGap(from);
                        std::string outerSym = curSym_;
                        expandStack_.push_back(n->ruleName);
                        int join = -1;
                        for (size_t i = 0; i < bodies.size(); i++) {
                            curSym_ = syms[i]; // a candidate's <sym> is its OWN literal
                            auto* callee = static_cast<const Regex*>(bodies[i]);
                            int e = buildNode(callee->root_.get(), from, branch, litDepth, depth + 1);
                            if (e < 0) continue; // that candidate's prefix ended inside
                            if (join < 0) join = addState();
                            states_[e].eps.push_back({join, 0});
                            if (states_[join].litDepth < states_[e].litDepth)
                                states_[join].litDepth = states_[e].litDepth;
                        }
                        expandStack_.pop_back();
                        curSym_ = outerSym;
                        return join; // -1 if every candidate's prefix ended inside
                    }
                    default: break; // fall through to the lexical route
                }
            }
            // the match path hardcodes <ws> for lexical regexes (no shadowing),
            // so the \s* model applies whenever the grammar route didn't claim it
            // …and it ENDS the prefix: Rakudo's `ws` opens with `<!ww>`, a
            // lookaround, so a `rule`'s implicit <.ws> stops LTM right there
            // (`rule { \w+ '-'+ }` ranks at the word, below `token { \w+ '-' }`)
            if (n->ruleName == "ws") return accept(from);
            // A QUALIFIED call — `<dt=DateTime::Parse::Grammar::rfc1123-date>`, a
            // rule of ANOTHER grammar — ends the prefix the way Rakudo's NFA ends
            // it: a fair ranking point, not a model gap. As a gap it sent the
            // whole proto to the full-match probe, which let Cro's
            // `cookie-av:sym<extension> { <path> }` beat `:sym<expires> { :i
            // 'Expires=' <dt=…> }` and dropped every cookie's Expires.
            if (n->ruleName.find("::") != std::string::npos) return accept(from);
            if (!buildCtx_->hooks || !buildCtx_->hooks->namedRule)
                return acceptGap(from);
            std::string text, flags;
            if (!buildCtx_->hooks->namedRule(n->ruleName, text, flags))
                return acceptGap(from); // builtins, protos, qualified names, rules
            auto callee = std::make_unique<Regex>(text, flags);
            if (!callee->ok()) return acceptGap(from);
            expandStamps_[n->ruleName] = text;
            expandStack_.push_back(n->ruleName);
            int e = buildNode(callee->root_.get(), from, branch, litDepth, depth + 1); // friend access
            expandStack_.pop_back();
            owned_.push_back(std::move(callee)); // the NFA borrows its Nodes: keep it alive
            return e; // -1 propagates: the callee's own prefix end was recorded
        }
        case K::Look:
            // A lookaround IS the spec's prefix end — it does NOT continue the
            // prefix the way a zero-width `<?{…}>` does (K::Code above), and it
            // is NOT a model gap: the branch stays a ranking candidate at the
            // length reached here. Oracle (LaTeX::Grammar, issue #61): on
            // "r1abcdefgh", `'r1ab' <?before 'c'> 'cdefgh' | 'r1ab' 'cdefgh'`
            // picks the SECOND branch in Rakudo — continuing the prefix would
            // tie at 10 and take the first. Same for `<!before>`; a branch whose
            // prefix ends at a leading lookaround is still tried (ranked last),
            // it is never pruned. Marking this a gap instead degraded the WHOLE
            // alternation to the greedy probe, which ranks by full-match end and
            // so picked the earlier-declared branch on every tie.
            return accept(from);
        default:
            return acceptGap(from);
    }
}

std::unique_ptr<LtmNfa> LtmNfa::buildForAlt(const Regex& re, const void* altNode,
                                            const LtmExpand* ctx) {
    auto* alt = static_cast<const Regex::Node*>(altNode);
    if (!alt || alt->k != Regex::K::Alt) return nullptr;
    std::unique_ptr<LtmNfa> nfa(new LtmNfa());
    nfa->owner_ = &re;
    nfa->buildCtx_ = ctx;
    nfa->nBranches_ = (int)alt->kids.size();
    nfa->addState(); // state 0 = entry
    for (int b = 0; b < (int)alt->kids.size(); b++) {
        // each branch gets its OWN entry state, ε-linked from state 0 — if
        // branches build directly from the shared entry, a sibling's Rep
        // loop-back through it re-anchors every other branch mid-string
        // (found by the harness on `a* | aa` over "aaa": branch 1 reported
        // a prefix end of 3)
        int entry = nfa->addState();
        nfa->states_[0].eps.push_back({entry, 0});
        nfa->branchStart_ = nfa->states_.size(); // each branch gets its own size budget
        int e = nfa->buildNode(alt->kids[b].get(), entry, b, 0, 0);
        if (e >= 0) nfa->states_[e].acceptBranch = b; // fully declarative: accept at the end
    }
    nfa->buildCtx_ = nullptr; // build-time only; rank() never resolves anything
    nfa->branchStart_ = 0;
    return nfa;
}

std::unique_ptr<LtmNfa> LtmNfa::buildForBranches(const std::vector<const void*>& regexes,
                                                 const std::vector<std::string>& syms,
                                                 const LtmExpand* ctx) {
    std::unique_ptr<LtmNfa> nfa(new LtmNfa());
    nfa->buildCtx_ = ctx;
    nfa->nBranches_ = (int)regexes.size();
    nfa->addState(); // state 0 = entry
    for (int b = 0; b < (int)regexes.size(); b++) {
        auto* re = static_cast<const Regex*>(regexes[b]);
        if (!re || !re->root_) { nfa->anyGap_ = true; continue; }
        int entry = nfa->addState();
        nfa->states_[0].eps.push_back({entry, 0});
        nfa->curSym_ = b < (int)syms.size() ? syms[b] : std::string();
        nfa->branchStart_ = nfa->states_.size(); // each branch gets its own size budget
        int e = nfa->buildNode(re->root_.get(), entry, b, 0, 0);
        if (e >= 0) nfa->states_[e].acceptBranch = b;
    }
    nfa->curSym_.clear();
    nfa->buildCtx_ = nullptr;
    nfa->branchStart_ = 0;
    return nfa;
}

bool LtmNfa::stillValid(const GrammarHooks* hooks) const {
    if (expandStamps_.empty()) return true; // nothing expanded: always valid
    if (!hooks || !hooks->namedRule) return false;
    for (auto& kv : expandStamps_) {
        std::string text, flags;
        if (!hooks->namedRule(kv.first, text, flags) || text != kv.second)
            return false; // the name resolves differently now: rebuild
    }
    return true;
}

// ---- the ranking runner -----------------------------------------------------
std::vector<LtmNfa::Ranked> LtmNfa::rank(const std::string& s, long pos) const {
    const int N = (int)states_.size();
    // Per live state we carry the PATH-DEPENDENT leading-literal run: the
    // count of consecutive literal edges from the scan start, FROZEN at the
    // first non-literal edge. It must be path-dependent — a static per-state
    // value poisons ties: in `token bar { aa | <foo> }` the dead `aa` path's
    // literal count leaked onto the join state and beat `foo` on input the
    // `aa` path never matched (longest-alternative.t test 35).
    // Encoding: -1 = dead; else (run << 1) | frozenBit. Bigger raw value =
    // longer run (frozen compares equal-run below unfrozen, which is fine —
    // an unfrozen equal run can only grow).
    auto runOf   = [](long v) { return v >> 1; };
    auto frozen  = [](long v) { return (v & 1) != 0; };
    auto mk      = [](long run, bool fr) { return (run << 1) | (fr ? 1 : 0); };
    std::vector<long> cur(N, -1), nxt(N, -1);
    std::vector<long> bestEnd(nBranches_, -1), bestLit(nBranches_, 0);
    // ε-closure, recording accepts at position `at` with the PATH's run
    auto close = [&](std::vector<long>& set, long at) {
        std::vector<int> work;
        for (int i = 0; i < N; i++) if (set[i] >= 0) work.push_back(i);
        while (!work.empty()) {
            int st = work.back(); work.pop_back();
            int b = states_[st].acceptBranch;
            if (b >= 0) {
                long lit = runOf(set[st]);
                if (at > bestEnd[b] || (at == bestEnd[b] && lit > bestLit[b])) {
                    bestEnd[b] = at; bestLit[b] = lit;
                }
            }
            for (auto& e : states_[st].eps)
                if (set[e.first] < set[st]) { set[e.first] = set[st]; work.push_back(e.first); }
        }
    };
    cur[0] = mk(0, false);
    close(cur, pos);
    long p = pos;
    while (p < (long)s.size()) {
        uint32_t cp; int w = cpAt(s, p, cp);
        if (!w) break;
        std::fill(nxt.begin(), nxt.end(), -1L);
        bool any = false;
        for (int i = 0; i < N; i++) {
            if (cur[i] < 0) continue;
            for (auto& e : states_[i].edges) {
                if (!predMatch(preds_[e.first], cp)) continue;
                bool isLit = preds_[e.first].kind == 'L';
                long v = frozen(cur[i]) ? cur[i]
                       : isLit          ? mk(runOf(cur[i]) + 1, false)
                                        : mk(runOf(cur[i]), true); // first non-lit edge freezes
                if (v > nxt[e.second]) { nxt[e.second] = v; any = true; }
            }
        }
        if (!any) break;
        p += w;
        cur.swap(nxt);
        close(cur, p);
    }
    std::vector<Ranked> out;
    for (int b = 0; b < nBranches_; b++)
        if (bestEnd[b] >= 0) out.push_back({b, bestEnd[b], bestLit[b]});
    std::stable_sort(out.begin(), out.end(), [](const Ranked& a, const Ranked& b) {
        if (a.prefixEnd != b.prefixEnd) return a.prefixEnd > b.prefixEnd;
        if (a.litPrefix != b.litPrefix) return a.litPrefix > b.litPrefix;
        return a.branch < b.branch; // declaration order
    });
    return out;
}

} // namespace rakupp
