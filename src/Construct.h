// Construct.h — what the default construction shares with the other places an
// attribute is given a value (`.clone`, a `$!x` parameter). See Construct.cpp.
#pragma once
#include "AttrLayout.h"
#include "Interpreter.h"
#include "PlainFill.h"

#include <set>
#include <string>

namespace rakupp {

extern const std::set<std::string> kQuantHashKinds;

// A value as an attribute's container takes it: a Nil is the attribute's
// default, and the readonly mark of the name it was read through stays there
Value nilResetForAttr(const Value& v, const ClassAttr& a);

// `t`, or what the composition of `ci` bound it to when it is a role's type
// parameter (then a copy in `held`)
const std::string& roleTypeIn(ClassInfo* ci, const std::string& t, std::string& held);

// Refuse a `$` attribute's value where `$!name = value` would; `ty` is the
// declared type, resolved, and `scope` where the class was declared
void checkAttrStore(Interpreter& I, Value& v, const ClassAttr& at, const std::string& ty, bool wasNil, Env* scope);

// An `@` or `%` attribute's value with the declared element type on it and asked of its elements
Value typedAttrContainer(Interpreter& I, Value v, const ClassAttr& at, ClassInfo* ci);

// The container a declaration names (`is List`, `is Set`, `is MyArray`), empty or
// filled from `given`; and the filling of an object that is one (DeclaredContainer.cpp)
bool declaredContainer(Interpreter& I, const std::string& type, char sigil, const Value* given, Value& out);
bool fillBoxedContainer(Interpreter& I, Value& obj, const Value& given, char sigil);

// Has the class whose turn level `i` of `chain` is filled on a `submethod
// BUILD` of its own? Then a named argument reaches its attributes through that.
bool attrLevelOwnsBuild(const AttrChainView& chain, size_t i);
// Must the attributes of `ci` be filled class by class, between the hooks?
// (PlainFill::turns is the answer, kept)
bool attrsTakeTurns(ClassInfo* ci);
// Has a hook given the attribute `at` a value already, in its slot?
bool attrWritten(const ObjectData& od, const Value& slot, const ClassAttr& at);

// The attributes of one object under construction. Rakudo builds an object
// class by class from the root: a class's BUILD, or its arguments when it has
// none, then the default of each attribute that has nothing yet, then its TWEAK.
// So a default sees what the hooks before it did, and a parent's hook does not
// see the child's part. begin() gives every attribute its value where no hook
// can tell; where one could (`turns`) it gives each what it starts from, and
// turn(c, …), called by the build chain between c's BUILD and its TWEAK, the rest.
struct Interpreter::AttrBuild {
    AttrBuild(Interpreter& I, const PRef<ObjectData>& od, const std::shared_ptr<ClassInfo>& ci, ValueList& args, bool hooksFollow);
    ~AttrBuild();
    AttrBuild(const AttrBuild&) = delete;
    enum Pass { All, Seed, Given, Default };
    void begin();
    void turn(ClassInfo* c, Pass p);   // (Given, then Default)
    // for runBuildChain, where nothing but turn() is to be done there
    BuildStep step() { return turns ? BuildStep{[](void* p, ClassInfo* c) {
        for (Pass s : {Given, Default}) static_cast<AttrBuild*>(p)->turn(c, s); }, this} : BuildStep{nullptr, nullptr}; }

    // the levels filled on the turn of the class at level `at`: its own, and its roles'
    template <class F> void eachOfTurn(size_t at, F&& f) const {
        f(at);
        for (size_t r = at + 1; r < chain.n && chain.at(r)->isRole; r++) f(r);
    }

    Interpreter& I;
    const PRef<ObjectData>& od;
    const std::shared_ptr<ClassInfo>& ci;
    ValueList& args;
    const bool turns;
    bool watching = false;   // the slots written are noted (attrInitWatchOpen)
    ClassInfo* chainBuf[8];
    std::vector<ClassInfo*> chainSpill;
    AttrChainView chain;

private:
    // The named arguments that fill an attribute, looked up before the walk: a
    // value given is stored DURING it, so a LATER default that reads an earlier
    // attribute sees it (`has Code:D $.converter = get-converter($!type)` in
    // Getopt::Long read the declared Str, never the Int passed). A std::map
    // here allocated a node and copied the key for every argument of every
    // construction; the list is the arguments of one call, searched linearly,
    // and borrows each key from `args`, which outlives it.
    struct GivenArg {
        std::string_view name;   // (the named argument's own key)
        const Value* val;
        const ClassAttr* at;
        bool onChain;            // a level of the chain declares it
    };
    // (a handful of named arguments: on the stack, spilling past eight)
    struct GivenList {
        GivenArg buf[8]; std::vector<GivenArg> spill; size_t n = 0;
        GivenArg* begin() { return n <= 8 ? buf : spill.data(); }
        GivenArg* end() { return begin() + n; }
        void push_back(const GivenArg& a) {
            if (n < 8) { buf[n++] = a; return; }
            if (n == 8) spill.assign(buf, buf + 8);
            spill.push_back(a); n++;
        }
    } given;
    const PlainFill* plan = nullptr;   // the walk is the plan's, with these arguments
    const Value* planGiven[16];
    signed char ownBuild[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
    std::string roleHeld;
    // `self` for the defaults: a Value wrapping the new object, made only when
    // one has to be evaluated, which for most constructions is never
    Value selfEarly;
    bool selfEarlyMade = false;

    struct Scope;
    bool givenAfterDefault(size_t at);
    bool ownsBuild(size_t i);
    void readArgs();
    const std::string& typeOf(const ClassAttr& at);
    Value namedStore(const Value* pv, const ClassAttr& at, Env* scope);
    Value typedContainer(Value v, const ClassAttr& at);
    void level(size_t lvlIx, Pass pass, Scope& sc);
};

}
