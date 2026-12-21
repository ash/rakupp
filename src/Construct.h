// Construct.h — what the default construction shares with the other places an
// attribute is given a value (`.clone`, a `$!x` parameter). See Construct.cpp.
#pragma once
#include "Interpreter.h"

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

}
