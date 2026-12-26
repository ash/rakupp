// PlainFill.h — the default construction of a plain class, planned once
#pragma once

#include "Value.h"

#include <memory>
#include <string>
#include <vector>

namespace rakupp {

class Interpreter;

// What `K.new(…)` stores for a class whose `.new` is the default construction
// (plainNewClass, ClassLanes.cpp) and whose attributes are all plain `$`,
// untyped or of one of six built-in types, or containers (Slot::kind): one
// slot an attribute, in the order runAttrDefaults stores them, each with the
// key it is stored under, that key's hash and the value it starts from. Built
// once per class and kept while the symbol generation finds it unchanged
// (ClassInfo::plainFill). The plans are the class's, freed with it: one it
// replaced may still be read by a construction on another thread.
struct PlainFill {
    struct Slot {
        std::string key;      // attrStoreKey's
        uint64_t hash = 0;    // ValueHash::keyHash(key)
        std::string name;     // the attribute's, which a named argument gives
        bool buildable = false;   // public or `is built`: a named argument may be for it
        bool takesArg = false;    // …and is, its class having no BUILD of its own
        Value dflt;           // Any (its type object, for a typed one), or its literal default
        // `has Int $.x`: 'I', 'N', 'S' or 'B' for Int, Num, Str or Bool — an
        // argument must then be a plain value of exactly that type for the
        // fill to store it (anything else is runAttrDefaults', check and all); 0 untyped.
        // '@' or '%': a container, fresh for each object, with its element type
        // in `elem` (none: untyped). 's' and 'n': `has str` and `has num`.
        char kind = 0;
        std::string elem{};
        bool hasDefault = false;   // `dflt` is a default written in the class
        Value seed{};              // …and this what the slot holds before it, where hooks run first (`turns`)
        const ClassInfo* turn = nullptr;   // the class on whose turn it is filled
        std::shared_ptr<const ClassAttr> at{};   // a container's attribute, for one that is given (fillContainer)
    };
    std::vector<Slot> slots;
    bool fills = false;     // every attribute is one the fill stores as runAttrDefaults would
    bool ok = false;        // …and one a loop kernel knows too (no native, no typed container)
    bool noHooks = false;   // no POPULATE, BUILD, TWEAK or DESTROY in the ancestry: nothing follows the fill
    bool turns = false;     // a hook could tell this fill from the class-by-class one (attrsTakeTurns): AttrBuild's then
    uint32_t lid = 0;       // the class's AttrLayout id when `slots` store exactly its keys, in its order (SPEED-PLAN S2)
    bool same(const PlainFill& o) const;
};

// Whether a plain stored value (plainStoredValue) is exactly of a typed slot's type
inline bool plainFillKindIs(char kind, const Value& v) {
    return kind != '@' && kind != '%' && v.t == (kind == 'I' ? VT::Int : kind == 'N' || kind == 'n' ? VT::Num : kind == 'S' || kind == 's' ? VT::Str : VT::Bool);
}

// What a typed or untyped `@`/`%` attribute of `ci` holds once it is given `v`,
// as runAttrDefaults' typedContainer makes it (Construct.cpp)
Value fillContainer(Interpreter& I, Value v, const ClassAttr& at, ClassInfo* ci);
// The plan for `ci`, a class plainNewClass answered 1 for. Never null.
const PlainFill* plainFillPlan(ClassInfo& ci);
// The attributes of `ci`, each stored under its bare name: for a reader of an
// object of a class whose construction no plan covers. False for a class with a
// second class parent, two attributes of one name, or a store key of its own.
bool readableAttrNames(ClassInfo* ci, std::vector<std::string>& names);
// The fill: `od`'s attributes from the named arguments `args` and the
// defaults, as runAttrDefaults leaves them. False, with nothing stored, when
// the plan or an argument is not one it takes; runAttrDefaults answers then.
bool plainFillRun(Interpreter& I, const PlainFill& pf, ObjectData& od, ClassInfo& ci, const ValueList& args);
// The same fill class by class, between the hooks (AttrBuild, Construct.h).
// Which argument fills which slot, in `given`; false as above. Then what each
// slot starts from, for all of them, and on each class's turn its values.
bool plainFillGiven(const PlainFill& pf, ClassInfo& ci, const ValueList& args, const Value* (&given)[16]);
void plainFillSeed(const PlainFill& pf, ObjectData& od);
void plainFillTurn(Interpreter& I, const PlainFill& pf, ObjectData& od, ClassInfo& ci, const ClassInfo* turn, const Value* const (&given)[16]);


// A class's `multi method new` candidates add to those of its ancestors and
// to Mu's, which is the default construction. `group` is the dispatcher of
// `new` found from `from`; this answers the ancestor whose own group is asked
// when that one takes none of the arguments, and puts its dispatcher in
// `group`. Null, with `group` null, when only Mu's is left. An ancestor's
// `new` that is no multi is hidden by the group and passed over.
ClassInfo* nextNewGroup(ClassInfo* from, Value*& group);
// Whether no user candidate can take a `.new` with named arguments only,
// whatever they are: `new` is a multi with no `proto` of the user's, and every
// candidate nextNewGroup reaches requires a positional. The default
// construction then answers every such call.
bool newNeedsPositional(ClassInfo& ci);
// Whether a class under the built-in `n` is constructed by Mu's `new` and
// `bless`, the built-in having none of its own.
bool constructsAsMu(const std::string& n);

}  // namespace rakupp
