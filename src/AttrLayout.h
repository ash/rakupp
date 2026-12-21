// AttrLayout.h — the keys an instance of a class stores its declared
// attributes under, in the order runAttrDefaults stores them
// (docs/dev/plans/OBJECT-SLOTS-PLAN.md). Batch 1 builds the layout and checks
// it against every object runAttrDefaults builds; nothing reads it yet.
#pragma once

#include "Value.h"

#include <memory>
#include <string>
#include <vector>

namespace rakupp {

// The ancestor chain runAttrDefaults walks (attrChainOf: the class itself,
// then its parents, and a second class parent's whole linearization), as it
// holds it: the first eight on its stack, the rest spilled.
struct AttrChainView {
    ClassInfo* const* buf;
    const std::vector<ClassInfo*>* spill;
    size_t n;
    ClassInfo* at(size_t i) const { return i < 8 ? buf[i] : (*spill)[i - 8]; }
};

// The classes a construction seeds and checks attributes on, most-derived
// first, into a stack buffer that spills past eight: the parent chain — a role
// that took the parent slot included — and, when a CLASS parent comes past the
// first (`is A is B`, or `does R is A`, where R took the slot), the whole
// linearization instead (attrChainMore). The walk followed `parent` alone, so
// A's (or B's) defaults never ran and its `is required` was never asked for:
// FunctionalParsers' `does … is Raku::AST` actions got none of their actions.
void attrChainMore(ClassInfo* ci, ClassInfo** buf, std::vector<ClassInfo*>& spill, size_t& n);   // InterpreterCalls.cpp
inline void attrChainOf(ClassInfo* ci, ClassInfo** buf, std::vector<ClassInfo*>& spill, size_t& n) {
    bool more = false;
    for (ClassInfo* c = ci; c; c = c->parent.get()) {
        if (n < 8) buf[n] = c; else spill.push_back(c);
        n++;
        for (auto& p : c->extraParents) more |= p && !p->isRole;
    }
    if (more) attrChainMore(ci, buf, spill, n);
}

// The levels of a chain in the order their attributes get their values: the
// least derived class first, and a role's right after those of the class that
// composes it, as Rakudo appends them (so a role's default reads the class's
// attributes). `f(level, the level of the class whose turn it is)`.
template <class F> void eachAttrLevel(const AttrChainView& chain, F&& f) {
    for (size_t i = chain.n; i-- > 0;) {
        if (i && chain.at(i)->isRole) continue;
        f(i, i);
        for (size_t r = i + 1; r < chain.n && chain.at(r)->isRole; r++) f(r, i);
    }
}

// `has Digest $.digest` beside `has &!digest`: same bare name, different
// sigils. The table is keyed by bare name, so the twins clobbered each other
// (Auth::SCRAM's callable ended up holding the enum). A non-$ twin stores
// under "&name"/"@name"/"%name"; the read/write paths try that spelling first.
// Twins are a matter of ONE class. The same name declared again by a subclass,
// whatever its sigil, is shadowing: the ancestor's slot is the class-qualified
// one and the subclass keeps the bare name, which is where its accessor reads
// (ClassInfo::findAccessorAttr). Counting sigils over the whole chain put
// `class B is A { has %.data }` under "%data", beside A's `has @.data`, and
// left `B.new.data` answering Any. Only a NON-$ attribute can need the
// sigil-prefixed spelling, so a class of plain `$` attributes never scans.
inline bool attrHasTwin(const ClassInfo* lvl, const ClassAttr& at) {
    for (auto& a2 : lvl->attrs)
        if (a2.sigil != at.sigil && a2.name == at.name) return true;
    return false;
}

// The key the attribute `at`, declared at level `lvlIx` of `chain`, is stored
// under: its bare name; "@name" for a non-$ attribute with a same-named twin
// of another sigil in its own class; either of them as "Owner\x01name" when a
// more derived level declares the name too. The one rule runAttrDefaults and the layout
// share, inline because runAttrDefaults asks it for every attribute of every
// construction (always inline: out of line, the call cost every construction
// ~86 instructions, objnew +0.8%). Points into `at` or into `buf`.
RAKUPP_ALWAYS_INLINE const std::string& attrStoreKey(const AttrChainView& chain, size_t lvlIx, const ClassAttr& at, std::string& buf) {
    const ClassInfo* lvl = chain.at(lvlIx);
    // a MORE-DERIVED class declares this name too: this level's storage is its
    // own, under a class-qualified key
    for (size_t k = 0; k < lvlIx; k++)
        for (auto& a2 : chain.at(k)->attrs)
            if (a2.name == at.name) {
                buf = lvl->name + "\x01";
                if (at.sigil != '$' && attrHasTwin(lvl, at)) buf += at.sigil;
                buf += at.name;
                return buf;
            }
    if (at.sigil != '$' && attrHasTwin(lvl, at)) { buf = std::string(1, at.sigil) + at.name; return buf; }
    return at.name;
}

// Does the chain of `ci` declare one attribute name twice? 0: no, so a name is
// its slot's key, whatever routine asks. 1: only as twins of different sigils
// in one class. 2: two of its classes declare it, so which slot `$!x` is
// depends on the class whose code says it. Decided once per class.
int attrsShadowedSlow(const ClassInfo* ci);
inline int attrsShadowed(const ClassInfo* ci) { return ci->shadowsAttrs >= 0 ? ci->shadowsAttrs : attrsShadowedSlow(ci); }

// What `$!x` means in code written in the class `owner`, for an object of
// `ci`: the declaration, and the key it is stored under (attrStoreKey's; in
// `buf`). `name` is the bare name, or "@name" for a twin (VarExpr::attrTwin).
// A class that declares no such name is not asked about: null, and the
// most derived declaration is the one meant. Both tiers find it here.
const ClassAttr* ownAttrIn(const ClassInfo* ci, const std::string& owner, char sigil, std::string_view bare, std::string& buf);

// The class of `ci`'s chain that `owner` names, or null.
const ClassInfo* chainClassNamed(const ClassInfo* ci, const std::string& owner);

struct AttrLayout {
    std::vector<std::string> keys;   // in store order (eachAttrLevel), declaration order within
    // the chain it was built from — each level and its attribute count — so a
    // class whose attributes change (makeTypedEx appends to exception classes,
    // the MOP adds) gets a new layout, and an object keeps the one it was built with
    std::vector<std::pair<const ClassInfo*, size_t>> built;
    // SPEED-PLAN S2: an id no other layout has (an object's table keeps it,
    // AttrTable::layoutId) and each key's ValueHash::keyHash
    uint32_t id = 0;
    std::vector<uint64_t> hashes;
};

// The layout for `ci` over `chain`, built once per version of the chain.
std::shared_ptr<const AttrLayout> attrLayoutFor(ClassInfo* ci, const AttrChainView& chain);

// The same for a construction: the class's current layout when it was built
// from this chain (no lock, no count), else attrLayoutFor's. Lives as long as ci.
bool attrLayoutMatches(const AttrLayout& l, const AttrChainView& chain);
inline const AttrLayout* attrLayoutNow(ClassInfo* ci, const AttrChainView& chain) {
    const AttrLayout* l = ci->attrLayoutHint.get();
    return l && attrLayoutMatches(*l, chain) ? l : attrLayoutFor(ci, chain).get();
}

// A site that reads the attribute stored under `key` (hash `h`) of objects of
// `ci`: the slot, or null when the table has no such key. A site remembers
// (lid, at), the layout and the entry the key sits at in it, and reads that
// entry directly while an object has that layout; else it finds the key, and
// remembers where when the object's layout is its class's current one and
// the key is one of the layout's own (not appended after it, by a mixin).
inline Value* attrSlotAt(AttrTable& t, const ClassInfo* ci, std::string_view key, uint64_t h, SlotMemo& m) {
    const uint32_t tl = t.layoutId();
    const uint64_t w = m.w.load(std::memory_order_relaxed);
    if (tl && tl == (uint32_t)(w >> 32)) return &t.slotAt((uint32_t)w);
    const int32_t e = t.entryOf(key, h ? h : ValueHash::keyHash(key));   // (h 0: not made yet)
    if (e < 0) return nullptr;
    if (tl) {
        const AttrLayout* l = ci->attrLayoutHint.get();
        if (l && l->id == tl && (size_t)e < l->keys.size()) m.w.store((uint64_t)tl << 32 | (uint32_t)e, std::memory_order_relaxed);
    }
    return &t.slotAt((size_t)e);
}

// RAKUPP_ATTR_LAYOUT_CHECK=<file> (batch 1): every object runAttrDefaults
// builds is compared with its class's layout, and each distinct difference is
// appended to the file as one line — pid, kinds, class, the keys stored, the
// layout's keys — with a summary line per process at exit. Null when unset.
extern const char* const g_attrLayoutCheck;
void attrLayoutCheck(const ObjectData& od, ClassInfo* ci, const AttrChainView& chain, bool wasEmpty);

}  // namespace rakupp
