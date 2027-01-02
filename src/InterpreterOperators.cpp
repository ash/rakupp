// InterpreterOperators.cpp — operators, mixins, phasers, gather, reductions and subscripts
//
// One of the parts InterpreterParts.h lists; what they share is declared there.
#include "ComplexOps.h"
#include "InterpreterParts.h"
#include "AttrLayout.h"
#include "CallCheck.h"

namespace rakupp {

// Is an operand a Whatever (or a curried WhateverCode) that came from somewhere
// ELSE — a variable, a return, an element — rather than from a `*` written at
// this site? Currying is syntactic, so only a written star composes.
bool Interpreter::whateverArrivedAsValue(Binary* b, const Value& l, const Value& r) {
    auto wish = [](const Value& v) {
        return v.t == VT::Whatever || (v.t == VT::Code && v.code() && v.code()->ci().isWhateverCode);
    };
    if (!wish(l) && !wish(r)) return false;
    return !exprHasWhateverLit(b->lhs.get()) && !exprHasWhateverLit(b->rhs.get());
}

// An infix made by a metaoperator: `X`, `Z`, `R` or `S` in front of another one,
// or a hyper around it; the plain `X` and `Z` too. (`Xor` is `X` over `or`;
// `!eq` is no such thing here: a negated infix curries as its base does.)
bool isMetaInfix(std::string_view op) {
    if (op == "X" || op == "Z") return true;
    if (op.size() < 2) return false;
    const auto side = [](std::string_view s) { return s == ">>" || s == "<<" || s == "\xC2\xBB" || s == "\xC2\xAB"; };
    if (op.size() >= 5 && side(op.substr(0, 2)) && side(op.substr(op.size() - 2))) return true;
    if (op[0] != 'X' && op[0] != 'Z' && op[0] != 'R' && op[0] != 'S') return false;
    const std::string_view base = op.substr(1);
    return !ascii::isalnum((unsigned char)base[0]) || isWordInfixName(base) || base == "o" || isMetaInfix(base);
}

// Under a metaoperator a `*` WRITTEN in either operand makes the whole of it a
// WhateverCode, whatever the operator is: `(1, 2) X~~ *.so`, `5 Rxx *`,
// `(1, 2) Z (* + 1)` (Rakudo since 2026.11). Only the bare `~~` and `!~~` leave
// a WhateverCode on their right alone, and a star that is a value, `(*)` or a
// variable's, is an operand like another.
bool Interpreter::metaInfixCurries(const Binary* b) {
    const std::string& op = b->op;
    if (b->curryClosed) return false;
    if (!isMetaInfix(op)) {
        bool overUserOp = false;   // `Rpl`, `XRpl` over the program's own `infix:<pl>`
        Env* env = tctx().cur.get();
        for (size_t i = 1; env && !overUserOp && i < op.size() && std::strchr("XZRS", op[i - 1]); i++)
            overUserOp = env->find("&infix:<" + op.substr(i) + ">") != nullptr;
        if (overUserOp && env->find("&infix:<" + op + ">")) return false;
        if (!overUserOp) return false;
    }
    if (!isCurryExpr(b->lhs.get()) && !isCurryExpr(b->rhs.get())) return false;
    // (`1 X+ * X+ 3` is ONE list infix over its operands, which its own arm folds)
    const Expr* e = b;
    size_t links = 0;
    bool bare = true;
    for (; e->kind == NK::Binary && !(links && (e->inParens || static_cast<const Binary*>(e)->parenned)) && static_cast<const Binary*>(e)->op == op; links++) {
        const Expr* r = static_cast<const Binary*>(e)->rhs.get();
        bare = bare && (r->kind == NK::Whatever || !isCurryExpr(r));
        e = static_cast<const Binary*>(e)->lhs.get();
    }
    return !(links > 1 && bare && (e->kind == NK::Whatever || !isCurryExpr(e)) && (op[0] == 'X' || op[0] == 'Z') && op.size() > 1);
}
// …and run on the values it was called with. Each `R` hands the operands over
// the other way round, down to a base that applyBinOp may not know: the
// short-circuit ones, `xx`, a sequence, a list.
Value Interpreter::applyMetaInfix(const std::string& op, const Value& l, const Value& r) {
    if (op.size() > 1 && op[0] == 'R') return applyMetaInfix(op.substr(1), r, l);
    if (op == "&&" || op == "and") return boolify(l) ? r : l;
    if (op == "||" || op == "or") return boolify(l) ? l : r;
    if (op == "//") return isDefined(l) ? l : r;
    if (op == "xx") return applyArith(op, l, r);
    if (op == "...") return seqOp(l, r, false);
    if (op == "...^") return seqOp(l, r, true);
    if (op == ",") { Value out = Value::array({l, r}); out.isList = true; return out; }
    if (op == "~~" || op == "!~~") return rtSmartmatch(*this, op.c_str(), l, r);
    return applyBinOp(op, l, r);
}
Value rtMetaInfix(Interpreter& I, const char* op, const Value& l, const Value& r) { return I.applyMetaInfix(op, l, r); }
Value Interpreter::metaInfixCurry(Binary* b) {
    Value l = eval(b->lhs.get()), r = eval(b->rhs.get());
    return whateverInfixCurry(b->written(), b->op, l, r, true);
}

static Value mixinAttrDefault(const ClassAttr& a) {
    // an `@` or `%` attribute starts as an empty Array / Hash, as a class's own
    // does: `$r does R` with `has @.s is rw` then `push &b.s, …` (routines.t)
    if (a.sigil == '@') {
        Value v = Value::array();
        if (!a.type.empty() && a.type != "Any" && a.type != "Mu") v.ofTypeM() = a.type;
        return v;
    }
    if (a.sigil == '%') return Value::makeHash();
    // `has Mu:U $!x` starts as Mu, not Any — Red tests `$!relationship-model<>
    // =:= Mu` to learn that no model was loaded yet
    if (a.type == "Mu") return Value::typeObj("Mu");
    if (!a.type.empty() && a.type != "Any")
        return Value::typeObj(a.type);
    return Value::any();
}

// `.WHAT` and the metamethods go by the class's name: list a marked exception's
// class when one is called on it. Never over a class of that name already there,
// which another thread may hold.
void Interpreter::listMark(const Value& ex, const std::string& m) {
    if (ex.t != VT::Object || !ex.obj() || !ex.obj()->cls || !ex.obj()->cls->unlisted) return;
    if (m.empty() || (m[0] != '^' && m != "WHAT" && m != "HOW")) return;
    std::lock_guard<std::mutex> lk(markMu_);
    if (classes_.count(ex.obj()->cls->name)) return;
    noteSymbolMutation("exception mark");
    classes_[ex.obj()->cls->name] = ex.obj()->cls;
}

Value Interpreter::mixinValue(Value base, const Value& rhs, bool copy, bool rhsIsLiteralList,
                              const std::vector<std::pair<std::string, Value>>* presets, bool enumAsRole, bool mark) {
    // Collect the role(s) and attribute Pair(s) from the RHS (a single role type,
    // a list of them, or a `:name(value)` Pair mixing one attribute).
    std::vector<ClassInfo*> roleInfos;
    std::vector<std::string> roleNames;
    ValueList pairs, valueMixins;
    std::function<void(const Value&)> collect = [&](const Value& v) {
        if (v.t == VT::Type) {
            roleNames.emplace_back(v.s);
            auto it = classes_.find(v.s);
            if (it != classes_.end()) roleInfos.push_back(it->second.get());
        } else if (v.t == VT::Pair) {
            pairs.push_back(v);
        } else if (v.t == VT::Array && v.arr() &&
                   (rhsIsLiteralList || &v != &rhs ||
                    std::all_of(v.arr()->begin(), v.arr()->end(),
                                [](const Value& e) { return e.t == VT::Type || e.t == VT::Pair; }))) {
            for (auto& e : *v.arr()) collect(e);
        } else {
            // `X but VALUE` mixes in a method named after VALUE's type that
            // returns it: 5 but "t" stringifies as "t"; 0 but True is true.
            // The role it composes is anonymous but NOT nameless — Rakudo calls
            // it `<anon|N>`, so `1 but 2` is an `Int+{<anon|1>}`. Without a name
            // the mixin rendered as the bare `Int+{}`.
            // …unless it is an enum mixed in AS A ROLE, `X but E(b)`: `Str+{E}`
            valueMixins.push_back(v);
            roleNames.push_back(enumAsRole && !v.enumName().empty() && !v.enumType().empty()
                                    ? std::string(v.enumType().str())
                                    : "<anon|" + std::to_string(++anonMixinSeq_) + ">");
        }
    };
    collect(rhs);

    // `$method does SomeRole` where $method is a ROUTINE: mix in place, for exactly
    // the reason the attribute path below does. A method trait_mod is handed the
    // Method object and mixes a marker role into it (`$method does Constraint($p)`,
    // Path::Finder tagging every matcher method with its precedence); Rakudo's
    // `does` mutates that object, so the class's method table — which shares the
    // Callable — sees it. Boxing into a fresh object left `^lookup('file') ~~
    // Constraint` False and the module refused its own keys.
    if (!copy && base.t == VT::Code && base.code() && !roleNames.empty()) {
        auto c = base.code();
        auto& mx = c->mixinsRW();
        for (auto& rn : roleNames)
            if (std::find(mx.roles.begin(), mx.roles.end(), rn) == mx.roles.end())
                mx.roles.push_back(rn);
        for (auto& p : pairs)
            if (p.pairVal()) c->mixinsRW().attrs[p.s.copyText()] = *p.pairVal();
        // a role's own attributes exist even unset, so its accessors answer
        for (ClassInfo* role : roleInfos)
            if (role)
                for (auto& a : role->attrs)
                    c->mixinsRW().attrs.emplace(a.name, mixinAttrDefault(a));
        return base;
    }
    // `$a does SomeRole` where $a is an ATTRIBUTE meta-object: mix in place. The
    // meta-object is a Hash whose map is shared by every copy, so recording the
    // role (and its attributes' defaults) in that map is visible to the holder of
    // the ClassAttr — where boxing it into a fresh object, as the general path
    // does, would leave the trait's work in a value nobody can reach. This is the
    // shape every attribute trait_mod uses: `$a does MetaAttribute::Customary;
    // $a.where = 'unknown'` (META6), and the JSON:: ecosystem's traits likewise.
    // A Parameter meta-object is the same shape and needs the same treatment:
    // `$param does Formatted::Named(:$argument)` inside a `trait_mod:<is>` has
    // to land in the map the signature hands out, or `.signature.params` answers
    // a Parameter that has forgotten its own trait (Getopt::Long reads every
    // option spec back that way).
    if (base.t == VT::Hash &&
        (base.hashKind == "Attribute" || base.hashKind == "Parameter") && base.hash()) {
        // …and `$attr but R` is the same on a COPY of the map. Boxed into a
        // generic object instead, it stopped being an Attribute at all: Red's
        // `Attribute.new(…) but Red::Attr::Relationship[…]` (a relationship
        // transferred to a model alias) had no `.type`.
        if (copy) {
            Value nb = base;
            nb.setHash(makePayload<ValueMap>(*base.hash()));
            if (auto rit = nb.hash()->find(ATTR_ROLES_KEY);
                rit != nb.hash()->end() && rit->second.t == VT::Array && rit->second.arr()) {
                Value fresh = Value::array(); fresh.isList = true;
                *fresh.arr() = *rit->second.arr();
                rit->second = std::move(fresh);   // the copy's role list is its own
            }
            base = std::move(nb);
        }
        Value& roles = (*base.hash())[ATTR_ROLES_KEY];
        if (roles.t != VT::Array || !roles.arr()) { roles = Value::array(); roles.isList = true; }
        for (auto& rn : roleNames) roles.arr()->push_back(Value::str(rn));
        // Seed the role's attributes as plain keys, so the role's own accessors
        // (`$a.where`, `$a.optionality`) read and write them. Composed roles count:
        // META6 mixes in MetaAttribute::Specification, whose attributes are all
        // inherited from the MetaAttribute it does — miss those and the trait's
        // very next line, `$a.optionality = …`, has no slot to assign to.
        std::set<ClassInfo*> seeded;
        std::function<void(ClassInfo*)> seedRole = [&](ClassInfo* role) {
            if (!role || !seeded.insert(role).second) return;
            for (auto& a : role->attrs) {
                // A PRIVATE attribute is seeded under a key no method call can
                // reach. Under its bare name it became a de-facto accessor and
                // SHADOWED the role's own method of that name: Red::Attr::Column
                // has `has Red::Column $!column` beside `method column`, so
                // `$attr.column` answered the empty attribute — a Red::Column type
                // object — and never ran the method that builds one (issue #77).
                // A PUBLIC attribute keeps the bare key, which is what serves its
                // accessor and what `%!args` reads back through.
                const std::string key = a.pub ? a.name : privMixinKey(a.name);
                if (base.hash()->count(key)) continue;
                Value dv = mixinAttrDefault(a);
                if (a.hasDefVal) dv = a.defVal;
                else if (a.def) {
                    // evaluated as a construction would: `self` is the Attribute
                    // being mixed into (its own `$!x` already seeded above), and
                    // the role's parameters are in scope — Red's
                    // `has Bool $.no-prefetch = $!has-one // $no-prefetch // self.type ~~ Positional`
                    auto saved = tctx().cur;
                    auto denv = makeSlabShared<Env>();
                    denv->parent = role->declEnv ? role->declEnv : tctx().cur;
                    denv->define("self", base);
                    for (ClassInfo* rb : roleInfos)
                        for (auto& b : rb->roleParamBindings)
                            if (!b.first.empty() && !denv->local(b.first)) denv->define(b.first, b.second);
                    for (auto& b : role->roleParamBindings)
                        if (!b.first.empty() && !denv->local(b.first)) denv->define(b.first, b.second);
                    tctx().cur = denv;
                    try { dv = eval(const_cast<Expr*>(a.def)); } catch (...) { dv = Value::any(); }
                    tctx().cur = saved;
                }
                (*base.hash())[key] = dv;
            }
            for (auto& sub : role->doneRoles) {
                roles.arr()->push_back(Value::str(sub));
                auto sit = classes_.find(sub);
                if (sit != classes_.end()) seedRole(sit->second.get());
            }
        };
        for (ClassInfo* role : roleInfos) seedRole(role);
        for (auto& p : pairs) (*base.hash())[p.s] = p.pairVal() ? *p.pairVal() : Value::any();
        return base;
    }

    PRef<ObjectData> obj;
    bool baseWasType = false; // `C but R` on a KNOWN class stays a TYPE OBJECT (C+{R})
    if (base.t == VT::Object && base.obj()) {
        obj = base.objS();
        if (copy) { // `but` works on a fresh copy; the original is untouched
            auto nd = makePayload<ObjectData>();
            nd->cls = obj->cls;
            nd->attrs = obj->attrs;
            nd->boxed() = obj->boxed();
            nd->hasBoxed = obj->hasBoxed;
            obj = nd;
        }
    } else {
        // non-object base (`5 but Role`, `{} does R`): box the value so the mixed
        // object still coerces / dispatches to it. `does`/`but` are both copies here.
        obj = makePayload<ObjectData>();
        obj->boxed() = base;
        obj->hasBoxed = true;
        // `True but False`: the mixed-in Bool is what the value now IS in every
        // coercion — Rakudo answers 0, "False" and False for +, ~ and ? (only
        // `.key` still says True). The anon role already answered `.Bool`; the
        // box underneath kept stringifying as "True" (integration/advent2010-day19.t).
        if (base.t == VT::Bool)
            for (auto& vm : valueMixins)
                if (vm.t == VT::Bool) obj->boxed() = Value::boolean(vm.b);
        // A TYPE OBJECT of a class we know derives from THAT class, so its own
        // methods and grammar rules survive the mixin (`Base but GR` has to keep
        // parsing with Base's rules). Only an unknown/builtin type gets the bare
        // placeholder.
        auto known = base.t == VT::Type ? classes_.find(base.s) : classes_.end();
        if (known != classes_.end() && known->second) { obj->cls = known->second; baseWasType = true; }
        else {
            auto bc = std::make_shared<ClassInfo>();
            bc->name = base.typeName();
            bc->nativeParent = base.typeName();
            obj->cls = bc;
            // A BUILT-IN type object mixes in to a type object just as a user
            // class does — `Str but R` is the type `Str+{R}`, undefined, and
            // usable as a constraint. Only the known-class branch said so, so
            // `my constant StrType = Str but Type` was an INSTANCE: it was not
            // .defined the way Rakudo has it, nothing smartmatched against it,
            // and a `StrType:D` candidate could never bind. That is the whole of
            // Needle::Compile's mixed-in-type path (`implicit2explicit` read
            // every tagged needle as a plain string and lost its type).
            baseWasType = base.t == VT::Type;
        }
    }
    // A new anonymous class derived from the current one, composing the role(s).
    auto nc = std::make_shared<ClassInfo>();
    nc->parent = obj->cls;
    std::string suffix;
    for (auto& rn : roleNames) suffix += (suffix.empty() ? "" : ",") + rn;
    nc->name = obj->cls->name + "+{" + suffix + "}";
    // An attribute the object's class declares too stays that class's own, under
    // the key a subclass's declaration leaves it (attrStoreKey): the class's
    // methods go on reading it, and the role's starts with its own default.
    // `A.new but R`, both with a `has $!x`, gave R's methods A's value and A's none.
    auto keepOwn = [&](const ClassAttr& a) {
        auto it = obj->attrs.find(a.name);
        for (auto& na : nc->attrs) if (na.name == a.name) return;   // (two of the roles: one slot)
        for (ClassInfo* c = obj->cls.get(); c && it != obj->attrs.end(); c = c->parent.get())
            for (auto& own : c->attrs)
                if (own.name == a.name && (own.sigil == '$' || !attrHasTwin(c, own))) {
                    Value v = std::move(it->second);
                    obj->attrs.erase(a.name);
                    obj->attrs[c->name + "\x01" + a.name] = std::move(v);
                    return;
                }
    };
    // (a role whose body declares something per class has it run for this one)
    RolesForClass forClass;
    for (ClassInfo*& role : roleInfos) {
        auto it = classes_.find(role->name);
        if (it == classes_.end() || it->second.get() != role) continue;
        auto mine = roleForClass(it->second, forClass);
        if (mine.get() == role) continue;
        role = mine.get();
        nc->composedRoles.push_back(std::move(mine));
    }
    if (!nc->composedRoles.empty()) { classes_[nc->name] = nc; runRolesForClass(nc.get(), nc->name); }
    for (ClassInfo* role : roleInfos) {
        // what the mixin brings was declared where the ROLE was: its rules'
        // code calls the role's lexical subs (a slang's `^mixin`ed tokens)
        if (!nc->declEnv && role->declEnv) nc->declEnv = role->declEnv;
        for (auto& kv : role->methods) {
            // two roles mixed in together that both bring `multi method m`
            // contribute ONE dispatch group with every candidate — the second
            // replacing the first lost R5's `()` when R6 added `(Numeric)`
            auto have = nc->methods.find(kv.first);
            if (have != nc->methods.end() && have->second.t == VT::Code && kv.second.t == VT::Code &&
                have->second.code() && kv.second.code() &&
                have->second.code()->ci().isMultiDispatcher && kv.second.code()->ci().isMultiDispatcher) {
                auto merged = makePayload<Callable>(*have->second.code());
                for (auto& cand : kv.second.code()->cold().candidates) merged->coldM().candidates.push_back(cand);
                Value mv = have->second; mv.setCode(merged);
                have->second = mv;
                continue;
            }
            nc->methods[kv.first] = kv.second;
        }
        for (auto& sub : role->doneRoles) nc->doneRoles.insert(sub);
        // …and its GRAMMAR RULES. A role composed at runtime brought its methods
        // and attributes but not its tokens, so `Base but SomeGrammarRole` had
        // nothing to parse with — which is how Lingua::NumericWordForms picks a
        // language (`WordFormParser but %langToRole{$lang}`).
        for (auto& kv : role->rules) {
            if (nc->rules.count(kv.first)) continue;
            nc->rules[kv.first] = kv.second;
            auto hi = role->ruleHome.find(kv.first);
            if (hi != role->ruleHome.end()) nc->ruleHome[kv.first] = hi->second;
            else if (role->declEnv) nc->ruleHome[kv.first] = role->declEnv;
            auto ki = role->ruleKind.find(kv.first);
            if (ki != role->ruleKind.end()) nc->ruleKind[kv.first] = ki->second;
            auto pi = role->ruleParams.find(kv.first);
            if (pi != role->ruleParams.end()) nc->ruleParams[kv.first] = pi->second;
        }
        for (auto& nm : role->ruleOrder)
            if (std::find(nc->ruleOrder.begin(), nc->ruleOrder.end(), nm) == nc->ruleOrder.end())
                nc->ruleOrder.push_back(nm);
        if (role->isGrammar) nc->isGrammar = true;
        // A parameterized role mixed in at RUNTIME binds its params too, exactly as
        // a class body's `does R` does — `Array[T] but JSON::Class` then `.to-json`
        // must still see $opt-in (JSON::Class 050-array.t). A pun (`R[3]`) already
        // carries its bindings, and they come first so they win over the defaults.
        for (auto& b : role->roleParamBindings) nc->roleParamBindings.push_back(b);
        ValueList noArgs;
        bindRoleParamsInto(nc.get(), role, noArgs, role->declEnv);
        // compose attrs and initialize each to its default, evaluated in the role's
        // own declaration scope (so `role { has $.x = $val }` captures $val).
        for (auto& a : role->attrs) {
            keepOwn(a);
            nc->attrs.push_back(a);
            if (obj->attrs.count(a.name)) continue;
            Value dv = mixinAttrDefault(a);
            if (a.hasDefVal) dv = a.defVal;
            else if (a.def) {
                auto saved = tctx().cur;
                // …with the role's PARAMETERS bound: `role R[$val] { has $.attr = $val }`
                auto denv = makeSlabShared<Env>();
                denv->parent = role->declEnv ? role->declEnv : tctx().cur;
                for (auto& b : nc->roleParamBindings)
                    if (!b.first.empty() && !denv->local(b.first)) denv->define(b.first, b.second);
                tctx().cur = denv;
                try { dv = eval(const_cast<Expr*>(a.def)); } catch (...) { dv = Value::any(); }
                tctx().cur = saved;
            }
            obj->attrs[a.name] = dv;
        }
    }
    // …and the roles THOSE roles compose. Only the directly-named ones were
    // copied, so a role declared `role Leaf does Base` brought Base's NAME —
    // `.does(Base)` answered True — and none of what Base declares. PDF wraps
    // every scalar it reads that way (`unit role PDF::COS::Bool; also does
    // PDF::COS;`), so a coerced value could not answer the `.obj-num` its
    // serializer asks every object for. A directly-named role's own methods win,
    // which is why this is a second pass rather than part of the loop above.
    {
        std::set<ClassInfo*> composedRoles(roleInfos.begin(), roleInfos.end());
        // A name is the role in this role's own `does` slots when one carries
        // it: the candidates of a role GROUP share one name and `classes_` has
        // the latest, so for `role W['X'] does W` the name W was W['X'] again,
        // and `$obj does W['X']` got none of what the bare W declares.
        auto doneRole = [&](ClassInfo* role, const std::string& name) -> ClassInfo* {
            if (role->parent && role->parent->isRole && role->parent->name == name) return role->parent.get();
            for (auto& r : role->composedRoles) if (r && r->name == name) return r.get();
            for (auto& r : role->extraParents) if (r && r->isRole && r->name == name) return r.get();
            auto sit = classes_.find(name);
            return sit == classes_.end() ? nullptr : sit->second.get();
        };
        std::function<void(ClassInfo*)> composeChain = [&](ClassInfo* role) {
            for (auto& sub : role->doneRoles) {
                nc->doneRoles.insert(sub);
                ClassInfo* sr = doneRole(role, sub);
                if (!sr || !composedRoles.insert(sr).second) continue;
                for (auto& kv : sr->methods) nc->methods.emplace(kv.first, kv.second);
                for (auto& kv : sr->rules) {
                    if (nc->rules.count(kv.first)) continue;
                    nc->rules[kv.first] = kv.second;
                    auto hi = sr->ruleHome.find(kv.first);
                    if (hi != sr->ruleHome.end()) nc->ruleHome[kv.first] = hi->second;
                    else if (sr->declEnv) nc->ruleHome[kv.first] = sr->declEnv;
                    auto ki = sr->ruleKind.find(kv.first);
                    if (ki != sr->ruleKind.end()) nc->ruleKind[kv.first] = ki->second;
                    auto pi = sr->ruleParams.find(kv.first);
                    if (pi != sr->ruleParams.end()) nc->ruleParams[kv.first] = pi->second;
                }
                for (auto& nm : sr->ruleOrder)
                    if (std::find(nc->ruleOrder.begin(), nc->ruleOrder.end(), nm) == nc->ruleOrder.end())
                        nc->ruleOrder.push_back(nm);
                if (sr->isGrammar) nc->isGrammar = true;
                for (auto& a : sr->attrs) {
                    keepOwn(a);
                    bool have = false;
                    for (auto& na : nc->attrs) if (na.name == a.name) { have = true; break; }
                    if (!have) nc->attrs.push_back(a);
                    if (obj->attrs.count(a.name)) continue;
                    Value dv = mixinAttrDefault(a);
                    if (a.hasDefVal) dv = a.defVal;
                    else if (a.def) {
                        auto saved = tctx().cur;
                        if (sr->declEnv) tctx().cur = sr->declEnv;
                        try { dv = eval(const_cast<Expr*>(a.def)); } catch (...) { dv = Value::any(); }
                        tctx().cur = saved;
                    }
                    obj->attrs[a.name] = dv;
                }
                composeChain(sr);
            }
        };
        for (ClassInfo* role : roleInfos) if (role) composeChain(role);
    }
    // (the enum of `X but E(b)` names the mixin and is not among its roles:
    // `.does(E)` is False in Rakudo, rakudo#1296, and stays False here)
    for (auto& rn : roleNames)
        if (!(enumAsRole && (enumPairs_.count(rn) || coreEnumTable(rn)))) nc->doneRoles.insert(rn);
    // `True but (1, 1)` — two generated roles both supplying `.Int` conflict
    {
        std::set<std::string> seenT;
        for (auto& vm : valueMixins) {
            std::string tn = vm.typeName();
            if (!seenT.insert(tn).second)
                throwTypedV("X::Role::Method::Conflict", {{"method", Value::str(tn)}},
                            "Method '" + tn + "' must be resolved by class " + base.typeName() +
                            " because it exists in multiple roles");
        }
    }
    // `but VALUE` — a constant method named after the value's type (Str/Bool/Int/…).
    for (auto& vm : valueMixins) {
        Value method = Value::closure([vm](ValueList&) { return vm; });
        method.code()->ciM().isMethod = true;
        nc->methods[vm.typeName()] = method;
        // …and an enum mixed in AS A ROLE, `$x but Maybe(Yes)`, brings a method
        // per member, True for the one given: `.Yes` True and `.No` False. A
        // member mixed in as a value, `$x but Yes`, brings `.Maybe` alone, as
        // any value brings the method of its type.
        if (enumAsRole && !vm.enumName().empty() && !vm.enumType().empty()) {
            Value en;
            try {   // the enum TYPE as its name resolves (not a bare type object)
                NameTerm tn(std::string(vm.enumType().c_str()));
                en = methodCall(eval(&tn), "enums", ValueList{});
            } catch (...) {}
            if (en.t == VT::Hash && en.hash())
                for (auto& kv : *en.hash()) {
                    const bool mine = kv.first == vm.enumName().c_str();
                    Value m = Value::closure([mine](ValueList&) { return Value::boolean(mine); });
                    m.code()->ciM().isMethod = true;
                    if (!nc->methods.count(kv.first)) nc->methods[kv.first] = m;
                }
        }
    }
    // `but :name(value)` — mix one attribute with a public read accessor.
    for (auto& p : pairs) {
        ClassAttr ca; ca.name = p.s; ca.sigil = '$'; ca.pub = true;
        nc->attrs.push_back(ca);
        obj->attrs[p.s] = p.pairVal() ? *p.pairVal() : Value::any();
    }
    // A mark made while other threads run is not registered, as exceptionFor does
    // not register a type then: threads awaiting failures at once each put a
    // class of the one name here, and freed one another's (a crash in about half
    // the runs of `start { await start { die } }` by the hundred). The object
    // holds its class, which is all a throw and a CATCH need; listMark is for
    // the program that asks for more.
    if (mark && symbolsFrozen_.load(std::memory_order_relaxed)) {
        nc->unlisted = true;
        unlistedMarks_.store(true, std::memory_order_relaxed);
    } else {
        noteSymbolMutation("does/but mixin");
        classes_[nc->name] = nc;
    }
    obj->cls = nc;
    // Mixing into a TYPE OBJECT answers a type object, as Rakudo does: `C but R`
    // is `C+{R}` with `.DEFINITE` False, and `.new`/`.parse` on it behave like
    // any other type. Boxing it into an instance made every type-level call —
    // a grammar's `.parse` above all — dispatch to the box instead.
    if (baseWasType) return Value::typeObj(nc->name);
    Value out; out.t = VT::Object; out.setObj(obj);
    // `but R(value)` presets the role's attribute first: the role's TWEAK is
    // where it gets checked (highlighter's `"bar" but Type<words>` dies in
    // TWEAK unless `$!type` is already "words", as it is on Rakudo)
    if (presets) for (auto& pr : *presets) obj->attrs[pr.first] = pr.second;
    // A role mixed in at RUNTIME runs its BUILD submethod NOW, on the object it
    // was mixed into — construction already happened, so this is the only point
    // at which a mixed-in role can initialise anything.
    // …and then its TWEAK, the same order construction runs them in
    for (const char* sub : {"BUILD", "TWEAK"})
        for (ClassInfo* role : roleInfos) {
            auto bi = role->methods.find(sub);
            if (bi == role->methods.end() || bi->second.t != VT::Code) continue;
            ValueList none;
            invokeMethod(bi->second, out, none);
        }
    return out;
}

// hyper prefix `-«(…)` / `--«%h`: apply the op per element, descending into
// nested arrays and hash values (keys kept); ++/-- mutate the elements in
// place through the shared containers and yield the new values (prefix).
// The container walk both hyper-unary forms do: descend nested arrays and
// ranges (a range hyper-applies as a list), keep hash keys and quanthash
// flavour, and hand each leaf to `leaf`. The two callers used to carry
// identical copies of this recursion and differ only in the leaf — which is
// the whole point of the operation, so it is the only part they still write.
// A hyper over a Set/Bag/Mix maps each WEIGHT and answers the same kind —
// a Set keeps the keys whose answer is true, a Bag the positive counts
Value Interpreter::hyperQuantWeights(const Value& inv, const std::function<Value(const Value&, const std::string&)>& f) {
    Value out = Value::makeHash(); out.hashKind = inv.hashKind; out.ofTypeM() = inv.ofType();
    const std::string& k = inv.hashKind.str();
    const bool setty = k == "Set" || k == "SetHash", mixy = k == "Mix" || k == "MixHash";
    const ValueHash weights = *inv.hash();   // (`f` may store a weight, and a spent one takes its key away)
    for (auto& kv : weights) {
        Value w = f(kv.second, kv.first);
        Value stored;
        if (setty) { if (!boolify(w)) continue; stored = Value::boolean(true); }
        else if (mixy) { if (w.toNum() == 0) continue; stored = w; }
        else { Value n = w.t == VT::Int ? w : Value::integer((long long)w.toNum()); if (n.toInt() <= 0) continue; stored = n; }
        stored.pairKeyRawM() = quantElem(weights, kv.first, kv.second);
        (*out.hash())[kv.first] = std::move(stored);
    }
    return out;
}

Value Interpreter::hyperWalk(Value& v, const std::function<Value(Value&)>& leaf) {
    std::function<Value(Value&)> deep = [&](Value& x) -> Value {
        if (x.t == VT::Array && x.arr()) {
            if (x.ext()) forceLazy(x);   // (a map nobody read yet: its elements)
            Value out = Value::array(); out.isList = x.isList;
            for (auto& e : *x.arr()) out.arr()->push_back(deep(e));
            return out;
        }
        if (x.t == VT::Range) {
            Value out = Value::array(); out.isList = true;
            for (auto& e : x.flatten()) out.arr()->push_back(deep(e));
            return out;
        }
        if (x.t == VT::Hash && x.hash() && !opaqueHashKind(x.hashKind)) {   // (a Failure or a DateTime is a leaf)
            Value out = Value::makeHash(); out.hashKind = x.hashKind;
            for (auto& kv : *x.hash()) (*out.hash())[kv.first] = deep(kv.second);
            // (an object hash and a Set, Bag or Mix keep the keys themselves)
            out.ofTypeM() = x.ofType(); out.objKeyed = x.objKeyed;
            for (auto& kv : *x.hash())
                if (const Value* ok = x.hash()->objKey(kv.first)) out.hash()->setObjKey(kv.first, *ok);
                else if (kv.second.elemKey()) (*out.hash())[kv.first].pairKeyRawM() = kv.second.elemKey();
            return out;
        }
        return leaf(x);
    };
    return deep(v);
}

// One link of a chain (`$a < $b < $c`) that the program's own operator
// answers, asked as evalBinary asks it for the same two operands: a shadowing
// binding or plain sub (lexShadowedInfix), a multi that meets the built-in
// over core operands (userInfixOverCore), a multi over an object or an enum,
// where a no-match leaves the link to the built-in. False: chainLink's.
bool Interpreter::chainLinkUser(const std::string& op, const Value& l, const Value& r, Value& out) {
    // (a chain of two or more links keeps its operators' ASCII spellings: one
    // written `≤` is asked for as `<=`, the twins' rule before a968d622)
    if (lexShadowPossible(op)) {
        if (Value* f = lexShadowedInfix(op, l, r)) { out = callCallable(*f, ValueList{l, r}); return true; }
        if (userInfixOverCore(op, l, r, out)) return true;
    }
    if ((l.t == VT::Object || r.t == VT::Object || userClassTypeObj(*this, l) || userClassTypeObj(*this, r) ||
         !l.enumType().empty() || !r.enumType().empty()) && boundInfixPossible(op))
        if (Value* f = tctx().cur->find("&infix:<" + op + ">"))
            try { out = callCallable(*f, ValueList{l, r}); return true; }
            catch (RakuError& e) {
                std::string en = e.payload.t == VT::Type ? e.payload.s.copyText() : e.payload.typeName();
                if (en != "X::Multi::NoMatch" && en != "X::Multi::Ambiguous") throw;
            }
    return false;
}

// `$bag»++`, `--«$set`: the weights of what cannot change are no containers to step
static void refuseFixedHyperStep(const std::string& op, bool prefix, const Value& v) {
    if ((op != "++" && op != "--") || !Interpreter::isFixedQuant(v) || v.hash()->empty()) return;
    throw RakuError{Value::typeObj("X::Multi::NoMatch"),
        "Cannot resolve caller " + std::string(prefix ? "prefix" : "postfix") + ":<" + op + ">(" +
        v.hash()->begin()->second.typeName() + ":D); the following candidates match the type but require mutable arguments"};
}

// The weights that ran out under `$h»--` or `--«$h` take their elements with them.
static void dropSpentWeights(const std::string& op, Value& v) {
    if ((op != "++" && op != "--") || v.t != VT::Hash || !v.hash()) return;
    const std::string k = v.hashKind.str();
    if (k != "BagHash" && k != "MixHash" && k != "SetHash") return;
    for (auto it = v.hash()->begin(); it != v.hash()->end();) {
        const Value& w = it->second;
        const bool gone = k == "MixHash" ? w.toNum() == 0 : w.toNum() <= 0;
        if (gone) { it = v.hash()->erase(it); continue; }
        if (k == "SetHash") { Value t = Value::boolean(true); t.pairKeyRawM() = w.pairKeyShared(); it->second = t; }
        ++it;
    }
}

Value Interpreter::hyperUnary(const std::string& op, Value v) {
    refuseFixedHyperStep(op, true, v);
    // a user overload for an OBJECT leaf wins, as it does for the plain prefix
    Value* userOp = tctx().cur ? tctx().cur->find("&prefix:<" + op + ">") : nullptr;
    Value uf = userOp ? *userOp : Value();
    Value res = hyperWalk(v, [&](Value& x) -> Value {
        if (userOp && x.t == VT::Object && x.obj() && x.obj()->cls) {
            try { return callCallable(uf, ValueList{x}); }
            catch (RakuError& e) {
                if (!isMultiNoMatch(e)) throw;
            }
        }
        if (op == "++" || op == "--") {   // each element steps as `++$x` does: .succ / .pred
            Value nv = stepValue(x, op == "++");
            nv.pairKeyRawM() = x.pairKeyShared();   // (a weight still stands for its element)
            x = nv;
            return nv;
        }
        if (op == "-" && x.isNumeric() && !x.isAllomorph()) return prefixNumeric(op, x);   // (0 - 0e0 has lost its sign)
        if (op == "-") return applyBinOp("-", Value::integer(0), x);
        if (op == "+") {
            if (x.isAllomorph()) { // +IntStr strips to the pure numeric side
                Value nx = x; nx.hashKind.clear(); nx.s.clear(); return nx;
            }
            return applyBinOp("+", Value::integer(0), x);
        }
        if (op == "!") return Value::boolean(!boolify(x));
        if (op == "?") return Value::boolean(boolify(x));
        return prefixStringify(x); // ~
    });
    dropSpentWeights(op, v);
    return res;
}

// hyper postfix `@a»++` / `%h»!` / `(2,3)»i`: descends nested arrays, keeps
// hash keys; ++/-- mutate in place and yield the OLD values (postfix).
Value Interpreter::hyperPostfixApply(const std::string& op, Value v) {
    refuseFixedHyperStep(op, false, v);
    Value* userPost = tctx().cur->find("&postfix:<" + op + ">");
    Value res = hyperWalk(v, [&](Value& x) -> Value {
        if (op == "++" || op == "--") {
            Value old = x;
            x = stepValue(x, op == "++");      // as `$x++` steps: .succ / .pred (`False--` stays False)
            x.pairKeyRawM() = old.pairKeyShared();
            // postfix yields the OLD value — 0 for an undefined one, as `$x++` does
            return isDefined(old) || old.t == VT::Bool ? old : Value::integer(0);
        }
        if (userPost) return callCallable(*userPost, ValueList{x});
        if (op == "i") return postfixI(x);
        throw RakuError{Value::typeObj("X::AdHoc"),
                        "No postfix:<" + op + "> operator for hyper"};
    });
    dropSpentWeights(op, v);
    return res;
}

// Is this key a NAME that holds a list as itself and not as an item: the topic
// of `given 1..2`, a sigilless one, `$r := 1..2`? The name is only looked up,
// so asking runs nothing.
bool listNamed(Env* e, const Expr* k) {
    const std::string* n = nullptr;
    if (k->kind == NK::VarExpr) {
        auto* v = static_cast<const VarExpr*>(k);
        if (!v->declare && v->name.size() > 1 && v->name[0] == '$' && v->name[1] != '!' && v->name[1] != '.') n = &v->name;
    }
    else if (k->kind == NK::NameTerm) n = &static_cast<const NameTerm*>(k)->name;
    const Value* v = n && e ? e->find(*n) : nullptr;
    return v && (v->t == VT::Array || v->t == VT::Range) && !v->itemized && !isJunction(*v);
}

// `@a.grep(…)»++`, `++«%h.values`, `@a.reverse»--`: a hyper over a view of an
// Array's or a Hash's own storage steps the containers the view hands back, as
// Rakudo's does; containerSlots says which, the questions a `for` loop asks of
// its source. A prefix other than `++`/`--` writes nothing and reads the value;
// So does a list of an Array's elements, kept (`my $r = @a.reverse; $r»++`:
// viewElemSlot). So does a hyper over anything else (`@a»++` steps @a's
// shared storage). `got` is the operand's value when the caller has it already.
Value Interpreter::hyperInPlace(const std::string& op, Expr* operand, bool prefix, const Value* got) {
    // a source of bare values has no element to step: `(1, 2, 3)»++` is refused as
    // `for 1, 2, 3 { $_++ }` is (immutableLoopSource), in Rakudo's words
    if ((op == "++" || op == "--") && immutableLoopSource(operand)) {
        const ValueList els = (got ? *got : eval(operand)).flatten();
        const Value e0 = els.empty() ? Value::any() : els[0];
        throw RakuError{Value::typeObj("X::Multi::NoMatch"),
            "Cannot resolve caller " + std::string(prefix ? "prefix" : "postfix") + ":<" + op + ">(" + e0.typeName() +
            ":D); the following candidates match the type but require mutable arguments"};
    }
    // a SLICE's elements are written whether they exist or not: `@a[0, 1]»++` on an
    // empty @a makes both, and `$set<a b>»++` adds the keys (sliceRewrite, #305)
    if ((op == "++" || op == "--") && operand->kind == NK::Index &&
        (!got || pureSliceSubscript(static_cast<Index*>(operand)->index.get()))) {
        Value r, out;
        auto step = [&](const ValueList& olds) {
            Value tmp = Value::array();
            tmp.isList = true;
            *tmp.arr() = olds;
            r = prefix ? hyperUnary(op, tmp) : hyperPostfixApply(op, tmp);
            return *tmp.arr();
        };
        if (sliceRewrite(static_cast<Index*>(operand), step, out)) return r;
    }
    std::vector<Value*> slots;
    const bool steps = !prefix || op == "++" || op == "--";
    Value v;
    if (!(steps && operand->kind != NK::VarExpr && containerSlots(operand, slots))) {
        v = got ? *got : eval(operand);
        if (steps && v.ext() && v.elemView()) materializeLazy(v, kDrainAll);   // (grep's, read whole: the hyper steps all of it)
        if (steps && viewElemSlot(v, 0))
            for (size_t i = 0; i < v.arr()->size(); i++)
                if (Value* s = viewElemSlot(v, i)) slots.push_back(s); else { slots.clear(); break; }
        if (slots.empty()) return prefix ? hyperUnary(op, v) : hyperPostfixApply(op, v);
    }
    Value tmp = Value::array();
    tmp.isList = true;   // (what a view answers is a List: `say @a.reverse»++` is `(2 1 0)`)
    for (Value* s : slots) tmp.arr()->push_back(*s);
    Value r = prefix ? hyperUnary(op, tmp) : hyperPostfixApply(op, tmp);
    for (size_t j = 0; j < slots.size() && j < tmp.arr()->size(); j++) *slots[j] = (*tmp.arr())[j];
    if (v.arr()) for (size_t j = 0; j < slots.size(); j++) viewElemSync(v, j);
    return r;
}

// Prefix `+` and prefix `-` on a value, whole. This lived only inside
// evalUnary, and the WhateverCode that `+*` / `-*` curries into carried its own,
// much thinner copy — which had drifted badly. That copy numified through
// toNum() and boxed a Num, so `"123".comb.map(+*)` produced (1e0, 2e0, 3e0)
// where the same operator applied directly gives (1, 2, 3); a list numified to
// its element count as a Num rather than an Int, a Bool came back as a Bool,
// `-*` over a Rat gave a Num and over a Complex gave -0e0, and `-*` over a
// bignum saturated through toInt(). One implementation now, so the curried form
// and the direct one cannot disagree again.
//
// Every `op` reaching here is "+" or "-". The arms are verbatim from evalUnary
// and in the order it ran them, each keeping its own — now redundant — check of
// which of the two it serves, so that an arm stays readable and movable on its
// own. The last two always return, so this is total for both operators.
// prefix `~` on one value. A user `method Str` that answers a TYPE OBJECT is
// answering "no string" — `~$field` is `Str`, not "" — and strOf() cannot say
// so, because it has to flatten everything to a std::string. Text::CSV's
// :blank-is-undef fields are exactly this shape; `».Str`, which never goes
// through strOf, was already right about them.
Value Interpreter::prefixStringify(const Value& v) {
    if (v.t == VT::Object && v.obj() && v.obj()->cls)
        if (v.obj()->cls->findMethod("Str")) {
            // Dispatch it, rather than calling the resolved method: a `method Str`
            // that defers with `nextsame` needs the dispatcher frame `$o.Str` gets,
            // and calling the body straight died "not in the dynamic scope of a
            // dispatcher" for `~$o` alone (CSS::Writer's Str over Any.Str).
            ValueList none;
            Value r = methodCall(v, "Str", none);
            if (!isDefined(r)) return r;
            return Value::str(strOf(r));
        }
    return Value::str(strOf(v));
}
// Instant/Duration algebra: Instant−Instant→Duration, Instant±Duration→Instant,
// Duration±x→Duration; everything else drops to plain numbers (like Rakudo's *).
void tagTemporal(const std::string& op, const Value& l, const Value& r, Value& res) {
    // `*`, `/` and `**` with an Instant or Duration operand take Real's path
    // through the Num bridge, as Rakudo does: `Duration.new(3) * 2` is the
    // Num 6, not a Rat (and `$d * $d` is a Num too)
    if ((opEq(op, "*") || opEq(op, "/") || opEq(op, "**")) && res.isNumeric() && res.hashKind.empty() &&
        (l.hashKind == "Duration" || r.hashKind == "Duration" ||
         l.hashKind == "Instant" || r.hashKind == "Instant")) {
        res = Value::number(res.toNum());
        return;
    }
    if (!(opEq(op, "+") || opEq(op, "-") || opEq(op, "%")) || !res.isNumeric() || !res.hashKind.empty()) return;
    bool li = l.hashKind == "Instant", ri = r.hashKind == "Instant";
    bool ld = l.hashKind == "Duration", rd = r.hashKind == "Duration";
    // Real − Instant and Real − Duration have no candidate of their own, and
    // Real's takes both Bridges, as `%` does with a non-Duration on the left:
    // `0 - $d` is the Num -1.5, not Duration.new(-1.5)
    if ((opEq(op, "-") && (ri || rd) && !li && !ld) || (opEq(op, "%") && !ld && (li || ri || rd))) {
        res = Value::number(res.toNum());
        return;
    }
    if (opEq(op, "%")) {   // Duration % Real is a Duration; nothing else stays temporal
        if (ld) {
            if (res.t == VT::Num && std::isfinite(res.n) && g_revInterp) {
                Value b = res; b = g_revInterp->methodCall(b, "Rat", ValueList{});
                if (b.t == VT::Rat) res = b;
            }
            res.hashKind = "Duration"; identify(res);
        }
        return;
    }
    if (!(li || ri || ld || rd)) return;
    // two points in time do not add up to a third
    if (opEq(op, "+") && li && ri)
        throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                        "Cannot resolve caller infix:<+>(Instant:D, Instant:D)"};
    if (opEq(op, "-")) res.hashKind = (li && ri) ? "Duration" : li ? "Instant" : "Duration";
    else res.hashKind = (li || ri) ? "Instant" : "Duration";
    // a Duration is a Rat (Rakudo's `has Rat $.tai`): `Duration.new(4.5) - 1e0`
    // is Duration.new(3.5), not a float
    if (res.hashKind == "Duration" && ((res.t == VT::Num && std::isfinite(res.n)) || res.t == VT::Int) &&
        g_revInterp) {
        Value b = res; b.hashKind = "";
        b = g_revInterp->methodCall(b, "Rat", ValueList{});
        if (b.t == VT::Rat) { b.hashKind = "Duration"; res = b; }
    }
    identify(res); // the sum is a new Instant/Duration, with its own identity
}
// The literal-operator applyArith's general case (Interpreter.h), which every
// compiled operator reaches: an Instant or Duration operand is tagged as the
// interpreter's binary operator tags it after applyArith. Compiled, `$d - 0`
// and `$d % 1` were the bare Rat, and `0 - $d` a Rat for the Num.
Value applyArithLit(const char* op, const Value& l, const Value& r) {
    const std::string o(op);
    Value res = applyArith(o, l, r);
    if (!l.hashKind.empty() || !r.hashKind.empty()) tagTemporal(o, l, r, res);
    return res;
}
// `-$i` for a machine Int: the one value whose negation does not fit, the
// minimum int64, promotes to a big Int (`-(-2**63)` is 2**63, not itself).
static Value negInt(long long i) {
    if (i == LLONG_MIN) return Value::bigint(-BigInt(i));
    return Value::integer(-i);
}

Value Interpreter::prefixNumeric(const std::string& op, const Value& v) {
    // a Failure throws what it holds; a handled one is NaN (Rakudo's). Here, and
    // not in evalUnary alone: `.max(-*)` negated the two slots it is kept in.
    if (RAKUPP_UNLIKELY(v.t == VT::Hash) && v.hashKind == "Failure") {
        failureDetonate(v);
        return Value::number(std::numeric_limits<double>::quiet_NaN());
    }
    // what an object numified to, negated AS WHAT IT IS: a big Int stays one
    // and a Rat or a Complex stays exact (`-A.new` with a `Numeric` of 2**100
    // was -9223372036854775807, and of 1/3 a Num)
    const auto negOf = [&](const Value& n) { return n.t == VT::Object ? Value::number(-n.toNum()) : prefixNumeric("-", n); };
    // An element BOUND to another (`%a<x> := %b<y>`) is read through its
    // Proxy, as `~` reads it (strOf): `+` counted the Proxy record's own
    // three entries, so Template::Mustache's spec runner planned 3 tests
    // for each file of 11 and walked the record instead of the tests.
    if (v.t == VT::Hash && v.hashKind == proxyKind() && v.hash()) return prefixNumeric(op, deproxy(v));
    if (v.t == VT::Hash && (op == "+" || op == "-") && v.hash() && !v.hashKind.empty() && quantValueType(v.hashKind.str()))
        return prefixNumeric(op, quantTotal(v));   // (a Set, a Bag, a Mix: its weights, added up exactly)
    if (v.t == VT::Array) { v.seqTouch(); raceOn(&v, std::string()); }   // `+$s` is its count: a Seq is cached (SeqToken)
    // (…a WhateverCode a variable holds included: `my $k = * - 1; +$k`)
    if ((op == "+" || op == "-") && (v.t == VT::Whatever || (v.t == VT::Code && v.code() && !v.code()->ci().isBlock)))
        throwCodeNumeric(v);
    // `+Mu` / `-Mu`: Mu is below Any, and the prefix has no candidate for it
    if ((op == "+" || op == "-") && v.t == VT::Type && v.s == "Mu")
        throw RakuError{Value::typeObj("X::Multi::NoMatch"),
                        "Cannot resolve caller prefix:<" + op + ">(Mu:U); none of these signatures matches:\n    (\\a)"};
    // `+Any` / `-Int`: an undefined value used as a number is 0, with Rakudo's
    // warning (naming where it happened — the routine and the line)
    // (…and Nil, "Use of Nil in numeric context")
    if ((op == "+" || op == "-") && (v.t == VT::Any || v.t == VT::Nil || (v.t == VT::Type && v.s != "IterationEnd")))
        warnUninitNum(v);
    // an enum's TYPE OBJECT is no count of its members: `+Color` is Color.Numeric,
    // which warns and refuses (InterpreterCalls.cpp's enumTypeObjectMethod)
    if ((op == "+" || op == "-") && v.t == VT::Array && !v.enumType().empty() && isEnumTypeObject(v))
        return methodCall(v, "Numeric", ValueList{});
    // numeric prefix on an object uses its .Numeric (or .Bridge/.Int): `+$o`, `-$o`
    if ((op == "+" || op == "-") && v.t == VT::Object && v.obj() && v.obj()->cls) {
        for (const char* nm : {"Numeric", "Bridge", "Int"})
            if (nm[0] != 'I' && v.obj()->cls->delegates(nm)) {
                Value n = methodCall(v, nm, ValueList{});
                return op == "-" ? negOf(n) : n;
            }
            else if (Value* m = v.obj()->cls->findMethod(nm)) {
                ValueList none; Value n = invokeMethod(*m, v, none);
                if (op == "-") return negOf(n);
                return n;
            }
        // …and a class deriving a built-in numifies as the value it BOXES:
        // `+Int64.new(-42)` is -42, not the object's address.
        if (v.obj()->hasBoxed) {
            Value b = v.obj()->boxed();
            ValueList none;
            Value n = b.isNumeric() ? b : methodCall(b, "Numeric", none);
            if (op == "-") return negOf(n);
            return n;
        }
    }
    // a LAZY list (a handle's `.lines`, a gather) counts what it WILL hold,
    // not the part pulled so far: `+$fh.lines` reads to the end
    if ((op == "+" || op == "-") && v.t == VT::Array && v.ext() && v.hashKind.empty() && v.enumName().empty()) {
        ValueList none; Value n = methodCall(v, "elems", none);
        if (op == "-") return n.t == VT::Int ? negInt(n.toInt()) : Value::number(-n.toNum());
        return n;
    }
    // …and a CAPTURE numifies to its POSITIONAL count: the named parts are not
    // elements, so `+\(2, 3, :a(7))` is 2, not 3.
    if ((op == "+" || op == "-") && v.t == VT::Array && v.hashKind == "Capture") {
        ValueList none; Value n = methodCall(v, "Numeric", none);
        return op == "-" ? negInt(n.toInt()) : n;
    }
    // A Blob/Buf is Positional too, so numeric context is its ELEMENT COUNT, not a
    // numification of its bytes as text. `+"key".encode` is 3; rakupp was reading
    // the bytes as the string "key" and throwing "Cannot convert string to number".
    // Digest's HMAC pads its key with `if +$key < $block-size`, so every HMAC came
    // out wrong — the padding branch never ran.
    if ((op == "+" || op == "-") && v.t == VT::Str && !v.itemized &&
        (v.hashKind == "Blob" || v.hashKind == "Buf" || v.hashKind == "utf8")) {
        long long n = v.blobElems();
        return (op == "-" ? negInt(n) : Value::integer(n));
    }
    // …but a Range with an infinite or NaN endpoint has no element count and
    // still numifies: `+(1..*)` is Inf and `+(1..NaN)` is NaN, where `.elems`
    // on either is a Failure (Range sheet RG-08). Reading the element count
    // gave the 10,000-element prefix an endless range hands out.
    if ((op == "+" || op == "-") && v.t == VT::Range) {
        double sp;
        if (rangeNumericSpecial(v, sp)) {
            if (op == "-") sp = -sp;
            return std::isfinite(sp) ? Value::integer((long long)sp) : Value::number(sp);
        }
        // …and one whose Int ends are carried (a BigInt, or an Int at the edge
        // of int64) is counted from them, as `.elems` counts it: its fields
        // saturate and flatten() hands back a prefix, so `+(1..10**30)` was
        // 1000000.
        if (const RangeEnds* re = rangeEnds(v); re && re->from.t == VT::Int && re->to.t == VT::Int && g_applyArith) {
            Value n = g_applyArith("+", g_applyArith("-", re->to, re->from),
                                   Value::integer(1 - (v.rExFrom() ? 1 : 0) - (v.rExTo() ? 1 : 0)));
            if (g_applyArith("<", n, Value::integer(0)).truthy()) n = Value::integer(0);
            return op == "-" ? g_applyArith("-", Value::integer(0), n) : n;
        }
    }
    // Numeric context of a list/array/hash/range is its element count —
    // except a Proc / Proc::Async, which numifies to its exit status (+$proc).
    if ((op == "+" || op == "-") &&
        (v.t == VT::Array || v.t == VT::Hash || v.t == VT::Range) &&
        !(v.t == VT::Hash && (v.hashKind == "Proc" || v.hashKind == "Proc::Async" ||
                              v.hashKind == "StrDistance"))) {
        // a Bag/Mix numifies to its .total (sum of counts/weights), possibly fractional
        if (v.t == VT::Hash && v.hash() &&
            (v.hashKind.rfind("Bag", 0) == 0 || v.hashKind.rfind("Mix", 0) == 0)) {
            double t = 0; bool allInt = true;
            for (auto& kv : *v.hash()) { t += kv.second.toNum(); if (kv.second.t != VT::Int && kv.second.t != VT::Bool) allInt = false; }
            if (op == "-") t = -t;
            return allInt ? Value::integer((long long)t) : Value::number(t);
        }
        // +$ptr is the ADDRESS, not an element count: a NativeCall Pointer is
        // a { addr, of } hash, so counting its keys numified every pointer to 2.
        if (v.t == VT::Hash && v.hash() && (v.hashKind == "Pointer" || v.hashKind == "CArray")) {
            auto it = v.hash()->find("addr");
            if (it != v.hash()->end()) {
                long long a = it->second.toInt();
                return (op == "-" ? negInt(a) : Value::integer(a));
            }
        }
        // +$date is its DAYCOUNT and +$datetime its Instant (Rakudo's Dateish
        // Numeric) — counting the hash's fields gave a number that meant nothing.
        if (v.t == VT::Hash && v.hash() && (v.hashKind == "Date" || v.hashKind == "DateTime")) {
            ValueList none;
            Value n = methodCall(v, "Numeric", none);
            if (op == "-") return n.t == VT::Int ? negInt(n.toInt()) : Value::number(-n.toNum());
            return n;
        }
        long long n;
        if (v.t == VT::Array) n = (long long)v.arr()->size();
        else if (v.t == VT::Hash) n = (long long)v.hash()->size();
        else n = (long long)v.flatten().size();
        return (op == "-" ? negInt(n) : Value::integer(n));
    }
    if (op == "-") {
        // a Duration negates to a Duration (Rakudo's prefix:<->(Duration:D));
        // an Instant has no candidate of its own, and Real's is its Bridge's,
        // a Num. Both were the bare Rat.
        if (v.isNumeric() && (v.hashKind == "Duration" || v.hashKind == "Instant")) {
            Value bare = v; bare.hashKind.clear();
            if (v.hashKind == "Instant") return Value::number(-bare.toNum());
            Value r = prefixNumeric("-", bare); r.hashKind = "Duration";
            return identify(r);
        }
        // (`-i` has a POSITIVE zero real part and `-0i` a negative zero imaginary one: cxNeg)
        auto negC = [](const Value& c) { const Cx z = cxNeg({c.n, c.im()}); return Value::complex(z.re, z.im); };
        if (v.t == VT::Complex) return negC(v);
        if (v.t == VT::Int && v.big()) return Value::bigint(-(*v.big()));
        if (v.t == VT::Int || v.t == VT::Bool) return negInt(v.toInt());
        if (v.t == VT::Rat) { Value r = Value::rat(-(*v.ratN()), *v.ratD()); r.setFatRat(v.fatRat()); return r; }
        if (v.t == VT::Str || v.t == VT::Match) {
            Value n = v.t == VT::Str ? numifyStrFailure(v.s) : numifyStr(strOf(v));
            // negating the Failure USES it: `-"2 foo"` throws X::Str::Numeric
            if (n.t == VT::Hash && n.hashKind == "Failure") failureDetonate(n);
            if (n.t == VT::Complex) return negC(n);
            if (n.t == VT::Int && n.big()) return Value::bigint(-(*n.big()));
            if (n.t == VT::Int && !n.big()) return negInt(n.toInt());
            return n.t==VT::Rat ? Value::rat(-(*n.ratN()),*n.ratD()) : Value::number(-n.toNum());
        }
        if (!isDefined(v)) return Value::integer(0); // `-$undef` is 0, an Int (Rakudo warns; the binary ladder agrees)
        return Value::number(-v.toNum());
    }
    if (op == "+") {
        if (v.t == VT::Bool) return Value::integer(v.b ? 1 : 0); // +True == 1
        if (v.isAllomorph()) { // +IntStr strips to the pure numeric side
            Value nv = v; nv.hashKind.clear(); nv.s.clear(); return nv;
        }
        // +$0 of digits is an Int, like +Str — and of anything else the same
        // Failure (X::Str::Numeric), not an undefined value
        if (v.t == VT::Match) return numifyStrFailure(strOf(v));
        if (v.isNumeric() && !v.enumName().empty()) { // +EnumValue is a PLAIN Int, not the name
            Value nv = v; nv.setEnumName(IStr()); nv.setEnumType(IStr()); return nv;
        }
        // `+"a"` is an error, not an undefined value (Rakudo: X::Str::Numeric)
        if (v.t == VT::Complex) return v;            // `+(3i)` is 3i — Complex is Numeric
        if (!isDefined(v)) return Value::integer(0); // `+$undef` is 0, an Int
        return v.isNumeric() ? v : (v.t == VT::Str ? numifyStrFailure(v.s) : Value::number(v.toNum()));
    }
}

// ---- nested BEGIN / CHECK / INIT -------------------------------------------
// A phaser written inside a block or a closure runs before the code around it
// (BEGIN at compile time, CHECK at its end, INIT at the start of the run), once,
// and when it stands as an expression every later evaluation yields the value it
// computed. The lexicals it reads are the ones of its enclosing scopes as they
// exist at that moment — declared, not yet initialized — so each enclosing scope
// gets a STATIC environment, and that scope's first real run starts from it
// (`{ my $s; BEGIN { $s = 3 }; say $s }` says 3: `my $s;` does not reset it).
// A walked routine body's parameters, by the body (spWalkStmt fills it, runStaticPhasers
// reads it): a phaser in a default (`$y = INIT { $x }`) runs at program start, before
// any call has bound $x, so $x is declared there and still undefined, as in Rakudo.
static thread_local std::unordered_map<const void*, std::vector<const Param*>> t_spParams;
struct StaticPhaserRec {
    std::string kind;
    Block* blk = nullptr;          // statement form
    BlockExpr* be = nullptr;       // expression form
    Assign* constant = nullptr;    // (kind CONSTANT: a constant's declaration, bindNestedConstants)
    std::vector<const std::vector<StmtPtr>*> chain;   // enclosing scopes, outermost first
};
static void spWalkBody(const std::vector<StmtPtr>& body, std::vector<const std::vector<StmtPtr>*>& chain,
                       std::vector<StaticPhaserRec>& out, bool newScope);
static void spWalkStmt(Stmt* s, std::vector<const std::vector<StmtPtr>*>& chain, std::vector<StaticPhaserRec>& out);
static void spWalkExpr(Expr* e, std::vector<const std::vector<StmtPtr>*>& chain, std::vector<StaticPhaserRec>& out) {
    if (!e) return;
    switch (e->kind) {
        case NK::BlockExpr: {
            auto* be = static_cast<BlockExpr*>(e);
            spWalkBody(be->body, chain, out, true);
            return;
        }
        case NK::Unary: {
            auto* u = static_cast<Unary*>(e);
            if (u->op == "do" && u->operand && u->operand->kind == NK::BlockExpr) {
                auto* be = static_cast<BlockExpr*>(u->operand.get());
                if (be->phaser == "ENTER" || be->phaser == "FIRST") { spWalkBody(be->body, chain, out, true); return; }
                if (!be->phaser.empty()) {
                    // (a TERM at the top level too: nothing else runs it before the
                    // mainline, where `say "x"; my $v = INIT …` printed x first)
                    out.push_back({be->phaser, nullptr, be, nullptr, chain});
                    return;   // its own body belongs to that one run
                }
            }
            spWalkExpr(u->operand.get(), chain, out);
            return;
        }
        case NK::Assign: { auto* a = static_cast<Assign*>(e);
            if (a->target && a->target->kind == NK::VarExpr && static_cast<VarExpr*>(a->target.get())->d().declInCode && !chain.empty())
                out.push_back({"CONSTANT", nullptr, nullptr, a, chain});
            spWalkExpr(a->target.get(), chain, out); spWalkExpr(a->value.get(), chain, out); return; }
        case NK::Binary: { auto* b = static_cast<Binary*>(e); spWalkExpr(b->lhs.get(), chain, out); spWalkExpr(b->rhs.get(), chain, out); return; }
        case NK::Call: { auto* c = static_cast<Call*>(e); spWalkExpr(c->callee.get(), chain, out); for (auto& a : c->args) spWalkExpr(a.get(), chain, out); return; }
        case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); spWalkExpr(m->inv.get(), chain, out); for (auto& a : m->args) spWalkExpr(a.get(), chain, out); return; }
        case NK::Ternary: { auto* t = static_cast<Ternary*>(e); spWalkExpr(t->cond.get(), chain, out); spWalkExpr(t->then.get(), chain, out); spWalkExpr(t->els.get(), chain, out); return; }
        case NK::ListExpr: for (auto& i : static_cast<ListExpr*>(e)->items) spWalkExpr(i.get(), chain, out); return;
        case NK::Pair: { auto* p = static_cast<PairExpr*>(e); spWalkExpr(p->keyExpr.get(), chain, out); spWalkExpr(p->value.get(), chain, out); return; }
        // an interpolation block is code like any other: `"{ BEGIN { … } }"`
        case NK::InterpStr: for (auto& p : static_cast<InterpStr*>(e)->parts) spWalkExpr(p.get(), chain, out); return;
        default: return;
    }
}
static void spWalkBody(const std::vector<StmtPtr>& body, std::vector<const std::vector<StmtPtr>*>& chain,
                       std::vector<StaticPhaserRec>& out, bool newScope) {
    if (newScope) chain.push_back(&body);
    for (auto& s : body) spWalkStmt(s.get(), chain, out);
    if (newScope) chain.pop_back();
}
static void spWalkStmt(Stmt* s, std::vector<const std::vector<StmtPtr>*>& chain, std::vector<StaticPhaserRec>& out) {
    if (!s) return;
    switch (s->kind) {
        case NK::Block: {
            auto* b = static_cast<Block*>(s);
            if (b->phaser == "BEGIN" || b->phaser == "CHECK" || b->phaser == "INIT") {
                // the TOP level keeps its own handling; a hoisted INIT already ran.
                // A statement-form `BEGIN stmt` joins the others, so the order
                // holds across both spellings (will.t: BEGIN a, `will begin` b,
                // BEGIN c); what it reaches that this pass cannot model — an
                // EVAL string, a routine declared around it — the filter in
                // runStaticPhasers leaves for the run-time path, as before.
                if (!chain.empty() && !b->initHoisted) out.push_back({b->phaser, b, nullptr, nullptr, chain});
                return;
            }
            if (b->isCatch || !b->phaser.empty()) return;
            spWalkBody(b->stmts, chain, out, true);
            return;
        }
        case NK::ExprStmt: spWalkExpr(static_cast<ExprStmt*>(s)->e.get(), chain, out); return;
        case NK::ReturnStmt: spWalkExpr(static_cast<ReturnStmt*>(s)->value.get(), chain, out); return;
        case NK::IfStmt: { auto* f = static_cast<IfStmt*>(s);
            for (auto& br : f->branches) { spWalkExpr(br.first.get(), chain, out); if (br.second) spWalkBody(br.second->stmts, chain, out, true); }
            if (f->elseBlock) spWalkBody(f->elseBlock->stmts, chain, out, true); return; }
        case NK::ForStmt: { auto* f = static_cast<ForStmt*>(s);
            spWalkExpr(f->list.get(), chain, out); if (f->body) spWalkBody(f->body->stmts, chain, out, true); return; }
        case NK::WhileStmt: { auto* w = static_cast<WhileStmt*>(s);
            spWalkExpr(w->cond.get(), chain, out); if (w->body) spWalkBody(w->body->stmts, chain, out, true); return; }
        // …and a SUB's body: its INIT (`my $fh = INIT open(…)`) runs once, at program
        // start, not at each call (integration/advent2012-day15.t)
        case NK::SubDecl: { auto* sd = static_cast<SubDecl*>(s);
            if (sd->isMethod || sd->name.empty()) return;
            // …and its parameter defaults, which are in the routine's scope:
            // `:$language = INIT { user-language }` is computed once
            chain.push_back(&sd->body);
            for (auto& p : sd->params) if (!p.name.empty()) t_spParams[&sd->body].push_back(&p);
            for (auto& p : sd->params) spWalkExpr(p.defaultVal.get(), chain, out);
            chain.pop_back();
            spWalkBody(sd->body, chain, out, true); return; }
        default: return;
    }
}
void spCallsE(const Expr* e, std::set<std::string>& out) {
    if (!e) return;
    switch (e->kind) {
        case NK::Call: { auto* c = static_cast<const Call*>(e); out.insert(c->name);
            spCallsE(c->callee.get(), out); for (auto& a : c->args) spCallsE(a.get(), out); return; }
        case NK::MethodCall: { auto* m = static_cast<const MethodCall*>(e); spCallsE(m->inv.get(), out);
            for (auto& a : m->args) spCallsE(a.get(), out); return; }
        case NK::Assign: { auto* a = static_cast<const Assign*>(e); spCallsE(a->target.get(), out); spCallsE(a->value.get(), out); return; }
        case NK::Binary: { auto* b = static_cast<const Binary*>(e); spCallsE(b->lhs.get(), out); spCallsE(b->rhs.get(), out); return; }
        case NK::Unary: spCallsE(static_cast<const Unary*>(e)->operand.get(), out); return;
        case NK::Ternary: { auto* t = static_cast<const Ternary*>(e); spCallsE(t->cond.get(), out); spCallsE(t->then.get(), out); spCallsE(t->els.get(), out); return; }
        case NK::ListExpr: for (auto& i : static_cast<const ListExpr*>(e)->items) spCallsE(i.get(), out); return;
        case NK::BlockExpr: {
            auto* be = static_cast<const BlockExpr*>(e);
            // a NAMED sub term declares its name where it stands (`my &up = sub k($c)
            // {…}; k(49)`), noted as "\x02k" for checkUndeclaredCalls
            if (be->isSub && !be->isMethodTerm && !be->anonTerm && !be->termName.empty())
                out.insert("\x02" + be->termName);
            for (auto& st : be->body) spCallsS(st.get(), out);
            return;
        }
        case NK::SymbolicRef: out.insert("\x01other"); return;   // `&::("infix:<x>")` — a name decided at run time
        case NK::VarExpr: {   // …and `&nope` mentions a routine as a call does (not `&?ROUTINE`, `&*x`, `&A::b`)
            auto* v = static_cast<const VarExpr*>(e);
            const char c1 = v->name.size() > 1 ? v->name[1] : 0;
            if (!v->declare && v->name[0] == '&' && ((c1 >= 'a' && c1 <= 'z') || (c1 >= 'A' && c1 <= 'Z') || c1 == '_') &&
                v->name.find("::") == std::string::npos)
                out.insert(v->name.substr(1));
            return;
        }
        default: return;
    }
}
// What a scope declares with `my`, directly: `my $x;`, `my $x = …`, `my ($a, $b)`.
// A declaration the scope then gives a trait at run time (`my @a does R` is
// followed by `@a does R`) is left out: its static stand-in would lack it.
static void spDeclaredIn(const std::vector<StmtPtr>& body, std::vector<const VarExpr*>& out) {
    std::set<std::string> traited;
    for (auto& s : body) {
        if (!s || s->kind != NK::ExprStmt) continue;
        const Expr* e = static_cast<const ExprStmt*>(s.get())->e.get();
        if (e && e->kind == NK::Binary && (static_cast<const Binary*>(e)->op == "does" ||
                                           static_cast<const Binary*>(e)->op == "but")) {
            const Expr* l = static_cast<const Binary*>(e)->lhs.get();
            if (l && l->kind == NK::VarExpr) traited.insert(static_cast<const VarExpr*>(l)->name);
        }
    }
    std::vector<const VarExpr*> all;
    spDeclaredInRaw(body, all);
    for (auto* v : all) if (!traited.count(v->name)) out.push_back(v);
}
void spDeclaredInRaw(const std::vector<StmtPtr>& body, std::vector<const VarExpr*>& out) {
    auto one = [&](const Expr* e) {
        if (e && e->kind == NK::VarExpr) {
            auto* v = static_cast<const VarExpr*>(e);
            if (v->declare && v->d().declScope == "my" && v->name.size() > 1 && std::strchr("$@%", v->name[0])) out.push_back(v);
        }
        else if (e && e->kind == NK::ListExpr)
            for (auto& it : static_cast<const ListExpr*>(e)->items)
                if (it && it->kind == NK::VarExpr) {
                    auto* v = static_cast<const VarExpr*>(it.get());
                    if (v->declare && v->d().declScope == "my" && v->name.size() > 1 && std::strchr("$@%", v->name[0])) out.push_back(v);
                }
    };
    for (auto& s : body) {
        if (!s || s->kind != NK::ExprStmt) continue;
        const Expr* e = static_cast<const ExprStmt*>(s.get())->e.get();
        if (e && e->kind == NK::Assign) one(static_cast<const Assign*>(e)->target.get());
        else one(e);
    }
}
// Does the unit hold an INIT inside a routine or block (`:$x = INIT f()`)?
// EVAL asks, to declare its subs before such a phaser runs.
bool unitHasNestedPhasers(const std::vector<StmtPtr>& stmts) {
    std::vector<StaticPhaserRec> recs;
    std::vector<const std::vector<StmtPtr>*> chain;
    for (auto& s : stmts) spWalkStmt(s.get(), chain, recs);
    for (auto& r : recs) if (r.kind == "INIT") return true;
    return false;
}

// ---- constants inside routines and blocks -----------------------------------
// A constant is made ONCE, when it is compiled: before the mainline, and in
// source order with the unit's own constants. What it reads is therefore not
// initialized yet: a parameter is undefined, and so is a `my $x = 1` around it,
// which a later run of that `my` sets whatever the constant did to it.
void bareNamesIn(ExprPtr& e, std::set<std::string>& out);   // CompileTime.cpp
bool unitHasNestedConstants(const std::vector<StmtPtr>& stmts) {
    std::vector<StaticPhaserRec> recs;
    std::vector<const std::vector<StmtPtr>*> chain;
    for (auto& s : stmts) spWalkStmt(s.get(), chain, recs);
    for (auto& r : recs) if (r.constant) return true;
    return false;
}
// Make the ones statement S holds, each in a scope that stands in for those
// around it. One that cannot be made yet (it calls a routine its own scope
// declares, or names a type the mainline has still to declare or load) is made
// where it is first reached, and reports there what it dies of.
void Interpreter::bindNestedConstants(Stmt* s, const std::shared_ptr<Env>& unitEnv) {
    std::vector<StaticPhaserRec> recs;
    std::vector<const std::vector<StmtPtr>*> chain;
    t_spParams.clear();
    spWalkStmt(s, chain, recs);
    std::unordered_map<const void*, std::shared_ptr<Env>> made;
    for (auto& r : recs) {
        if (!r.constant) continue;
        std::shared_ptr<Env> env = unitEnv;
        std::set<std::string> calls;
        spCallsE(r.constant->value.get(), calls);
        bool wait = calls.count("EVAL") || calls.count("\x01other");
        for (auto* scope : r.chain) {
            for (auto& st : *scope)
                if (st && st->kind == NK::SubDecl && calls.count(static_cast<SubDecl*>(st.get())->name)) wait = true;
            // (a scope a BEGIN has set variables in is that one)
            if (auto se = staticEnvs_.find(scope); se != staticEnvs_.end()) { env = se->second; continue; }
            auto& e = made[scope];
            if (!e) {
                e = makeSlabShared<Env>(); e->parent = env;
                if (auto pi = t_spParams.find(scope); pi != t_spParams.end())
                    for (auto* p : pi->second) e->define(p->name, typedDefault(p->type, p->sigil));
                std::vector<const VarExpr*> decls;
                spDeclaredIn(*scope, decls);
                for (auto* v : decls) e->define(v->name, typedDefault(v->d().declType, v->name[0]));
            }
            env = e;
        }
        if (wait) continue;
        struct Back { std::shared_ptr<Env>& c; std::shared_ptr<Env> was; ~Back() { c = was; } } back{tctx().cur, tctx().cur};
        tctx().cur = env;
        std::set<std::string> names;
        bareNamesIn(r.constant->value, names);
        Value known;
        for (auto& n : names)
            if (!env->find(n) && !env->find("&" + n) && !isKnownTypeName(n) && !classes_.count(n) && !subsets_.count(n) &&
                !coreEnumValueRef(n) && !nameTermConstant(n, known) && !builtinRef(n)) wait = true;
        if (wait) continue;
        try { evalAssign(r.constant, /*sink=*/true); }
        catch (RakuError&) {}
    }
}
// `constant X = …` where the program reaches it: X takes the value it was made
// with, the same object each time. False for the full path, which makes it: no
// value yet, and then this is called again and keeps the one it left.
bool Interpreter::nestedConstant(Assign* a, bool sink, Value& out) {
    auto* v = static_cast<VarExpr*>(a->target.get());
    auto kept = [&] { std::lock_guard<std::mutex> lk(beginCacheMu_); return v->d().constOnce; };
    std::shared_ptr<Value> once = kept();
    if (!once) {
        static thread_local const Assign* making = nullptr;
        if (making == a) return false;
        struct Back { const Assign* was; ~Back() { making = was; } } back{making};
        making = a;
        out = evalAssign(a, sink);
        const Value* now = tctx().cur ? tctx().cur->find(v->name) : nullptr;
        if (!now) return true;
        std::lock_guard<std::mutex> lk(beginCacheMu_);
        if (!v->d().constOnce) v->dm().constOnce = std::make_shared<Value>(*now);
        return true;
    }
    tctx().keepListOf = nullptr;
    Value* slot = lvalue(v);
    { SlotStripe ws(*this, slot, RaceAcc::Write); *slot = *once; }
    slot->readonly = true;
    if (v->name[0] == '$') tctx().cur->x().varConstant.insert(v->name);
    out = sink ? Value::any() : *slot;
    return true;
}

// The phasers in TERM position that a scope's own statements hold — `my $v =
// ENTER …`, `say FIRST $_` — not a nested block's, which does its own entry
// work. `want` 'E': ENTER and FIRST; 'F': FIRST alone (a loop's first
// iteration). See Interpreter::valuePhaser.
static void vpWalkExpr(Expr* e, std::vector<BlockExpr*>& out, char want) {
    if (!e) return;
    switch (e->kind) {
        case NK::Unary: {
            auto* u = static_cast<Unary*>(e);
            if (u->op == "do" && u->operand && u->operand->kind == NK::BlockExpr) {
                auto* be = static_cast<BlockExpr*>(u->operand.get());
                if (be->phaser == "FIRST" || (want == 'E' && be->phaser == "ENTER")) out.push_back(be);
                return;   // any other block is a scope of its own
            }
            vpWalkExpr(u->operand.get(), out, want); return;
        }
        case NK::Assign: { auto* a = static_cast<Assign*>(e); vpWalkExpr(a->target.get(), out, want); vpWalkExpr(a->value.get(), out, want); return; }
        case NK::Binary: { auto* b = static_cast<Binary*>(e); vpWalkExpr(b->lhs.get(), out, want); vpWalkExpr(b->rhs.get(), out, want); return; }
        case NK::Call: { auto* c = static_cast<Call*>(e); vpWalkExpr(c->callee.get(), out, want); for (auto& a : c->args) vpWalkExpr(a.get(), out, want); return; }
        case NK::MethodCall: { auto* m = static_cast<MethodCall*>(e); vpWalkExpr(m->inv.get(), out, want); for (auto& a : m->args) vpWalkExpr(a.get(), out, want); return; }
        case NK::Index: { auto* x = static_cast<Index*>(e); vpWalkExpr(x->base.get(), out, want); vpWalkExpr(x->index.get(), out, want); return; }
        case NK::Ternary: { auto* t = static_cast<Ternary*>(e); vpWalkExpr(t->cond.get(), out, want); vpWalkExpr(t->then.get(), out, want); vpWalkExpr(t->els.get(), out, want); return; }
        case NK::Range: { auto* r = static_cast<RangeExpr*>(e); vpWalkExpr(r->from.get(), out, want); vpWalkExpr(r->to.get(), out, want); return; }
        case NK::Pair: { auto* p = static_cast<PairExpr*>(e); vpWalkExpr(p->keyExpr.get(), out, want); vpWalkExpr(p->value.get(), out, want); return; }
        case NK::ListExpr: for (auto& i : static_cast<ListExpr*>(e)->items) vpWalkExpr(i.get(), out, want); return;
        case NK::ArrayLit: for (auto& i : static_cast<ArrayLit*>(e)->items) vpWalkExpr(i.get(), out, want); return;
        case NK::ChainExpr: for (auto& i : static_cast<ChainExpr*>(e)->operands) vpWalkExpr(i.get(), out, want); return;
        case NK::InterpStr: for (auto& p : static_cast<InterpStr*>(e)->parts) vpWalkExpr(p.get(), out, want); return;
        default: return;
    }
}
void valuePhasersInStmt(Stmt* s, std::vector<BlockExpr*>& out, char want) {
    if (!s) return;
    switch (s->kind) {
        case NK::ExprStmt: vpWalkExpr(static_cast<ExprStmt*>(s)->e.get(), out, want); break;
        case NK::ReturnStmt: vpWalkExpr(static_cast<ReturnStmt*>(s)->value.get(), out, want); break;
        case NK::IfStmt: for (auto& br : static_cast<IfStmt*>(s)->branches) vpWalkExpr(br.first.get(), out, want); break;
        case NK::ForStmt: vpWalkExpr(static_cast<ForStmt*>(s)->list.get(), out, want); break;
        case NK::WhileStmt: vpWalkExpr(static_cast<WhileStmt*>(s)->cond.get(), out, want); break;
        default: break;
    }
}
void valuePhasersIn(const std::vector<StmtPtr>& stmts, std::vector<BlockExpr*>& out, char want) {
    for (auto& st : stmts) valuePhasersInStmt(st.get(), out, want);
}
// Where an ENTER or FIRST term keeps its value: the scope it was run for.
std::string valuePhaserSlot(const BlockExpr* be) { return "\x01phv" + std::to_string((uintptr_t)be); }

// A phaser in TERM position — `my $v = INIT now`, `say FIRST 2`, `ENTER $x`,
// `(BEGIN …)[$i]` — is its value as computed at ITS phase, not where the
// expression stands: `say "body"; my $x = INIT say "init"` says init first.
// - BEGIN, CHECK and INIT run before the code around them (runStaticPhasers)
//   and are read from staticPhaserVal_. One that pass could not model runs
//   once, here, and is kept: Digest::SHA2 indexes `(BEGIN blob64.new: map {
//   frac 3√$_, 64 }, @primes[^80])[$t]` in its round loop, and running it per
//   round recomputed 6,400 FatRat square roots per block.
// - ENTER and FIRST run at their block's entry (runEnterPhasers) and at a
//   loop's first iteration (runFirstPhasers), which keep the value under
//   valuePhaserSlot; one they did not reach runs here.
Value Interpreter::valuePhaser(BlockExpr* be) {
    auto run = [&]() { return runsInPlace(be) ? runBlockInPlace(be) : callCallable(makeClosure(be), {}); };
    const std::string& ph = be->phaser;
    if (ph == "ENTER" || ph == "FIRST") {
        const std::string slot = valuePhaserSlot(be);
        if (tctx().cur) if (const Value* v = tctx().cur->find(slot)) return *v;
        Value v = run();
        if (ph == "FIRST" && tctx().cur) tctx().cur->define(slot, v);
        return v;
    }
    if (!staticPhaserVal_.empty()) {
        auto sv = staticPhaserVal_.find(be);
        if (sv != staticPhaserVal_.end()) return sv->second;
    }
    {
        std::lock_guard<std::mutex> lk(beginCacheMu_);
        auto it = beginCache_.find(be);
        if (it != beginCache_.end()) return it->second;
    }
    Value v = run();
    std::lock_guard<std::mutex> lk(beginCacheMu_);
    return beginCache_.emplace(be, v).first->second;
}

void Interpreter::runStaticPhasers(const std::vector<StmtPtr>& stmts, const std::shared_ptr<Env>& unitEnv,
                                   bool unitIsLive) {
    std::vector<StaticPhaserRec> recs;
    std::vector<const std::vector<StmtPtr>*> chain;
    t_spParams.clear();
    for (auto& s : stmts) spWalkStmt(s.get(), chain, recs);
    recs.erase(std::remove_if(recs.begin(), recs.end(), [](const StaticPhaserRec& r) { return r.constant; }), recs.end());
    if (recs.empty()) return;
    // A MAINLINE variable declared bare (`my $hist;`) is pre-declared before
    // any of this runs, and its declaration does not reset what a phaser put
    // there, so a phaser that reads or writes one may run early as well:
    // `"{ BEGIN { $hist ~= 'B' } }"` in an interpolation block.
    std::set<std::string> unitBare, init;   // (…and an INIT may read an initialized one: the initializer runs after it)
    if (!unitIsLive && unitEnv) {
        std::vector<const VarExpr*> decls;
        spDeclaredIn(stmts, decls);
        for (auto& st : stmts)
            if (st && st->kind == NK::ExprStmt) {
                const Expr* e = static_cast<const ExprStmt*>(st.get())->e.get();
                if (e && e->kind == NK::Assign && static_cast<const Assign*>(e)->target &&
                    (static_cast<const Assign*>(e)->op == "=" || static_cast<const Assign*>(e)->op == ":=") &&
                    static_cast<const Assign*>(e)->target->kind == NK::VarExpr)
                    init.insert(static_cast<const VarExpr*>(static_cast<const Assign*>(e)->target.get())->name);
            }
        // (`my $str ~= 'o'` is not an initializer that wipes: it appends to
        // whatever an INIT already left there)
        for (auto* v : decls) if (!init.count(v->name) && v->d().containerIs.empty()) unitBare.insert(v->name);
    }
    // Only a phaser whose variables all live in the scopes being made static —
    // or, for an EVAL, in the live code around it — runs early. One that reads
    // anything else (a mainline variable, an `our`, a container with a trait)
    // keeps running where it is written, as it always has.
    recs.erase(std::remove_if(recs.begin(), recs.end(), [&](const StaticPhaserRec& r) {
        std::set<std::string> ment;
        if (r.blk) collectMentionedB(r.blk, ment);
        else for (auto& st : r.be->body) collectMentionedS(st.get(), ment);
        std::set<std::string> declared;
        for (auto* scope : r.chain) {
            std::vector<const VarExpr*> decls;
            spDeclaredIn(*scope, decls);
            for (auto* v : decls) declared.insert(v->name);
            if (auto pi = t_spParams.find(scope); pi != t_spParams.end()) for (auto* p : pi->second) declared.insert(p->name);
            // (one its scope INITIALIZES, `my $foo = 42`, too: a constant around it
            // reads what the phaser left, and the initializer then sets it afresh)
        }
        {   // no EVAL, and no routine the enclosing scopes declare
            std::set<std::string> calls;
            if (r.blk) for (auto& st : r.blk->stmts) spCallsS(st.get(), calls);
            else for (auto& st : r.be->body) spCallsS(st.get(), calls);
            if (calls.count("EVAL") || calls.count("\x01other")) return true;
            for (auto* scope : r.chain)
                for (auto& st : *scope)
                    if (st && st->kind == NK::SubDecl && calls.count(static_cast<SubDecl*>(st.get())->name))
                        return true;
        }
        for (auto& n : ment) {
            if (n.size() > 1 && n[0] == '&') return true;   // a routine variable: not modelled statically
            if (n.size() < 2 || !std::strchr("$@%", n[0])) continue;
            if (!(nameLetterAt(n, 1) || n[1] == '_')) continue;   // $*x, $!x, $/, $_ …
            if (n == "$_") continue;
            if (declared.count(n)) continue;
            if (unitIsLive && unitEnv && unitEnv->find(n)) continue;
            if ((unitBare.count(n) || (r.kind == "INIT" && init.count(n))) && unitEnv->find(n)) continue;
            return true;
        }
        return false;
    }), recs.end());
    if (recs.empty()) return;
    auto staticEnvFor = [&](const StaticPhaserRec& r) -> std::shared_ptr<Env> {
        std::shared_ptr<Env> parent = unitEnv;
        for (auto* scope : r.chain) {
            auto it = staticEnvs_.find(scope);
            if (it == staticEnvs_.end()) {
                // a routine's parameters, unbound at that phase, get a layer of
                // their own UNDER the scope's: seedStaticScope hands the scope's
                // own lexicals to its first call, and must not hand it these
                if (auto pi = t_spParams.find(scope); pi != t_spParams.end()) {
                    auto pe = makeSlabShared<Env>(); pe->parent = parent;
                    for (auto* p : pi->second) pe->define(p->name, typedDefault(p->type, p->sigil));
                    parent = pe;
                }
                auto env = makeSlabShared<Env>(); env->parent = parent;
                std::vector<const VarExpr*> decls;
                spDeclaredIn(*scope, decls);
                for (auto* v : decls) env->define(v->name, typedDefault(v->d().declType, v->name[0]));
                it = staticEnvs_.emplace(scope, env).first;
            }
            parent = it->second;
        }
        return parent;
    };
    auto runOne = [&](const StaticPhaserRec& r) {
        const void* key = r.blk ? (const void*)r.blk : (const void*)r.be;
        if (staticPhaserVal_.count(key)) return;
        auto senv = staticEnvFor(r);
        // A BEGIN written between a stub `sub f {...}` and the sub's real body
        // sees the STUB — at that point of the parse nothing else exists yet —
        // so calling it there is X::StubCode (S06-advanced/stub.t). The stub is
        // bound in a scope of its own, just for this phaser.
        if (r.kind == "BEGIN" && r.blk && !r.chain.empty()) {
            const auto& scope = *r.chain.back();
            size_t pi = scope.size();
            for (size_t i = 0; i < scope.size(); i++) if (scope[i].get() == r.blk) { pi = i; break; }
            auto isStubSub = [](const Stmt* s) {
                if (!s || s->kind != NK::SubDecl) return false;
                auto* sd = static_cast<const SubDecl*>(s);
                if (sd->body.size() != 1 || !sd->body[0] || sd->body[0]->kind != NK::ExprStmt) return false;
                const Expr* e = static_cast<const ExprStmt*>(sd->body[0].get())->e.get();
                if (!e || e->kind != NK::Call) return false;
                auto* c = static_cast<const Call*>(e);
                return (c->name == "..." || c->name == "!!!" || c->name == "???") && c->args.empty() && !c->callee;
            };
            std::shared_ptr<Env> ov;
            for (size_t i = 0; i < pi && pi < scope.size(); i++) {
                if (!isStubSub(scope[i].get())) continue;
                const std::string& nm = static_cast<const SubDecl*>(scope[i].get())->name;
                bool realLater = false;
                for (size_t j = pi + 1; j < scope.size() && !realLater; j++)
                    if (scope[j] && scope[j]->kind == NK::SubDecl && !isStubSub(scope[j].get()) &&
                        static_cast<const SubDecl*>(scope[j].get())->name == nm)
                        realLater = true;
                if (!realLater) continue;
                if (!ov) { ov = makeSlabShared<Env>(); ov->parent = senv; }
                auto savedCur = tctx().cur;
                tctx().cur = ov;
                try { exec(scope[i].get()); } catch (...) { tctx().cur = savedCur; throw; }
                tctx().cur = savedCur;
            }
            if (ov) senv = ov;
        }
        auto saved = tctx().cur;
        tctx().cur = senv;
        Value v;
        try {
            // a statement-form phaser (`BEGIN $x = 1`, `BEGIN my $y = 2`) runs in
            // the scope itself, so a declaration it makes is the scope's
            if (r.blk && r.blk->stmtForm) v = execBlock(r.blk, senv);
            else if (r.blk) { auto sc = makeSlabShared<Env>(); sc->parent = senv; v = execBlock(r.blk, sc); }
            else v = callCallable(makeClosure(r.be), {});
        } catch (ReturnEx&) {
            // `sub { CHECK return }` — no routine is running at compile time, so
            // the `return` has nothing to leave: X::ControlFlow::Return, which a
            // BEGIN or CHECK reports as a compile-time failure (return.t)
            tctx().cur = saved;
            RakuError re{Value::typeObj("X::ControlFlow::Return"), "Attempt to return outside of any Routine"};
            if (r.kind == "INIT") throw re;
            throwBeginTime(re, r.kind);
        } catch (RakuError& e) {
            // …and so is every error a BEGIN or CHECK dies with, as in Rakudo: `sub {
            // CHECK die "x" }` and the X::ControlFlow::Return a `return` there now
            // throws where it runs are X::Comp::BeginTime; an INIT's is its own
            tctx().cur = saved;
            if (r.kind == "INIT") throw;
            throwBeginTime(e, r.kind);
        } catch (...) { tctx().cur = saved; throw; }
        tctx().cur = saved;
        staticPhaserVal_[key] = v;
    };
    for (auto& r : recs) if (r.kind == "BEGIN") runOne(r);
    for (auto it = recs.rbegin(); it != recs.rend(); ++it) if (it->kind == "CHECK") runOne(*it);
    for (auto& r : recs) if (r.kind == "INIT") runOne(r);
}
// A scope's FIRST run takes the lexicals its BEGIN-time phasers already set.
void Interpreter::seedStaticScope(const void* key, Env* env) {
    auto it = staticEnvs_.find(key);
    if (it == staticEnvs_.end() || !env) return;
    if (!staticSeeded_.insert(key).second) return;
    for (auto& kv : it->second->vars) env->define(kv.first, kv.second);
    env->staticSeeded = true;
}

// The frame of the routine whose body lexically encloses the current scope
// (0 when there is none — mainline, or a scope that lost its routine).
// A `return` needs the routine it was WRITTEN in to be running still: a
// block that outlived it (`sub a1 { my &x = { return }; &x }`) has nothing to
// return from — X::ControlFlow::Return, out of its dynamic scope
bool Interpreter::lexicalRoutineLive() {
    // the routine ACTIVATION the code was written in, by identity (frame
    // numbers are reused by later calls at the same depth)
    Env* mine = nullptr;
    for (Env* e = tctx().cur.get(); e; e = e->parent.get())
        if (e->routineFrame) { mine = e; break; }
    return routineEnvRunning(mine);
}
bool Interpreter::routineEnvRunning(const Env* mine) {
    if (!mine || mine == tctx().curRoutineEnv) return true;
    // …running now: the current routine, or one of the callers'
    for (auto it = tctx().dynStack.rbegin(); it != tctx().dynStack.rend(); ++it)
        for (Env* e = *it; e; e = e->parent.get())
            if (e->routineFrame) { if (e == mine) return true; break; }
    return false;
}
void Interpreter::checkReturnInDynamicScope(uint64_t lf) {
    if (!lf || lexicalRoutineLive()) return;
    throwTypedV("X::ControlFlow::Return", {{"out-of-dynamic-scope", Value::boolean(true)}},
                "Attempt to return outside of immediately-enclosing Routine (i.e. `return` execution "
                "is outside the dynamic scope of the Routine where `return` was used)");
}
uint64_t Interpreter::lexicalRoutineFrame() {
    for (Env* e = tctx().cur.get(); e; e = e->parent.get())
        if (e->routineFrame) return e->routineFrameId;
    return 0;
}

// The routine whose body lexically encloses the running code: `&?ROUTINE`, and
// what `samewith` calls again. In a block another routine runs, the RUNNING
// routine is that other one — `sub g { apply({ &?ROUTINE.name }) }` answered
// "apply". The routine's scope is found on the call frames while it runs; once
// it has returned (a block it made outlives it), or from another thread (a
// `start` block), the record a block made in it left there answers.
const Value* Interpreter::lexicalRoutineVal() {
    for (Env* e = tctx().cur.get(); e; e = e->parent.get()) {
        if (!e->routineFrame) continue;
        bool block = false;
        for (auto it = tctx().callFrames.rbegin(); it != tctx().callFrames.rend(); ++it)
            if (it->calleeEnv == e) {
                if (it->code && it->code->t == VT::Code && it->code->code() && !it->code->code()->ci().isBlock)
                    return it->code;
                block = true;   // a block's own frame (a `start` block's): look further out
                break;
            }
        if (block) continue;
        if (e->ex && e->ex->lexRoutine.t == VT::Code) return &e->ex->lexRoutine;
        break;   // not running here, and nothing recorded
    }
    return tctx().curRoutineVal;
}
// Is the frame a `fail` written here would leave a BLOCK's own — a `start`
// block's, a hyper `map`'s, which run as routines of their own on a worker —
// rather than a routine's? Then there is no routine to leave, and Rakudo's
// `fail` throws: `start { fail "x" }` breaks its promise.
bool Interpreter::lexicalRoutineIsBlock() {
    for (Env* e = tctx().cur.get(); e; e = e->parent.get()) {
        if (!e->routineFrame) continue;
        for (auto it = tctx().callFrames.rbegin(); it != tctx().callFrames.rend(); ++it)
            if (it->calleeEnv == e)
                return it->code && it->code->t == VT::Code && it->code->code() && it->code->code()->ci().isBlock;
        return false;
    }
    return false;
}
void Interpreter::recordLexicalRoutine() {
    for (Env* e = tctx().cur.get(); e; e = e->parent.get()) {
        if (!e->routineFrame) continue;
        if (e->ex && e->ex->lexRoutine.t == VT::Code) return;
        bool block = false;
        for (auto it = tctx().callFrames.rbegin(); it != tctx().callFrames.rend(); ++it)
            if (it->calleeEnv == e) {
                if (it->code && it->code->t == VT::Code && it->code->code() && !it->code->code()->ci().isBlock) {
                    e->x().lexRoutine = *it->code;
                    return;
                }
                block = true;
                break;
            }
        if (!block) return;
    }
}

// ---- gather as a coroutine -------------------------------------------------
// `gather BLOCK` runs nothing when it is evaluated. It is a Seq whose block
// runs on a stack of its own (Coro.h) the first time something pulls from it,
// and only as far as that pull needs: a `take` that brings the collected
// count up to what the consumer asked for switches straight back to the
// consumer, leaving the block suspended where it is — inside whatever loops,
// calls and scopes it was in — until the next pull resumes it. Rakudo's gather
// is the same shape (a continuation per take), which is what lets
//     my $g := gather { for 1..5 { $n++; take $_ } };  $g[0];   # $n == 1
// and `for gather { … } { last }` pull exactly one element.
//
// This replaced a probe that ran the block up to 64 takes when the gather was
// WRITTEN, and a block that outgrew the probe was re-run from the start, with a
// snapshot of the variables it wrote, every time more was wanted. That code is
// still here for targets that have no context switch (RAKUPP_HAVE_CORO).
//
// What a switch has to carry. The interpreter keeps the state of the code it is
// running in thread-local "registers" — tctx() (an ExecContext) and a set of
// statics set around a region and restored after it. A suspended block is in
// the middle of such regions, and so is the consumer, so every switch swaps
// the whole set: the block runs with its own, the consumer gets its own back.
// Three kinds of state are not simply swapped:
//  · the DYNAMIC chains — dynamic variables, CONTROL handlers, callframes —
//    are the consumer's, with the block's own frames on top. Rakudo resolves
//    `$*X` in a gather's block through whoever is reifying it, and `quietly`
//    around the consumer mutes the block's warnings;
//  · the counted scopes the block inherits the same way (`quietly`, CATCH
//    depth) keep the block's own net change;
//  · the recursion guard measures the stack that is actually running.
//
// A block that dies, or a `last`/`next` in it aimed at a loop outside, ends
// its gather: the exception is carried to the consumer and raised where the
// pull happened — the dynamic scope Rakudo raises it in. A `return` has no
// routine to return from and is X::ControlFlow::Return, as before.
//
// A gather dropped while its block is suspended still has C++ frames on its
// stack that own things (and may hold locks). It goes to a graveyard, and at
// the next gather operation on its thread it is resumed once more with
// `cancel` set: its `take` throws StopGatherEx, the frames unwind, and LEAVE
// phasers stay silent on the way out (Rakudo never runs them for a gather that
// is simply dropped). A suspended block is thread-affine (Coro.h); one dropped
// on another thread, or resumed from one, cannot be.
#if RAKUPP_HAVE_CORO
struct GatherRegs {
    ExecContext ctx;
    Value* builtinTopicWB = nullptr;
    const Interpreter::ArgWriter* builtinArgWriter = nullptr;
    bool deferGather = false, valueSmartmatch = false,
         matchVarSuppressed = false, hoistingSubs = false, fatalTry = false;
    const std::vector<StmtPtr>* loopFirstBody = nullptr;
    std::string declaringType;
    std::vector<Interpreter::RedispatchCtx*> redispatchStack;
    std::vector<std::unique_ptr<Interpreter::RedispatchFn>> keptFrames;   // …whose first entries these are (gatherSeqOver)
    std::vector<Interpreter::ProtoCtx> protoStack;
    std::vector<std::shared_ptr<ReactCtx>> reactStack;
    const Value* rxRoutine = nullptr;
    const std::string* hyperOpName = nullptr;
    std::vector<RxTempSave> rxTemps;
    std::vector<std::shared_ptr<Env>> evalUnits;
    std::vector<std::string> classBodies;
    char* stackTop = nullptr;
    size_t stackLimit = 0;
    long long gatherDeadline = 0;
    unsigned gatherTickCtr = 0;
    int stmtLine = 0;
    // the block's own net change to the counted scopes it inherits
    int quietDelta = 0, catchDelta = 0;
    // while the block runs: where the consumer's part of each chain ends, and
    // the consumer's counts
    size_t dynBase = 0, ctlBase = 0, framesBase = 0;
    int quietBase = 0, catchBase = 0;
};

struct GatherCoro {
    Interpreter* I = nullptr;
    Unary* gu = nullptr;          // the `gather` node
    Value block;                  // its closure, for a block operand
    std::shared_ptr<Env> env;     // the scope a statement operand runs in
    std::string pkgPrefix;        // the package the gather was written in
    std::vector<int> endUnitKey;  // …and where it stands in the END order
    const Stmt* endCurTopStmt = nullptr;
    // What the block has taken since the last hand-over: the collector of the
    // gather frame the block runs under. Emptied into the Seq at each pull.
    PRef<ValueList> buf = makePayload<ValueList>();
    size_t want = 1;              // hand back once buf holds this many
    bool cancel = false;          // resumed only to unwind (see above)
    std::exception_ptr err;       // what ended the block, raised at the pull
    GatherRegs regs;              // the block's registers while it is suspended
    Coro co{&GatherCoro::entry, this};
    static void entry(void* p);
};

static void setCurrentStmtLine(int l) {
    if (g_stmtLineThreaded.load(std::memory_order_relaxed)) t_stmtLine = l;
    else g_stmtLine.store(l, std::memory_order_relaxed);
}

// Swap two execution contexts member by member. std::swap on the whole struct
// builds and destroys a 1.4 KB temporary and move-ASSIGNS its containers — a
// deque that clears and shrinks, a hash map that rebuilds — and profiling a
// `for` over a gather put 40% of the loop in exactly that. Member by member,
// every container swap is O(1).
//
// EVERY member of ExecContext must be listed here: one left out would leak
// between a gather's block and its consumer. The size check below trips on the
// machine of record when the struct grows, so a new register cannot be missed
// silently; update the list and the number together.
static void swapExecContext(ExecContext& a, ExecContext& b) {
    using std::swap;
    swap(a.cur, b.cur); swap(a.subSigBind, b.subSigBind); swap(a.rwInvocantExpr, b.rwInvocantExpr); swap(a.endUnitKey, b.endUnitKey);
    swap(a.endsBeforeStmt, b.endsBeforeStmt); swap(a.endCurTopStmt, b.endCurTopStmt); swap(a.dynStack, b.dynStack); swap(a.callDepth, b.callDepth);
    swap(a.nqpArgs, b.nqpArgs); swap(a.nqpDepth, b.nqpDepth); swap(a.curStateEnv, b.curStateEnv); swap(a.gatherStack, b.gatherStack);
    swap(a.gatherLimits, b.gatherLimits); swap(a.gatherDeadlines, b.gatherDeadlines); swap(a.topicAliases, b.topicAliases); swap(a.supplyStack, b.supplyStack);
    swap(a.tapStack, b.tapStack); swap(a.makeTargets, b.makeTargets); swap(a.controlHandlers, b.controlHandlers); swap(a.pkgPrefix, b.pkgPrefix);
    swap(a.returning, b.returning); swap(a.returnV, b.returnV); swap(a.frameTop, b.frameTop); swap(a.redispatchFloor, b.redispatchFloor);
    swap(a.curRoutineFrame, b.curRoutineFrame); swap(a.curRoutineEnv, b.curRoutineEnv); swap(a.builtinFallback, b.builtinFallback); swap(a.loopCtl, b.loopCtl);
    swap(a.curStmtExpr, b.curStmtExpr); swap(a.coopAssign, b.coopAssign); swap(a.coopAssignFrame, b.coopAssignFrame); swap(a.valContained, b.valContained); swap(a.metaForwarding, b.metaForwarding); swap(a.typeScope, b.typeScope); swap(a.curLoopFrame, b.curLoopFrame);
    swap(a.givenCtl, b.givenCtl); swap(a.givenV, b.givenV); swap(a.curGivenFrame, b.curGivenFrame); swap(a.curBlockVal, b.curBlockVal);
    swap(a.curRoutineVal, b.curRoutineVal); swap(a.callFrames, b.callFrames); swap(a.leaveResult, b.leaveResult); swap(a.leaveReturned, b.leaveReturned);
    swap(a.leaveReturnV, b.leaveReturnV); swap(a.leaveError, b.leaveError); swap(a.arityCallName, b.arityCallName); swap(a.wantLvalue, b.wantLvalue);
    swap(a.wantTailContainer, b.wantTailContainer); swap(a.catchFrames, b.catchFrames); swap(a.transpFrames, b.transpFrames); swap(a.ctxId, b.ctxId);
    swap(a.bindRawTails, b.bindRawTails); swap(a.tailVarSlot, b.tailVarSlot); swap(a.rwMirror, b.rwMirror); swap(a.rwMirrorFrames, b.rwMirrorFrames); swap(a.rwMirrorSigil, b.rwMirrorSigil); swap(a.lvalueImmutable, b.lvalueImmutable);
    swap(a.lvalueImmutableGist, b.lvalueImmutableGist); swap(a.lvalueImmutableVal, b.lvalueImmutableVal); swap(a.lvalueOutLocal, b.lvalueOutLocal); swap(a.lvalueOut, b.lvalueOut);
    swap(a.lvalueOutCell, b.lvalueOutCell); swap(a.collectTailBody, b.collectTailBody); swap(a.collectTail, b.collectTail); swap(a.unsunkBody, b.unsunkBody); swap(a.sinkTailCallable, b.sinkTailCallable); swap(a.protoDepth, b.protoDepth);
    swap(a.lastLvalueAttrType, b.lastLvalueAttrType); swap(a.lastLvalueAttrWhere, b.lastLvalueAttrWhere); swap(a.lastLvalueAttrDefault, b.lastLvalueAttrDefault); swap(a.lastLvalueAttrCls, b.lastLvalueAttrCls); swap(a.lastLvalueAttr, b.lastLvalueAttr); swap(a.lastLvalueElemType, b.lastLvalueElemType); swap(a.lastLvalueGrowBase, b.lastLvalueGrowBase); swap(a.lastLvalueGrowSize, b.lastLvalueGrowSize); swap(a.lastLvalueElemIdx, b.lastLvalueElemIdx); swap(a.viewMirrorArr, b.viewMirrorArr); swap(a.viewMirrorIdx, b.viewMirrorIdx);
    swap(a.dynMethodNode, b.dynMethodNode); swap(a.dynMethodName, b.dynMethodName); swap(a.curGather, b.curGather);
    swap(a.loopView, b.loopView); swap(a.ctorCatchSkip, b.ctorCatchSkip); swap(a.ctorCatchDepth, b.ctorCatchDepth);
    swap(a.topicWriteback, b.topicWriteback); swap(a.topicWritebackGuard, b.topicWritebackGuard); swap(a.pendingRwSlots, b.pendingRwSlots);
    swap(a.pendingArgWriter, b.pendingArgWriter); swap(a.noAutothread, b.noAutothread);
    swap(a.forceRoutineFrame, b.forceRoutineFrame); swap(a.loopPhaserCtl, b.loopPhaserCtl); swap(a.blockLoopCtl, b.blockLoopCtl);
    swap(a.loopCtlLabel, b.loopCtlLabel); swap(a.labelLoops, b.labelLoops);
    swap(a.uninitName, b.uninitName); swap(a.bindingParams, b.bindingParams); swap(a.keepListOf, b.keepListOf); swap(a.lvalueListSlot, b.lvalueListSlot);
    swap(a.lvalueNoPlace, b.lvalueNoPlace); swap(a.coreSubscriptOf, b.coreSubscriptOf);
    swap(a.compiledTry, b.compiledTry); swap(a.evalRoutineFrame, b.evalRoutineFrame); swap(a.lastLvalueElemArr, b.lastLvalueElemArr);
    swap(a.heldCallOf, b.heldCallOf); swap(a.heldCall, b.heldCall); swap(a.topicKeys, b.topicKeys); swap(a.heldRhsFor, b.heldRhsFor); swap(a.heldRhs, b.heldRhs); swap(a.wholeOpFor, b.wholeOpFor);
    // (framePool is not listed, deliberately: it is the OS thread's scratch —
    // a free list of unused frames — and either side may use it)
    // (nor is threadTag, the OS thread's number)
}
#if defined(__APPLE__) && defined(__aarch64__) && defined(_LIBCPP_VERSION) && !defined(RAKUPP_IN_AUDIT) && !defined(RAKUPP_STR_CENSUS) && RAKUPP_POOLS   // (an ASan build has none, and another size)
static_assert(sizeof(ExecContext) == (RAKUPP_BODY_HANDLES ? 1520 : 1600),
              "ExecContext changed: list the new member in swapExecContext (Interpreter.cpp), "
              "then update this size");
#endif

// The addresses of every thread-local register a switch swaps, resolved ONCE
// per thread. Each mention of a thread_local is a _tlv_get_addr call on macOS
// (and an init guard for the non-trivial ones); a switch touching thirty of
// them four times over spent more in those calls than in the swap itself.
struct GatherTls {
    ExecContext* ctx;
    Value** builtinTopicWB;
    const Interpreter::ArgWriter** builtinArgWriter;
    bool *deferGather, *valueSmartmatch, *matchVarSuppressed,
         *hoistingSubs;
    const std::vector<StmtPtr>** loopFirstBody;
    bool *fatalTry;
    std::string* declaringType;
    std::vector<Interpreter::RedispatchCtx*>* redispatchStack;
    std::vector<Interpreter::ProtoCtx>* protoStack;
    std::vector<std::shared_ptr<ReactCtx>>* reactStack;
    const Value** rxRoutine;
    const std::string** hyperOpName;
    std::vector<RxTempSave>* rxTemps;
    std::vector<std::shared_ptr<Env>>* evalUnits;
    std::vector<std::string>* classBodies;
    char** stackTop; size_t* stackLimit;
    long long* gatherDeadline; unsigned* gatherTickCtr;
};
static thread_local GatherTls* t_gatherTls = nullptr;   // trivial: no init guard
static GatherTls& gatherTls() {
    if (GatherTls* p = t_gatherTls) return *p;
    auto* p = new GatherTls{   // one per thread that runs a gather, deliberately never freed
        &Interpreter::tctx(),
        &Interpreter::builtinTopicWB_,
        &Interpreter::builtinArgWriter_,
        &Interpreter::deferGather_, &Interpreter::valueSmartmatch_,
        &Interpreter::matchVarSuppressed_,
        &Interpreter::hoistingSubs_, &t_hot.poll.firstBody, &t_fatalTry,
        &Interpreter::declaringType_,
        &Interpreter::redispatchStack(), &Interpreter::protoStack_, &Interpreter::reactStack_,
        &g_rxRoutine, &g_hyperOpName, &g_rxTemps, &g_evalUnits, &g_classBodies,
        &t_stack.top, &t_stack.limit, &t_hot.poll.gatherDeadline, &t_hot.poll.gatherTickCtr};
    t_gatherTls = p;
    return *p;
}

// Swap every register but the ExecContext (identical going in and out).
static void gatherSwapStatics(const GatherTls& T, GatherRegs& r) {
    std::swap(*T.builtinTopicWB, r.builtinTopicWB);
    std::swap(*T.builtinArgWriter, r.builtinArgWriter);
    std::swap(*T.deferGather, r.deferGather);
    std::swap(*T.valueSmartmatch, r.valueSmartmatch);
    std::swap(*T.matchVarSuppressed, r.matchVarSuppressed);
    std::swap(*T.hoistingSubs, r.hoistingSubs);
    std::swap(*T.loopFirstBody, r.loopFirstBody);
    std::swap(*T.fatalTry, r.fatalTry);
    T.declaringType->swap(r.declaringType);
    T.redispatchStack->swap(r.redispatchStack);
    T.protoStack->swap(r.protoStack);
    T.reactStack->swap(r.reactStack);
    std::swap(*T.rxRoutine, r.rxRoutine);
    std::swap(*T.hyperOpName, r.hyperOpName);
    T.rxTemps->swap(r.rxTemps);
    T.evalUnits->swap(r.evalUnits);
    T.classBodies->swap(r.classBodies);
    std::swap(*T.stackTop, r.stackTop);
    std::swap(*T.stackLimit, r.stackLimit);
    t_hot.stackFloor = UINTPTR_MAX;   // (another stack: a compiled routine's guard learns its floor anew)
    std::swap(*T.gatherDeadline, r.gatherDeadline);
    std::swap(*T.gatherTickCtr, r.gatherTickCtr);
    { int line = currentStmtLine(); setCurrentStmtLine(r.stmtLine); r.stmtLine = line; }
}

// The consumer's registers out, the block's in. The resumer calls this right
// before Coro::resume and gatherSwapOut right after it returns, so the block
// itself never has to.
static void gatherSwapIn(Interpreter& I, GatherRegs& r) {
    const GatherTls& T = gatherTls();
    swapExecContext(*T.ctx, r.ctx);
    ExecContext& live = *T.ctx;
    const ExecContext& cons = r.ctx;
    // …the consumer's callers, then the consumer's own frame, exactly what a
    // call from the pull site would have stacked
    r.dynBase = cons.dynStack.size() + 1;
    live.dynStack.insert(live.dynStack.begin(), cons.dynStack.begin(), cons.dynStack.end());
    live.dynStack.insert(live.dynStack.begin() + cons.dynStack.size(),
                         cons.cur ? cons.cur.get() : nullptr);
    r.ctlBase = cons.controlHandlers.size();
    live.controlHandlers.insert(live.controlHandlers.begin(), cons.controlHandlers.begin(),
                                cons.controlHandlers.end());
    r.framesBase = cons.callFrames.size();
    live.callFrames.insert(live.callFrames.begin(), cons.callFrames.begin(), cons.callFrames.end());
    gatherSwapStatics(T, r);
    r.quietBase = I.quietDepth_; I.quietDepth_ += r.quietDelta;
    r.catchBase = I.catchDepth_; I.catchDepth_ += r.catchDelta;
}

static void gatherSwapOut(Interpreter& I, GatherRegs& r) {
    const GatherTls& T = gatherTls();
    ExecContext& live = *T.ctx;
    auto dropPrefix = [](auto& v, size_t n) { v.erase(v.begin(), v.begin() + std::min(n, v.size())); };
    dropPrefix(live.dynStack, r.dynBase);
    dropPrefix(live.controlHandlers, r.ctlBase);
    dropPrefix(live.callFrames, r.framesBase);
    swapExecContext(*T.ctx, r.ctx);
    gatherSwapStatics(T, r);
    r.quietDelta = I.quietDepth_ - r.quietBase; I.quietDepth_ = r.quietBase;
    r.catchDelta = I.catchDepth_ - r.catchBase; I.catchDepth_ = r.catchBase;
}

// Runs on the coroutine's own stack, with the block's registers already live.
void GatherCoro::entry(void* p) {
    auto* g = static_cast<GatherCoro*>(p);
    Interpreter& I = *g->I;
    ExecContext& t = Interpreter::tctx();
    // the recursion guard measures THIS stack from here on (on Windows a fresh
    // fiber's top is not known yet, and the guard notes it at its first frame)
    t_stack.top = g->co.stackTop();
    t_stack.limit = g->co.stackUsable();
    t_hot.stackFloor = UINTPTR_MAX;
    t.curGather = g;
    t.cur = g->env;
    t.pkgPrefix = g->pkgPrefix;
    t.endUnitKey = g->endUnitKey;
    t.endCurTopStmt = g->endCurTopStmt;
    I.pushGatherFrame(g->buf, 0, 0);
    try {
        if (g->block.t == VT::Code) {   // (its last statement sinks: see ExecContext::sinkTailCallable)
            ValueList none; ExecContext& gt = Interpreter::tctx();
            const void* savedST = std::exchange(gt.sinkTailCallable, (const void*)g->block.code());
            try { I.callCallable(g->block, none); } catch (...) { Interpreter::tctx().sinkTailCallable = savedST; throw; }
            Interpreter::tctx().sinkTailCallable = savedST;
        }
        else I.eval(g->gu->operand.get());
        // a `return` in the block has no routine to return from: the gather
        // runs lazily, after (or apart from) whatever routine wrote it
        if (t.returning) {
            t.returning = false;
            throw RakuError{Value::typeObj("X::ControlFlow::Return"),
                            "Attempt to return outside of any Routine"};
        }
    }
    catch (StopGatherEx&) {}   // cancelled: the consumer let go
    // a plain `last` — in the block itself or in a routine it calls — ends the
    // gather, as it does in Rakudo; one aimed at a LABEL flies on to its loop
    catch (LastEx& e) { if (!e.label.empty()) g->err = std::current_exception(); }
    catch (ReturnEx&) {
        t.returning = false;
        g->err = std::make_exception_ptr(RakuError{Value::typeObj("X::ControlFlow::Return"),
                                                   "Attempt to return outside of any Routine"});
    }
    catch (...) { g->err = std::current_exception(); }
    I.popGatherFrame();
    t.curGather = nullptr;
}

// Dropped while suspended, waiting to be unwound on their thread (see above).
// Deliberately a leaked pointer: it must survive this thread's TLS teardown,
// during which the last Values can still be released.
static thread_local std::vector<GatherCoro*>* t_gatherGraveyard = nullptr;

static void gatherRun(Interpreter& I, GatherCoro* g) {
    if (!g->co.prepare())
        throw RakuError{Value::typeObj("X::AdHoc"), "Cannot start a gather: no address space is left for its stack"};
    gatherSwapIn(I, g->regs);
    g->co.resume();
    gatherSwapOut(I, g->regs);
}

static void reapGatherGraveyard(Interpreter& I) {
    auto* gy = t_gatherGraveyard;
    if (!gy || gy->empty()) return;
    static thread_local bool reaping = false;
    if (reaping) return;
    reaping = true;
    while (!gy->empty()) {
        GatherCoro* g = gy->back();
        gy->pop_back();
        g->cancel = true;
        gatherRun(I, g);
        delete g;
    }
    reaping = false;
}

// The deleter of the GatherCoro a gather's Seq owns.
static void gatherRelease(GatherCoro* g) {
    if (g->co.started() && !g->co.finished() && !g->co.running() &&
        g->co.ownerThread() == std::this_thread::get_id()) {
        if (!t_gatherGraveyard) t_gatherGraveyard = new std::vector<GatherCoro*>;
        t_gatherGraveyard->push_back(g);
        return;
    }
    delete g;   // not started, finished — or suspended on another thread: abandoned
}

// One pull: run the block until it has taken `pullHint` more (at least one),
// or ends, and move what it took into `out`. False once it has ended.
static bool gatherPull(Interpreter& I, GatherCoro* g, LazySeqState* st, ValueList& out) {
    const size_t want = st->pullHint ? st->pullHint : 1;
    st->pullHint = 0;
    if (g->co.finished()) { st->exhausted = true; return false; }
    if (g->co.running())
        throw RakuError{Value::typeObj("X::AdHoc"),
                        "Cannot pull from a gather while its own block is producing it"};
    if (g->co.started() && g->co.ownerThread() != std::this_thread::get_id())
        throw RakuError{Value::typeObj("X::AdHoc"),
                        "A gather that has started producing can only be read on the thread that "
                        "started it"};
    reapGatherGraveyard(I);
    g->want = want;
    gatherRun(I, g);
    // (no reserve(): growing by the exact amount on every one-element pull
    // would defeat the vector's doubling and make a `for` over a gather
    // quadratic)
    if (!g->buf->empty()) {
        for (auto& x : *g->buf) out.push_back(std::move(x));
        g->buf->clear();
    }
    if (!g->co.finished()) return true;
    st->exhausted = true;
    if (g->err) { std::exception_ptr e = g->err; g->err = nullptr; std::rethrow_exception(e); }
    return false;
}

// The Seq over a gather whose block is `block` (a closure) or, when that is
// empty, `gu`'s statement operand run in the current scope.
static Value gatherSeqOver(Interpreter& I, Value block, Unary* gu, bool declaredLazy);
Value Interpreter::makeGatherSeq(Unary* gu, bool declaredLazy) {
    Value block;
    if (gu->operand->kind == NK::BlockExpr)
        block = makeClosure(static_cast<BlockExpr*>(gu->operand.get()));
    return gatherSeqOver(*this, std::move(block), gu, declaredLazy);
}
static Value gatherSeqOver(Interpreter& I, Value block, Unary* gu, bool declaredLazy) {
    ExecContext& tc = Interpreter::tctx();
    reapGatherGraveyard(I);
    std::shared_ptr<GatherCoro> g(new GatherCoro, &gatherRelease);
    g->I = &I;
    g->gu = gu;
    g->block = std::move(block);
    g->env = tc.cur;
    g->pkgPrefix = tc.pkgPrefix;
    g->endUnitKey = tc.endUnitKey;
    g->endCurTopStmt = tc.endCurTopStmt;
    g->regs.stmtLine = currentStmtLine();
    // The block is lexically inside the routine that WROTE the gather, and its
    // `samewith`/`callsame` mean that routine's dispatch however late it runs:
    // Digest's SHA-3 is `multi Keccak(…) { gather for samewith … { … } }`.
    // (The redispatch stack is a region-scoped static, so the block would
    // otherwise start with an empty one — see gatherSwapStatics.)
    // The block may run after that routine has returned, so only what outlives
    // it is kept: `restart` (samewith), which holds its dispatcher by value,
    // and no WRAPPER's frame, whose closures point into the dispatching
    // call's own locals. Without `next` (callsame, nextsame) the frame reads
    // as the last candidate, which is what those then answer.
    for (const auto* rc : Interpreter::redispatchStack()) {
        if (rc->wrapperFrame) continue;
        auto kept = std::make_unique<Interpreter::RedispatchFn>(rc->sameArgs, nullptr, rc->restartFn());
        kept->lastcall = true;
        g->regs.redispatchStack.push_back(kept.get());
        g->regs.keptFrames.push_back(std::move(kept));
    }
    Value arr = Value::array(); arr.isList = true; arr.s = "Seq";
    if (declaredLazy) arr.b = true;   // .is-lazy
    auto st = std::make_shared<LazySeqState>();
    st->gatherSeq = true;
    st->dropsRead = true;   // (gatherPull only appends what was taken: #263)
    st->declaredLazy = declaredLazy;
    LazySeqState* stp = st.get();
    Interpreter* self = &I;
    st->appendNext = [self, g, stp](ValueList& out) -> bool { return gatherPull(*self, g.get(), stp, out); };
    arr.extM() = st;
    arr.setSeqTok(makeHRef<SeqToken>());   // read once (SeqToken)
    return arr;
}

void Interpreter::gatherTakeYield(ValueList& coll) {
    GatherCoro* g = tctx().curGather;
    if (!g || &coll != g->buf.get()) return;
    if (g->cancel) {
        // keep unwinding: a take the block reaches after swallowing the first
        // StopGatherEx is thrown out of too — but never from a destructor
        if (std::uncaught_exceptions() == 0) throw StopGatherEx{};
        return;
    }
    if (coll.size() < g->want) return;
    g->co.yield();
    if (g->cancel) throw StopGatherEx{};
}

bool gatherCancelling() {
    GatherCoro* g = Interpreter::tctx().curGather;
    return g && g->cancel;
}
Env* gatherDynBoundary(GatherCoro* g) {
    if (g->block.t == VT::Code && g->block.code()) return g->block.code()->closure.get();
    return g->env.get();
}
size_t gatherDynBase(GatherCoro* g) { return g->regs.dynBase; }
Value gatherSeqForNative(Interpreter& I, Value blockClosure) {
    return gatherSeqOver(I, std::move(blockClosure), nullptr, false);
}
#else
Value gatherSeqForNative(Interpreter&, Value) { return Value::any(); }
Env* gatherDynBoundary(GatherCoro*) { return nullptr; }
size_t gatherDynBase(GatherCoro*) { return 0; }
void Interpreter::gatherTakeYield(ValueList&) {}
Value Interpreter::makeGatherSeq(Unary*, bool) { return Value::any(); }
bool gatherCancelling() { return false; }
#endif

// Stringify honouring user-defined `method gist` / `method Str` (Raku: say/note use
// .gist; print/put/string interpolation use .Str, which itself falls back to .gist).
// The value stored into $! / $_ when an error is caught. A bare exception TYPE
// payload (`throw RakuError{Value::typeObj("X::Foo"), msg}`) would be an
// UNDEFINED type object — `$!.defined` must be True and `.message` must answer,
// so wrap it into a defined instance of that class (registered on the fly).
void Interpreter::warnUninit(const std::string& text) {
    const std::string msg = withoutOwnMark(text);
    // …with the line it happened on, as `warn` shows it (Rakudo does both)
    if (quietDepth_ == 0 && !runControlWarn(msg)) std::cerr << msg << "\n" << warnFrame();
}
void Interpreter::warnUninitStr(const Value& v) {
    if (v.t == VT::Nil) { warnUninit("Use of Nil in string context"); return; }
    const std::string& nm = tctx().uninitName;
    warnUninit("Use of uninitialized value " + (nm.empty() ? std::string() : nm + " ") + "of type " +
               v.typeName() + " in string context.\n"
               "Methods .^name, .raku, .gist, or .say can be used to stringify it to something meaningful.");
}
void Interpreter::warnUninitNum(const Value& v) {
    if (v.t == VT::Nil) { warnUninit("Use of Nil in numeric context"); return; }
    const std::string& nm = tctx().uninitName;
    warnUninit("Use of uninitialized value " + (nm.empty() ? std::string() : nm + " ") + "of type " +
               v.typeName() + " in numeric context");
}
// An undefined operand of an infix, as Rakudo meets it: a numeric operator
// warns in numeric context (naming the container for the arithmetic and
// comparison operators, not for the integer and bitwise ones; `mod` twice),
// and the numeric TYPE objects are not numbers at all — `Int + 1` dies; a
// string comparison warns in string context; infix `~` converts the operand
// here, as an `element` when it was read from a container, so `Int ~ "x"` is
// "x" with the warning.
void Interpreter::uninitBinaryOperands(Binary* b, const std::string& op, Value& l, Value& r) {
    static const std::set<std::string> kNumNamed = {
        "+", "-", "*", "/", "%", "**", "==", "!=", "<", ">", "<=", ">=", "<=>", "gcd", "lcm",
        "\u00D7", "\u00F7", "\u2212", "\u2264", "\u2265", "\u2260"};
    static const std::set<std::string> kNumBare = {"div", "mod", "+&", "+|", "+^", "+<", "+>"};
    static const std::set<std::string> kStrNamed = {"eq", "ne", "lt", "gt", "le", "ge", "leg", "cmp"};
    static const std::set<std::string> kNotANumber = {"Int", "UInt", "Num", "Rat", "FatRat", "Bool", "Real"};
    auto side = [&](Value& v, Expr* e, const Value& other) {
        if (!uninitOperand(v)) return;
        if (op == "~") {
            UninitNameScope nm(*this, uninitNameOf(e).empty() ? std::string() : std::string("element"));
            v = Value::str(strOf(v));
            return;
        }
        if (op == "x" || op == "xx") {   // the repeated string; an undefined COUNT warns where it is used
            if (op == "x" && &v == &l) {
                UninitNameScope nm(*this, uninitNameOf(e));
                v = Value::str(strOf(v));
            }
            return;
        }
        const bool named = kNumNamed.count(op) != 0;
        if (named || kNumBare.count(op)) {
            if (v.t == VT::Type && kNotANumber.count(std::string(v.s.c_str())) && other.t != VT::Type)
                throwTypedV("X::Numeric::Uninitialized", {{"type", v}},
                            "Use of uninitialized value of type " + std::string(v.s.c_str()) + " in numeric context");
            // …nor is an enum's type object (`Color + 1`), whose pair list
            // would otherwise count as its member count
            if (v.t == VT::Array)
                throwTypedV("X::Numeric::Uninitialized", {{"type", v}},
                            "Use of uninitialized value of type " + std::string(v.enumType().str()) + " in numeric context");
            UninitNameScope nm(*this, named ? uninitNameOf(e) : std::string());
            warnUninitNum(v);
            if (op == "mod") warnUninitNum(v);
            return;
        }
        if (kStrNamed.count(op)) {
            UninitNameScope nm(*this, uninitNameOf(e));
            warnUninitStr(v);
        }
    };
    side(l, b->lhs.get(), r);
    side(r, b->rhs.get(), l);
}
// Rakudo names the CONTAINER an undefined value was read from: a variable, an
// element of an array or a hash (`@a[2]`, `%h{'k'}`), an attribute. A parameter
// bound read-only has no container of its own, and its value is unnamed.
std::string Interpreter::uninitNameOf(Expr* e) {
    if (!e) return "";
    if (e->kind == NK::VarExpr) {
        const std::string& n = static_cast<VarExpr*>(e)->name;
        if (n.size() < 2 || (n[0] != '$' && n[0] != '@' && n[0] != '%')) return "";
        if (n[1] == '.') return "";   // `$.x` is a method call: its value has no container here
        // an `is rw` parameter IS the caller's container, and is named after it
        for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
            if (!en->local(n)) continue;
            if (!en->ex) break;
            auto oi = en->ex->rwOrigin.find(n);
            if (oi != en->ex->rwOrigin.end()) return oi->second;
            auto it = en->ex->rwLinks.find(n);
            if (it == en->ex->rwLinks.end()) break;
            auto saved = tctx().cur;
            tctx().cur = it->second.second;
            std::string outer;
            try { outer = uninitNameOf(it->second.first); } catch (...) {}
            tctx().cur = saved;
            return outer;
        }
        if (tctx().cur)
            if (Value* p = tctx().cur->find(n))
                if (p->readonly) return "";
        return n;
    }
    if (e->kind == NK::Index) {
        auto* ix = static_cast<Index*>(e);
        if (!ix->base || ix->base->kind != NK::VarExpr || ix->multiDim || !ix->adverb.empty()) return "";
        const std::string& bn = static_cast<VarExpr*>(ix->base.get())->name;
        if (bn.size() < 2 || (bn[0] != '@' && bn[0] != '%')) return "";
        if (!ix->index) return bn;   // the zen slice `@a[]` is the array itself
        const NK k = ix->index->kind;
        if (k != NK::IntLit && k != NK::StrLit && k != NK::VarExpr) return "";   // nothing re-evaluated that could do something
        const std::string key = eval(ix->index.get()).toStr();
        return ix->isHash ? bn + "{'" + key + "'}" : bn + "[" + key + "]";
    }
    return "";
}

// The call uninitMethodShape (InterpreterCore.cpp) picked out: a `.Str`,
// `.Numeric`, `.Int`, `.join` or `.sum` that warns about an undefined value.
Value Interpreter::uninitMethodCall(const MethodCall* mc, const Value& inv) {
    const std::string& m = mc->method;
    if (inv.t != VT::Array) {
        // (a type object's .Numeric/.Int is a candidate of its own, which names nothing)
        UninitNameScope nm(*this, inv.t == VT::Any || m == "Str" ? uninitNameOf(mc->inv.get()) : std::string());
        if ((m == "Str" || m == "Stringy") && (inv.t == VT::Any || inv.t == VT::Nil || !typeObjHasOwnStr(inv))) {
            warnUninitStr(inv);
            return Value::str("");
        }
        if (inv.t == VT::Any || inv.t == VT::Nil) { warnUninitNum(inv); return Value::integer(0); }
        return methodCall(inv, m, ValueList{});
    }
    std::string name;
    if (m == "join" && mc->inv->kind == NK::VarExpr) name = uninitNameOf(mc->inv.get());
    else if (m == "sum" && mc->inv->kind == NK::ListExpr) {
        auto& items = static_cast<ListExpr*>(mc->inv.get())->items;
        if (items.size() == inv.arr()->size())
            for (size_t k = 0; k < items.size(); k++)
                if (uninitOperand((*inv.arr())[k])) { name = uninitNameOf(items[k].get()); break; }
    }
    UninitNameScope nm(*this, std::move(name));
    ValueList args = evalArgs(mc->args);
    return methodCall(inv, m, std::move(args), &mc->args);
}
bool Interpreter::runControlWarn(const std::string& msg) {
    if (tctx().controlHandlers.empty()) return false;
    return runControlException(exceptionFor(RakuError{Value::typeObj("CX::Warn"), msg}));
}
// A CONTROL exception (`warn`'s CX::Warn, or a user class `is X::Control`) goes
// to the innermost CONTROL block rather than to CATCH. True when the handler
// `.resume`d (execution carries on after the throw); a handler that matched
// without resuming leaves its block (ControlHandledEx); false = nobody took it.
bool Interpreter::runControlException(const Value& ex) {
    if (tctx().controlHandlers.empty()) return false;
    // pop while running: a warn INSIDE the handler goes to the next one out
    auto handler = tctx().controlHandlers.back();
    tctx().controlHandlers.pop_back();
    struct Repush {
        ExecContext& t;
        std::pair<Block*, std::shared_ptr<Env>> h;
        ~Repush() { t.controlHandlers.push_back(std::move(h)); }
    } repush{tctx(), handler};

    auto env = makeSlabShared<Env>();
    env->parent = handler.second;
    env->define("$_", ex);
    env->define("$!", ex);
    auto saved = tctx().cur;
    tctx().cur = env;
    uint64_t savedGF = tctx().curGivenFrame;
    tctx().curGivenFrame = ExecContext::kNoFrame; // `when` inside the handler must THROW to be seen
    struct Restore {
        Interpreter& I; std::shared_ptr<Env> e; uint64_t gf;
        ~Restore() { I.tctx().cur = e; I.tctx().curGivenFrame = gf; }
    } restore{*this, saved, savedGF};
    bool resumed = false, handled = false;
    try {
        struct G { int& d; G(int& x) : d(x) { d++; } ~G() { d--; } } g{catchDepth_}; // .resume is legal here
        for (auto& s : handler.first->stmts) exec(s.get());
    }
    catch (BreakGivenEx& bg) { handled = true; if (bg.hasVal) sinkDiscarded(bg.v); }   // a when/default matched (its value sunk)
    catch (ResumeEx&) { resumed = true; }
    // Handled but not resumed: the warning is consumed AND the block that
    // declared the CONTROL is left, exactly as a CATCH leaves its block (Rakudo:
    // `{ CONTROL { when CX::Warn { … } }; warn "x"; say "after" }` never says
    // "after"). S32-basics/warn.t plans on it — its first block's two tests
    // after the warn are never reached, and the plan of 9 counts them out; we
    // ran on and emitted 11. A handler that matched nothing lets the warning
    // through to the default printer, and execution continues.
    if (handled && !resumed) throw ControlHandledEx{handler.first};
    return resumed;
}

// The opaque handle an exception object carries until something asks for its
// backtrace: one shared_ptr, no BacktraceFrame hashes built. `s` doubles as the
// origin file (the frame files that have no declaring routine).
static void attachFrames(Value& ex, const RakuError& e) {
    if (!e.bt || e.bt->frames.empty()) return;
    if (ex.t != VT::Object || !ex.obj()) return;
    // never overwrite: a rethrow, a `.resume`, or `die $caught` keeps the
    // position the exception was FIRST thrown from, as Rakudo's does
    if (ex.obj()->attrs.count("__bt")) return;
    Value h = Value::any();
    h.extM() = e.bt;
    ex.obj()->attrs["__bt"] = std::move(h);
}

// A built-in exception's attributes in Rakudo's own order, where a class made by
// its first throw or `.new` would take them in the caller's (rakudo#2434):
// `.raku` shows them so. Null for a type with no entry.
const std::vector<std::string>* builtinExAttrOrder(const std::string& t) {
    static const std::map<std::string, std::vector<std::string>> kOrder = {
        {"X::Numeric::DivideByZero", {"using", "details", "numerator"}}};
    auto o = kOrder.find(t);
    return o == kOrder.end() ? nullptr : &o->second;
}

Value Interpreter::exceptionFor(const RakuError& e) {
    // A Str payload NAMING an exception type ("X::Recursion", "X::Multi::NoMatch")
    // builds a real exception object like a type payload would — otherwise the
    // caught value is a bare Str and `.message` in CATCH dies, masking the error.
    bool strTypeName = e.payload.t == VT::Str && e.payload.s.rfind("X::", 0) == 0;
    if (e.payload.t != VT::Type && !strTypeName) {
        Value p = e.payload;
        attachFrames(p, e);   // `die $obj` / the X::AdHoc `die "msg"` builds
        return p;
    }
    std::string tn = e.payload.s.empty() ? std::string("X::AdHoc") : e.payload.s.copyText();
    std::shared_ptr<ClassInfo> ci;
    auto it = classes_.find(tn);
    if (it != classes_.end()) ci = it->second;
    else {
        ci = std::make_shared<ClassInfo>();
        ci->name = tn; ci->synthEx = true;
        ci->nativeParent = "Exception";   // as the registered ones are
        ClassAttr a; a.name = "message"; a.sigil = '$'; a.pub = true;
        ci->attrs.push_back(a);
        // …and an X::AdHoc kind needs the accessor as well as the value: the
        // attribute below is set on the object either way, but `.payload` is a
        // missing METHOD without a declaration to generate it from.
        if (isAdHocKind(tn)) { ClassAttr pa; pa.name = "payload"; pa.sigil = '$'; pa.pub = true; ci->attrs.push_back(pa); }
        // …kept for the next one only while the program is single-threaded:
        // once the symbol tables freeze, other threads read classes_ without a
        // lock, and an insert that rehashed it under them lost their lookups
        // (`DeepCompareRec.new` died "No such method 'new'" in Cro::RPC::JSON's
        // WebSocket test the moment a socket write failed with X::IO elsewhere)
        if (!symbolsFrozen_.load(std::memory_order_relaxed)) {
            noteSymbolMutation("exception type");
            classes_[tn] = ci;
        }
    }
    auto od = makePayload<ObjectData>();
    od->cls = ci;
    od->attrs["message"] = Value::str(e.message);
    // An undeclared routine or type carries Rakudo's "Did you mean" hashes —
    // `routine_suggestion<huc>` is ["uc"] — recovered from the name the message
    // quotes, since every site that throws it names the symbol that way.
    if (tn == "X::Undeclared::Symbols") {
        auto quoted = [&](const std::string& lead) -> std::string {
            if (e.message.rfind(lead, 0) != 0) return "";
            size_t q = e.message.find('\'', lead.size());
            return q == std::string::npos ? "" : e.message.substr(lead.size(), q - lead.size());
        };
        std::string rn = quoted("Undefined routine '"), tyn = quoted("Undeclared name '");
        Value rs = Value::makeHash(), ts = Value::makeHash();
        std::vector<std::string> sug;
        if (!rn.empty()) sug = routineSuggestions(rn);
        else if (!tyn.empty()) sug = typeSuggestions(tyn);
        if (!sug.empty()) {
            Value sl = Value::array(); sl.isList = true;
            for (auto& n : sug) sl.arr()->push_back(Value::str(n));
            (*(rn.empty() ? ts : rs).hash())[rn.empty() ? tyn : rn] = sl;
            if (e.message.find("Did you mean") == std::string::npos)
                od->attrs["message"] = Value::str(e.message + didYouMean(sug));
        }
        od->attrs["routine_suggestion"] = rs;
        od->attrs["type_suggestion"] = ts;
        for (const char* an : {"routine_suggestion", "type_suggestion"})
            if (!ci->findAttr(an)) { ClassAttr a; a.name = an; a.sigil = '$'; a.pub = true; ci->attrs.push_back(a); }
    }
    // an X::AdHoc's .payload is whatever was passed to `die` — for `die "msg"`
    // that's the message itself, and the same holds for anything parented to it
    if (isAdHocKind(tn)) od->attrs["payload"] = Value::str(e.message);
    Value out = Value::object(od);
    attachFrames(out, e);
    return out;
}

// A Failure carries `exception` as a bare type object and the diagnostic in a
// separate `message` slot. That pair is fine internally, but the moment the
// exception reaches user code — `$!` after a `try`, `.exception`, `.throw` —
// it has to be a DEFINED instance: an undefined type object boolifies False,
// so `try { "a".Int }; if $! {…}` never entered its block, and `.message` on it
// was a missing method rather than the diagnostic we had all along.
Value Interpreter::failureException(const Value& failure) {
    if (failure.t != VT::Hash || failure.hashKind != "Failure" || !failure.hash())
        return Value::nil();
    auto it = failure.hash()->find("exception");
    Value ex = it != failure.hash()->end() ? it->second : Value::typeObj("X::AdHoc");
    if (ex.t != VT::Type) return ex; // already an instance (`fail $obj`)
    auto mm = failure.hash()->find("message");
    return exceptionFor(RakuError{ex, mm != failure.hash()->end() ? mm->second.toStr() : ex.s.copyText(),
                                  RakuError::NoCapture{}});
}
// An UNHANDLED Failure detonates the moment its value is actually used —
// `say +"a"` throws, while `(+"a").defined` stays quiet. (`.handled`, set by
// `try`/CATCH/`.so`, makes it inert.) It throws ONCE: having thrown, it is
// handled, as in Rakudo, so `$f + 1` after `try { $f + 1 }` is NaN.
void markFailureHandled(const Value& v) {
    (*const_cast<Value&>(v).hash())["handled"] = Value::boolean(true);
}
void failureDetonate(const Value& v) {
    if (v.t == VT::Hash && v.hashKind == "Failure" && v.hash()) {
        auto h = v.hash()->find("handled");
        if (h != v.hash()->end() && h->second.truthy()) return;
        markFailureHandled(v);
        auto m = v.hash()->find("message");
        auto e = v.hash()->find("exception");
        RakuError err{e != v.hash()->end() ? e->second : Value::typeObj("X::AdHoc"),
                      m != v.hash()->end() ? m->second.toStr() : "Failure"};
        // A Failure has TWO positions, and the one the reader needs first is
        // where it was made: `my $r = risky()` is where the error is, and this
        // line merely used the value. The constructor captured the detonation;
        // put the creation site in front of it and label the other, as Rakudo
        // does. (Rakudo's word for the detonation is "Actually thrown at:".)
        if (auto made = btOf(v)) {
            err.altBt = err.bt;
            err.altLabel = "Actually thrown at:";
            err.bt = made;
        }
        throw err;
    }
}
std::string Interpreter::gistOf(const Value& v, bool skipUser) {
    failureDetonate(v);
    if (v.t == VT::Type && !bareStubTypes_.empty() && bareStubTypes_.count(std::string(v.s.c_str())))
        throwTypedV("X::Method::NotFound", {{"method", Value::str("gist")}, {"typename", Value::str(v.s)}},
                    "Method " + v.s + ".gist not found");
    // an enum's type object gists as any type object does: `say day` is (day)
    if (isEnumTypeObject(v)) return v.gist();
    // An ENDLESS lazy sequence gists as Rakudo's "(...)", and a lazy ARRAY as
    // "[...]" — neither shows what happens to be reified, because say/print
    // must not pretend the cached prefix is the whole list (sheet LA-02).
    if (v.t == VT::Array && v.arr() && v.ext() &&
        std::static_pointer_cast<LazySeqState>(v.ext())->infinite)
        return v.isList ? "(...)" : "[...]";
    // Gisting a container READS it, so a Proxy runs FETCH — `say $q<baz>` must
    // show the value, not the Proxy's own FETCH/STORE pair. The subscript path
    // still hands back the container so a write can reach STORE.
    if (v.t == VT::Hash && v.hashKind == "Proxy" && v.hash()) return gistOf(deproxy(v));
    // …and so does a Proxy sitting inside a list.
    if (v.t == VT::Array && v.arr() && v.enumName().empty()) {
        bool anyProxy = false;
        for (auto& e : *v.arr()) if (e.t == VT::Hash && e.hashKind == "Proxy") { anyProxy = true; break; }
        if (anyProxy) {
            Value copy = v;
            copy.setArr(makePayload<ValueList>());
            for (auto& e : *v.arr()) copy.arr()->push_back(deproxy(e));
            return gistOf(copy);
        }
    }
    // a DateTime/Date carrying a :formatter gists through .Str (which runs it) —
    // `say DateTime.now(formatter => …)` shows the formatted form
    if (v.t == VT::Hash && (v.hashKind == "DateTime" || v.hashKind == "Date") &&
        v.hash() && v.hash()->count("formatter"))
        return methodCall(v, "Str", {}).toStr();
    // a class's own `method gist` answers for its TYPE OBJECT too
    // (`my class { method gist { 'I ♥ Raku' } }` says that, not `(<anon>)`)
    if (v.t == VT::Type && !skipUser && !v.s.empty()) {
        auto ci = classes_.find(v.s);
        if (ci != classes_.end() && ci->second && !ci->second->isRole)
            if (Value* gm = ci->second->findMethod("gist"))
                if (gm->t == VT::Code && gm->code() && !gm->code()->ci().builtin)
                    return invokeMethodChain("gist", ci->second.get(), v, {}, nullptr).toStr();
    }
    if (v.t == VT::Object && v.obj() && v.obj()->cls) {
        // through the CHAIN, not straight at the method: a user `method gist`
        // that defers (`nextsame`/`callsame`) needs the candidate under it —
        // a parent's gist, or the built-in one — and invokeMethod alone
        // establishes neither.
        if (!skipUser && v.obj()->cls->delegates("gist")) return methodCall(v, "gist", ValueList{}).toStr();
        if (!skipUser && v.obj()->cls->findMethod("gist"))
            return invokeMethodChain("gist", v.obj()->cls.get(), v, {}, nullptr).toStr();
        // exceptions gist to their message (`say $!` prints "boom", not X::AdHoc<obj>)
        // NOTE: this is the X::-NAME test, not "is it an Exception". A user
        // subclass of Exception not named X::* gists as Class<obj> here while `~$e`
        // finds its message — three tests for one question. Unifying them was tried
        // and BACKED OUT: widening the predicate to the class graph costs 3
        // assertions in S32-exceptions/misc.t (throws-like matchers on compile-time
        // exceptions), and neither method-first, attribute-first nor
        // own-declared-method-first recovers them. The audit finding is real; the
        // fix needs to understand how the built-in X:: classes are synthesised
        // first, which is its own piece of work.
        // CX:: too — a control exception gists like any other (CX::Warn is the
        // one a CONTROL block reads).
        if (v.obj()->cls->name.rfind("X::", 0) == 0 ||
            v.obj()->cls->name.rfind("CX::", 0) == 0) {
            // X::Await::Died: where it was awaited, then the death itself
            auto ab = v.obj()->attrs.find("__awaitbt");
            if (ab != v.obj()->attrs.end() && ab->second.ext()) {
                auto rec = std::static_pointer_cast<BtRecord>(ab->second.ext());
                Value inner = v;
                auto od = makePayload<ObjectData>(*v.obj());
                od->attrs.erase("__awaitbt");
                inner.setObj(od);
                BtStyle plain; plain.excerpt = plain.typeLine = plain.colour = false;
                std::string g = gistOf(inner), ind;
                size_t st = 0;
                while (st <= g.size()) {
                    size_t nl = g.find('\n', st);
                    std::string ln = g.substr(st, nl == std::string::npos ? std::string::npos : nl - st);
                    if (!ln.empty()) ind += "    " + ln;
                    if (nl == std::string::npos) break;
                    ind += "\n"; st = nl + 1;
                }
                return "An operation first awaited:\n" + renderFrames(*rec, plain) +
                       "\nDied with the exception:\n" + ind;
            }
            // X::React::Died: the death as it happened, then the react it
            // ended, labelled as the uncaught-error printer labels a second
            // position. A whenever body that died on a worker has no frame of
            // that react in its own chain (see B["react"]).
            auto rb = v.obj()->attrs.find("__reactbt");
            if (rb != v.obj()->attrs.end()) {
                Value inner = v;
                auto od = makePayload<ObjectData>(*v.obj());
                od->attrs.erase("__reactbt");
                inner.setObj(od);
                std::string g = gistOf(inner);
                if (!rb->second.ext()) return g;
                auto rec = std::static_pointer_cast<BtRecord>(rb->second.ext());
                BtStyle plain; plain.excerpt = plain.typeLine = plain.colour = false;
                std::string fr = renderFrames(*rec, plain);
                if (fr.empty()) return g;
                if (!g.empty() && g.back() != '\n') g += '\n';
                return g + "\nIn the react block at:\n" + fr;
            }
            auto it = v.obj()->attrs.find("message");
            // a hand-built `X::AdHoc.new(payload => …)` has no message attribute:
            // its message IS the payload (see the .message accessor)
            if (v.obj()->cls->name == "X::AdHoc" && (it == v.obj()->attrs.end() || !rtIsDefined(it->second))) {
                auto pl = v.obj()->attrs.find("payload");
                if (pl != v.obj()->attrs.end() && rtIsDefined(pl->second)) return pl->second.toStr();
            }
            // `message` is a METHOD as often as an attribute — X::Protocol and
            // every other hand-rolled X:: class computes it from its other
            // fields. The base Exception hands down an undefined `message`
            // attribute, so the attribute branch below won and gisted to the
            // empty string: `say $e` printed a BLANK LINE where `~$e` printed
            // the message, because prefixStringify honours the method and this
            // did not. Ask the method whenever the attribute has nothing in it.
            // This does not widen the X::-name predicate above — it only
            // rescues classes already inside it.
            if (it == v.obj()->attrs.end() || !rtIsDefined(it->second)) {
                if (v.obj()->cls->findMethod("message")) {
                    std::string msg = invokeMethodChain("message", v.obj()->cls.get(), v, {}, nullptr).toStr();
                    if (!msg.empty()) {
                        if (v.obj()->attrs.count("__bt")) {
                            BtStyle plain; plain.excerpt = plain.typeLine = plain.colour = false;
                            std::string fr = renderBacktraceValue(backtraceOf(v), plain);
                            if (!fr.empty()) return msg + "\n" + fr;
                        }
                        return msg;
                    }
                }
            }
            if (it != v.obj()->attrs.end()) {
                // …plus the frames it was thrown from: `say $!` and `$!.gist`
                // print the chain in Rakudo, and consumers parse those lines.
                // PLAIN ones — no excerpt, no type line, no colour: a gist is a
                // string programs compare, not terminal output.
                std::string msg = it->second.toStr();
                if (v.obj()->attrs.count("__bt")) {
                    BtStyle plain; plain.excerpt = plain.typeLine = plain.colour = false;
                    std::string fr = renderBacktraceValue(backtraceOf(v), plain);
                    if (!fr.empty()) return msg + "\n" + fr;
                }
                return msg;
            }
        }
    }
    // a `but VALUE` mixin boxes the base and adds a method named after VALUE's type
    // (`42 but 'x'` → a Str method): its .gist is that mixed string, not the box's.
    // A boxed NON-Str gists through .Str — that is what `Int.gist` does, so
    // `say (41 but R)` is R's Str. A boxed STR does not: `Str.gist` is the
    // string itself, so `say ("v" but R)` is "v" and the role's Str is only
    // reached by asking for it. The two differ upstream and were one branch here.
    if (v.t == VT::Object && v.obj() && v.obj()->hasBoxed && v.obj()->cls &&
        v.obj()->boxed().t != VT::Str)
        if (Value* m = v.obj()->cls->findMethod("Str")) { ValueList none; return invokeMethod(*m, v, none).toStr(); }
    if (v.t == VT::Object && v.obj() && v.obj()->hasBoxed) return gistOf(v.obj()->boxed());
    // Rakudo's default gist for a hookless object IS its .raku — the same string,
    // byte for byte. Ours were two hand-written renderers that disagreed four ways:
    // .raku walked no parents (so it silently DROPPED every inherited attribute and
    // could not round-trip through EVAL), this one escaped only 5 characters (so a
    // Str attribute holding a newline printed a RAW newline inside what looked like
    // a string literal), they disagreed on container form, and they ordered the
    // attributes differently. One renderer now; the g_rakuRepr hook is already how
    // Value.cpp reaches it.
    if (v.t == VT::Object && v.obj() && v.obj()->cls && g_rakuRepr) return g_rakuRepr(v);
    return v.gist();
}
// A `Str but Role` mixin and a class `is Str` both box the underlying string;
// that box is what the Str:D candidates see. A NON-Str object (or one boxing a
// number) is not one and must keep going through `.Str`.
bool Interpreter::strishValue(const Value& v, std::string& out) {
    if (v.t != VT::Object || !v.obj() || !v.obj()->hasBoxed) return false;
    const Value& b = v.obj()->boxed();
    if (b.t != VT::Str) return false;
    out = b.s;
    return true;
}

// $*DISTRO / $*KERNEL / $*VM: tagged hashes that compare as their `.Str`
bool isPlatformHash(const Value& v) {
    return v.t == VT::Hash && v.hash() &&
           (v.hashKind == "Distro" || v.hashKind == "Kernel" || v.hashKind == "VM");
}
static bool strNeedsElementRead(const Value& e, int depth) {
    if (e.t == VT::Object || (e.t == VT::Hash && e.hashKind == "Proxy")) return true;
    if (depth < 8 && e.t == VT::Array && e.arr() && e.enumName().empty())
        for (auto& x : *e.arr()) if (strNeedsElementRead(x, depth + 1)) return true;
    return false;
}
bool strNeedsElementRead(const Value& e) { return strNeedsElementRead(e, 0); }

std::string Interpreter::strInStrContext(const Value& v) {
    std::string s;
    return strishValue(v, s) ? s : strOf(v);
}

std::string Interpreter::strOf(const Value& v) {
    failureDetonate(v);
    // a package's stash stringifies as the package's long name (`~Foo::Bar.WHO`)
    if (v.t == VT::Hash && v.hashKind == "Stash" && !v.s.empty()) return v.s.copyText();
    // A Code has no string form: Rakudo warns and yields "". Handing back
    // "sub { ... }" put a placeholder into real output — `~$block` and
    // `$block.join` both produced it — and never told anyone it was a mistake.
    // (.gist and .raku still show the routine; only .Str is empty.)
    if (v.t == VT::Code) {
        bool block = v.code() && v.code()->ci().isBlock;
        std::string msg = std::string(block ? "Block" : v.code() && v.code()->ci().isWhateverCode ? "WhateverCode" : "Sub") +
                          " object coerced to string (please use .gist or .raku to do that)";
        if (quietDepth_ == 0 && !runControlWarn(msg)) std::cerr << msg << "\n";
        // A NAMED routine still stringifies to its bare name (`~&infix:<+>` is
        // "infix:<+>"); only a block or an anonymous routine yields "".
        return block || !v.code() ? "" : v.code()->ci().name;
    }
    // Stringifying a container READS it, so a Proxy runs its FETCH. The subscript
    // path deliberately hands back the container (that is how a write reaches
    // STORE), which leaves value contexts like this one to do the read — without
    // it `say $q<baz>` printed the Proxy's own FETCH/STORE pair.
    if (v.t == VT::Hash && v.hashKind == "Proxy" && v.hash()) return strOf(deproxy(v));
    // A JUNCTION stringifies by AUTOTHREADING .Str over its eigenstates and
    // concatenating — `print 1 & 2` writes "12" (Rakudo). (`say` is different: it
    // uses .gist, which is the junction's own "all(1, 2)".)
    if (v.t == VT::Array && v.arr() &&
        (v.enumName() == "any" || v.enumName() == "all" || v.enumName() == "one" || v.enumName() == "none")) {
        std::string out;
        for (auto& e : *v.arr()) out += strOf(e);
        return out;
    }
    // a DateTime/Date carrying a :formatter stringifies through .Str (which runs it)
    if (v.t == VT::Hash && (v.hashKind == "DateTime" || v.hashKind == "Date") &&
        v.hash() && v.hash()->count("formatter"))
        return methodCall(v, "Str", {}).toStr();
    // $*DISTRO / $*KERNEL / $*VM are tagged HASHES whose `.Str` is a method, so
    // nothing that stringified them generically ever asked it: `$*DISTRO eq
    // 'macos'` and `$*DISTRO ~~ 'macos'` were both False while `.Str` said
    // "macos". Clipboard picks its backend with that exact test, so every macOS
    // run took the Linux branch and shelled out to xclip — 7 dists behind it.
    if (v.t == VT::Hash && v.hash() &&
        (v.hashKind == "Distro" || v.hashKind == "Kernel" || v.hashKind == "VM"))
        return methodCall(v, "Str", {}).toStr();
    // An enum's TYPE OBJECT is its pair list here, and undefined: "" with the
    // warning any type object gives (`"{Color}"`, `"a" ~ Color`, `put Color`)
    if (v.t == VT::Array && !v.enumType().empty() && isEnumTypeObject(v)) {
        warnUninitStr(v);
        return "";
    }
    // A LIST stringifies its elements space-separated, and each element through
    // ITS OWN .Str — a list of objects with a user `method Str` must not come out
    // as `T<obj> T<obj>` (XML::Element.contents is a list of XML::Text).
    if (v.t == VT::Array && v.arr() && v.enumName().empty()) {
        bool anyObj = false;
        // …and a Proxy ELEMENT is read the same way (URI::Query hands back a list
        // of Proxy containers so the list itself stays immutable) — also one in a
        // NESTED list: `@d.push: ($x, 6)` keeps $x's container in the inner list,
        // and `~@d` printed that Proxy's FETCH/STORE pair where "a 6" belongs
        // (iz4's write-scaffolds result, compared with `is`).
        for (auto& e : *v.arr())
            if (strNeedsElementRead(e) || uninitOperand(e)) { anyObj = true; break; }   // (an undefined element warns, naming the array)
        if (anyObj) {
            std::string out;
            for (size_t k = 0; k < v.arr()->size(); k++) { if (k) out += " "; out += strOf((*v.arr())[k]); }
            return out;
        }
    }
    // A TYPE OBJECT that declares .Str stringifies through it too — `~(class {
    // method Str { 'foo' } })` is "foo", not the empty string. (Only a user Str:
    // the built-in one warns and yields "", which is the existing behaviour.)
    if (v.t == VT::Type) {
        auto cit = classes_.find(v.s);
        if (cit != classes_.end() && cit->second)
            if (Value* m = cit->second->findMethod("Str")) { ValueList none; return invokeMethod(*m, v, none).toStr(); }
    }
    // Any other type object has no string form: Rakudo warns (S32-basics/warn.t
    // asserts the first sentence of this message) and yields "". It was silent.
    if (v.t == VT::Type || v.t == VT::Any) {
        warnUninitStr(v);   // naming its container, and where it happened
        return "";
    }
    // Nil has its own, shorter wording, and it fires wherever Nil reaches
    // string context: `~Nil`, an interpolation, `"x" ~ Nil`, and a Nil ELEMENT
    // of a list being joined (Nil-Any sheet NA-08, NA-41). `.gist` and `.raku`
    // still answer "Nil" silently — they never come through here.
    if (v.t == VT::Nil) {
        warnUninitStr(v);
        return "";
    }
    if (v.t == VT::Object && v.obj() && v.obj()->cls) {
        // through the CHAIN, as gistOf does: a user `method Str` that defers
        // (`nextsame` for the built-in stringification, as CSS::Writer's does
        // when it has no AST to write) needs the candidate under it, and
        // invokeMethod alone establishes no dispatcher — "nextsame is not in
        // the dynamic scope of a dispatcher" came out of `~$obj` while a plain
        // `$obj.Str` was fine.
        // (never .gist: an object with only a gist still stringifies as Type<id>)
        for (const char* nm : {"Str", "Stringy"}) // ~$o uses .Stringy, print uses .Str
            if (v.obj()->cls->delegates(nm)) return strOf(methodCall(v, nm, ValueList{}));   // (a `handles <Str>`)
            else if (v.obj()->cls->findMethod(nm))
                return invokeMethodChain(nm, v.obj()->cls.get(), v, {}, nullptr).toStr();
        // an Exception stringifies to its .message (Raku: Exception.Str is .message),
        // whether message is a method or a plain attribute.
        if (Value* m = v.obj()->cls->findMethod("message")) { ValueList none; return invokeMethod(*m, v, none).toStr(); }
        auto mit = v.obj()->attrs.find("message");
        if (mit != v.obj()->attrs.end() && rtIsDefined(mit->second)) return strOf(mit->second);
        // …and a built-in one made with `.new` computes it (X::OutOfRange's) or
        // has its payload (X::AdHoc's); one with none says so, as Exception.Str does
        if (v.obj()->cls->isException() || v.obj()->cls->name.rfind("X::", 0) == 0) {
            Value msg = methodCall(v, "message", ValueList{});
            return rtIsDefined(msg) ? strOf(msg) : "Something went wrong in " + Value::typeObj(v.obj()->cls->name).gist();
        }
        if (mit != v.obj()->attrs.end()) return strOf(mit->second);
        if (v.obj()->hasBoxed) return strOf(v.obj()->boxed());
        // A class that does the built-in SEQUENCE role stringifies as its
        // elements do (Sequence's `Str` is `self.cache.Str`): Red's ResultSeq
        // is one, and `is $rs.map(*.col), (10, 20, 30)` compares that string.
        bool sequence = v.obj()->cls->doesRole("Sequence");
        // (a lone `does Sequence` lands in the native-parent slot instead)
        for (ClassInfo* c = v.obj()->cls.get(); c && !sequence; c = c->parent.get())
            if (c->nativeParent == "Sequence") sequence = true;
        if (sequence) {
            ValueList items;
            if (objListItems(v, items)) {
                std::string out;
                for (size_t k = 0; k < items.size(); k++) { if (k) out += " "; out += strOf(items[k]); }
                return out;
            }
        }
    }
    return v.toStr();
}

// `temp $x` / `let $x` — snapshot the container now; temp restores when the
// scope leaves, let only when it leaves UNSUCCESSFULLY. Called BEFORE the
// generic argument pre-evaluation: `temp $a = 23` must snapshot $a first.
Value Interpreter::evalTempLet(Call* c) {
    // let = temp that only restores when the scope exits UNSUCCESSFULLY
    auto& restores = c->name == "let" ? tctx().cur->x().letRestores
                                      : tctx().cur->x().tempRestores;
    auto snap = [](Value v) { // detach container storage so later mutation misses the snapshot
        if (v.t == VT::Array && v.arr()) v.setArr(makePayload<ValueList>(*v.arr()));
        else if (v.t == VT::Hash && v.hash()) v.setHash(makePayload<ValueMap>(*v.hash()));
        return v;
    };
    // A VarExpr target restores THROUGH its owning Env by name — a raw
    // Value* into Env.vars (an unordered_map) dangles if the map rehashes
    // before the scope leaves (same reason the Index cases go by key).
    auto pushVarRestore = [&](Expr* tg) -> bool {
        if (tg->kind != NK::VarExpr) return false;
        std::string nm = static_cast<VarExpr*>(tg)->name;
        // a PACKAGE-qualified name (`$Test2::scalar`) lives where lvalue() finds
        // it, not under that spelling in the lexical chain: restore through it
        if (nm.find("::") != std::string::npos) {
            Value* lv = lvalue(tg);
            if (!lv) return false;
            // an `our` published under its long name is a VIEW (a Proxy onto
            // the package's own slot): snapshot what it shows, restore through it
            if (lv->t == VT::Hash && lv->hashKind == "Proxy" && lv->hash()) {
                Value proxy = *lv;
                Value snapshot = snap(deproxy(proxy));
                restores.push_back([this, proxy, snapshot]() {
                    try { proxyStore(proxy, snapshot); } catch (...) {}
                });
                return true;
            }
            Value snapshot = snap(*lv);
            Expr* tgt2 = tg;
            restores.push_back([this, tgt2, snapshot]() {
                try { if (Value* p = lvalue(tgt2)) *p = snapshot; } catch (...) {}
            });
            return true;
        }
        std::shared_ptr<Env> se = tctx().cur;
        while (se && !se->local(nm)) se = se->parent;
        if (!se) return false;
        // (a name bound to an element, `my $e := @a[0]` or an `is rw` parameter,
        // holds a Proxy over it: what comes back is the element's value)
        if (const Value held = *se->local(nm); isContainerElem(held) && !held.isCell()) {
            Value snapshot = snap(deproxy(held));
            restores.push_back([this, held, snapshot]() { try { proxyStore(held, snapshot); } catch (...) {} });
            return true;
        }
        Value snapshot = snap(*se->local(nm));
        restores.push_back([se, nm, snapshot]() {
            // by name, not by pointer: a map slot moves on rehash. local()
            // re-finds either home (the pad slot stays live — the captured
            // shared_ptr keeps the frame, and its mask, alive).
            if (Value* p = se->local(nm)) *p = snapshot;
            else se->vars[nm] = snapshot;
        });
        return true;
    };
    // `temp $a = 23`: the arg is an ASSIGN — snapshot the target BEFORE
    // the assignment stores the new value (else we "restore" the new one)
    if (c->args[0]->kind == NK::Assign) {
        auto* as = static_cast<Assign*>(c->args[0].get());
        if (!pushVarRestore(as->target.get())) {
            // (an array's element is re-found at the restore: a push in the
            // scope moves the storage, as the `temp @a[$i]` arm below knows)
            tctx().lastLvalueElemArr = nullptr;
            if (Value* lv = lvalue(as->target.get())) {
                ElemHome home; home.take(tctx(), lv);
                Value snapshot = snap(*lv);
                restores.push_back([lv, home, snapshot]() { *home.now(lv) = snapshot; });
            }
        }
        return eval(c->args[0].get());
    }
    // `temp @a[$i]` / `temp %h<k>`: restore THROUGH the container by key, not
    // through a raw element pointer — the element storage can reallocate (a
    // later push) before the scope leaves, dangling a captured Value*.
    Expr* tgt = c->args[0].get();
    if (tgt->kind == NK::Index) {
        auto* ix = static_cast<Index*>(tgt);
        Value base = eval(ix->base.get());
        Value key = eval(ix->index.get());
        if (base.t == VT::Array && base.arr() && !ix->isHash) {
            auto arr = base.arrS(); long long i = key.toInt(); // shared: the restore runs at scope exit, `base` is long gone
            if (i < 0) negIndexThrow(i);
            if (i < (long long)arr->size()) {
                Value snapshot = snap((*arr)[i]);
                restores.push_back([arr, i, snapshot]() {
                    if (i < (long long)arr->size()) (*arr)[i] = snapshot;
                });
                return (*arr)[i];
            }
        }
        else if (base.t == VT::Hash && base.hash()) {
            auto h = base.hashS(); std::string k = key.toStr(); // shared: the restore runs at scope exit, `base` is long gone
            auto it = h->find(k);
            bool existed = it != h->end();
            Value snapshot = existed ? snap(it->second) : Value::any();
            restores.push_back([h, k, snapshot, existed]() {
                if (existed) (*h)[k] = snapshot; else h->erase(k);
            });
            return existed ? it->second : Value::any();
        }
    }
    if (pushVarRestore(tgt)) { // plain `temp $x` / `temp @a`: restore by env+name
        if (Value* lv = lvalue(tgt)) return *lv;
        return Value::any();
    }
    // `temp &f.wrap({…})`: a call answering a plain VALUE has no container to
    // restore — the call just happens (Rakudo's temp of a non-container)
    if (tgt->kind == NK::MethodCall) {
        Value* lv = nullptr;
        try { lv = lvalue(tgt); }
        catch (RakuError& e) {
            if (e.message.find("not assignable") == std::string::npos) throw;
            return eval(tgt);
        }
        if (!lv) return Value::any();
        Value snapshot = snap(*lv);
        restores.push_back([lv, snapshot]() { *lv = snapshot; });
        return *lv;
    }
    if (Value* lv = lvalue(tgt)) { // non-var lvalue (attribute etc.)
        Value snapshot = snap(*lv);
        restores.push_back([lv, snapshot]() { *lv = snapshot; });
        return *lv;
    }
    return Value::any();
}

std::string Interpreter::subsetTypeOfVar(const std::string& nm) {
    for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
        auto di = en->xr().varDefault.find(nm);
        if (di != en->xr().varDefault.end()) {
            if (di->second.t == VT::Type && subsets_.count(std::string(di->second.s.c_str())))
                return di->second.s.c_str();
            return "";
        }
        if (en->local(nm)) break;
    }
    return "";
}

// A scalar typed with a type the PROGRAM declared (a class, a role, a role's
// parameterization) refuses an instance or type object of another user type:
// `class A {}; class B {}; my A $x = B.new` dies in Rakudo, and stored here.
// Only user objects are judged — a built-in value the engine represents its own
// way keeps the old leniency — and a pun (`my R[Int] $x`) is asked by the name
// it was written as, so a class doing R[Str] is refused.
bool Interpreter::userTypeRefuses(const Value& rhs, const std::string& want) {
    if (want.empty() || want == "Any" || want == "Mu") return false;
    // an ENUM type holds only its own values: `my Color $c = "for the fail"` dies
    if (enumPairs_.count(want) && rtIsDefined(rhs))
        return rhs.enumType().empty() || rhs.enumType().str() != want;
    if (rhs.t != VT::Object && rhs.t != VT::Type) {
        // a BUILT-IN value (42, [1], %h, `Any.new`) is no instance of a user
        // class — unless a mixin made it one (`42 but R` does R)
        if (rhs.t == VT::Nil || rhs.t == VT::Any || !rtIsDefined(rhs)) return false;
        if (rhs.t == VT::Hash && (rhs.hashKind == "Failure" || rhs.hashKind == "Proxy")) return false;
        if (isJunction(rhs) || subsets_.count(want)) return false;
        auto ci = classes_.find(want);
        if (ci == classes_.end() || !ci->second || !ci->second->nativeParent.empty()) return false;
        for (ClassInfo* c = ci->second.get(); c; c = c->parent.get())
            if (!c->nativeParent.empty()) return false;   // `class Foo is Int` — built-in backed
        return !typeMatchesArg(rhs, want);
    }
    if (subsets_.count(want)) return false;
    auto wi = classes_.find(want);
    // `my R[Int] $x` may carry the parameterization as WRITTEN: its base role
    // is what the program declared
    if (wi == classes_.end() && want.back() == ']') {
        size_t br = want.find('[');
        if (br != std::string::npos && br > 0) {
            auto bi = classes_.find(want.substr(0, br));
            if (bi != classes_.end() && bi->second && bi->second->isRole) wi = bi;
        }
    }
    if (wi == classes_.end() || !wi->second) return false;
    if (rhs.t == VT::Object) {
        if (!rhs.obj() || !rhs.obj()->cls || !classes_.count(rhs.obj()->cls->name)) return false;
    }
    else {
        if (rhs.s.empty() || rhs.s == want) return false;
        auto ri = classes_.find(rhs.s);
        if (ri == classes_.end() || !ri->second) return false;
    }
    const std::string& asked = wi->second->dispName.empty() || want.back() == ']' ? want : wi->second->dispName;
    if (rhs.t == VT::Type) {
        for (ClassInfo* c = classes_[rhs.s].get(); c; c = c->parent.get()) {
            if (c->name == want || c->doneRoles.count(asked)) return false;
            for (auto& ep : c->extraParents) if (ep && ep->name == want) return false;
        }
        return true;
    }
    return !typeMatchesArg(rhs, asked);
}

// …and a type NAME means what it means in the scope that wrote it. classes_ is
// keyed by short name, so an unrelated `class Bar` anywhere in the program
// answers for `Bar`, while a lexical import (`sub EXPORT { 'Bar' => Foo }`) or
// a `my constant Bar = Foo` has made the name another type there. A check whose
// global reading REFUSED a value asks this before it reports, so a check that
// passes never pays for the walk: true when `ty` is, in `scope`, an alias of a
// type `v` conforms to. checkAttrStore asks the same of a class's declaring
// scope (S11-modules/export.t).
// Multi dispatch refuses candidates on its HOT path, so it asks only once
// g_lexTypeAlias is set: a scope has bound a type under another name (an
// import's `'Bar' => Foo`, a `constant Bar = Foo`). A program without one never
// walks a scope for it.
std::atomic<bool> g_lexTypeAlias{false};
bool Interpreter::lexicalAliasAccepts(Env* scope, const std::string& ty, const Value& v) {
    if (!scope || ty.empty()) return false;
    Value* tv = scope->find(ty);
    if (!tv || tv->t != VT::Type || tv->s.empty() || tv->s.str() == ty) return false;
    // a parameterized type keeps its parameter: `constant AI = Array[Int]`
    // takes an Array[Int] and no untyped Array (issue #220)
    return tv->ofType().empty() ? typeOrSubsetMatches(v, tv->s.copyText()) : boolify(smartmatchValue("~~", v, *tv));
}

// A step or compound assignment on a SUBSET-typed scalar asks the subset
// about the new value, as `=` does: `my Even $x = 2; $x++` dies and keeps 2.
// Only programs that declare a subset pay for the lookup.
void Interpreter::subsetMutationCheck(const Expr* target, const Value& nv) {
    if (subsets_.empty() || !target || target->kind != NK::VarExpr) return;
    const std::string& nm = static_cast<const VarExpr*>(target)->name;
    if (nm.empty() || nm[0] != '$') return;
    std::string st = subsetTypeOfVar(nm);
    if (st.empty() || !isDefined(nv) || typeOrSubsetMatches(nv, st)) return;
    throwTypedV("X::TypeCheck::Assignment",
        {{"got", nv}, {"expected", Value::typeObj(st)}, {"symbol", Value::str(nm)}},
        "Type check failed in assignment to " + nm + "; expected " + st +
        " but got " + nv.typeName() + " (" + typeCheckRepr(nv) + ")");
}

// The typed-assign contract, shared by plain `=` (its own inline copy in
// evalAssignInner predates this) and atomic-assign: a declared core nominal
// type rejects a mismatched value; a declared atomicint coerces numerics to
// Int (Rakudo: $x \u269b= 4.5 stores 4) and rejects the rest.
// A value assigned into a coercion-typed variable: `my Rat(Str) $v = 1`
// refuses what its SOURCE type does not accept, and a nested source
// (`Str(Int(Cool))`) coerces inside out — 42.13 is Int 42 and then "42".
Value Interpreter::coerceVarValue(const Value& rhs, const std::string& target,
                                  const std::string& from, const std::string& nm) {
    if (typeOrSubsetMatches(rhs, target) && isDefined(rhs)) return rhs;
    Value v = rhs;
    if (!from.empty()) {
        size_t lp = from.find('(');
        if (lp != std::string::npos && lp > 0 && from.back() == ')') {
            std::string innerT = from.substr(0, lp), innerF = from.substr(lp + 1, from.size() - lp - 2);
            v = coerceVarValue(v, innerT, innerF, nm);
        }
        else if (from != "Any" && from != "Mu" && !typeOrSubsetMatches(v, from))
            throwTypedV("X::TypeCheck::Assignment",
                {{"got", v}, {"expected", Value::typeObj(target + "(" + from + ")")}, {"symbol", Value::str(nm)}},
                "Type check failed in assignment to " + nm + "; expected " + target + "(" + from +
                ") but got " + v.typeName() + (isDefined(v) ? " (" + typeCheckRepr(v) + ")" : ""));
    }
    if (typeOrSubsetMatches(v, target) && isDefined(v)) return v;
    return coerceToType(v, target);
}

// The stripe pool for cas and the atomic-* family: real mutual exclusion in
// parallel (no-GIL) mode, negligible uncontended cost under the GIL. Hashed by
// the container's ADDRESS so ops on the same atomicint always share a lock.
//
// 256 stripes, each on a 128-byte line of its own (Apple Silicon's line; two
// lines on x86), picked by a multiplicative hash of the address. The pool was
// 64 bare mutexes indexed by address bits 4-9: two 64-byte mutexes shared each
// line, and frames malloc placed a multiple of 1 KiB apart landed on the same
// stripe, so two workers with no data in common took turns on one lock.
namespace {
constexpr unsigned kStripeBits = 8;
struct alignas(128) Stripe { std::recursive_mutex m; };
// function-local, as before: constructed on first use, whatever order the
// translation units' static initialisers run in
inline Stripe* stripes() {
    static Stripe s[1u << kStripeBits];
    return s;
}
inline unsigned stripeIndex(const void* p) {
    // Fibonacci hashing: the multiply carries every address bit into the top byte
    return (unsigned)(((uint64_t)reinterpret_cast<uintptr_t>(p) * 0x9E3779B97F4A7C15ull) >> (64 - kStripeBits));
}
// RAKUPP_STRIPE_STATS=1: how often a ParStripe found its stripe already held,
// per stripe, printed at exit. Counts only acquisitions made while workers are
// live (ParStripe takes no lock otherwise).
struct StripeStats {
    std::atomic<uint64_t> taken[1u << kStripeBits];
    std::atomic<uint64_t> waited[1u << kStripeBits];
};
StripeStats* stripeStats() {
    static StripeStats* s = [] () -> StripeStats* {
        const char* e = std::getenv("RAKUPP_STRIPE_STATS");
        if (!e || !*e || *e == '0') return nullptr;
        auto* st = new StripeStats();   // never freed: the atexit hook reads it
        for (auto& a : st->taken) a.store(0, std::memory_order_relaxed);
        for (auto& a : st->waited) a.store(0, std::memory_order_relaxed);
        std::atexit([] {
            StripeStats* st = stripeStats();
            uint64_t t = 0, w = 0, busiest = 0; unsigned bi = 0;
            for (unsigned i = 0; i < (1u << kStripeBits); i++) {
                uint64_t ti = st->taken[i].load(), wi = st->waited[i].load();
                t += ti; w += wi;
                if (wi > busiest) { busiest = wi; bi = i; }
            }
            std::fprintf(stderr, "stripes: %llu acquisitions, %llu waited (%.2f%%); busiest stripe %u waited %llu times\n",
                         (unsigned long long)t, (unsigned long long)w, t ? 100.0 * (double)w / (double)t : 0.0, bi,
                         (unsigned long long)busiest);
        });
        return st;
    }();
    return s;
}
} // namespace

std::recursive_mutex& Interpreter::atomicStripe(const void* p) {
    return stripes()[stripeIndex(p)].m;
}

// SlotStripe's slow half: no lock for a private slot (PARALLEL-SCALING-PLAN P3)
[[gnu::noinline]] std::unique_lock<std::recursive_mutex> Interpreter::lockSlotStripe(const void* p) const {
    for (const Env* e = tctx().cur.get(); e; e = e->parent.get()) {
        if (!e->layout || e->pad.empty()) continue;
        const Value* b = &e->pad[0];
        const size_t n = e->pad.size();
        if (p >= (const void*)b && p < (const void*)(b + n)) {
            if (slotPrivate(e, (int)((const Value*)p - b))) return {};
            return lockStripe(p);
        }
        // =all, the contract tests' mode: a cell's inside counts as its slot
        if (privateSlots_ == 2)
            for (size_t i = 0; i < n; i++)
                if (b[i].isCell() && (const void*)b[i].deref() == p) return {};
    }
    return lockStripe(p);
}

std::unique_lock<std::recursive_mutex> Interpreter::lockStripe(const void* p) {
    unsigned i = stripeIndex(p);
    std::recursive_mutex& m = stripes()[i].m;
    if (StripeStats* st = stripeStats()) {
        st->taken[i].fetch_add(1, std::memory_order_relaxed);
        if (!m.try_lock()) { st->waited[i].fetch_add(1, std::memory_order_relaxed); m.lock(); }
        return std::unique_lock<std::recursive_mutex>(m, std::adopt_lock);
    }
    return std::unique_lock<std::recursive_mutex>(m);
}

// Two stripes are needed: the hash's, so the entry is not deleted, and the
// entry's own, so the value is not stored to while it is copied. The second is
// only tried. When another thread has it, both are let go and taken again.
bool Interpreter::hashEntryRead(const ValueHash& h, const std::string& key, Value& out) const {
    for (;;) {
        ParStripe hs(*this, &h);
        auto it = h.find(key);
        if (it == h.end()) return false;
        if (!hs.l.owns_lock()) { out = it->second; return true; }   // (no other thread is running)
        if (std::unique_lock<std::recursive_mutex> es(atomicStripe(&it->second), std::try_to_lock); es.owns_lock()) {
            out = it->second;
            return true;
        }
        hs.l.unlock();
        std::this_thread::yield();
    }
}

// What `op=` starts an undefined target from, the operator's answer to no
// operands: `my $x; $x *= 2` is 1 * 2. False where the operator has its own
// way with an undefined left side (`max`, `+|`); one that has no such answer
// refuses. The interpreter's `op=` and a compiled one's ask here.
bool opNeutral(const std::string& op, Value& out) {
    if (op == "*" || op == "**" || op == "%%") out = Value::integer(1);
    else if (op == "~") out = Value::str("");
    else if (op == "+" || op == "-") out = Value::integer(0);
    else if (op == "+&") out = Value::integer(-1);
    else if (op == "%" || op == "x" || op == "/" || op == "gcd" || op == "+<" || op == "+>")
        throw RakuError{Value::typeObj("X::NoZeroArgMeaning"), "No zero-argument meaning for: infix:" +
                        (op[0] == '+' ? "\xC2\xAB" + op + "\xC2\xBB" : "<" + op + ">")};
    else if (op == "div" || op == "mod")
        throw RakuError{Value::typeObj("X::AdHoc"), "Too few positionals passed; expected 2 arguments but got 0"};
    else if (isSetOpStr(op) && !isSetPredicateStr(op)) out = setEmpty(setOpMinTier(op));
    else return false;
    return true;
}
void rtOpStart(const char* op, Value& dst) { Value n; if (opNeutral(op, n)) dst = std::move(n); }
// `$x OP= y` by the operator, the last arm of both OP= paths: the big multiply
// in place when it applies (it refuses while workers are live), else
// applyArith over slotView, stored back with slotStore. The op's type picks
// applyArith's overload as the caller's did: a literal also tags a temporal.
void Interpreter::opAssignArith(Value* lv, const char* op, const Value& r) {
    if (applyArithIntoTry(op, raceW(lv), r)) return;
    Value c0;
    slotStore(lv, applyArith(op, slotView(lv, c0), r));
}
void Interpreter::opAssignArith(Value* lv, const std::string& op, const Value& r) {
    if (op.size() == 1 && applyArithIntoTry(op.c_str(), raceW(lv), r)) return;
    Value c0;
    slotStore(lv, applyArith(op, slotView(lv, c0), r));
}

// `$s ~= x` in evalAssignInner's general path. Under the slot's stripe, with
// the types checked under it too: another thread may be appending to the same
// buffer, or storing something else, at the same time. False, the slot
// untouched, when the append is not one of these.
bool Interpreter::catAssignInPlace(Value* lv, const Value& rhs) {
    if (rhs.t != VT::Str && rhs.t != VT::Int) return false;
    bool asciiRhs = true;
    if (rhs.t == VT::Str)
        for (unsigned char c : rhs.s) if (c >= 0x80) { asciiRhs = false; break; }
    SlotStripe ws(*this, lv, RaceAcc::Write);
    if (lv->t != VT::Str) return false;
    // `$s ~= $n` with a plain Int: its decimal text is ASCII, so it appends in
    // place like an ASCII Str below. Through applyBinOp every append copied the
    // whole string — `$s ~= $_ % 10` over 300k iterations took 8.5 s.
    if (rhs.t == VT::Int) {
        if (!lv->hashKind.empty() || rhs.x_ || rhs.pk_ != PK::None || !rhs.hashKind.empty() ||
            !rhs.enumName().empty() || !rhs.enumType().empty() || rhs.natBits()) return false;
        lv->s.appendAscii(std::to_string(rhs.i));
        return true;
    }
    // `$s ~= …` appends into the existing buffer instead of rebuilding the whole
    // string each step. Appending PURE-ASCII text can never change the NFC form of
    // the existing buffer (ASCII is a base, never a combining mark, and is already
    // NFC), so append in place — O(1) amortised, keeping string-building O(n). Only
    // a non-ASCII right-hand side needs a re-normalisation across the join.
    auto bloby = [](const Value& v) {
        return !v.itemized &&
               (v.hashKind == "Blob" || v.hashKind == "Buf" || v.hashKind == "utf8");
    };
    // `$blob ~= $blob` of one type appends BYTES and keeps it, like the binary form;
    // any other buffer pair is the binary form's (a plain Buf). Normalizing here
    // would corrupt them, and a high byte looks non-ASCII.
    if (bloby(*lv) || bloby(rhs)) {
        if (!bloby(*lv) || !bloby(rhs) || lv->typeName() != rhs.typeName()) return false;
        lv->s += rhs.s;
        identify(*lv); // `$b ~= …` is `$b = $b ~ …` — a NEW buffer in the variable
        return true;
    }
    if (asciiRhs) lv->s.appendAscii(rhs.s.str());
    else if (lv->hashKind.empty() && rhs.hashKind.empty()) nfcAppendCow(lv->s, rhs.s);
    else lv->s = nfcNormalize(lv->s + rhs.s);   // (a Buf on one side: its bytes are not text)
    return true;
}

// A private call needs a `self` in scope — OR a routine declared inside the
// class itself: `my multi rulify(Path::Finder:D $rule) { $rule!rules }` sits in
// the class body, has no invocant of its own, and is exactly how Path::Finder
// reaches another instance's rules. Rakudo allows a private call anywhere
// lexically inside the declaring class; the running routine's own package is
// the part of that we can see at runtime.
// A child that declares an attribute its parent also declares does not share
// the parent's storage: each class's own code sees its own `$!name`, and a
// block, wherever it is called, the one of the class it is written in. The
// most-derived declaration keeps the bare slot; an ancestor's is qualified by
// its class (attrStoreKey). Classes without such shadowing pay one cached flag
// test: `self` is bound with its class's name only where the test says so.
void Interpreter::noteSelfOwner(Env& env, const Value& self, const std::string& owner) {
    if (self.t != VT::Object || !self.obj() || !self.obj()->cls) return;
    if (RAKUPP_UNLIKELY(attrsShadowed(self.obj()->cls.get()) == 2)) env.x().selfOwner = owner;
}
const std::string& Interpreter::attrOwnerHere() {
    static const std::string none;
    for (Env* e = tctx().cur.get(); e; e = e->parent.get())
        if (e->selfSlot) {
            if (e->ex && !e->ex->selfOwner.empty()) return e->ex->selfOwner;
            break;
        }
    const Value* r = tctx().curRoutineVal;   // (a scope that bound `self` without saying whose)
    return r && r->t == VT::Code && r->code() ? r->code()->ci().pkg : none;
}
const std::string& Interpreter::attrSlotKey(const ObjectData* od, char sigil, const std::string& bare,
                                            const std::string& owner, std::string& buf) {
    if (od && od->cls && attrsShadowed(od->cls.get()) == 2 && ownAttrIn(od->cls.get(), owner, sigil, bare, buf)) return buf;
    if (sigil != '$' && od) {   // a twin's own key, when the object has one
        buf = sigil + bare;
        if (od->attrs.find(buf) != od->attrs.end()) return buf;
    }
    return bare;
}
const std::string& Interpreter::attrSlotHere(const ObjectData* od, char sigil, const std::string& bare, std::string& buf) {
    static const std::string none;
    return attrSlotKey(od, sigil, bare, od && od->cls && attrsShadowed(od->cls.get()) == 2 ? attrOwnerHere() : none, buf);
}
const std::string& Interpreter::attrSlotFor(const ObjectData* od, const VarExpr* ve, std::string& buf) {
    static const std::string none;   // (`$.x` is what the accessor answers: the most derived)
    return ve->name[1] == '!' ? attrSlotHere(od, ve->name[0], ve->attrBare, buf) : attrSlotKey(od, ve->name[0], ve->attrBare, none, buf);
}
const ClassAttr* Interpreter::attrDeclOf(const ClassInfo* ci, char sigil, const std::string& bare, const std::string& owner) {
    std::string buf;
    if (attrsShadowed(ci) == 2)
        if (const ClassAttr* at = ownAttrIn(ci, owner, sigil, bare, buf)) return at;
    return ci->findAttr(bare);
}
const ClassAttr* Interpreter::attrDeclHere(const ClassInfo* ci, char sigil, const std::string& bare) {
    return attrsShadowed(ci) == 2 ? attrDeclOf(ci, sigil, bare, attrOwnerHere()) : ci->findAttr(bare);
}

// Which attribute slots an object's construction WRITES: what Rakudo's `is
// required` check asks (nqp::attrinited), rather than whether a slot holds a
// defined value. `submethod BUILD(:$!t)` initializes $!t with no `t` passed,
// and so do `$!t = $t` and `$!t = Nil`; a BUILD that only reads $!t, or skips
// the assignment, does not.
//
// A construction opens a watch on the object only where a BUILD and an `is
// required` attribute meet, or where a default runs after a hook that may have
// written its attribute (`always`: AttrBuild::turns). The write sites — the attribute lvalue,
// attrAssignLane and attrParamRef — pay one relaxed load of the open-watch
// count; only while a watch is open do they ask whether THIS thread watches
// that object. Slots are noted by address: an object's attribute table never
// moves an entry (ValueHash's reference-stability contract).
std::atomic<int> g_attrInitWatchers{0};
static thread_local std::vector<const ObjectData*> t_attrInitWatched;
static thread_local std::vector<std::pair<const ObjectData*, const Value*>> t_attrInits;

void noteAttrInit(const ObjectData* od, const Value* slot) {
    if (std::find(t_attrInitWatched.begin(), t_attrInitWatched.end(), od) == t_attrInitWatched.end()) return;
    // (a BUILD looping over one slot notes it once: the repeat finds the last entry first)
    for (auto it = t_attrInits.rbegin(); it != t_attrInits.rend(); ++it)
        if (it->first == od && it->second == slot) return;
    t_attrInits.emplace_back(od, slot);
}

bool attrInitNoted(const ObjectData* od, const Value* slot) {
    return std::find(t_attrInits.begin(), t_attrInits.end(), std::make_pair(od, slot)) != t_attrInits.end();
}

// an `is required` attribute in `c`, its parents or the roles it composed?
static bool anyRequiredAttr(const ClassInfo* c, int depth = 0) {
    if (!c || depth > 64) return false;
    for (auto& at : c->attrs) if (at.required) return true;
    if (anyRequiredAttr(c->parent.get(), depth + 1)) return true;
    for (auto& p : c->extraParents) if (anyRequiredAttr(p.get(), depth + 1)) return true;
    return false;
}

// Open the watch over `od` when its class needs one (and say so); every open
// watch is closed by attrInitWatchClose, which drops the object's notes.
bool attrInitWatchOpen(const ObjectData* od, ClassInfo* ci, bool always) {
    if (!always && (!ci->findMethod("BUILD") || !anyRequiredAttr(ci))) return false;
    t_attrInitWatched.push_back(od);
    g_attrInitWatchers.fetch_add(1, std::memory_order_relaxed);
    return true;
}

void attrInitWatchClose(const ObjectData* od) {
    t_attrInits.erase(std::remove_if(t_attrInits.begin(), t_attrInits.end(),
                                     [&](const auto& e) { return e.first == od; }),
                      t_attrInits.end());
    auto w = std::find(t_attrInitWatched.begin(), t_attrInitWatched.end(), od);
    if (w != t_attrInitWatched.end()) t_attrInitWatched.erase(w);
    g_attrInitWatchers.fetch_sub(1, std::memory_order_relaxed);
}

// The slot an attributive parameter `pname` of a method of `owner` writes —
// `submethod BUILD(:$!x)`, `method m($!x)`, `*@!items`: the one `$!x` reads in
// its body (attrSlotKey). Writing the bare name put a parent BUILD's `:$!x`
// into the SUBCLASS's attribute of that name.
Value& Interpreter::attrParamRef(ObjectData* od, const std::string& pname, const std::string& owner) {
    std::string buf;
    Value* slot = &od->attrs[attrSlotKey(od, pname[0], pname.substr(2), owner, buf)];
    // (a BUILD's attributive parameter initializes the slot for the
    // `is required` check under way — see noteAttrInit)
    if (g_attrInitWatchers.load(std::memory_order_relaxed)) noteAttrInit(od, slot);
    return *slot;
}

// `my Int:D $x` takes only a defined value, `my Int:U $x` only a type object:
// checked before the store, so a refused one leaves the old value. A Nil
// resets to the default, refused only when a `:D` one has no defined default.
void Interpreter::varSmileyCheck(const std::string& nm, const Value& rhs) {
    if (!elemSmileyDeclared_.load(std::memory_order_relaxed) || nm.empty() || nm[0] != '$') return;
    for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
        auto si = en->xr().varSmiley.find(nm);
        if (si != en->xr().varSmiley.end()) {
            auto di = en->xr().varDefault.find(nm);
            const bool def = rhs.t == VT::Nil ? di != en->xr().varDefault.end() && isDefined(di->second) : isDefined(rhs);
            if ((si->second == 'D' && !def) || (si->second == 'U' && def && rhs.t != VT::Nil))
                smileyRefused(nm, rhs, di != en->xr().varDefault.end() && di->second.t == VT::Type
                                       ? std::string(di->second.s.c_str()) : std::string("Any"), si->second);
            return;
        }
        if (en->local(nm)) return;
    }
}
// (Rakudo's words: a Nil is the type it resets to, and an undefined value under a
// `:D` asks "perhaps Nil was assigned to a :D which had no default?")
void Interpreter::smileyRefused(const std::string& nm, const Value& rhs, std::string want, char sm) {
    const Value got = rhs.t == VT::Nil ? Value::typeObj(want) : rhs;
    want += sm == 'D' ? ":D" : ":U";
    throwTypedV("X::TypeCheck::Assignment",
        {{"got", got}, {"expected", Value::typeObj(want)}, {"symbol", Value::str(nm)}},
        "Type check failed in assignment to " + nm + "; expected " + plainTypeName(want) + " but got " + plainTypeName(smileyGot(got, sm)));
}
std::string smileyGot(const Value& got, char sm) {
    if (isDefined(got)) return got.typeName() + " (" + typeCheckRepr(got) + ")";
    return got.typeName() + " (" + got.typeName() + ")" + (sm == 'D' ? " (perhaps Nil was assigned to a :D which had no default?)" : "");
}
// --exe: a store into a compiled `my T:D $x` / `my T:U $x` (Codegen::scalarStore),
// as varSmileyCheck has the interpreter's: no `is default` compiles, so a Nil is
// refused by a `:D` and resets a `:U` to its type
void Interpreter::rtSmileyStore(const Value& rhs, char sm, const char* want, const char* nm) {
    const bool def = rhs.t != VT::Nil && isDefined(rhs);
    if ((sm == 'D' && !def) || (sm == 'U' && def)) smileyRefused(nm, rhs, want, sm);
}

// `my $x where Int|Num` — every assignment asks the constraint, a smartmatch
// (a Code is called) evaluated in the declaring scope with $_ as the value
void Interpreter::varWhereCheckIn(const std::shared_ptr<Env>& owner, const Expr* where, const std::string& nm, const Value& rhs) {
    auto wenv = makeSlabShared<Env>();
    wenv->parent = owner;
    wenv->define("$_", rhs);
    auto saved = tctx().cur; tctx().cur = wenv;
    bool ok;
    try {
        Value cv = eval(const_cast<Expr*>(where));
        if (cv.t == VT::Code && cv.code()) ok = boolify(callCallable(cv, ValueList{rhs}));
        else ok = boolify(smartmatchValue("~~", rhs, cv));
    } catch (...) { tctx().cur = saved; throw; }
    tctx().cur = saved;
    if (!ok) rtWhereRefused(rhs, nm.c_str());
}
void Interpreter::varWhereCheck(const std::string& nm, const Value& rhs) {
    if (nm.empty() || nm[0] != '$') return;
    // Walked by raw pointer: this runs for every scalar assignment, and a
    // shared_ptr per level was two atomic refcount steps per frame. The owning
    // pointer is needed only when a constraint is found, to parent its scope.
    for (Env* en = tctx().cur.get(); en; en = en->parent.get()) {
        {
            auto wi = en->xr().varWhere.find(nm);
            if (wi != en->xr().varWhere.end()) {
                if (rhs.t == VT::Nil) return;   // Nil resets to the default
                // …and a TYPED one is a subset of its type: what the type refuses is
                // refused as that subset, `expected <anon>`, the clause never run on it
                if (auto di = en->xr().varDefault.find(nm); di != en->xr().varDefault.end() && !en->xr().varDefaultUntyped.count(nm)) {
                    auto dti = en->xr().varDefaultType.find(nm);   // (the declared type, where `is default` holds the reset value)
                    const Value& dty = dti != en->xr().varDefaultType.end() ? dti->second : di->second;
                    if (dty.t == VT::Type && dty.s != "Any" && dty.s != "Mu" && rtIsDefined(rhs) && !typeOrSubsetMatches(rhs, dty.s.copyText()))
                        rtWhereRefused(rhs, nm.c_str());
                }
                std::shared_ptr<Env> owner = tctx().cur;
                while (owner.get() != en) owner = owner->parent;
                varWhereCheckIn(owner, wi->second, nm, rhs);
                return;
            }
        }
        if (en->local(nm)) return;
    }
}

// …and its refusal, which a compiled store's inline check throws too
void Interpreter::rtWhereRefused(const Value& rhs, const char* nm) {
    throwTypedV("X::TypeCheck::Assignment",
        {{"got", rhs}, {"expected", Value::typeObj("<anon>")}, {"symbol", Value::str(nm)}},
        std::string("Type check failed in assignment to ") + nm + "; expected <anon> but got " +
        rhs.typeName() + (isDefined(rhs) ? " (" + typeCheckRepr(rhs) + ")" : ""));
}

// `$o!Pkg::meth` from outside Pkg: only a package Pkg `trusts` may call it.
// (Roles are not judged: their methods run as the class that composes them.)
void Interpreter::checkPrivatePermission(const std::string& qualified) {
    size_t q = qualified.rfind("::");
    if (q == std::string::npos) return;
    std::string pkg = qualified.substr(0, q);
    auto ti = classes_.find(pkg);
    if (ti == classes_.end() && !tctx().pkgPrefix.empty()) ti = classes_.find(tctx().pkgPrefix + pkg);
    if (ti == classes_.end() || !ti->second || ti->second->isRole) return;
    ClassInfo* target = ti->second.get();
    std::string caller;
    if (tctx().curRoutineVal && tctx().curRoutineVal->t == VT::Code && tctx().curRoutineVal->code())
        caller = tctx().curRoutineVal->code()->ci().pkg;
    ClassInfo* callerCls = nullptr;
    if (!caller.empty() && caller != "GLOBAL") {
        auto ci = classes_.find(caller);
        if (ci == classes_.end()) return;          // a package we cannot place: not judged
        callerCls = ci->second.get();
        if (!callerCls || callerCls->isRole || callerCls == target) return;
    }
    const std::string who = caller.empty() ? std::string("GLOBAL") : caller;
    if (target->trusts.count(who)) return;
    if (callerCls && target->trusts.count(callerCls->name)) return;
    {   // a trusted name written short (`trusts Trustee` inside a module)
        size_t w = who.rfind("::");
        if (w != std::string::npos && target->trusts.count(who.substr(w + 2))) return;
    }
    throwTypedV("X::Method::Private::Permission",
        {{"method", Value::str(qualified.substr(q + 2))}, {"source-package", Value::str(pkg)},
         {"calling-package", Value::str(who)}},
        "Cannot call private method '" + qualified.substr(q + 2) + "' on package " + pkg +
        " because it does not trust " + who);
}

void Interpreter::requirePrivateCallScope(const std::string& name) {
    if (tctx().cur->findSelf()) return;
    if (tctx().curRoutineVal && tctx().curRoutineVal->t == VT::Code &&
        tctx().curRoutineVal->code()) {
        const std::string& pkg = tctx().curRoutineVal->code()->ci().pkg;
        if (!pkg.empty() && pkg != "GLOBAL") {
            auto pit = classes_.find(pkg);
            if (pit != classes_.end() && pit->second &&
                pit->second->findMethod("!" + name)) return;
        }
    }
    throw RakuError{Value::typeObj("X::Method::NotFound"),
        "Private method call to '" + name + "' outside the defining class"};
}
// a QUALIFIED routine name is also looked up from the package the running
// routine was declared in, outward: `Our::Package::pkg()` inside `package
// PackageTest` is PackageTest::Our::Package::pkg
Value* Interpreter::pkgRelativeRoutine(const std::string& name) {
    if (name.find("::") == std::string::npos || !tctx().cur) return nullptr;
    std::string pre;
    if (tctx().curRoutineVal && tctx().curRoutineVal->t == VT::Code && tctx().curRoutineVal->code())
        pre = tctx().curRoutineVal->code()->ci().pkg;
    if (pre == "GLOBAL") pre.clear();
    if (pre.empty() && !tctx().pkgPrefix.empty()) pre = tctx().pkgPrefix.substr(0, tctx().pkgPrefix.size() - 2);
    while (!pre.empty()) {
        const std::string full = "&" + pre + "::" + name;
        Value* f = tctx().cur->find(full);
        if (!f && global_) f = global_->find(full);
        if (f && f->t == VT::Code) return f;
        size_t cut = pre.rfind("::");
        pre = cut == std::string::npos ? std::string() : pre.substr(0, cut);
    }
    return nullptr;
}

// An infinite Range keeps the ±LLONG_MAX sentinel in its integer endpoints; a
// fractional one (1.5..Inf) keeps a real infinity in its doubles.
bool isEndlessRange(const Value& v) {
    if (v.t != VT::Range) return false;
    if (v.rNum()) return std::isinf(v.n) || std::isinf(v.im());
    bool loSent = v.rFrom() <= -9000000000000000000LL, hiSent = v.rTo() >= 9000000000000000000LL;
    if (!loSent && !hiSent) return false;
    // The sentinel also stands in for an endpoint too big for a long long, so
    // the WRITTEN endpoint decides when it was kept: `1..10**100` is a finite
    // (very long) range — it parks its BigInt bound in `big` — and `1..Inf` is
    // not. A Rat/Num endpoint is kept in RangeEnds instead.
    if (v.big()) return false;
    if (const RangeEnds* re = rangeEnds(v)) {
        auto runaway = [](const Value& e) {
            return e.t == VT::Whatever || (e.t == VT::Num && std::isinf(e.n));
        };
        return (hiSent && runaway(re->to)) || (loSent && runaway(re->from));
    }
    return true;
}

bool isEndlessLazy(const Value& v) {
    return v.t == VT::Array && v.ext() &&
           std::static_pointer_cast<LazySeqState>(v.ext())->infinite;
}

Value endlessRangeSum(const Value& v) {
    bool lowInf = endlessLow(v), highInf = endlessHigh(v);
    if (lowInf && highInf) return Value::number(NAN); // -Inf..Inf: Rakudo says NaN
    return Value::number(highInf ? INFINITY : -INFINITY);
}

// `[-]` over an endless range: the first element minus a tail that grows
// without bound, which is -Inf whichever side ran away (a low-endless range
// starts AT -Inf and only gets smaller). Both sides is Inf - Inf: NaN.
static Value endlessRangeDiff(const Value& v) {
    if (endlessLow(v) && endlessHigh(v)) return Value::number(NAN);
    return Value::number(-INFINITY);
}

// `[*]` over an endless range. Zero is absorbing: once an element is 0 every
// partial product from there on is 0, so that IS the value. Otherwise the
// magnitudes grow without bound and only the sign is left to settle — a range
// bounded below has finitely many negative elements, so their count decides it.
// A range running down to -Inf has no first element to start from: the partial
// products flip sign forever without settling, which is NaN.
static Value endlessRangeProduct(const Value& v) {
    if (endlessLow(v)) return Value::number(NAN);
    // the WRITTEN low endpoint, which is where the walk starts: `-2.5..Inf`
    // keeps its -2.5 in RangeEnds while rFrom has already floored to -3
    const RangeEnds* re = rangeEnds(v);
    double lo = re && re->from.isNumeric() ? re->from.toNum()
              : v.rNum()                    ? v.n
                                          : (double)v.rFrom();
    if (v.rExFrom()) lo += 1.0;
    // stepping by 1 from `lo` lands on 0 only when lo is a non-positive integer:
    // `-2.5..Inf` skips straight from -0.5 to 0.5
    if (lo <= 0 && std::floor(lo) == lo) return Value::integer(0);
    long long negatives = lo < 0 ? (long long)std::ceil(-lo) : 0;
    return Value::number(negatives % 2 ? -INFINITY : INFINITY);
}

// The endpoint an endless Range is bounded by, as .min/.max report it: the
// written endpoint object when there is one (1.5..Inf keeps its 1.5), and ±Inf
// on the side that runs away.
static Value endlessRangeEnd(const Value& v, bool high) {
    if ((high ? endlessHigh(v) : endlessLow(v)))
        return Value::number(high ? INFINITY : -INFINITY);
    if (const RangeEnds* re = rangeEnds(v)) return high ? re->to : re->from;
    if (v.rNum()) return Value::number(high ? v.im() : v.n);
    return Value::integer(high ? v.rTo() : v.rFrom());
}

// A reduce over an operand that never ends — an infinite Range (1..Inf / 1..*)
// or an endless lazy list. Folding it element by element never returns (Rakudo
// spins forever on `[+] 1..Inf`), and folding the finite prefix Value::flatten
// hands back answers a DIFFERENT question: `[+] 1..Inf` came out 50005000, the
// sum of the first ten thousand, with nothing to say it was not the total.
// What CAN be answered is what the partial folds converge to, which the range's
// bounds already decide: `+` is the series limit `.sum` gives, `*` is 0 or a
// signed infinity, `-` runs away downward, and min/max settle on the bounds.
// `~` and the rest have no limit to name in their own domain and say so, as
// does every endless LAZY list — its elements do not follow from its bounds.
// A merely lazy operand is drained and folded in full, and refused only when it
// will not drain.
// The built-in operator a reducer stands for: "" for a block, a user's routine
// or a wrapped operator, which no answer from the ends may speak for.
std::string reducerOpName(const Value& code) {
    if (code.t != VT::Code || !code.code()) return {};
    const auto& ci = code.code()->ci();
    if (!ci.engineInfix || !code.code()->cold().wrappers.empty()) return {};
    const std::string& n = ci.name;
    return n.rfind("infix:<", 0) == 0 && n.back() == '>' ? n.substr(7, n.size() - 8) : std::string();
}

bool endlessReduce(const std::string& op, const Value& v, Value& out) {
    bool range = isEndlessRange(v);
    if (range) {
        if (op == "+") { out = endlessRangeSum(v); return true; }
        if (op == "-") { out = endlessRangeDiff(v); return true; }
        if (op == "*") { out = endlessRangeProduct(v); return true; }
        if (op == "min" || op == "max") { out = endlessRangeEnd(v, op == "max"); return true; }
        throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot reduce an infinite range"};
    }
    if (v.t != VT::Array || !v.ext() || !v.arr()) return false;         // not lazy: fold as usual
    if (!isEndlessLazy(v)) {
        // A merely LAZY list holds only the prefix something has already pulled
        // — folding that is how `[+] (1..Inf).grep(* %% 2)` answered 0 — so drain
        // it first. Whether a grep over an endless source ends is only knowable
        // by trying (`.grep({last if …})` does end); one that will not drain has
        // no honest answer, so it joins the endless ones below.
        auto st = std::static_pointer_cast<LazySeqState>(v.ext());
        const size_t CAP = st->mayNotEnd() ? 1000000 : (size_t)-1; // materializeLazy's own ceiling
        if (st->appendNext)
            while (v.arr()->size() < CAP && st->appendNext(*v.arr())) {}
        // (a view that ran into an endless source's ceiling marks itself endless
        // while draining, so ask again before deciding it drained)
        if (v.arr()->size() < CAP && !isEndlessLazy(v)) return false; // every element is present
    }
    throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot reduce a lazy list"};
}

// A FINITE Int range can be too long to fold as well: one whose ends are
// carried (a BigInt, or an Int at the edge of int64) and that holds more
// elements than Value::flatten hands back. Folding that prefix is the endless
// range's wrong answer over again — `[+] 1..10**30` was 500000500000, the sum
// of its first million. Its ends decide `+` (Gauss), `-`, min and max exactly,
// and `*` when it holds a zero. Any other product is too large to exist, and
// any other reducer — another operator, a block, an operator the program
// declares (`op` is "" for the last two, or found in scope) — would have to
// visit every element, which Rakudo does without returning: those are refused.
//
// Only for a WHOLE operand: unlike Inf, this answer does not absorb the
// operands beside it. It must stay true that every reduce of one operand asks
// here before it folds, so that no fold is handed such a range's prefix.
static bool rangeTooLongToWalk(const Value& v, Value& lo, Value& hi, Value& count) {
    if (v.t != VT::Range || v.rNum() || v.ofType() == "Str" || !g_applyArith) return false;
    const RangeEnds* re = rangeEnds(v);
    if (!re || re->from.t != VT::Int || re->to.t != VT::Int) return false;
    const Value one = Value::integer(1);
    lo = v.rExFrom() ? g_applyArith("+", re->from, one) : re->from;
    hi = v.rExTo() ? g_applyArith("-", re->to, one) : re->to;
    count = g_applyArith("+", g_applyArith("-", hi, lo), one);
    return g_applyArith(">", count, Value::integer((long long)kRangeWalkCap)).truthy();
}

bool Interpreter::longRangeReduce(const std::string& op, const Value& v, Value& out) {
    Value lo, hi, count;
    if (!rangeTooLongToWalk(v, lo, hi, count)) return false;
    const bool times = op == "*" || op == "×";
    const bool own = !op.empty() && !(tctx().cur && tctx().cur->find("&infix:<" + op + ">"));
    const Value zero = Value::integer(0), two = Value::integer(2);
    auto sum = [&] { return g_applyArith("div", g_applyArith("*", count, g_applyArith("+", lo, hi)), two); };
    if (own && op == "+") out = sum();
    else if (own && op == "-") out = g_applyArith("-", g_applyArith("*", two, lo), sum());   // lo - (the rest)
    else if (own && op == "min") out = lo;
    else if (own && op == "max") out = hi;
    else if (own && times && g_applyArith("<=", lo, zero).truthy() && g_applyArith(">=", hi, zero).truthy()) out = zero;
    else if (own && times) throw RakuError{Value::typeObj("X::Numeric::Overflow"), "Numeric overflow"};
    else throw RakuError{Value::typeObj("X::Cannot::Lazy"), "Cannot reduce a range of " + count.toStr() + " elements"};
    return true;
}

// `* OP x` as a WhateverCode (whateverInfixCurry in InterpreterParts.h):
// applyArith's curry, and evalBinary's for a node written `×` (named `×`,
// built-in `*`).
Value whateverInfixCurry(const std::string& name, const std::string& op, const Value& l, const Value& r, bool overUserOp) {
    Value code; code.t = VT::Code; code.setCode(makePayload<Callable>());
    code.code()->ciM().isWhateverCode = true;
    // each `*` consumes one argument left-to-right, so `* + *` has arity 2
    auto arityOf = [](const Value& v) -> long long {
        if (v.t == VT::Whatever) return 1;
        if (v.t == VT::Code && v.code() && v.code()->ci().isWhateverCode) return v.code()->ci().whateverArity > 0 ? v.code()->ci().whateverArity : 1;
        return 0;
    };
    code.code()->ciM().whateverArity = arityOf(l) + arityOf(r);
    std::string opc = op, nm = name; Value lc = l, rc = r;
    // `my &precedes = * cmp * == Less` inside a routine that took
    // `&infix:<cmp>` as a parameter: the closure ESCAPES that routine (this
    // is how BinaryHeap's MIXIN hands a comparator to its role), so the
    // shadowing lexical has to be captured here, where `* cmp *` was
    // written, not looked up in whatever scope happens to run it later.
    Value shadow;
    if (g_lexInfixLookup) if (Value* sf = g_lexInfixLookup(nm)) shadow = *sf;
    const bool meta = overUserOp || isMetaInfix(op);
    code.code()->ciM().builtin = [opc, nm, lc, rc, shadow, meta](Interpreter& I, ValueList& a) -> Value {
        size_t idx = 0;
        const Interpreter::ArgWriter* outerW = I.builtinArgWriter_;
        auto resolve = [&](const Value& v) -> Value {
            if (v.t == VT::Whatever) return idx < a.size() ? a[idx++] : Value::any();
            if (v.t == VT::Code && v.code() && v.code()->ci().isWhateverCode) {
                long long ar = v.code()->ci().whateverArity > 0 ? v.code()->ci().whateverArity : 1;
                size_t base = idx;
                ValueList sub;
                for (long long k = 0; k < ar && idx < a.size(); k++) sub.push_back(a[idx++]);
                // `*++ + *--`: each side writes ITS arguments back
                // through the composed call's writer, re-indexed
                if (!outerW) return I.callCallable(v, sub);
                Interpreter::ArgWriter shifted = [outerW, base](size_t i, const Value& nv) {
                    (*outerW)(base + i, nv);
                };
                Interpreter::tctx().pendingArgWriter = &shifted;
                try { Value r = I.callCallable(v, sub); Interpreter::tctx().pendingArgWriter = nullptr; return r; }
                catch (...) { Interpreter::tctx().pendingArgWriter = nullptr; throw; }
            }
            return v;
        };
        Value lv = resolve(lc); // resolve left before right — argument order matters
        Value rv = resolve(rc);
        // the shadow captured where the curry was WRITTEN wins; failing that,
        // one visible from here (a `* cmp *` written and run in one scope)
        if (shadow.t == VT::Code && shadow.code())
            return I.callCallable(shadow, ValueList{lv, rv});
        // …then what `lv op rv` written out meets (applyUniOp): a shadow visible
        // from here, a user multi over an object or enum operand, the built-in.
        // Two operands with no cold block (so no enum tag) that are no object or
        // type object can meet no user multi: the shadow, then the built-in.
        if (meta) return I.applyMetaInfix(opc, lv, rv);
        auto bare = [](const Value& v) { return v.t != VT::Object && v.t != VT::Type && !v.x_; };
        if (!bare(lv) || !bare(rv)) return I.applyUniOp(nm, opc.c_str(), lv, rv);
        if (Value* f = I.lexShadowedInfix(nm, lv, rv)) return I.callCallable(*f, ValueList{lv, rv});
        return applyArith(opc, lv, rv);
    };
    return code;
}

// An operator NAMED `×` `÷` `−` `≤` `≥` `≠` on two values — how a metaop's
// inner operator (`[×]`, `Z×`, `»×»`, `R×`), a compound `»×=»` and a call of
// `&infix:<×>` reach applyBinOp. Raku's `&infix:<×>` is an operator of its own
// over the built-in `*` (uniOpWritten): a user operator is looked up by
// `name` — a shadowing binding, then a multi over objects, as evalBinary
// dispatches one — and the built-in runs as `builtin`, never meeting a
// `&infix:<*>` the program bound.
Value Interpreter::applyUniOp(const std::string& name, const char* builtin, const Value& l, const Value& r) {
    if (whateverish(l) || whateverish(r)) return whateverInfixCurry(name, builtin, l, r);
    if (Value* f = lexShadowedInfix(name, l, r)) return callCallable(*f, ValueList{l, r});
    if ((l.t == VT::Object || r.t == VT::Object || userClassTypeObj(*this, l) || userClassTypeObj(*this, r) ||
         !l.enumType().empty() || !r.enumType().empty()) && boundInfixPossible(name) && tctx().cur)
        if (Value* f = tctx().cur->find("&infix:<" + name + ">"))
            try { if (Value uv; userInfixForOperands(*f, name, l, r, uv)) return uv; }
            catch (RakuError& e) { // only "no candidate took these operands" falls back
                std::string en = e.payload.t == VT::Type ? e.payload.s.copyText() : e.payload.typeName();
                if (en != "X::Multi::NoMatch" && en != "X::Multi::Ambiguous") throw;
            }
    // …and, as applyBinOp's own last resort, a user operator of that name
    // where the built-in has no answer
    try { return applyArith(builtin, l, r); }
    catch (RakuError&) {
        if (tctx().cur) if (Value* f = tctx().cur->find("&infix:<" + name + ">")) return callCallable(*f, ValueList{l, r});
        throw;
    }
}

// A numeric operator over an object that has a .Bridge or .Numeric (Rakudo's
// `infix:<+>(\a, \b) { a.Numeric + b.Numeric }`) answers through it: true with
// `out` set, false when the operator is not one of these or an operand still
// is an object. `cmp`, `before` and `after` are not among them: Rakudo
// compares an object that is not a Real by its string, not its number.
bool bridgedNumericInfix(Interpreter& I, const std::string& op, const Value& l, const Value& r, Value& out) {
    if (l.t != VT::Object && r.t != VT::Object) return false;
    bool numOp;
    switch (op.size()) {
        case 1: numOp = op[0] == '+' || op[0] == '-' || op[0] == '*' || op[0] == '/' ||
                        op[0] == '%' || op[0] == '<' || op[0] == '>'; break;
        case 2: numOp = opEq(op, "**") || opEq(op, "%%") || opEq(op, "==") || opEq(op, "!=") ||
                        opEq(op, "<=") || opEq(op, ">="); break;
        case 3: numOp = opEq(op, "div") || opEq(op, "mod") || opEq(op, "gcd") || opEq(op, "lcm") ||
                        opEq(op, "<=>"); break;
        default: numOp = false;
    }
    if (!numOp) return false;
    Value l2 = bridgeReal(I, l), r2 = bridgeReal(I, r);
    if (l2.t == VT::Object || r2.t == VT::Object) return false;
    out = applyArith(op, l2, r2);
    tagTemporal(op, l2, r2, out);
    return true;
}

// An object or enum operand that reaches applyBinOp — a step of `[+]`, `Z+`,
// `X+`, `R+` — meets what evalBinary gives `V + V`: a `multi infix:<op>` some
// scope declared, when a candidate takes the operands, and then the numeric
// bridge above. False leaves the operands to the built-in as they are.
// A user `&infix:<op>` for operands one of which is an object, a user class's
// type object or an enum value. An object is the multi's to answer. An enum
// value is a core value too (`Green` is an Int), so the built-in has a
// candidate of its own for it, and the user's answers only where it is the
// narrower one, as for two core operands (userInfixOverCoreOf): with `multi
// infix:<==>(Color, Cool)`, `Green == "1"` is the user's and `Green == 1` the
// built-in's. False: the built-in runs.
bool Interpreter::userInfixForOperands(const Value& f, const std::string& op, const Value& l, const Value& r, Value& out) {
    if (l.t != VT::Object && r.t != VT::Object && !userClassTypeObj(*this, l) && !userClassTypeObj(*this, r)) {
        bool unmodelled = false;
        if (userInfixOverCoreOf(f, op, l, r, out, &unmodelled)) return true;
        if (!unmodelled) return false;
    }
    out = callCallable(f, ValueList{l, r});
    return true;
}
bool objectOperandInfix(Interpreter& I, const std::string& op, const Value& l, const Value& r, Value& out) {
    if (boundInfixPossible(op) && Interpreter::tctx().cur)
        if (Value* f = Interpreter::tctx().cur->find("&infix:<" + op + ">"))
            try { if (I.userInfixForOperands(*f, op, l, r, out)) return true; }
            catch (RakuError& e) { // only "no candidate took these operands" falls back
                std::string en = e.payload.t == VT::Type ? e.payload.s.copyText() : e.payload.typeName();
                if (en != "X::Multi::NoMatch" && en != "X::Multi::Ambiguous") throw;
            }
    return bridgedNumericInfix(I, op, l, r, out);
}

// valueCmp's `cmp` over an object operand (g_objCmp, Value.h) — what `sort`,
// `min`, `max`, `before` and `$a cmp $b` order objects by. Rakudo's `cmp` is
// `a.Stringy cmp b.Stringy` unless both sides are Reals; an object's default
// Str is `Name<address>`, which made the order change from run to run.
static bool objectCmpHook(const Value& a, const Value& b, int& out) {
    Interpreter* I = g_revInterp;
    if (!I) return false;
    if (a.t == VT::Object && b.t == VT::Object && a.obj() == b.obj()) { out = 0; return true; }
    // a Real's number: a built-in one, or an object that does Real or boxes one
    // (`is Int`), through its .Bridge / .Numeric when it has them
    auto realOf = [I](const Value& v, Value& n) {
        if (v.t != VT::Object) { n = v; return v.isNumeric(); }
        if (!v.obj() || !v.obj()->cls) return false;
        const bool boxed = v.obj()->hasBoxed && v.obj()->boxed().isNumeric();
        if (!boxed && !I->typeOrSubsetMatches(v, "Real")) return false;
        n = bridgeReal(*I, v);
        if (n.t == VT::Object && boxed) n = v.obj()->boxed();
        return n.isNumeric();
    };
    if (Value x, y; realOf(a, x) && realOf(b, y)) { out = valueCmp(x, y); return true; }
    auto stringy = [I](const Value& v) {
        if (v.t == VT::Object && v.obj() && v.obj()->cls)
            if (Value* m = v.obj()->cls->findMethod("Stringy")) {
                ValueList none;
                return Value::str(I->strOf(I->invokeMethod(*m, v, none)));
            }
        return Value::str(I->strOf(v));
    };
    out = valueCmp(stringy(a), stringy(b));
    return true;
}
static const bool g_objCmpInstalled = ((g_objCmp = &objectCmpHook), true);

// One side of an n-way zip or cross (`[X] …`, `[Z] …`): its elements, and a
// junction as ONE item, as the two-sided form takes it (zxOp): `[X+] (1, 2),
// (3|4)` threads each step. (An itemized array spreads here, as in Rakudo.)
static ValueList nwaySide(const Value& it) {
    if (isJunction(it)) return ValueList{it};
    if (it.t == VT::Array && it.arr()) return *it.arr();
    if (it.t == VT::Range) return it.flatten();
    if (it.t == VT::Str && (it.hashKind == "Blob" || it.hashKind == "Buf")) return it.blobList();
    return ValueList{it};
}

// [op] reduce over an item list — shared by the [op] unary, prefix:<[op]>(…)
// calls, and &prefix:<[op]> references. `op` may carry a leading '\' (scan form).
Value Interpreter::applyReduce(std::string op, ValueList& items) {
    bool scan = !op.empty() && op.front() == '\\'; // [\+] : running partial reductions
    if (scan) op = op.substr(1);
    // The reverse metaop turns the whole REDUCTION around rather than each step:
    // `[R-] 1,2,3` is 3-2-1 (0), not R-(R-(1,2),3) (2), and `[R,]` is how a list
    // gets reversed in an index. Reversing the operands and folding with the
    // base operator is exactly that. (Rakudo's `[\R,]` is the one exception: it
    // reports the growing prefixes of the ORIGINAL list, each reversed.)
    bool revMeta = op.size() > 1 && op[0] == 'R' &&
                   (!ascii::isalnum((unsigned char)op[1]) || reverseWordOp(op));
    if (revMeta) { op = op.substr(1); std::reverse(items.begin(), items.end()); }
    // `[×]` reduces with `&infix:<×>` (uniOpWritten): a shadow of that name
    // folds as any user operator does. Without one it is the built-in `*`, run
    // as `[*]` itself unless some `&infix:<*>` (or a multi of either name)
    // could tell the two apart; then each step goes by the written name.
    std::string chainRule;   // the built-in whose chaining rule applies, when not `op`'s
    if (const char* asc = uniOpAscii(op))
        if (!lexInfixLookup(op)) {
            if (items.size() < 2 || (!lexShadowPossible(asc) && !boundInfixPossible(asc) && !boundInfixPossible(op)))
                return applyReduce((scan ? "\\" : "") + std::string(asc), items);
            chainRule = asc;
        }
    // a CHAINING user infix (`is assoc<chain>`) reduces like `<`: every
    // adjacent pair must hold
    if (!scan && tctx().cur && items.size() >= 2)
        if (Value* uf = tctx().cur->find("&infix:<" + op + ">"))
            if (uf->t == VT::Code && uf->code() && uf->code()->ci().assocChain) {
                for (size_t i = 0; i + 1 < items.size(); i++)
                    if (!callCallable(*uf, ValueList{items[i], items[i + 1]}).truthy())
                        return Value::boolean(false);
                return Value::boolean(true);
            }
    // an N-ARY user infix (`sub infix:<leftly> { $^a + $^b * $^c }`) folds N-1
    // items per step — the .reduce method knows how
    if (tctx().cur)
        if (Value* uf = tctx().cur->find("&infix:<" + op + ">"))
            if (uf->t == VT::Code && uf->code() && !uf->code()->ci().isMultiDispatcher) {
                size_t arity = 0;
                if (uf->code()->ci().params && !uf->code()->ci().params->empty()) {
                    for (auto& pp : *uf->code()->ci().params)
                        if (!pp.named && !pp.slurpy && !pp.optional && !pp.defaultVal) arity++;
                } else
                    for (auto& ph : uf->code()->ci().placeholders)
                        if (!ph.empty() && ph.find(':') == std::string::npos) arity++;
                if (arity > 2) {
                    Value lst = Value::array(items); lst.isList = true;
                    // …and the TRIANGLE form produces the same way
                    return methodCall(lst, scan ? "produce" : "reduce", ValueList{*uf});
                }
            }
    // comparison reduces CHAIN pairwise ([<] 1,2,3 == 1<2 && 2<3); a leading
    // `!` negates each pairwise test ([!=:=] $x,$y,$x == $x !=:= $y && $y !=:= $x)
    static const std::set<std::string> chainOps = {
        "<", "<=", ">", ">=", "==", "!=", "!==", "eq", "ne", "lt", "le", "gt", "ge",
        "=:=", "===", "eqv", "before", "after", "~~"};
    bool neg = op.size() > 1 && op[0] == '!' && op != "!=" && op != "!==";
    std::string base = neg ? op.substr(1) : op;
    // (the set relations chain too: `[⊆] ()` is vacuously True, `[∈] (1,)` True)
    const bool chains = chainOps.count(chainRule.empty() ? base : chainRule) != 0 || isSetPredicateStr(base);
    // the program's own operator, which every step below meets as `a op b` would
    Value* uf = metaInfixUser(op);
    Value* ufBase = neg ? metaInfixUser(base) : uf;
    if (scan) { // yield (a, a op b, a op b op c, …)
        Value out = Value::array(); out.isList = true; out.s = "Seq"; // `[\+]` is lazy (Rakudo)
        if (items.empty()) return out;
        if (op == ",") { // [\,] : growing prefixes — ((1) (1 2) (1 2 3))
            for (size_t k = 0; k < items.size(); k++) {
                Value pre = Value::array(); pre.isList = true;
                // `[\R,]`: items are already reversed, so the k-th REVERSED
                // prefix of the original is the k-th suffix of what we hold
                if (revMeta) pre.arr()->assign(items.end() - k - 1, items.end());
                else pre.arr()->assign(items.begin(), items.begin() + k + 1);
                out.arr()->push_back(pre);
            }
            return out;
        }
        if (op == "**") { // right-assoc scan: suffix reductions — [\**] 1,2,3 → (3 8 1)
            Value acc = items.back();
            out.arr()->push_back(acc);
            for (size_t k = items.size() - 1; k-- > 0; ) {
                acc = metaInfixStep(uf, op, items[k], acc);
                out.arr()->push_back(acc);
            }
            return out;
        }
        // the LIST infixes (`X~`, `Z~`, `minmax`) scan as the reduction of each
        // PREFIX, a lone list in a prefix standing for its own elements (the
        // one-argument rule): [\X~](<a b c>, <1 2 3>) is (("abc",), <a1 … c3>)
        // (`[\RZ]` takes the growing prefixes of the ORIGINAL list, as `[\R,]` does)
        if (op == "minmax" || op == "X" || op == "Z" ||
            (op.size() > 1 && (op[0] == 'X' || op[0] == 'Z') && !ascii::isalnum((unsigned char)op[1]))) {
            for (size_t k = 0; k < items.size(); k++) {
                ValueList pre(revMeta && op.size() == 1 ? items.end() - k - 1 : items.begin(),
                              revMeta && op.size() == 1 ? items.end() : items.begin() + k + 1);
                if (pre.size() == 1 && pre[0].t == VT::Array && pre[0].arr()) pre = pre[0].flatten();
                out.arr()->push_back(applyReduce(op, pre));
            }
            return out;
        }
        if (op == "^^" || op == "xor") { // prefix one-xor: [\^^] 1,1,x → (1 Nil Nil)
            for (size_t k = 0; k < items.size(); k++) {
                ValueList pre(items.begin(), items.begin() + k + 1);
                out.arr()->push_back(applyReduce(op, pre));
            }
            return out;
        }
        if (chains) { // sticky chain: [\<] 1,3,2,4 → (True True False False)
            bool ok = true;
            out.arr()->push_back(Value::boolean(true)); // a single element chains truthfully
            for (size_t k = 1; k < items.size(); k++) {
                bool c = metaInfixStep(ufBase, base, items[k - 1], items[k]).truthy();
                if (neg) c = !c;
                ok = ok && c;
                out.arr()->push_back(Value::boolean(ok));
            }
            return out;
        }
        Value acc = items[0];
        out.arr()->push_back(acc);
        for (size_t k = 1; k < items.size(); k++) {
            // (the prefix of two is the two-operand form, a longer one the list's)
            const Value step = metaInfixStep(uf, op, acc, items[k]);
            if (uf || !extremeTie(op, acc, items[k])) acc = step;
            out.arr()->push_back(k == 1 ? step : acc);
        }
        return out;
    }
    if (op == "minmax" && items.size() == 1)   // one operand still spans its extremes
        return applyBinOp("minmax", items[0], Value::list({}));
    if (op == "min" || op == "max") { // undefined items are skipped; empty → ±Inf
        ValueList def;
        for (auto& it : items)   // (a Failure takes part: comparing it throws)
            if (isDefined(it) || (it.t == VT::Hash && it.hashKind == "Failure")) def.push_back(it);
        if (def.empty()) return Value::number(op == "min" ? INFINITY : -INFINITY);
        Value acc = def[0];
        const bool two = items.size() == 2;
        for (size_t k = 1; k < def.size(); k++)
            if (uf || two || !extremeTie(op, acc, def[k])) acc = metaInfixStep(uf, op, acc, def[k]);
        return acc;
    }
    if (items.empty()) {
        // hyper form empty ([>>+<<]) falls back to the inner op's identity
        if (op.size() >= 5 && (op.compare(0, 2, ">>") == 0 || op.compare(0, 2, "<<") == 0) &&
            (op.compare(op.size() - 2, 2, ">>") == 0 || op.compare(op.size() - 2, 2, "<<") == 0))
            return applyReduce(op.substr(2, op.size() - 4), items);
        if (op == "+" || op == "-") return Value::integer(0);
        if (op == "*") return Value::integer(1);
        if (op == "~" || op == "~|" || op == "~^") return Value::str("");
        // `[/] ()` has no identity to name — 1 is the identity of `*`, and
        // reusing it here made the reduction of nothing come back defined.
        if (op == "/" || op == "+<" || op == "+>" || op == "~&" || op == "~<" || op == "~>")
            return armedFailure("X::NoZeroArgMeaning", "No zero-arg meaning for infix:<" + op + ">");
        // the junction constructors reduce to the EMPTY junction of their kind
        if (op == "&" || op == "|" || op == "^") {
            Value j = Value::array(); j.isList = true;
            j.setEnumName(op == "&" ? "all" : op == "|" ? "any" : "one");
            return j;
        }
        // the rest of the identities (Rakudo): `if [&&] @checks` with no checks
        // used to take the FALSE branch on an Any
        if (op == "&&" || op == "and" || op == "?&") return Value::boolean(true);
        if (op == "?|" || op == "?^") return Value::boolean(false);
        if (op == "||" || op == "or" || op == "^^" || op == "xor") return Value::boolean(false);
        if (op == "**") return Value::integer(1);
        if (op == "+&") return Value::integer(-1);
        if (op == "+|" || op == "+^") return Value::integer(0);
        if (op == "lcm") return Value::integer(1);
        if (op == "gcd" || op == "x" || op == "xx")
            return armedFailure("X::NoZeroArgMeaning", "No zero-arg meaning for infix:<" + op + ">");
        if (isSetOpStr(op) && !isSetPredicateStr(op)) return setEmpty(setOpMinTier(op)); // [∪] () is set(), [⊎] () bag()
        // list-building ops over nothing build nothing: [Z] () / [Z~] () / [X] () are ()
        if (op == "," ) { Value o = Value::array(); o.isList = true; return o; }
        if (op == "Z" || op == "X" ||
            (op.size() > 1 && (op[0] == 'Z' || op[0] == 'X')))
            return Value::seq();
        if (chains) return Value::boolean(true); // [<] () is vacuously True
        return Value::any();
    }
    // a HYPER op over ONE operand is its inner op's one-argument form: `[»+«]
    // [[1,2],]` numifies the list, 2 (rakudo#5951)
    if (items.size() == 1 && op.size() >= 5 && (op.compare(0, 2, ">>") == 0 || op.compare(0, 2, "<<") == 0) &&
        (op.compare(op.size() - 2, 2, ">>") == 0 || op.compare(op.size() - 2, 2, "<<") == 0))
        return applyReduce(op.substr(2, op.size() - 4), items);
    // the one-argument arithmetic candidates NUMIFY: `[+] "2"` is 2, `[*] $obj`
    // is `$obj.Numeric`, and `[-] 'hello'` throws X::Str::Numeric
    if (items.size() == 1 && (op == "+" || op == "-" || op == "*" || op == "/")) {
        if (items[0].t == VT::Object) { ValueList none; return methodCall(items[0], "Numeric", none); }
        if (items[0].t == VT::Num) return Value::number(items[0].n);   // (-0e0 plus 0 would be 0e0)
        if (items[0].t == VT::Range) return prefixNumeric("+", items[0]);   // (one a `$` holds: how many it has)
        return applyBinOp("+", items[0], Value::integer(0));
    }
    // …and the boolean ones BOOLIFY it: `[?|] 0` and `infix:<?^>("")` are False
    if (items.size() == 1 && (op == "?|" || op == "?&" || op == "?^"))
        return Value::boolean(boolify(items[0]));
    // …and the one-argument `~` STRINGIFIES: `[~] 1` and `&[~](1)` are "1"
    // (S32-list/unique.t maps with `&[~]`)
    // (a LIST joins its elements, as Rakudo's one-argument candidate does: `ab`)
    if (items.size() == 1 && op == "~" && items[0].t != VT::Str && !isJunction(items[0])) {
        if ((items[0].t == VT::Array && items[0].arr() && items[0].hashKind.empty()) || items[0].t == VT::Range) {
            std::string out; for (auto& e : toList(items[0])) out += strOf(e);
            return Value::str(out);
        }
        return Value::str(strOf(items[0]));
    }
    if (chains) {
        for (size_t k = 1; k < items.size(); k++) {
            bool ok = metaInfixStep(ufBase, base, items[k - 1], items[k]).truthy();
            if (neg) ok = !ok;
            if (!ok) return Value::boolean(false);
        }
        return Value::boolean(true);
    }
    if (op == ",") { Value out = Value::list(items); return out; } // [,] : the list itself
    if (op == "^^" || op == "xor") {
        // one-xor is list-aware: exactly one truthy item → that item;
        // none truthy → the last item; more than one → Nil
        const Value* found = nullptr;
        for (auto& it : items) {
            if (!it.truthy()) continue;
            if (found) return Value::nil();
            found = &it;
        }
        return found ? *found : items.back();
    }
    // right-associative reduces fold from the right: [**] 2,3,2 == 2**(3**2),
    // [=>] 1,2,3 == 1 => (2 => 3)
    if (op == "=>" || op == "**" || (!rightAssocOps_.empty() && rightAssocOps_.count(op))) {
        Value acc = items.back();
        for (size_t k = items.size() - 1; k-- > 0; ) {
            if (op == "=>") { // `[=>] 1,2,3` keeps the Int keys (like Z=>)
                Value p = Value::pair(items[k].toStr(), acc);
                if (items[k].t != VT::Str) p.setPairKey(items[k]);
                acc = p;
            }
            else acc = metaInfixStep(uf, op, items[k], acc);
        }
        return acc;
    }
    // an ENDLESS operand (`1..*`, an infinite lazy list) makes the n-ary zip or
    // cross itself endless and lazy: `1..* Z 1..* Z 1..*` and `42 X 1..* X 43`
    // pull one tuple at a time, the way the two-operand forms (zxOp) do
    if ((op == "Z" || op == "X") && items.size() > 1) {
        auto endless = [](const Value& v) {
            if (v.t == VT::Range && !v.rNum() && v.rTo() >= 9000000000000000000LL) return true;
            if (v.t == VT::Array && v.ext()) {
                auto st = std::static_pointer_cast<LazySeqState>(v.ext());
                return st && st->infinite;
            }
            return false;
        };
        size_t nEndless = 0;
        for (auto& it : items) if (endless(it)) nEndless++;
        if (nEndless > 0 && (op == "X" || nEndless == items.size())) {
            struct Dim { Value src; bool endless; ValueList fin; };
            auto dims = std::make_shared<std::vector<Dim>>();
            for (auto& it : items) {
                Dim d; d.src = it; d.endless = endless(it);
                if (!d.endless) {
                    d.fin = it.t == VT::Array && it.arr() && it.itemized ? ValueList{it} : nwaySide(it);
                }
                if (!d.endless && d.fin.empty()) return Value::seq();
                dims->push_back(std::move(d));
            }
            auto idx = std::make_shared<std::vector<size_t>>(items.size(), 0);
            auto done = std::make_shared<bool>(false);
            const bool zip = op == "Z";
            Value out = Value::seq();
            auto st = std::make_shared<LazySeqState>(); st->infinite = true;
            st->appendNext = [this, dims, idx, done, zip](ValueList& cache) -> bool {
                if (*done) return false;
                Value t = Value::array(); t.isList = true;
                for (size_t k = 0; k < dims->size(); k++) {
                    Dim& d = (*dims)[k];
                    size_t i = (*idx)[k];
                    if (!d.endless) t.arr()->push_back(d.fin[i]);
                    else if (d.src.t == VT::Range)
                        t.arr()->push_back(Value::integer(d.src.rFrom() + (d.src.rExFrom() ? 1 : 0) + (long long)i));
                    else {
                        materializeLazy(d.src, i + 1);
                        t.arr()->push_back(d.src.arr() && i < d.src.arr()->size() ? (*d.src.arr())[i] : Value::any());
                    }
                }
                cache.push_back(t);
                if (zip) { for (auto& i : *idx) i++; return true; }
                size_t k = dims->size();
                while (k > 0) {
                    Dim& d = (*dims)[k - 1];
                    if (++(*idx)[k - 1] < d.fin.size() || d.endless) break;
                    (*idx)[k - 1] = 0; k--;
                }
                if (k == 0) *done = true;
                return true;
            };
            out.extM() = st;
            return out;
        }
    }
    if (op == "Z") { // n-ary zip: [Z] rows == transpose (a fold would nest tuples)
        std::vector<ValueList> rows;
        for (auto& it : items) rows.push_back(nwaySide(it));
        Value out = Value::seq();
        if (!rows.empty()) {
            size_t n = rows[0].size();
            for (auto& r : rows) n = std::min(n, r.size());
            for (size_t i = 0; i < n; i++) {
                Value t = Value::array(); t.isList = true;
                for (auto& r : rows) t.arr()->push_back(r[i]);
                out.arr()->push_back(t);
            }
        }
        return out;
    }
    if (op == "X") { // n-ary cross: [X] 1..2, 3..4, 5..6 yields 3-tuples
        std::vector<ValueList> rows;
        for (auto& it : items) rows.push_back(nwaySide(it));
        Value out = Value::seq();
        bool any = !rows.empty();
        for (auto& r : rows) if (r.empty()) any = false;
        if (any) {
            std::vector<size_t> idx(rows.size(), 0);
            for (;;) {
                Value t = Value::array(); t.isList = true;
                for (size_t k = 0; k < rows.size(); k++) t.arr()->push_back(rows[k][idx[k]]);
                out.arr()->push_back(t);
                size_t k = rows.size();
                while (k > 0 && ++idx[k - 1] == rows[k - 1].size()) idx[--k] = 0;
                if (k == 0) break;
            }
        }
        return out;
    }
    // `Zop` / `Xop`: one n-way zip (or cross), each tuple then folded with the
    // INNER operator over ALL of its elements. Folding the outer metaop in pairs
    // instead zips tuples against a list, and for an inner operator that is not
    // associative — `(^)` — even a correctly shaped pairwise fold is the wrong
    // answer: `1..3, 1..3 Z(^) 2..4, 1..4 Z(^) 2..3, 2..3` is a THREE-way
    // symmetric difference per tuple.
    if (op.size() > 1 && (op[0] == 'Z' || op[0] == 'X')) {
        Value tuples = applyReduce(std::string(1, op[0]), items);
        std::string inner = op.substr(1);
        if (inner.empty() || inner == "," || !tuples.arr()) return tuples;
        if (tuples.ext()) { // an endless tuple stream folds lazily too
            auto src = std::make_shared<Value>(tuples);
            auto pos = std::make_shared<size_t>(0);
            Value out = Value::seq();
            auto st = std::make_shared<LazySeqState>(); st->infinite = true;
            st->appendNext = [this, src, pos, inner](ValueList& cache) -> bool {
                materializeLazy(*src, *pos + 1);
                if (!src->arr() || *pos >= src->arr()->size()) return false;
                const Value& t = (*src->arr())[(*pos)++];
                ValueList parts = t.t == VT::Array && t.arr() ? *t.arr() : ValueList{t};
                cache.push_back(applyReduce(inner, parts));
                return true;
            };
            out.extM() = st;
            return out;
        }
        Value out = Value::seq();
        for (auto& t : *tuples.arr()) {
            ValueList parts = t.t == VT::Array && t.arr() ? *t.arr() : ValueList{t};
            out.arr()->push_back(applyReduce(inner, parts));
        }
        return out;
    }
    // [(^)] / [⊖] : symmetric difference is a genuine list op (max − 2nd-max per
    // key), not the left fold the general reducer below would compute
    if (op == "(^)" || op == "\xE2\x8A\x96") return setSymDiffN(items);
    if (isSetOpStr(op) && !isSetPredicateStr(op))
        if (auto j = setOpFoldN(op, items)) return *j;   // one joint tier over every operand
    // `[~]` over plain strings appends into ONE buffer, as `~=` does: folding
    // pairwise copied the growing string at each step (`run/str-concat-reduce`)
    if (op == "~" && items.size() > 2 && !lexShadowPossible(op) && !uf) {
        bool plain = true;
        for (auto& it : items)
            if (it.t != VT::Str || !it.hashKind.empty() || it.isAllomorph() || it.itemized) { plain = false; break; }
        if (plain) {
            Value acc = Value::str(items[0].s);
            for (size_t k = 1; k < items.size(); k++) {
                const CowStr& r = items[k].s;
                bool ascii = true;
                for (unsigned char c : r) if (c >= 0x80) { ascii = false; break; }
                if (ascii) acc.s.appendAscii(r.str());
                else nfcAppendCow(acc.s, r);
            }
            return acc;
        }
    }
    Value acc = items[0];
    for (size_t k = 1; k < items.size(); k++) acc = metaInfixStep(uf, op, acc, items[k]);
    return acc;
}

// $*TZ: a user-assigned dynamic wins; otherwise the system UTC offset
long long Interpreter::tzOffsetDyn() {
    Value* tp = findDynamicLenient("$*TZ");
    if (tp) return tp->toInt();
    // portable UTC offset: local time minus UTC of the same instant
    time_t t = ::time(nullptr);
    struct tm lt, gt;
#if defined(_WIN32)
    localtime_s(&lt, &t); gmtime_s(&gt, &t);
#else
    localtime_r(&t, &lt); gmtime_r(&t, &gt);
#endif
    long long off = (lt.tm_hour - gt.tm_hour) * 3600LL + (lt.tm_min - gt.tm_min) * 60LL;
    int dd = lt.tm_yday - gt.tm_yday;
    if (dd == 1 || dd < -1) off += 86400;      // local is a day ahead (incl. year wrap)
    else if (dd == -1 || dd > 1) off -= 86400; // local is a day behind
    return off;
}

double Interpreter::toleranceDyn() {
    Value* tp = findDynamicLenient("$*TOLERANCE");
    return tp ? tp->toNum() : 1e-15;
}

// postfix:<i> — multiply by the imaginary unit; honours .Numeric/.Bridge on
// objects and type objects (`postfix:<i>(class :: does Numeric {…})`).
Value Interpreter::postfixI(Value v) {
    if (v.t == VT::Complex) return Value::complex(-v.im(), v.n);
    if (!v.isNumeric()) {
        ClassInfo* ci = nullptr;
        if (v.t == VT::Object && v.obj()) ci = v.obj()->cls.get();
        else if (v.t == VT::Type) { auto it = classes_.find(v.s); if (it != classes_.end()) ci = it->second.get(); }
        if (ci)
            for (const char* nm : {"Numeric", "Bridge"})
                if (v.t == VT::Object && ci->delegates(nm)) { v = methodCall(v, nm, ValueList{}); break; }
                else if (Value* m = ci->findMethod(nm)) { ValueList none; v = invokeMethod(*m, v, none); break; }
        if (v.t == VT::Complex) return Value::complex(-v.im(), v.n);
    }
    return Value::complex(0.0, v.toNum());
}

bool Interpreter::keySubscriptIsSlice(const Expr* ixExpr, const Value& iv) {
    if (!(iv.t == VT::Array || iv.t == VT::Range)) return false;
    if (iv.itemized) return false;
    // an ENUM TYPE object rides in a tagged pair-list, but as a subscript it
    // is ONE key, not a slice — `%converter-for-type{$type}` with an enum
    // $type must answer one entry (Getopt::Long), and a Junction key stays
    // one key for the autothreading layer to handle
    if (!iv.enumType().empty() || !iv.enumName().empty()) return false;
    if (ixExpr && ixExpr->kind == NK::VarExpr) {
        auto* ve = static_cast<const VarExpr*>(ixExpr);
        if (!ve->name.empty() && ve->name[0] == '$') return false;
    }
    return true;
}
// A subscript base whose evaluation has no side effects: a variable, a literal,
// a Range or `^N` of those, a list of them — evaluating it twice is harmless.
bool pureSubscriptBase(const Expr* b) {
    if (!b) return false;
    switch (b->kind) {
        case NK::VarExpr: case NK::IntLit: case NK::StrLit: case NK::NumLit: return true;
        case NK::InterpStr:   // a "quoted" string whose parts are all literal
            for (auto& p : static_cast<const InterpStr*>(b)->parts)
                if (!p || p->kind != NK::StrLit) return false;
            return true;
        case NK::Range: {
            auto* r = static_cast<const RangeExpr*>(b);
            return pureSubscriptBase(r->from.get()) && pureSubscriptBase(r->to.get());
        }
        case NK::Unary: {
            auto* u = static_cast<const Unary*>(b);
            return u->op == "^" && pureSubscriptBase(u->operand.get());
        }
        case NK::Binary: {   // `@a[$i, $i + 1]`: arithmetic on pure terms reads nothing twice
            auto* x = static_cast<const Binary*>(b);
            return (x->op == "+" || x->op == "-" || x->op == "*") &&
                   pureSubscriptBase(x->lhs.get()) && pureSubscriptBase(x->rhs.get());
        }
        case NK::ListExpr:
            for (auto& it : static_cast<const ListExpr*>(b)->items)
                if (!pureSubscriptBase(it.get())) return false;
            return true;
        case NK::ArrayLit:   // …and `<b c>`, which is an Array literal of words
            for (auto& it : static_cast<const ArrayLit*>(b)->items)
                if (!pureSubscriptBase(it.get())) return false;
            return true;
        default: return false;
    }
}

// Does anything declare the operator `name` spells — `infix:<op>`,
// `prefix:<op>`, `postfix:<op>`, `circumfix:<…>`, `postcircumfix:<…>`? A
// name of any other shape is not this question's, and answers true. Rakudo
// refuses an operator nobody declared as an undeclared routine, by either
// spelling (`infix:<nosuch>(42)`, `&infix:<nosuch>`); the call form here gave
// back its one argument, and the `&` form a working Callable, so a typo in an
// operator's name passed in silence (found by FatRoast, 2026-10-19).
//
// Declared means: CORE has it (Rakudo's own list, `CORE::.keys` on
// 2026-10-19), the scope does, or it is a metaoperator over one that is —
// R S Z X !, hyper, `op=` on an infix, `[op]` and `[\op]` as a prefix. Last,
// whatever infix the engine can apply counts too, so nothing the call form
// already evaluated is refused now; an operator CORE has and the engine lacks
// keeps its X::NYI.
static bool opDeclaredHere(Interpreter& I, const std::string& full) {
    if (I.tctx().cur && I.tctx().cur->find("&" + full)) return true;
    return I.global_ && I.global_->find("&" + full);
}
static bool startsWithHyper(const std::string& s, size_t& n) {
    if (s.compare(0, 2, ">>") == 0 || s.compare(0, 2, "<<") == 0 ||
        s.compare(0, 2, "\xC2\xBB") == 0 || s.compare(0, 2, "\xC2\xAB") == 0) { n = 2; return true; }
    return false;
}
static bool endsWithHyper(const std::string& s, size_t& n) {
    if (s.size() < 2) return false;
    const std::string t = s.substr(s.size() - 2);
    if (t == ">>" || t == "<<" || t == "\xC2\xBB" || t == "\xC2\xAB") { n = 2; return true; }
    return false;
}
static const std::set<std::string> kCoreInfixOps = {
    "!=", "!~~", "%%", "%", "&&", "&", "(&)", "(+)", "(-)", "(.)", "(==)", "(^)", "(cont)",
    "(elem)", "(|)", "**", "*", "+&", "+", "+^", "+|", ",", "-", "...", "...^", "..", "..^",
    "//", "/", "=:=", "===", "==", "=", "=~=", "=~", "?&", "?^", "?|", "X", "Z", "^...",
    "^...^", "^..", "^..^", "^", "^^", "^\xE2\x80\xA6", "^\xE2\x80\xA6^", "after", "and",
    "andthen", "before", "but", "cmp", "coll", "div", "does", "eq", "eqv", "gcd", "ge", "gt",
    "lcm", "le", "leg", "lt", "max", "min", "minmax", "mod", "ne", "notandthen", "o", "or",
    "orelse", "unicmp", "x", "xor", "xx", "|", "||", "~&", "~", "~^", "~|", "~~",
    "\xC3\x97", "\xC3\xB7", "\xE2\x80\xA6", "\xE2\x80\xA6^", "\xE2\x87\x92", "\xE2\x88\x88",
    "\xE2\x88\x89", "\xE2\x88\x8A", "\xE2\x88\x8B", "\xE2\x88\x8C", "\xE2\x88\x8D",
    "\xE2\x88\x92", "\xE2\x88\x96", "\xE2\x88\x98", "\xE2\x88\xA9", "\xE2\x88\xAA",
    "\xE2\x89\x85", "\xE2\x89\xA0", "\xE2\x89\xA1", "\xE2\x89\xA2", "\xE2\x89\xA4",
    "\xE2\x89\xA5", "\xE2\x89\xBC", "\xE2\x89\xBD", "\xE2\x8A\x82", "\xE2\x8A\x83",
    "\xE2\x8A\x84", "\xE2\x8A\x85", "\xE2\x8A\x86", "\xE2\x8A\x87", "\xE2\x8A\x88",
    "\xE2\x8A\x89", "\xE2\x8A\x8D", "\xE2\x8A\x8E", "\xE2\x8A\x96", "\xE2\x9A\x9B+=",
    "\xE2\x9A\x9B-=", "\xE2\x9A\x9B=", "\xE2\x9A\x9B\xE2\x88\x92=", "\xE2\xA9\xB5",
    "\xE2\xA9\xB6", "(<)", "(<+)", "(<=)", "(>)", "(>+)", "(>=)", "+<", "+>", "<=>", "<=",
    "<", "=>", ">=", ">", "~<", "~>"};
static const std::set<std::string> kCorePrefixOps = {
    "!", "++", "++\xE2\x9A\x9B", "+", "+^", "--", "--\xE2\x9A\x9B", "-", "?", "?^", "^",
    "let", "not", "so", "temp", "|", "~", "~^", "\xE2\x88\x92", "\xE2\x9A\x9B"};
static const std::set<std::string> kCorePostfixOps = {
    "++", "--", "i", "\xE2\x81\xBF", "\xE2\x9A\x9B++", "\xE2\x9A\x9B--"};
static const std::set<std::string> kCoreCircumfixOps = {":{ }", "[ ]", "{ }"};
static const std::set<std::string> kCorePostcircumfixOps = {"[ ]", "[; ]", "{ }", "{; }"};
// A TYPED Array operand of a hyper keeps its type on the result when every element still fits it
// (`my Int @a; @a >>*>> 4` is an Array[Int]), and the answer is a plain List when one does not (`@a >>/>> 4`) — S03-metaops/hyper.t
Value typedHyperResult(Interpreter& I, const Value& l, const Value& r, Value res) {   // (…and its LEFT operand's container: `$[1,2] »+« $[3,4]` is `$[4, 6]`)
    if (l.itemized && (res.t == VT::Array || res.t == VT::Hash || res.t == VT::Range)) res.itemized = true;
    const Value* typed = (l.t == VT::Array && !l.isList && !l.ofType().empty()) ? &l
                       : (r.t == VT::Array && !r.isList && !r.ofType().empty()) ? &r : nullptr;
    if (!typed || res.t != VT::Array || !res.arr() || isNativeTypeName(typed->ofType())) return res;
    bool fits = true;
    for (auto& e : *res.arr()) if (!I.typeOrSubsetMatches(e, typed->ofType())) { fits = false; break; }
    if (fits) { res.isList = false; res.ofTypeM() = typed->ofType(); }
    else { res.isList = true; res.ofTypeM() = ""; }
    return res;
}

// The operands a reduction takes from ONE Array: its elements, which an Array
// holds in containers. Under a hyper operator, whose answer takes its left
// operand's container, that is what makes `[»+«] @a` one item, `$[…]`, as in
// Rakudo (rakudo#5951); a List's elements and every other operator are as they were.
void reduceArrayElems(const std::string& op, const Value& arr, ValueList& items) {
    const std::string o = !op.empty() && op[0] == '\\' ? op.substr(1) : op;
    auto marker = [&](size_t at) { return o.compare(at, 2, ">>") == 0 || o.compare(at, 2, "<<") == 0 ||
                                          o.compare(at, 2, "\xC2\xBB") == 0 || o.compare(at, 2, "\xC2\xAB") == 0; };
    const bool items_ = o.size() > 4 && marker(0) && marker(o.size() - 2) && !arr.isList && arr.s != "Seq";
    for (auto& x : *arr.arr()) {
        items.push_back(x);
        if (items_ && (x.t == VT::Array || x.t == VT::Hash || x.t == VT::Range)) items.back().itemized = true;
    }
}
// `CALLERS::<$_>` reaches a routine's own `$_`, or the mainline's, which are
// dynamic, but not the topic a `given`, a `for` or any block binds, which is
// a parameter of that block (rakudo#2639: `given 'foo' { f() }` with
// `CALLERS::('$_')` in f answers the mainline's Any). Every other name as before.
// EVAL'd code is judged alone, but it sees its caller's imports, as in Rakudo:
// `use Test; EVAL 'ok 1'` calls Test's `ok`. So a Test or NativeCall routine
// the check found undeclared is no finding when the calling scope has the
// module: Test by the marker its `use` leaves in that scope, NativeCall by the
// names it installs.
void dropGatedInScope(Interpreter& I, std::vector<DoomedCall>& dc) {
    dc.erase(std::remove_if(dc.begin(), dc.end(), [&](const DoomedCall& d) {
        const char* mod = d.undeclared ? gatedModuleOf(d.name) : nullptr;
        if (!mod) return false;
        if (!std::strcmp(mod, "Test")) return I.tctx().cur && I.tctx().cur->find("\x01import:Test") != nullptr;
        return I.global_ && I.global_->find("NativeCall") != nullptr;
    }), dc.end());
}
bool callersSees(Interpreter& I, Env* frame, const std::string& name) {
    if (name != "$_" || I.langRev_ < 1) return true;   // (6.c's `$_` is dynamic everywhere)
    for (Env* e = frame; e; e = e->parent.get()) {
        const bool here = (!e->vars.empty() && e->vars.find(name) != e->vars.end()) || (e->layout && e->padFind(name));
        if (here) return e->routineFrame || !e->parent || e == I.global_.get();
        if (e->routineFrame || e->callEnv) return false;
    }
    return false;
}
bool corePrefixName(const std::string& n) { return n.size() > 10 && kCorePrefixOps.count(n.substr(9, n.size() - 10)); }
bool coreUnaryOp(const std::string& cat, const std::string& op) {   // (Parser::takeModule)
    return (cat == "prefix" ? kCorePrefixOps : kCorePostfixOps).count(op) != 0;
}
static const std::set<std::string>* coreOpsOf(const std::string& cat) {
    return cat == "infix" ? &kCoreInfixOps : cat == "prefix" ? &kCorePrefixOps
         : cat == "postfix" ? &kCorePostfixOps : cat == "circumfix" ? &kCoreCircumfixOps
         : cat == "postcircumfix" ? &kCorePostcircumfixOps : nullptr;
}
// For the C++ backend (Codegen::knownOp): does the run-time dispatch apply
// `op`? An operator the backend hands it unlowered and it does not know died
// "Unsupported operator" in the binary, so the program bundles instead.
bool arithOpKnown(const std::string& op) {
    try { applyArith(op, Value::integer(1), Value::integer(1)); }
    catch (RakuError& e) { return e.message.rfind("Unsupported operator", 0) != 0; }
    catch (...) {}
    return true;
}
static bool infixDeclared(Interpreter& I, const std::string& op, int depth) {
    if (op.empty() || depth > 8) return false;
    if (kCoreInfixOps.count(op) || opDeclaredHere(I, "infix:<" + op + ">")) return true;
    size_t n = 0;
    if (op.size() > 4 && startsWithHyper(op, n)) {   // »+« and >>+<<, either way round
        size_t m = 0;
        if (endsWithHyper(op, m) && op.size() > n + m)
            return infixDeclared(I, op.substr(n, op.size() - n - m), depth + 1);
    }
    if (op.size() > 1 && std::strchr("RSZX!", op[0]) && infixDeclared(I, op.substr(1), depth + 1)) return true;
    if (op.size() > 1 && op.back() == '=' && infixDeclared(I, op.substr(0, op.size() - 1), depth + 1)) return true;
    if (depth > 0 || op[0] == '&') return false;
    // the operators the engine applies that CORE spells through a metaop or
    // not at all: whatever the fold the call form makes does not refuse
    try { I.applyBinOpPublic(op, Value::integer(1), Value::integer(1)); }
    catch (RakuError& e) { return e.message.rfind("Unsupported operator", 0) != 0; }
    catch (...) {}
    return true;
}
// `infix:<op>` → "infix" and "op" (the `«op»` and `<<op>>` spellings too);
// false for a name of no operator's shape
static bool splitOperatorName(const std::string& name, std::string& cat, std::string& op) {
    const size_t c = name.find(':');
    if (c == std::string::npos || c + 2 >= name.size() || name.back() == ':') return false;
    cat = name.substr(0, c);
    if (name[c + 1] == '<' && name.back() == '>') op = name.substr(c + 2, name.size() - c - 3);
    else if (name.compare(c + 1, 2, "\xC2\xAB") == 0 && name.size() >= c + 5 &&
             name.compare(name.size() - 2, 2, "\xC2\xBB") == 0)
        op = name.substr(c + 3, name.size() - c - 5);
    else return false;
    // `infix:<<∈>>` — the operator inside a second pair of angles, except the
    // ones that are themselves `<…>`-shaped (`infix:<<=>>` is `<=>`)
    if (op.size() > 2 && op.front() == '<' && op.back() == '>' && op != "<=>" && op != "<==>" &&
        op != "<->" && op != "<<>>")
        op = op.substr(1, op.size() - 2);
    return coreOpsOf(cat) != nullptr;
}
bool operatorNameDeclared(Interpreter& I, const std::string& name) {
    std::string cat, op;
    if (!splitOperatorName(name, cat, op)) return true;
    // (CORE first: `&infix:<+>` may sit in a hot loop, and the table is cheap)
    if (coreOpsOf(cat)->count(op) || opDeclaredHere(I, name) || opDeclaredHere(I, cat + ":<" + op + ">") ||
        I.builtinPtr(name))
        return true;
    size_t n = 0;
    if (cat == "infix") return infixDeclared(I, op, 0);
    if (cat == "prefix" && op.size() > 2 && endsWithHyper(op, n))   // -« : the hyper prefix
        return operatorNameDeclared(I, "prefix:<" + op.substr(0, op.size() - n) + ">");
    if (cat == "prefix" && op.size() > 2 && op.front() == '[' && op.back() == ']') {   // [+], [\+]
        std::string in = op.substr(1, op.size() - 2);
        if (!in.empty() && in[0] == '\\') in = in.substr(1);
        return infixDeclared(I, in, 0);
    }
    if (cat == "postfix" && op.size() > 2 && startsWithHyper(op, n))   // »++ : the hyper postfix
        return operatorNameDeclared(I, "postfix:<" + op.substr(n) + ">");
    return false;
}
// The operators of `name`'s category, spelled as names, for its "Did you mean"
void operatorNameCandidates(const std::string& name, std::vector<std::string>& out) {
    std::string cat, op;
    if (!splitOperatorName(name, cat, op)) return;
    for (auto& o : *coreOpsOf(cat)) out.push_back(cat + ":<" + o + ">");
}

#ifdef RAKUPP_NODE_COUNT
// IR campaign instrumentation (phase I0, docs/dev/experiments/IR-PLAN.md).
// Compiled in ONLY with -DRAKUPP_NODE_COUNT, so a shipped build carries neither
// the counters nor the increments. It answers the question the plan's escape
// hatch rests on: how many AST nodes does a run actually visit? Without that,
// the per-node crossing cost measured by tools/ir-boundary.cpp cannot be turned
// into a fraction of runtime.
unsigned long long g_evalNodes = 0, g_execStmts = 0;
namespace {
struct NodeCountReport {
    ~NodeCountReport() {
        fprintf(stderr, "[node-count] eval=%llu exec=%llu\n", g_evalNodes, g_execStmts);
    }
} g_nodeCountReport;
}  // namespace
#endif

// A type parameterized at run time, `CArray[$T]` / `Array[$T]` / `Buf[$U]`:
// the base type with the parameter appended to the ones it has. The
// interpreter's Index and the compiled rtIndexGet both answer it here; the
// compiled one subscripted the type object instead — Nil, and a NULL handed
// to C when the type was a CArray (#261).
// Several at once, `Hash[$V, $K]` / `Hash[v, k]`, are a list of type objects:
// each is appended in turn, as the written `Hash[Int, Str]` has them.
Value rtParameterizeType(const Value& type, const Value& param) {
    if (param.t == VT::Array) {
        Value ty = type;
        for (auto& p : *param.arr()) ty = rtParameterizeType(ty, p);
        return ty;
    }
    Value ty = Value::typeObj(type.s);
    ty.ofTypeM() = type.ofType().empty() ? param.s.copyText() : type.ofType() + "," + param.s;
    return ty;
}
// (the list rtParameterizeType takes: two or more type objects, not an item)
bool isTypeParamList(const Value& v) {
    if (!(v.t == VT::Array && v.isList && !v.itemized && !v.ext() && v.arr() && v.arr()->size() >= 2)) return false;
    for (auto& e : *v.arr()) if (e.t != VT::Type) return false;
    return true;
}


// A write through every element of a SLICE — `@a[0, 1]»++`, `$set<a b>»++`,
// `%h<a b> Z= 1, 2`. What each element holds now (read as `@a[…]` reads it,
// vivifying nothing) goes to `f`, and the values it answers go back through
// sliceStore, exactly as `@a[0, 1] = …` would store them: a missing element is
// MADE by the write, as Rakudo's slice containers are, and a QuantHash or a
// typed container applies its own rule (#305). `f` may answer fewer values
// than there are elements; only that many are written. False, and nothing
// stored, when `ix` is not a slice of a container this can store into (a
// subscript it had to evaluate to learn that is parked for the caller).
bool Interpreter::sliceRewrite(Index* ix, const std::function<ValueList(const ValueList&)>& f, Value& out) {
    if (!ix->index || ix->multiDim || !ix->adverb.empty() || !ix->base || ix->base->kind == NK::Call) return false;
    if (!writtenSlice(ix->index.get()) && !listNamed(tctx().cur.get(), ix->index.get())) return false;
    Value keys;
    ValueList ks;
    Value* bp = slicePlace(ix, keys, ks);
    parkSubscript(ix->index.get(), keys);
    if (!bp) return false;
    const ValueList olds = eval(ix).flatten();
    ValueList news = f(olds);
    if (news.size() < olds.size()) {
        if (!ks.empty()) ks.resize(news.size());
        else for (size_t i = news.size(); i < olds.size(); i++) news.push_back(olds[i]);   // (a Range's: as it was)
    }
    Value rv = Value::array();
    rv.isList = true;
    *rv.arr() = std::move(news);
    out = sliceStore(*bp, keys, std::move(ks), rv, ix->isHash, false, containerNameOf(ix->base.get(), ix->isHash ? '%' : '@'));
    rwWriteThrough(ix->base.get());
    return true;
}

// The container a slice subscript stores into, with the keys it names there; null
// when the subscript is one element's. A star answers for the container's size
// first (`^(*-1)`, `*`). `ks` is empty for a Range, which sliceStore resolves:
// the read and the store agree on it. `keys` is always what the caller parks.
Value* Interpreter::slicePlace(Index* ix, Value& keys, ValueList& ks) {
    keys = subscriptKey(ix->index.get());
    const bool star = keys.t == VT::Whatever ||
                      (!ix->isHash && keys.t == VT::Code && keys.code() && keys.code()->ci().isWhateverCode);
    auto many = [&] { return (keys.t == VT::Array || keys.t == VT::Range) && !keys.itemized && !keys.ext() && !isJunction(keys); };
    if (!star && !many()) return nullptr;
    Value* bp = lvalue(ix->base.get(), /*asInvocant=*/true);
    if (!bp) return nullptr;
    if (star) {
        Value* c = boxedElems(bp, ix->isHash);
        if (ix->isHash && c->t == VT::Hash && c->hash()) {
            Value all = Value::array(); all.isList = true;
            for (auto& kv : *c->hash()) all.arr()->push_back(Value::str(kv.first));
            keys = std::move(all);
        }
        else if (!ix->isHash && c->t == VT::Array && c->arr()) {
            const long long n = (long long)c->arr()->size();
            keys = keys.t == VT::Whatever ? Value::range(0, n, false, true) : whateverPos(keys, n);
        }
        if (!many()) return nullptr;
    }
    if (keys.t != VT::Range) ks = keys.flatten();
    return bp;
}

// An ordinary `=` of a list worked out already, over the target as it is written.
Value Interpreter::assignListTo(Expr* target, Value vals) {
    auto tmpEnv = makeSlabShared<Env>(); tmpEnv->parent = tctx().cur;
    vals.isList = true; vals.itemized = false;
    tmpEnv->define("@__hyper_assign", vals);
    Assign tmpA;
    tmpA.op = "=";
    tmpA.target.reset(target);               // borrowed: released below
    tmpA.value = std::make_unique<VarExpr>("@__hyper_assign");
    struct Back { Assign& a; ExecContext& t; std::shared_ptr<Env> s;
        ~Back() { (void)a.target.release(); t.cur = s; } } back{tmpA, tctx(), tctx().cur};
    tctx().cur = tmpEnv;
    return evalAssign(&tmpA);
}

// `@a[0, 1] .= reverse` stores as `@a[0, 1] = @a[0, 1].reverse` does: a value an
// element, none left over an undefined one. It went to `@a[2]`, the element
// numbered by how many keys there are. False when `ix` is one element's.
bool Interpreter::sliceTake(Index* ix, const Value& v, Value& out) {
    if (ix->index && ix->base && ix->multiDim && ix->adverb.empty() && v.t == VT::Array && dimSlice(ix)) return out = assignListTo(ix, v), true;
    if (!ix->index || !ix->base || ix->multiDim || ix->semicolonSub || ix->zen || !(ix->adverb.empty() || ix->adverb == "v")) return false;
    const NK k = ix->index->kind;
    if (!writtenSlice(ix->index.get()) && !listNamed(tctx().cur.get(), ix->index.get()) && k != NK::Call && k != NK::MethodCall && k != NK::Index && k != NK::Binary) return false;
    Value keys;
    ValueList ks;
    Value* bp = slicePlace(ix, keys, ks);
    parkSubscript(ix->index.get(), keys);
    if (!bp) return false;
    out = sliceStore(*bp, keys, std::move(ks), v, ix->isHash, false, containerNameOf(ix->base.get(), ix->isHash ? '%' : '@'));
    rwWriteThrough(ix->base.get());
    return true;
}

bool rtSliceTake(Interpreter& I, Value& base, const Value& key, bool isHash, const char* name,
                 const std::function<void(Value&)>& apply, Value& out) {
    if (key.itemized || key.ext() || isJunction(key)) return false;
    Value vals = rtIndexGet(base, key, isHash);
    apply(vals);
    vals.itemized = false;
    out = I.sliceStore(base, key, key.t == VT::Range ? ValueList() : key.flatten(), vals, isHash, false, name);
    return true;
}

// The metaop over an assignment, applied to each element of a SLICE or each
// container of a LIST: `@a[0, 1] Z= 7, 8`, `%h<a b> Z+= 1, 2`, `($p, $q) Z= 1, 2`.
// Z pairs element i with value i, as many as the shorter side has; X applies
// every value to each element in turn (`@b[0, 1] X+= 10, 20` adds 30 to both).
// A missing element is made by the write (sliceRewrite, #305). False when the
// target is neither, which leaves it to the whole-container path.
bool Interpreter::zipCrossAssignEach(Assign* a, Value& out) {
    const bool zip = a->op[0] == 'Z';
    const std::string inner = a->op.substr(1, a->op.size() - 2);   // "" for `Z=` and `X=`
    auto combine = [&](Value cur, const Value& r) -> Value {
        if (inner.empty()) return r;
        if (cur.t == VT::Any || cur.t == VT::Nil || cur.t == VT::Type) {   // (as `$x Z+= 2` starts)
            if (inner == "+" || inner == "-") cur = Value::integer(0);
            else if (inner == "*" || inner == "**") cur = Value::integer(1);
            else if (inner == "~") cur = Value::str("");
        }
        return applyBinOp(inner, cur, r);
    };
    auto valuesOf = [&](size_t want) -> ValueList {
        Value rhs = eval(a->value.get());
        if ((rhs.t == VT::Range && isEndlessRange(rhs)) || (rhs.t == VT::Array && rhs.ext()))
            rhs = methodCall(rhs, "head", ValueList{Value::integer((long long)want)});
        if (rhs.t == VT::Range) return rhs.flatten();
        if (rhs.t == VT::Array && rhs.arr() && !rhs.itemized) return rhs.flatten();
        return ValueList{rhs};
    };
    auto apply = [&](const ValueList& olds) {
        const ValueList rs = valuesOf(olds.size());
        ValueList news;
        if (zip) for (size_t i = 0; i < olds.size() && i < rs.size(); i++) news.push_back(combine(olds[i], rs[i]));
        else if (!rs.empty())
            for (const Value& o : olds) {
                Value v = o;
                for (const Value& r : rs) v = combine(v, r);
                news.push_back(v);
            }
        return news;
    };
    if (a->target->kind == NK::Index) return sliceRewrite(static_cast<Index*>(a->target.get()), apply, out);
    // a list of scalar containers, each assigned as `$p = …` would be
    auto* le = static_cast<ListExpr*>(a->target.get());
    if (le->items.empty()) return false;
    for (auto& it : le->items) {
        if (!it || it->kind != NK::VarExpr) return false;
        auto* v = static_cast<VarExpr*>(it.get());
        if (v->declare || v->name.size() < 2 || v->name[0] != '$') return false;
    }
    ValueList olds;
    for (auto& it : le->items) olds.push_back(eval(it.get()));
    const ValueList news = apply(olds);
    out = Value::array();
    out.isList = true;
    for (size_t i = 0; i < news.size(); i++) out.arr()->push_back(assignChecked(le->items[i].get(), news[i]));
    return true;
}

} // namespace rakupp

namespace rakupp {

// `&f = …` / `&f := …` (#301): an `&` container holds a Callable. The store runs
// as any other (evalAssign re-enters for THIS node without the check), and what
// landed is judged: Nil resets it to (Callable), and anything that is no Callable
// puts the old value back and is refused, as Rakudo refuses `my &f = 42`.
Value Interpreter::ampCheckedAssign(Assign* a, bool sink) {
    auto* tv = static_cast<VarExpr*>(a->target.get());
    if (tv->declare && tv->d().declScope == "constant") return evalAssign(a, sink);
    Value* before = tv->declare || !tctx().cur ? nullptr : tctx().cur->find(tv->name);
    const bool had = before != nullptr;
    Value old = had ? *before : Value();
    Value r = evalAssign(a, sink);
    Value* now = tctx().cur ? tctx().cur->find(tv->name) : nullptr;
    Value attr;   // `&!cb = …` lives in the object: read it back there
    if (!now && tv->name.size() > 2 && tv->name[1] == '!') { attr = eval(tv); now = &attr; }
    if (!now) return r;
    if (now != &attr && (now->t == VT::Nil || now->t == VT::Any) && !routineRefExpr(a->value.get())) { *now = Value::typeObj("Callable"); return sink ? r : *now; }
    if (now->t == VT::Code || now->t == VT::Nil || now->t == VT::Any || typeOrSubsetMatches(*now, "Callable")) return r;
    const Value got = *now;
    if (had && now != &attr) *now = old;
    const bool bind = opEq(a->op, ":=");
    const std::string seen = plainTypeName(got.typeName()) + " (" + (isDefined(got) ? typeCheckRepr(got) : got.typeName()) + ")";
    if (bind)
        throwTypedV("X::TypeCheck::Binding", {{"got", got}, {"expected", Value::typeObj("Callable")}},
                    "Type check failed in binding; expected Callable but got " + seen);
    throwTypedV("X::TypeCheck::Assignment",
                {{"got", got}, {"expected", Value::typeObj("Callable")}, {"symbol", Value::str(tv->name)}},
                "Type check failed in assignment to " + tv->name + "; expected Callable but got " + seen);
}


// A compiled `my &f = …` / `&f = …` (Codegen coerceFor): as ampCheckedAssign
// judges the interpreter's store, before it lands.
Value rtCodeStore(const Value& v, const char* name, bool routineRef) {
    if (v.t == VT::Nil || v.t == VT::Any) return routineRef ? v : Value::typeObj("Callable");
    Interpreter* in = Interpreter::liveTarget();
    if (v.t == VT::Code || !in || in->typeOrSubsetMatches(v, "Callable")) return v;
    in->throwTypedV("X::TypeCheck::Assignment",
                    {{"got", v}, {"expected", Value::typeObj("Callable")}, {"symbol", Value::str(name)}},
                    std::string("Type check failed in assignment to ") + name + "; expected Callable but got " +
                    plainTypeName(v.typeName()) + " (" + (isDefined(v) ? typeCheckRepr(v) : v.typeName()) + ")");
}

} // namespace rakupp
