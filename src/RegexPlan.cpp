// RegexPlan.cpp — a regex prepared once for its every match
//
// `$t ~~ /foo/` in a loop paid for everything but the search at each turn:
// the pattern's text copied, read for adverbs, for `$` and `@` and `{`, the
// hooks a code block might need built and torn down, the compiled form looked
// up by that text. All of it has one answer for a pattern whose text reads
// nothing of its scope, and an RxPlan is that answer. Code in it is no
// objection: the text around the blocks is the same at every match, and what
// they do is asked when they run (RegexCode.cpp).
//
// A plan is kept under the pattern's TEXT and its declarator's flavour, per
// thread, as the compiled form is (compileRegexCached). So it belongs to no
// call site: a literal, an `rx//` in a variable, a `.grep` argument and
// compiled code all find the same one, and there is nothing to invalidate.
// What could make it wrong is a pattern that only looks self-contained.
// textStandsAlone therefore refuses whatever it does not recognise, and such
// a pattern takes regexMatch's full path, as before.
#include "BuiltinsShared.h"   // sharedSubject
#include "InterpreterParts.h"
#include "Regex.h"
#include "RegexCode.h"
#include <cstring>

namespace rakupp {

size_t rxClassEnd(const std::string& p, size_t i);   // InterpreterRegex.cpp: past a `<[…]>`/`<:…>` at i, or 0

struct RxPlan {
    std::string text;                  // the key: the pattern as written…
    signed char flavour = -1;          // …and 0 regex, 1 token, 2 rule (-1: an empty slot)
    bool on = false;                   // can be matched from here
    bool global = false;               // `m:g/…/`
    bool rules = false;                // calls a built-in rule, which a `my token` may replace
    bool captures = false;             // its Match holds more than its span
    unsigned wants = 0;                // it runs code: the hooks that takes (RxWants)
    std::shared_ptr<const Regex> re;
};

size_t rxLeadingAdverb(std::string_view pat, std::string_view adv) {
    size_t i = 0;
    for (;;) {
        while (i < pat.size() && pat[i] == ' ') i++;
        if (i >= pat.size() || pat[i] != ':') return std::string_view::npos;
        if (pat.substr(i, adv.size()) == adv) return i;
        size_t j = i + 1;
        if (j < pat.size() && pat[j] == '!') j++;
        const size_t b = j;
        while (j < pat.size() && ascii::isalnum((unsigned char)pat[j])) j++;
        if (j == b) return std::string_view::npos;
        if (j < pat.size() && pat[j] == '(') {
            int d = 0;
            while (j < pat.size()) { const char c = pat[j++]; if (c == '(') d++; else if (c == ')' && --d == 0) break; }
        }
        if (j < pat.size() && pat[j] != ' ' && pat[j] != ':') return std::string_view::npos;
        i = j;
    }
}

namespace {

// Is `p` a pattern whose text alone says what it matches? Outside quotes and
// character classes: no array, a `$` only where it is an anchor or names a
// capture, and no adverb but those the engine reads itself and `:g`. `code`:
// there is a block in it, or an assertion, whose own text is not looked into.
bool textStandsAlone(const std::string& p, bool& code) {
    auto block = [&](size_t& i) {   // i on a `{`: left on its `}`
        const size_t e = Regex::codeBlockEnd(p, i);
        if (!e || std::string_view(p).substr(i, e - i).find("&?") != std::string_view::npos) return false;   // (`&?ROUTINE` is the regex)
        i = e - 1; return code = true;
    };
    auto anchorEnds = [&](size_t i) {
        return i >= p.size() || p[i] == ')' || p[i] == ']' || p[i] == '|' || ascii::isspace((unsigned char)p[i]);
    };
    for (size_t i = 0; i < p.size(); i++) {
        const unsigned char c = (unsigned char)p[i];
        if (c < 0x20 && c != '\n' && c != '\t' && c != '\r') return false;   // a spliced sub-pattern's mark
        switch (c) {
            case '\\': i++; break;
            case '{': if (!block(i)) return false; break;
            case '}': case '@': case '#': return false;
            case '\'': case '"': {   // quoted text: literal, unless it could interpolate
                size_t j = i + 1;
                for (; j < p.size() && (unsigned char)p[j] != c; j++) {
                    if (p[j] == '\\') { j++; continue; }
                    if (p[j] == '$' || p[j] == '@' || p[j] == '{' || p[j] == '%' || p[j] == '&' ||
                        (unsigned char)p[j] < 0x20) return false;
                }
                if (j >= p.size()) return false;
                i = j;
                break;
            }
            case '<': {
                if (size_t e = rxClassEnd(p, i)) {
                    for (size_t k = i; k < e; k++)
                        if (p[k] == '(' && p[i + 1] != '[') return false;   // `<:Name(…)>` runs code
                    i = e - 1;
                    break;
                }
                const char n = i + 1 < p.size() ? p[i + 1] : '\0';
                const size_t b = n == '{' ? i + 1 : (n == '?' || n == '!') && i + 2 < p.size() && p[i + 2] == '{' ? i + 2 : 0;
                if (b) { i = b; if (!block(i) || i + 1 >= p.size() || p[i + 1] != '>') return false; i++; break; }
                if (n == '%' || n == '&' || n == ':' || n == '$') return false;
                break;
            }
            case '$': {
                const char n = i + 1 < p.size() ? p[i + 1] : '\0';
                if (n == '<' || ascii::isdigit((unsigned char)n)) break;   // a capture's name, or one read back
                if (n == '$') { if (!anchorEnds(i + 2)) return false; i++; break; }
                if (!anchorEnds(i + 1)) return false;
                break;
            }
            case ':': {
                size_t j = i + 1;
                if (j < p.size() && p[j] == '!') j++;
                const size_t b = j;
                while (j < p.size() && ascii::isalnum((unsigned char)p[j])) j++;
                const std::string_view w(p.data() + b, j - b);
                if (w.empty()) { if (b < p.size() && p[b] == ':') return false; break; }   // `a+:` is a ratchet
                if (j < p.size() && p[j] == '(') return false;
                if (w == "g" || w == "global") { if (j >= p.size() || p[j] != ' ' || b != i + 1) return false; break; }
                if (w == "i" || w == "ignorecase" || w == "m" || w == "ignoremark" || w == "r" || w == "ratchet" ||
                    w == "s" || w == "sigspace") break;
                return false;   // :c, :p, :nth, :x, :2nd, :ex, :ov, :P5, `:my`, and what nobody has met yet
            }
            default: break;
        }
    }
    return true;
}

// A capture-less Match: its lists are there when somebody asks (matchForce).
Value spanMatch(const std::shared_ptr<std::string>& orig, long from, long to) {
    Value v; v.t = VT::Match;
    v.s = std::string_view(*orig).substr((size_t)from, (size_t)(to - from));
    ValueExt& x = v.xw(); x.rFrom = from; x.rTo = to;
    auto m = makePayload<MatchData>();
    m->pending.v.store(true, std::memory_order_relaxed);   // (nobody else has seen it yet)
    v.setMatch(std::move(m));
    v.extM() = orig;
    return v;
}

// The slot a pattern's plan lives in: a few bytes of it say where to look, and
// the whole text says whether it is the one.
struct PlanTable { RxPlan slot[64][2]; };
RxPlan* planSlot(std::string_view t, signed char flavour, bool& hit) {
    static thread_local PlanTable tab;
    std::uint64_t h = 0;
    if (t.size() >= 8) {
        std::uint64_t a, b;
        std::memcpy(&a, t.data(), 8); std::memcpy(&b, t.data() + t.size() - 8, 8);
        h = a ^ (b * 0x9E3779B97F4A7C15ull);
    }
    else for (char c : t) h = h * 131 + (unsigned char)c;
    h = (h + t.size() * 7 + (unsigned)flavour) * 0x9E3779B97F4A7C15ull;
    RxPlan* way = tab.slot[h >> 58];
    for (int k = 0; k < 2; k++)
        if (way[k].flavour == flavour && way[k].text.size() == t.size() &&
            std::memcmp(way[k].text.data(), t.data(), t.size()) == 0) { hit = true; return &way[k]; }
    hit = false;
    std::swap(way[0], way[1]);   // the newer of the two stays
    return &way[0];
}

signed char flavourOf(const Value* rxVal, const std::string& declKind) {
    auto of = [](std::string_view k) { return k == "token" ? 1 : k == "rule" ? 2 : 0; };
    if (rxVal && rxVal->t == VT::Regex && !rxVal->hashKind.empty())
        if (int f = of(rxVal->hashKind.str())) return (signed char)f;
    return (signed char)(declKind.empty() ? 0 : of(declKind));
}

}

// The plan of a pattern, or null where the full path must run.
const RxPlan* Interpreter::rxPlanFor(std::string_view pattern, const Value* rxVal, const std::string& declKind) {
    if (pattern.size() > 1024) return nullptr;
    const signed char flavour = flavourOf(rxVal, declKind);
    bool hit;
    RxPlan* p = planSlot(pattern, flavour, hit);
    if (!hit) {
        RxPlan made;
        made.text = std::string(pattern); made.flavour = flavour;
        std::string pat = made.text;
        bool code = false;
        if (textStandsAlone(pat, code)) {
            // (as regexMatch takes them out)
            for (const char* adv : {":g ", ":global "}) {
                const size_t at = rxLeadingAdverb(pat, adv);
                if (at != std::string::npos) { made.global = true; pat.erase(at, std::strlen(adv)); }
            }
            made.re = compileRegexCached(pat, flavour == 1 ? "r" : flavour == 2 ? "sr" : "");
            made.on = made.re->ok() && made.re->badEscape().empty() && made.re->obsolete().empty() &&
                      made.re->standsAlone(made.rules, code ? &code : nullptr);
            if (made.on) { made.captures = made.re->captures(); if (code) made.wants = rxCodeWants(pat); }
            else made.re.reset();
        }
        *p = std::move(made);
    }
    return p->on && (!p->rules || namedRegex_.empty()) ? p : nullptr;
}

// One match of a prepared regex, and the `$/` it leaves. `held`: the string
// `subject` is the text of, which the Match then shares.
Value Interpreter::runRxPlan(const RxPlan& p, const std::string& subject, const CowStr* held, bool every,
                             const Value* rxVal, const std::string& declKind) {
    if (p.wants) return runRxCodePlan(p, subject, held, every, rxVal, declKind);
    const Regex& re = *p.re;
    std::shared_ptr<std::string> orig;   // the whole subject, kept by every Match of it
    auto keep = [&]() -> const std::shared_ptr<std::string>& {
        if (!orig) orig = held ? sharedSubject(*held) : std::make_shared<std::string>(subject);
        return orig;
    };
    // `if $t ~~ /foo/` lets go of its answer at once, so in a loop the `$/` of
    // the turn before is nobody else's by now: its blocks take the new span,
    // and its subject too when the text is the same.
    if (!p.global && !every && !p.captures && !matchVarSuppressed_)
        if (Value* slash = matchVarSlot(); slash && !slash->readonly) {
            long from = 0, to = 0;
            if (!re.searchSpan(subject, 0, from, to)) { *slash = Value::nil(); return Value::nil(); }
            if (!slash->isSpentSpan()) return *slash = spanMatch(keep(), from, to);
            Value v = slash->takeSpan();
            std::shared_ptr<void>& was = v.extM();
            const std::string& old = *static_cast<const std::string*>(was.get());
            if (&old != &subject && (subject.size() > 64 || old != subject)) was = keep();   // (a long text is shared, not compared)
            v.s = std::string_view(subject).substr((size_t)from, (size_t)(to - from));
            ValueExt& x = v.xw(); x.rFrom = from; x.rTo = to;
            *slash = v;
            return v;
        }
    // the next match from `pos` on, as a Match
    auto next = [&](long pos, long& from, long& to, Value& out) {
        if (!p.captures) {
            if (!re.searchSpan(subject, pos, from, to)) return false;
            out = spanMatch(keep(), from, to);
            return true;
        }
        RxMatch m;
        if (!re.search(subject, pos, m)) return false;
        from = m.from; to = m.to;
        out = matchFromSearch(m, subject, keep());
        return true;
    };
    long from = 0, to = 0;
    Value res;
    if (!p.global && !every) {
        if (!next(0, from, to, res)) res = Value::nil();
        setMatchVar(res);
        return res;
    }
    res = Value::array(); res.isList = true;
    ValueList& all = *res.arr();
    all.reserve(16);   // (a Match is a heavy Value to move at each of the first doublings)
    Value one;
    for (long pos = 0; pos <= (long)subject.size() && next(pos, from, to, one); pos = to > from ? to : to + 1)
        all.push_back(std::move(one));   // (past a match of nothing, one on)
    setMatchVar(res);
    return res;
}

// …and one with code in it, which runs where the regex was written: in the
// scope of the match for a literal there, in the scope it closed over for a
// regex that is a value. (What a block does may take this plan's slot.)
Value Interpreter::runRxCodePlan(const RxPlan& p, const std::string& subject, const CowStr* held, bool every,
                                 const Value* rxVal, const std::string& declKind) {
    const std::shared_ptr<const Regex> re = p.re;
    const bool all = p.global || every;
    const bool routine = rxVal && rxVal->t == VT::Regex && !rxVal->hashKind.empty();
    std::shared_ptr<std::string> orig;
    if (held) orig = sharedSubject(*held);
    GrammarHooks hooks;
    RxCodeRun run{subject, orig, routine || !declKind.empty() ? 0 : -1, {}, {}};
    rxCodeHooks(hooks, p.wants, run);
    Value res;
    if (all) { res = Value::array(); res.isList = true; }
    else res = Value::nil();
    {
        struct Back {
            ExecContext& t; std::shared_ptr<Env> cur;
            ~Back() { if (cur) t.cur = std::move(cur); }
        } back{tctx(), nullptr};
        if (rxVal && rxVal->t == VT::Regex && rxVal->ext()) {
            auto own = makeSlabShared<Env>();
            own->parent = std::static_pointer_cast<Env>(rxVal->ext());
            back.cur = std::exchange(tctx().cur, std::move(own));
        }
        for (long pos = 0; pos <= (long)subject.size();) {
            RxMatch m;
            run.made = PRef<Value>();
            if (!re->search(subject, pos, m, SubResolver(), nullptr, &hooks)) break;
            if (!orig) orig = std::make_shared<std::string>(subject);
            Value one = matchFromSearch(m, subject, orig);
            run.give(one);
            if (!all) { res = std::move(one); break; }
            res.arr()->push_back(std::move(one));
            pos = m.to > m.from ? m.to : m.to + 1;
        }
    }
    setMatchVar(res);
    return res;
}

// A plain Str matches on its own text, not on a copy of it, and its Match
// keeps that text too; anything else matches on its Str form.
// `all`: every match, as `:g` asks, whatever the pattern says.
bool Interpreter::regexMatchPrepared(const Value& topic, std::string_view pattern, const Value* rxVal, bool all, Value& out) {
    if (topic.t != VT::Str || !topic.enumName().empty() || !topic.hashKind.empty()) return false;
    const RxPlan* p = rxPlanFor(pattern, rxVal, std::string());
    if (!p) return false;
    if (const Ref<const StrBody> b = topic.s.bodyPtr()) { const CowStr held = topic.s; out = runRxPlan(*p, b->str(), &held, all, rxVal); }
    else out = runRxPlan(*p, topic.s.copyText(), nullptr, all, rxVal);
    return true;
}

Value Interpreter::regexMatchOn(const Value& topic, std::string_view pattern, const Value* rxVal, bool all) {
    if (Value m; regexMatchPrepared(topic, pattern, rxVal, all, m)) return m;
    if (all) return regexMatch(rxSubject(topic), ":g " + std::string(pattern), rxVal);
    return regexMatch(rxSubject(topic), pattern, rxVal);
}

bool Interpreter::regexAccepts(const Value& topic, std::string_view pattern, const Value* rxVal) {
    MatchVarGuard noSlash;
    if (const RxPlan* p = rxPlanFor(pattern, rxVal, std::string()); p && !p->wants) {
        long from, to;
        if (topic.t == VT::Str && topic.enumName().empty() && topic.hashKind.empty())
            if (const Ref<const StrBody> b = topic.s.bodyPtr()) return p->re->searchSpan(b->str(), 0, from, to);
        return p->re->searchSpan(rxSubject(topic), 0, from, to);
    }
    return regexMatch(rxSubject(topic), pattern, rxVal).truthy();
}

Value Interpreter::matchFromSearch(const RxMatch& m, const std::string& subject,
                                   const std::shared_ptr<std::string>& origStr) {
    auto mk = [&](long from, long to) { return spanMatch(origStr, from, to); };
    Value v = Value::matchVal(subject.substr(m.from, m.to - m.from), m.from, m.to);
    v.extM() = origStr;
    // A capture that captured something ITSELF was recorded as a child, and
    // that record — not the bare span — is what `$n` answers, so `$0[0]` of
    // `( (a) (b) )` reaches the inner captures.
    std::map<int, const std::vector<ParseNode>*> capKids;
    for (auto& kv : m.children)
        if (isPositionalKey(kv.first) && !kv.second.empty() && kv.second[0].capLocal >= 0)
            capKids[kv.second[0].capLocal] = &kv.second;
    for (size_t ci = 0; ci < m.caps.size(); ci++) {
        auto kit = capKids.find((int)ci);
        if (kit != capKids.end()) {
            const std::vector<ParseNode>& occ = *kit->second;
            if (occ.size() > 1 || m.listCaps.count((int)ci)) { // every iteration of a quantified capture
                Value lst = Value::array();
                for (auto& o : occ) lst.arrRef().push_back(matchFromNode(o, subject, origStr));
                v.arrRef().push_back(lst);
            } else v.arrRef().push_back(matchFromNode(occ[0], subject, origStr));
            continue;
        }
        if (m.listCaps.count((int)ci)) { // `(…)+`/`(…)*`/`(…)**n` → $ci is an Array of every occurrence
            Value lst = Value::array();
            auto it = m.capReps.find((int)ci);
            if (it != m.capReps.end())
                for (auto& o : it->second) lst.arrRef().push_back(mk(o.first, o.second));
            v.arrRef().push_back(lst);
            continue;
        }
        auto& c = m.caps[ci];
        if (c.first < 0) v.arrRef().push_back(Value::nil());
        else v.arrRef().push_back(mk(c.first, c.second));
    }
    // Rakudo sizes a match's positional list by what ACTUALLY matched, not by
    // how many groups the pattern has: `(a) | (x)(y)(z)` over "a" has ONE
    // capture, and `(a) (b)?` over "a" has one too. Only TRAILING unset
    // captures go — a hole in the middle stays, as `[(a)]? (b)` shows.
    while (v.arr() && !v.arr()->empty() && v.arr()->back().t == VT::Nil) v.arrRef().pop_back();
    for (auto& kv : m.named)
        if (!m.children.count(kv.first))
            v.hashRef()[kv.first] = mk(kv.second.first, kv.second.second);
    std::unordered_map<uint64_t, Value> aliasBuilt;   // an alias pair is one Match (ParseNode::aliasId)
    for (auto& kv : m.children) {
        if (isPositionalKey(kv.first)) continue;   // a NUMBER — presented above
        // `%<name>=…` — each occurrence's matched text is a Hash KEY (value undefined)
        if (m.hashNames && m.hashNames->count(kv.first)) {
            Value h = Value::makeHash();
            // …keyed by the occurrence's first positional capture when it
            // has one, and valued by its second
            auto span = [&](const std::pair<long, long>& p) {
                return subject.substr(p.first, p.second - p.first);
            };
            for (auto& c : kv.second) {
                if (!c.caps.empty() && c.caps[0].first >= 0) {
                    Value val = Value::any();
                    if (c.caps.size() > 1 && c.caps[1].first >= 0) val = Value::str(span(c.caps[1]));
                    h.hashRef()[span(c.caps[0])] = val;
                }
                else h.hashRef()[subject.substr(c.from, c.to - c.from)] = Value::any();
            }
            v.hashRef()[kv.first] = h;
            continue;
        }
        // a capture repeated under a quantifier collates into a list of Matches —
        // and a quantified name is a list even with a single occurrence
        bool asList = kv.second.size() > 1
                   || (m.listNames && m.listNames->count(kv.first));
        // A child carries its OWN captures — build it recursively rather than
        // as a bare span. `my regex ps { $<pr> = <Grammar::rule> }` matched
        // through `<ps>` produced a Match with an empty .hash, so URI::Path
        // could not tell which alternative had matched.
        auto childMatch = [&](const ParseNode& c) -> Value {
            if (!c.aliasId) return matchFromNode(c, subject, origStr);
            auto hit = aliasBuilt.find(c.aliasId);
            if (hit != aliasBuilt.end()) return hit->second;
            return aliasBuilt.emplace(c.aliasId, matchFromNode(c, subject, origStr)).first->second;
        };
        if (!asList) {
            v.hashRef()[kv.first] = childMatch(kv.second[0]);
        } else {
            Value arr = Value::array();   // a quantified NAMED capture is an Array, as in Rakudo
            for (auto& c : kv.second) arr.arr()->push_back(childMatch(c));
            v.hashRef()[kv.first] = arr;
        }
    }
    // a quantified capture that matched zero times is an empty list, not absent
    if (m.listNames) for (auto& nm : *m.listNames)
        if (!m.children.count(nm) && !v.hashRef().count(nm)) {
            Value arr = Value::array();
            v.hashRef()[nm] = arr;
        }
    // `%bases=( … )+` / `@a=( … )+` / `$x=( … )` alias a VARIABLE of the
    // enclosing scope, not a slot of `$/`: the regex compiler files them
    // under "\x02" + sigil + name, and they are written back here.
    for (auto it = v.hashRef().begin(); it != v.hashRef().end(); ) {
        const std::string k = it->first;
        if (k.size() < 3 || k[0] != '\x02') { ++it; continue; }
        Value got = it->second;
        it = v.hashRef().erase(it);
        Value* slot = tctx().cur ? tctx().cur->find(k.substr(1)) : nullptr;
        if (!slot) continue;
        if (k[1] == '%' && slot->hash()) {
            slot->hashRef().clear();
            if (got.hash()) for (auto& e : *got.hash()) slot->hashRef()[e.first] = e.second;
        }
        else if (k[1] == '@' && slot->arr()) {
            slot->arrRef().clear();
            if (got.arr()) for (auto& e : *got.arr()) slot->arrRef().push_back(e);
            else slot->arrRef().push_back(got);
        }
        else if (k[1] == '$') *slot = got;
    }
    return v;
}

}
